#pragma once
#include <string>

class IConnection {
public:
    virtual ~IConnection() = default;
    virtual void execute(const std::string &query) = 0;
    virtual void begin_transaction() = 0;
    virtual void commit() = 0;
    virtual void rollback() = 0;
};
