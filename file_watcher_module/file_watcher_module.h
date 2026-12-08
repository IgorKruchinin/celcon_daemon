// (C) 2026 Boykov Artur - Programming
// (C) 2026 Kruchinin Igor - Revision and Correction
#pragma once

#include "../core/event_bus_worker.h"
#include "../dto/task.h"
#include "../dto/file_info.h"
#include "../events/event.h"

#include <iostream>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <filesystem>
#include <sys/inotify.h>
#include <sys/epoll.h>
#include <unistd.h>
#include <cstring>

namespace fs = std::filesystem;

class File_watcher : public Event_bus_worker {
    int inotify_fd = -1;
    int epoll_fd = -1;
    std::unordered_set<std::string> tracked_files; // Полные пути к целевым файлам
    std::unordered_map<int, std::string> wd_to_path; // wd -> путь к папке (wd - watch descriptor)
    std::unordered_map<std::string, int> path_to_wd;  // путь к папке -> wd
    std::pair<std::string, std::string> split_path(const std::string& filepath) {
        fs::path p(filepath);
        return {p.parent_path().string(), p.filename().string()};
    }
    void init_events() {
        Event_bus_worker::subscribe_to_event("file.watching.watch", [this](const Event &event) {
            handle_watch_file_event(event);
        });
        Event_bus_worker::subscribe_to_event("file.watching.unwatch", [this](const Event &event) {
            handle_unwatch_file_event(event);
        });
    }
public:
    File_watcher(const std::string &worker_id, int pool_size, Config &config, Logger &logger, Event_bus event_bus)
    : Event_bus_worker(worker_id, pool_size, config, logger, event_bus) {
        init_events();
        // Инициализация механизма inotify в неблокирующем режиме.
        inotify_fd = inotify_init1(IN_NONBLOCK);
        if (inotify_fd < 0) {
            throw std::runtime_error("Ошибка в init inotify: " + std::string(strerror(errno)));
        }

        // Cоздание экземпляра epoll для мониторинга событий (при ошибке создания закрывает дескриптор inotify и выбрасывает исключение).
        epoll_fd = epoll_create1(0);
        if (epoll_fd < 0) {
            close(inotify_fd);
            throw std::runtime_error("Ошибка в init epoll: " + std::string(strerror(errno)));
        }

        // Добавление дескриптора событий файловой системы (inotify_fd) в экземпляр epoll (epoll_fd) дл отслеживания появления новых уведомлений об изменениях файлов или каталогов.
        epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.fd = inotify_fd;
        if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, inotify_fd, &ev) < 0) {
            close(epoll_fd);
            close(inotify_fd);
            throw std::runtime_error("Ошибка epoll_ctl: " + std::string(strerror(errno)));
        }
    }

    ~File_watcher() {
        if (epoll_fd >= 0) close(epoll_fd);
        if (inotify_fd >= 0) close(inotify_fd);
    }

    // Динамическое добавление файла
    void watch_file(const std::string& filepath) {
        std::string absolute_path = fs::absolute(filepath).string();
        if (tracked_files.count(absolute_path)) return; // Уже отслеживается

        auto [dir, filename] = split_path(absolute_path);

        // Если за этой папкой еще не следим, добавляем в inotify
        if (!path_to_wd.count(dir)) {
            // Интересующие нас флаги inotify.
            int wd = inotify_add_watch(inotify_fd, dir.c_str(), IN_MODIFY | IN_CREATE | IN_DELETE | IN_ATTRIB | IN_CLOSE_WRITE | IN_MOVED_FROM | IN_MOVED_TO);
            if (wd < 0) {
                logger_.send_log("File_watcher_module: cannot add directory to watching: " + dir + " (" + strerror(errno) + ")", Log_level::Warning);
                return;
            }
            wd_to_path[wd] = dir;
            path_to_wd[dir] = wd;
            logger_.send_log("File_watcher_module: directory watching began: " + dir, Log_level::Info);
        }

        tracked_files.insert(absolute_path);
        logger_.send_log("File_watcher_module: file watching began: " + absolute_path, Log_level::Info);
    }

    // Динамическое удаление файла
    void unwatch_file(const std::string& filepath) {
        std::string absolute_path = fs::absolute(filepath).string();
        if (!tracked_files.count(absolute_path)) return;

        tracked_files.erase(absolute_path);

        auto [dir, filename] = split_path(absolute_path);

        // Проверяем, остались ли другие файлы в этой папке
        bool dir_still_needed = false;
        for (const auto& file : tracked_files) {
            if (split_path(file).first == dir) {
                dir_still_needed = true;
                break;
            }
        }

        // Если в папке больше нет нужных файлов, удаляем watch descriptor
        if (!dir_still_needed && path_to_wd.count(dir)) {
            int wd = path_to_wd[dir];
            inotify_rm_watch(inotify_fd, wd);
            path_to_wd.erase(dir);
            wd_to_path.erase(wd);
        }
    }
    // Цикл обработки событий (вызывать в основном потоке или отдельном)
    void poll_events(int timeout_ms = -1) {
        epoll_event events[1];
        int nfds = epoll_wait(epoll_fd, events, 1, timeout_ms);

        if (nfds < 0) {
            if (errno == EINTR) return;
            logger_.send_log("File_watcher_module: epoll_wait error", Log_level::Warning);

            return;
        }

        for (int i = 0; i < nfds; ++i) {
            if (events[i].data.fd == inotify_fd) {
                char buffer[4096] __attribute__ ((aligned(__alignof__(struct inotify_event))));
                ssize_t len = read(inotify_fd, buffer, sizeof(buffer));

                if (len < 0 && errno != EAGAIN) {
                    logger_.send_log("inotify reading error", Log_level::Warning);
                    return;
                }

                const struct inotify_event* event;
                for (char* ptr = buffer; ptr < buffer + len; ptr += sizeof(struct inotify_event) + event->len) {
                    event = reinterpret_cast<const struct inotify_event*>(ptr);

                    if (event->len > 0) {
                        // Находим родительскую папку по wd
                        if (wd_to_path.count(event->wd)) {
                            std::string dir = wd_to_path[event->wd];
                            std::string full_path = (fs::path(dir) / event->name).string();

                            // ФИЛЬТРАЦИЯ: Проверяем, входит ли этот конкретный файл в список отслеживаемых
                            if (tracked_files.count(full_path)) {

                                // Изменение содержимого файла (версия 2).
                                // Отслеживает событие, когда файл, открытый для изменения, был закрыт.
                                // Ложное срабатывание 1: если открыли файл для изменения, но ничего не изменили и закрыли.
                                // Ложное срабатывание 2: может появляться дважды, если есть временные файлы.
                                // В остальных случаях может работать как аналог IN_MODIFY, только появляется 1 раз, а не несколько (меньше ложных срабатываний).
                                if (event->mask & IN_MODIFY) {
                                    Watching_file_event set_watching_event("file.watching.changed", full_path);
                                    Event_bus_worker::publish_event(set_watching_event);
                                }

                                // Изменение атрибутов файла.
                                // Должно работать.
                                if (event->mask & IN_ATTRIB) {
                                    Watching_file_event set_watching_event("file.watching.changed_attrs", full_path);
                                    Event_bus_worker::publish_event(set_watching_event);
                                }

                                // Удаление файла (версия 2).
                                // С учётом атомарной перезаписи.
                                if (event->mask & IN_DELETE) {
                                    // Проверяем, существует ли файл физически прямо сейчас (для исключения Write-and-Rename)
                                    struct stat buffer;
                                    if (stat(full_path.c_str(), &buffer) == 0) {
                                        // Файл СУЩЕСТВУЕТ. Это была атомарная перезапись!
                                        Watching_file_event set_watching_event("file.watching.changed", full_path);
                                        Event_bus_worker::publish_event(set_watching_event);

                                        // ТУТ ВАЖНО: Если вы отслеживали сам файл (а не папку),
                                        // вам нужно перевыпустить inotify_add_watch, так как старый inode мертв.
                                    } else {
                                        // Файла действительно больше нет в этой папке
                                        Watching_file_event set_watching_event("file.watching.deleted", full_path);
                                        Event_bus_worker::publish_event(set_watching_event);
                                    }
                                }

                            }
                            // Если файла нет в tracked_files, событие просто игнорируется (лишний файл)
                        }
                    }
                }
            }
        }
    }
    void handle_watch_file_event(const Event &event) {
        if (event.get_type() == "file.watching.watch" && auto &watch_event = dynamic_cast<const Watching_file_event>(&event)) {
            std::string path = watch_event.get_file_path();
            watch_file(path);
            Watching_file_event set_watching_event("file.watching.watched", path);
            Event_bus_worker::publish_event(set_watching_event);
        } else {
            logger_.send_log("File_watcher_module: incorrect event attempted for handle: " + event.type, Log_level::Warning);
        }
    }
    void handle_unwatch_file_event(const Event &event) {
        if (event.get_type() == "file.watching.unwatch" && auto &unwatch_event = dynamic_cast<const Watching_file_event>(&event)) {
            std::string path = unwatch_event.get_file_path();
            unwatch_file(path);
            Watching_file_event unset_watching_event("file.watching.unwatched", path);
            Event_bus_worker::publish_event(unset_watching_event);
        } else {
            logger_.send_log("File_watcher_module: incorrect event attempted for handle: " + event.type, Log_level::Warning);
        }
    }

};
