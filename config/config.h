#pragma once
#include <unordered_map>
#include <string>

class Config {
    std::unordered_map<std::string, std::string> config_parsed_;
    std::string config_path_;
    static std::string trim(const std::string& str);
public:
    explicit Config(const std::string &config_path = "/etc/celcon.conf");
    void read_config();
    void create_default_config();
    std::string get_string(const std::string &field_name) const;
    int get_value(const std::string &field_name) const;
    bool get_bool(const std::string &field_name) const;
    static const std::unordered_map<std::string, std::string>& get_default_config();
};
