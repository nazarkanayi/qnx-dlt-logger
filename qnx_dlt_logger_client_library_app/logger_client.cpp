#include "logger_client.h"

#include "logger_client_impl.h"

namespace qnx_logger {

LoggerClient::LoggerClient(const std::string &context_id)
    : impl_(new Impl(context_id))
{
    impl_->start();
}

LoggerClient::LoggerClient(const std::string &app_id, const std::string &context_id)
    : impl_(new Impl(app_id, context_id))
{
    impl_->start();
}

LoggerClient::~LoggerClient()
{
    if (impl_) {
        impl_->stop();
    }
}

LoggerClient::LoggerClient(LoggerClient &&) noexcept = default;
LoggerClient &LoggerClient::operator=(LoggerClient &&) noexcept = default;

bool LoggerClient::start()
{
    if (!impl_) {
        return false;
    }

    return impl_->start();
}

void LoggerClient::stop()
{
    if (impl_) {
        impl_->stop();
    }
}

bool LoggerClient::log(const std::string &message)
{
    if (!impl_) {
        return false;
    }

    return impl_->log(message);
}

LoggerClient &LoggerClient::operator<<(const std::string &message)
{
    log(message);
    return *this;
}

LoggerClient &LoggerClient::operator<<(const char *message)
{
    log(message != nullptr ? std::string(message) : std::string());
    return *this;
}

bool LoggerClient::running() const
{
    if (!impl_) {
        return false;
    }

    return impl_->running();
}

std::string LoggerClient::app_id() const
{
    if (!impl_) {
        return {};
    }

    return impl_->app();
}

uint64_t LoggerClient::dropped() const
{
    if (!impl_) {
        return 0;
    }

    return impl_->dropped();
}

std::string LoggerClient::context_id() const
{
    if (!impl_) {
        return {};
    }

    return impl_->context();
}

std::string LoggerClient::shared_memory_name() const
{
    if (!impl_) {
        return {};
    }

    return impl_->shared_memory_name();
}

} // namespace qnx_logger
