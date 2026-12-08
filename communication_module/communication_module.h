#pragma once
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <openssl/ssl.h>
#include <openssl/err.h>

#include "../core/event_bus_worker.h"

class Communication_module : public Queued_worker {
private:
    int port_;
    std::string cert_file_;
    std::string key_file_;
    int server_fd_;
    SSL_CTX* ctx_;

    std::atomic<bool> running_;
    std::thread acceptor_thread_;

    std::map<int, std::shared_ptr<ClientConnection>> clients_;
    std::mutex clients_mutex_;
public:
    void init_ssl() {
        OPENSSL_init_ssl(0, nullptr);

        const SSL_METHOD* method = TLS_server_method();
        ctx_ = SSL_CTX_new(method);

        SSL_CTX_use_certificate_file(ctx_, cert_file_.c_str(), SSL_FILETYPE_PEM);
        SSL_CTX_use_PrivateKey_file(ctx_, key_file_.c_str(), SSL_FILETYPE_PEM);
        SSL_CTX_check_private_key(ctx_);
    }

    void init_server_socket() {
        server_fd_ = socket(AF_INET, SOCK_STREAM, 0);

        int opt = 1;
        setsockopt(server_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

        struct sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port = htons(port_);

        bind(server_fd_, (struct sockaddr*)&addr, sizeof(addr));
        listen(server_fd_, 128);
    }

    void accept_loop() {
        while (running_) {
            struct sockaddr_in client_addr{};
            socklen_t client_len = sizeof(client_addr);

            int client_fd = accept(server_fd_, (struct sockaddr*)&client_addr, &client_len);
            if (client_fd < 0) continue;

            SSL* ssl = SSL_new(ctx_);
            SSL_set_fd(ssl, client_fd);

            // Выполняем handshake
            if (SSL_accept(ssl) <= 0) {
                SSL_free(ssl);
                close(client_fd);
                continue;
            }

            // Создаем клиентское соединение
            auto client = std::make_shared<ClientConnection>(
                ssl, client_fd,
                [this](const std::string& client_id, const std::string& message) {
                    on_client_message(client_id, message);
                },
                [this, client_fd]() {
                    on_client_disconnect(client_fd);
                }
            );

            {
                std::lock_guard<std::mutex> lock(clients_mutex_);
                clients_[client_fd] = client;
            }

            // Запускаем поток для чтения данных от этого клиента
            std::thread(&NetworkWorker::client_read_loop, this, client).detach();
        }
    }
    void client_read_loop(std::shared_ptr<ClientConnection> client) {
        char buffer[4096];

        while (running_) {
            int bytes = SSL_read(client->ssl_, buffer, sizeof(buffer) - 1);
            if (bytes <= 0) {
                // Клиент отключился
                client->on_disconnect_();
                break;
            }

            buffer[bytes] = '\0';
            std::string message(buffer);

            // Вызываем callback с полученным сообщением
            client->on_message_(std::to_string(client->get_fd()), message);
        }
    }
    void on_client_message(const std::string& client_id, const std::string& message) {
        // Публикуем событие о получении сообщения от клиента
        Event event;
        event.type = "client_message_received";
        event.data["client_id"] = client_id;
        event.data["message"] = message;
        publish_event(event);
    }

    void on_client_disconnect(int client_fd) {
        std::lock_guard<std::mutex> lock(clients_mutex_);
        clients_.erase(client_fd);

        Event event;
        event.type = "client_disconnected";
        event.data["client_fd"] = std::to_string(client_fd);
        publish_event(event);
    }

    void handle_outgoing_message(const Event& event) {
        // Создаем задачу на отправку сообщения клиенту
        Task task;
        task.type = "send_to_client";
        task.data["client_fd"] = event.data.at("client_fd");
        task.data["message"] = event.data.at("message");

        // Отправляем задачу в очередь (метод из queued_worker)
        enqueue_task(task);
    }
protected:
    void process_task(const Task &task) override {

    }
};
