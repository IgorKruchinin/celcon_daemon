#pragma once

#include "../dto/auth_user.h"

#include <string>

class JSON_protocol {
public:
    static inline const std::string &gen_auth_response_success(Authenticated_user user);
    static inline const std::string &gen_get_user_response_success();
    static inline const std::string &gen_error_unauthorized();
    static inline const std::string &gen_error_forbidden();
    static inline const std::string &gen_get_files_response_success();
    static inline const std::string &gen_add_files_response_success();
    static inline const std::string &gen_change_files_response_success();
    static inline const std::string &gen_delete_files_response_success();


};
