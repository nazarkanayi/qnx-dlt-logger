#pragma once

#include "logger_client.h"
#include "logger_client_internal.h"

#include <cstdint>
#include <memory>
#include <string>

namespace qnx_logger {
namespace internal {
class ProcessLoggerState;
}
} // namespace qnx_logger

namespace qnx_logger {

class LoggerClient::Impl {
public:
    explicit Impl(const std::string &requested_context_id);
    Impl(const std::string &requested_app_id, const std::string &requested_context_id);
    ~Impl();

    bool start();
    void stop();

    bool log(const std::string &message);
    bool running() const;
    const std::string &app() const;
    const std::string &context() const;
    uint64_t dropped() const;
    std::string shared_memory_name() const;

private:
    qnx_logger::internal::LogRingWriter writer;
    std::shared_ptr<qnx_logger::internal::ProcessLoggerState> process_logger_state;
};

} // namespace qnx_logger
