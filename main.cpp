#include <iostream>
#include <cstring>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/epoll.h>
#include <netinet/in.h>
#include <arpa/inet.h>

// Вспомогательная функция: переводит fd в неблокирующий режим
/*
В первой версии её не было — сокеты блокировали поток на accept() и recv()
*/
int set_nonblocking(int fd) {
    /*
    fcntl - устанавливает флаги открытого дескриптора:
            F_GETFL — прочитать текущие флаги состояния файла/сокета
            F_SETFL — записать новые флаги (flags | O_NONBLOCK, где O_NONBLOCK переводит операции в неблокирующий режим)
    */
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1) return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int main() {
    //1. Создаём сокет
    /*
    socket(AF_INET, SOCK_STREAM, 0): создаёт файловый дескриптор (fd) для TCP-сокета. AF_INET — IPv4, SOCK_STREAM — потоковый (TCP)
    */
    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        perror("socket");
        return 1;
    }

    // 2. Разрешаем повторное использование адреса
    /*
    Когда сервер перезапускается, предыдущий сокет часто остаётся в TIME_WAIT - защита от запоздавших пакетов
    Без SO_REUSEADDR новый bind() на тот же порт упадёт с EADDRINUSE (Address already in use)
    */
    int opt = 1;
    if (setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("setsockopt");
        return 1;
    }

    // 3. Привязываем сокет к порту 8080 на всех интерфейсах
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(8080);
    if (bind(listen_fd, (sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind");
        return 1;
    }

    // 4. Переводим сокет в режим прослушивания
    if (set_nonblocking(listen_fd) < 0) {
        perror("fcntl");
        return 1;
    }

    if (listen(listen_fd, SOMAXCONN) < 0) {
        perror("listen");
        return 1;
    }
    std::cout << "Listening on port 8080 (epoll)\n";

    // 5. Создаём экземпляр epoll вместо одноразового accept()
    int epoll_fd = epoll_create1(0);
    if (epoll_fd < 0) {
        perror("epoll_create1");
        return 1;
    }

    // 6. Регистрируем listen_fd в epoll (чтение + Edge-Triggered)
    epoll_event ev{};
    /*
    Маски событий:
        EPOLLIN - какое событие отслеживать (дескриптор готов к чтению)
        EPOLLET - режим доставки событий (ядро сообщает о готовности только в момент перехода состояния)
    */
    ev.events = EPOLLIN | EPOLLET;
    ev.data.fd = listen_fd;
    /*
    epoll_ctl - добавляет, меняет или удаляет отслеживаемые дескрипторы в экземпляре epoll:
        EPOLL_CTL_ADD - начать следить за целевым дескриптором (listen_fd)
        EPOLL_CTL_DEL - убрать listen_fd из слежки
        EPOLL_CTL_MOD - изменить маску событий для уже добавленного listen_fd
    */
    if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, listen_fd, &ev) < 0) {
        perror("epoll_ctl");
        return 1;
    }

    // Буфер готовых событий, который заполнит epoll_wait()
    epoll_event events[64];

    // 7. Бесконечный event loop вместо одного accept() и одного recv()/send()
    while (true) {
        // Ждём готовности любого зарегистрированного fd
        /*
        epoll_wait - ждёт события на зарегистрированных дескрипторах и возвращает число готовых
        */
        int n = epoll_wait(epoll_fd, events, 64, -1);  //последний параметр: -1 - ждать бесконечно, 0 - вернуть сразу, >0 - ждать указанное время
        if (n < 0) {
            perror("epoll_wait");
            break;
        }

        for (int i = 0; i < n; ++i) {
            int fd = events[i].data.fd;

            if (fd == listen_fd) {
                // Выгребаем ВСЕ накопившиеся соединения в цикле до EAGAIN/EWOULDBLOCK.
                while (true) {
                    // Адрес клиента здесь не сохраняется (nullptr вместо client_addr)
                    int client_fd = accept(listen_fd, nullptr, nullptr);
                    if (client_fd < 0) {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) //коды ошибок: операцию сейчас нельзя выполнить без ожидания, попробуй позже
                            break;
                        perror("accept");
                        break;
                    }
                    // Каждый клиентский сокет делаем неблокирующим и кладём в epoll
                    set_nonblocking(client_fd);
                    epoll_event client_ev{};
                    client_ev.events = EPOLLIN | EPOLLET;
                    client_ev.data.fd = client_fd;
                    epoll_ctl(epoll_fd, EPOLL_CTL_ADD, client_fd, &client_ev);
                    std::cout << "Client fd=" << client_fd << " connected\n";
                }
            }
            else {
                // Читаем данные от клиента в цикле до EAGAIN/EWOULDBLOCK (требование EPOLLET)
                char buf[1024];
                while (true) {
                    ssize_t n_read = recv(fd, buf, sizeof(buf), 0);
                    if (n_read > 0) {
                        send(fd, buf, n_read, 0);
                    }
                    else if (n_read == 0) {
                        // Явно удаляем fd из epoll перед close() и не выходим из сервера
                        std::cout << "Client fd=" << fd << " disconnected\n";
                        epoll_ctl(epoll_fd, EPOLL_CTL_DEL, fd, nullptr);
                        close(fd);
                        break;
                    }
                    else {
                        if (errno == EAGAIN || errno == EWOULDBLOCK)
                            break;
                        perror("recv");
                        epoll_ctl(epoll_fd, EPOLL_CTL_DEL, fd, nullptr);
                        close(fd);
                        break;
                    }
                }
            }
        }
    }

    // 8. Закрываем сокеты
    close(epoll_fd);
    close(listen_fd);
    return 0;
}