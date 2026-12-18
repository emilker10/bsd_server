#include <iostream>
#include <cstring>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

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
    if (listen(listen_fd, SOMAXCONN) < 0) {
        perror("listen");
        return 1;
    }
    std::cout << "Listening on port 8080\n";

    // 5. Принимаем одно соединение
    sockaddr_in client_addr{};
    socklen_t client_len = sizeof(client_addr);
    /*
    Достаёт одно готовое входящее соединение из очереди ядра и создаёт новый сокет специально для общения с этим клиентом.
    */
    int client_fd = accept(listen_fd, (sockaddr*)&client_addr, &client_len);
    if (client_fd < 0) {
        perror("accept");
        return 1;
    }
    std::cout << "Client connected\n";

    // 6. Читаем данные и отправляем обратно (один раз)
    char buffer[1024];
    ssize_t n = recv(client_fd, buffer, sizeof(buffer), 0);
    if (n > 0) {
        send(client_fd, buffer, n, 0);
    }

    // 7. Закрываем сокеты
    close(client_fd);
    close(listen_fd);
    return 0;
}