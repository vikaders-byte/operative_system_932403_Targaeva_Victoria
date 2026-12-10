#include <iostream>
#include <thread>
#include <mutex>
#include <atomic>
#include <memory>
#include <cstring>
#include <cerrno>

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <signal.h>
#include <sys/select.h>

using namespace std;

// ============================================================
// 1. АТОМАРНЫЙ ФЛАГ ДЛЯ ОБРАБОТЧИКА СИГНАЛА
// ============================================================
// std::atomic заменяет volatile sig_atomic_t
atomic<bool> was_sighup{ false };

// Обработчик сигнала SIGHUP
static void sighup_handler(int /*signal_number*/) {
    was_sighup.store(true, memory_order_relaxed);
}

// ============================================================
// 2. RAII-ОБЁРТКА ДЛЯ СОКЕТА
// ============================================================
class Socket {
private:
    int fd;

public:
    explicit Socket(int descriptor) : fd(descriptor) {}

    ~Socket() {
        if (fd != -1) {
            close(fd);
        }
    }

    // Запрещаем копирование
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    // Разрешаем перемещение
    Socket(Socket&& other) noexcept : fd(other.fd) {
        other.fd = -1;
    }

    Socket& operator=(Socket&& other) noexcept {
        if (this != &other) {
            if (fd != -1) close(fd);
            fd = other.fd;
            other.fd = -1;
        }
        return *this;
    }

    int get() const { return fd; }
    bool isValid() const { return fd != -1; }

    void reset(int new_fd) {
        if (fd != -1) close(fd);
        fd = new_fd;
    }
};

// ============================================================
// 3. КЛАСС СЕРВЕРА
// ============================================================
class Server {
private:
    int port;
    unique_ptr<Socket> server_socket;
    unique_ptr<Socket> client_socket;
    atomic<bool> running{ true };
    mutex server_mutex; // Для защиты состояния сервера

    // Инициализация серверного сокета
    bool init_socket() {
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd == -1) {
            perror("socket");
            return false;
        }

        server_socket = make_unique<Socket>(fd);

        // SO_REUSEADDR
        int opt = 1;
        if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) == -1) {
            perror("setsockopt");
            return false;
        }

        // Привязка к адресу
        struct sockaddr_in address;
        memset(&address, 0, sizeof(address));
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        address.sin_port = htons(port);

        if (bind(fd, (struct sockaddr*)&address, sizeof(address)) == -1) {
            perror("bind");
            return false;
        }

        // Прослушивание
        if (listen(fd, 16) == -1) {
            perror("listen");
            return false;
        }

        return true;
    }

    // Регистрация обработчика сигнала
    bool setup_signal_handler() {
        struct sigaction action;
        memset(&action, 0, sizeof(action));
        action.sa_handler = sighup_handler;
        sigemptyset(&action.sa_mask);
        action.sa_flags = 0;

        if (sigaction(SIGHUP, &action, NULL) == -1) {
            perror("sigaction");
            return false;
        }

        // Блокировка сигнала
        sigset_t blocked_mask;
        sigemptyset(&blocked_mask);
        sigaddset(&blocked_mask, SIGHUP);

        if (sigprocmask(SIG_BLOCK, &blocked_mask, NULL) == -1) {
            perror("sigprocmask");
            return false;
        }

        return true;
    }

public:
    explicit Server(int p) : port(p) {}

    bool start() {
        if (!init_socket()) return false;
        if (!setup_signal_handler()) return false;

        cout << "Сервер слушает порт " << port << "..." << endl;

        // Основной цикл с pselect()
        while (running.load()) {
            // Формируем набор дескрипторов
            fd_set read_fds;
            FD_ZERO(&read_fds);
            FD_SET(server_socket->get(), &read_fds);

            int max_fd = server_socket->get();

            if (client_socket && client_socket->isValid()) {
                FD_SET(client_socket->get(), &read_fds);
                if (client_socket->get() > max_fd) {
                    max_fd = client_socket->get();
                }
            }

            // Вызов pselect() с оригинальной маской (разблокирует SIGHUP)
            sigset_t original_mask;
            sigemptyset(&original_mask);

            int ready = pselect(max_fd + 1, &read_fds, NULL, NULL, NULL, &original_mask);

            if (ready == -1) {
                if (errno == EINTR) {
                    // Прерывание сигналом
                }
                else {
                    perror("pselect");
                    break;
                }
            }

            // Обработка сигнала
            if (was_sighup.load(memory_order_relaxed)) {
                cout << ">> Получен сигнал SIGHUP" << endl;
                was_sighup.store(false, memory_order_relaxed);
            }

            // Обработка нового подключения
            if (ready > 0 && FD_ISSET(server_socket->get(), &read_fds)) {
                int new_client = accept(server_socket->get(), NULL, NULL);
                if (new_client == -1) {
                    if (errno != EINTR) {
                        perror("accept");
                    }
                }
                else {
                    lock_guard<mutex> lock(server_mutex);
                    if (!client_socket || !client_socket->isValid()) {
                        client_socket = make_unique<Socket>(new_client);
                        cout << ">> Новое подключение принято (fd=" << new_client << ")" << endl;
                    }
                    else {
                        cout << ">> Новое подключение отклонено (уже есть активное)" << endl;
                        close(new_client);
                    }
                }
            }

            // Обработка данных клиента
            if (ready > 0 && client_socket && client_socket->isValid() &&
                FD_ISSET(client_socket->get(), &read_fds)) {
                char buffer[1024];
                ssize_t received = recv(client_socket->get(), buffer, sizeof(buffer), 0);

                if (received > 0) {
                    cout << ">> Получено байт: " << received << endl;
                }
                else if (received == 0) {
                    lock_guard<mutex> lock(server_mutex);
                    cout << ">> Клиент закрыл соединение (fd=" << client_socket->get() << ")" << endl;
                    client_socket.reset();
                }
                else {
                    if (errno != EINTR) {
                        perror("recv");
                        lock_guard<mutex> lock(server_mutex);
                        client_socket.reset();
                    }
                }
            }
        }

        return true;
    }

    void stop() {
        running.store(false);
    }
};

// ============================================================
// 4. ОСНОВНАЯ ФУНКЦИЯ
// ============================================================
int main(int argc, char* argv[]) {
    int port = 8080;
    if (argc > 1) {
        port = atoi(argv[1]);
        if (port <= 0 || port > 65535) {
            cerr << "Неверный порт: " << argv[1] << endl;
            return EXIT_FAILURE;
        }
    }

    Server server(port);

    // Запуск сервера в отдельном потоке
    thread server_thread([&server]() {
        if (!server.start()) {
            cerr << "Ошибка запуска сервера" << endl;
        }
        });

    // Основной поток может делать что-то другое
    // Например, ждать ввода пользователя для остановки
    cout << "Нажмите Enter для остановки сервера..." << endl;
    cin.get();

    server.stop();
    server_thread.join();

    cout << "Сервер остановлен." << endl;
    return EXIT_SUCCESS;
}