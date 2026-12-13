#include <iostream>
#include <cstdlib>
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

// Обработчик сигнала
volatile sig_atomic_t was_sighup = 0;
volatile sig_atomic_t terminate_server = 0;

static void signal_handler(int sig) {
    if (sig == SIGHUP) {
        was_sighup = 1;
    } else if (sig == SIGINT || sig == SIGTERM) {
        terminate_server = 1;
    }
}

// Доп. функции

void safe_print(const char* msg) {
    write(STDOUT_FILENO, msg, strlen(msg));
}

void safe_close(int fd) {
    if (fd != -1) {
        if (close(fd) == -1) {
            perror("close");
        }
    }
}

// Описание и работа сервера
int main(int argc, char* argv[]) {
    int port = 8080;
    if (argc > 1) {
        port = atoi(argv[1]);
        if (port <= 0 || port > 65535) {
            cerr << "Неверный порт: " << argv[1] << endl;
            return EXIT_FAILURE;
        }
    }

    // Создание TCP-сокета
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) {
        perror("socket");
        return EXIT_FAILURE;
    }

    // Разрешение повторного использования адреса
    int opt = 1;
    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) == -1) {
        perror("setsockopt");
        safe_close(server_fd);
        return EXIT_FAILURE;
    }

    // Привязка сокета к адресу и порту
    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(port);

    if (bind(server_fd, (struct sockaddr*)&address, sizeof(address)) == -1) {
        perror("bind");
        safe_close(server_fd);
        return EXIT_FAILURE;
    }

    // Перевод сокета в режим прослушивания
    if (listen(server_fd, 16) == -1) {
        perror("listen");
        safe_close(server_fd);
        return EXIT_FAILURE;
    }

    cout << "Сервер слушает порт " << port << "..." << endl;

    // Регистрация обработчика SIGHUP
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = signal_handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;

    if (sigaction(SIGHUP, &action, NULL) == -1) {
        perror("sigaction");
        safe_close(server_fd);
        return EXIT_FAILURE;
    }
    if (sigaction(SIGINT, &action, NULL) == -1) {
        perror("sigaction SIGINT");
    }
    if (sigaction(SIGTERM, &action, NULL) == -1) {
        perror("sigaction SIGTERM");
    }

    // Блокировка SIGHUP в основном потоке
    sigset_t blocked_mask;
    sigset_t original_mask;
    sigemptyset(&blocked_mask);
    sigaddset(&blocked_mask, SIGHUP);
    sigaddset(&blocked_mask, SIGINT);
    sigaddset(&blocked_mask, SIGTERM);

    if (sigprocmask(SIG_BLOCK, &blocked_mask, &original_mask) == -1) {
        perror("sigprocmask");
        safe_close(server_fd);
        return EXIT_FAILURE;
    }

    // Основной цикл обработки событий
    int client_fd = -1; 
    bool running = true;

    while (running) {
        // Формируем набор файловых дескрипторов для ожидания
        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(server_fd, &read_fds);

        int max_fd = server_fd;

        if (client_fd != -1) {
            FD_SET(client_fd, &read_fds);
            if (client_fd > max_fd) {
                max_fd = client_fd;
            }
        }

        // Вызов pselect(), проверка готовности дескрипторов
        int ready = pselect(max_fd + 1, &read_fds, NULL, NULL, NULL, &original_mask);

        if (ready == -1) {
            if (errno == EINTR) {
            }
            else {
                perror("pselect");
                break;
            }
        }

        // Обработка SIGHUP
        if (was_sighup) {
            safe_print(">> Получен сигнал SIGHUP\n");
            was_sighup = 0;
        }
         if (terminate_server) {
            safe_print(">> Получен сигнал завершения работы (Ctrl+C или SIGTERM)\n");
            running = false; // Выход из цикла
        }

        // Обработка нового подключения на серверном сокете
        if (ready > 0 && FD_ISSET(server_fd, &read_fds)) {
            int new_client = accept(server_fd, NULL, NULL);
            if (new_client == -1) {
                if (errno != EINTR) {
                    perror("accept");
                }
            }
            else {
                if (client_fd == -1) {
                    client_fd = new_client;
                    cout << ">> Новое подключение принято (fd=" << client_fd << ")" << endl;
                }
                else {
                    cout << ">> Новое подключение отклонено, так как уже есть активное" << endl;
                    safe_close(new_client);
                }
            }
        }

        // Обработка данных на клиентском сокете
        if (ready > 0 && client_fd != -1 && FD_ISSET(client_fd, &read_fds)) {
            char buffer[1024];
            ssize_t received = recv(client_fd, buffer, sizeof(buffer), 0);

            if (received > 0) {
                cout << ">> Получено байт: " << received << endl;
            }
            else if (received == 0) {
                cout << ">> Клиент закрыл соединение (fd=" << client_fd << ")" << endl;
                safe_close(client_fd);
                client_fd = -1;
            }
            else {
                if (errno != EINTR) {
                    perror("recv");
                    safe_close(client_fd);
                    client_fd = -1;
                }
            }
        }
    }

    // Освобождение ресурсов для завершения
    cout << "Завершение работы сервера..." << endl;

    if (client_fd != -1) {
        safe_close(client_fd);
    }
    safe_close(server_fd);

    // Восстанавливаем исходную маску сигналов
    if (sigprocmask(SIG_SETMASK, &original_mask, NULL) == -1) {
        perror("sigprocmask restore");
    }

    return EXIT_SUCCESS;
}