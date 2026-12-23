import socket
import threading
import time

# Генератор нагрузки (100 клиентов × 10 000 запросов = 1 млн итераций)
HOST = "127.0.0.1"
PORT = 8080
CLIENTS = 100
ITERATIONS = 10000
PAYLOAD = b"x" * 100

count = 0
lock = threading.Lock()


def worker():
    global count
    local = 0
    try:
        with socket.create_connection((HOST, PORT), timeout=5) as s:
            for _ in range(ITERATIONS):
                s.sendall(PAYLOAD)
                s.recv(100)
                local += 1
    except OSError:
        pass

    with lock:
        count += local


def main():
    t0 = time.perf_counter()
    threads = [threading.Thread(target=worker) for _ in range(CLIENTS)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    dt = time.perf_counter() - t0
    print(f"Done: {count}, RPS: {count / dt:.1f}")


if __name__ == "__main__":
    main()
