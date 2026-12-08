#include "config.h"
#include <iostream>
#include "../exceptions/config_exceptions.h"

Config::Config(const std::string &config_path)
    :config_path_(config_path) {
        read_config();
}

void Config::read_config() {
    std::ifstream file(config_path_);
    if (!file.is_open()) {
        create_default_config();
        file.open(config_path_);
    }

    std::string line;
    while (std::getline(file, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;

        size_t pos = line.find('=');
        if (pos != std::string::npos) {
            std::string key = trim(line.substr(0, pos));
            std::string value = trim(line.substr(pos + 1));
            if (!key.empty()) {
                config_parsed_[key] = value;
            }
        }
    }
}

std::string Config::trim(const std::string& str) {
    size_t first = str.find_first_not_of(" \t\n\r");
    if (std::string::npos == first) return "";
    size_t last = str.find_last_not_of(" \t\n\r");
    return str.substr(first, (last - first + 1));
}

void Config::create_default_config() {
    std::ofstream config_out;
    config_out.open(config_path_);
    if (!in.is_open()) {
        throw Config_create_exception("Failed to open config for create");
    }
    for (const auto &config_record: get_default_config()) {
        config_out << config_record.first << "=" << config_record.second << "\n";
    }
    config_out.close();

}

std::string Config::get_string(const std::string &field_name) {
    return config_parsed_.get(field_name);
}

const Config::get_default_config() {
    static const std::unordered_map<std::string, std::string> default_config = {
        {"checksum_threads", "4"},
        {"connection_port", "9999"}, // Уточнить порт демона
        {"debugging_events", "false"},
        {"log_sql_queries", "false"},
        {"dbms", "mysql"},
        {"syslog_logging", "true"},
        {"database_logging", "true"},
        {"min_log_level", "2"}
        {"file_logging", "true"},
        {"log_path", "/var/log/celcon.log"},
        {"watching_method", "inotify"}
    };
    return default_config;
}

std::string Config::get_string(const std::string &field_name) const {
    auto it = config_parsed_.find(field_name);
    if (it != config_parsed_.end()) {
        return it->second;
    }
    auto def_it = get_default_config().find(field_name);
    if (def_it != get_default_config().end()) {
        return def_it->second;
    }
    return "";
}

int Config::get_value(const std::string &field_name) const {
    std::string val = get_string(field_name);
    try {
        return std::stoi(val);
    } catch (...) {
        return std::stoi(get_default_config().at(field_name));
    }
}

bool Config::get_bool(const std::string &field_name) const {
    std::string val = get_string(field_name);
    std::transform(val.begin(), val.end(), val.begin(), ::tolower);
    return (val == "true" || val == "1" || val == "yes");
}
