#pragma once

#include <cstdint>
#include <memory>
#include <sstream>
#include <string>

namespace qnx_logger {

class LoggerClient {
public:
    // Starts the process logger during construction and releases it in destruction.
    explicit LoggerClient(const std::string &context_id = "APP");
    LoggerClient(const std::string &app_id, const std::string &context_id);
    ~LoggerClient();

    LoggerClient(const LoggerClient &) = delete;
    LoggerClient &operator=(const LoggerClient &) = delete;

    LoggerClient(LoggerClient &&) noexcept;
    LoggerClient &operator=(LoggerClient &&) noexcept;

    bool start();
    void stop();

    bool log(const std::string &message);
    LoggerClient &operator<<(const std::string &message);
    LoggerClient &operator<<(const char *message);

    template <typename T>
    LoggerClient &operator<<(const T &value)
    {
        std::ostringstream stream;
        stream << value;
        log(stream.str());
        return *this;
    }

    bool running() const;
    std::string app_id() const;
    uint64_t dropped() const;
    std::string context_id() const;
    std::string shared_memory_name() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace qnx_logger
