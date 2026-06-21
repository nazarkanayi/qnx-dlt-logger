#include "logger_client_impl.h"

#include "log_shared_memory.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <sys/dispatch.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#ifndef EOK
#define EOK 0
#endif

namespace {

extern "C" pid_t getpid(void);
extern "C" int ftruncate(int, off_t);
extern "C" int close(int);

std::string make_log_memory_name()
{
    return "/tmp/log_memory_" + std::to_string(::getpid());
}

LoggerRegisterMessage make_registration_message(const std::string &shared_memory_name)
{
    LoggerRegisterMessage message{};
    message.type = LOGGER_MSG_REGISTER;
    message.pid = static_cast<uint32_t>(getpid());
    message.shared_memory_size = sizeof(LogSharedMemory);
    std::strncpy(message.shared_memory_name, shared_memory_name.c_str(),
                 sizeof(message.shared_memory_name) - 1);
    return message;
}

} // namespace

namespace qnx_logger {
namespace internal {

class ProcessLoggerState {
public:
    static std::shared_ptr<ProcessLoggerState> acquire()
    {
        std::unique_lock<std::mutex> lock(instance_mutex());
        std::shared_ptr<ProcessLoggerState> state = weak_instance().lock();
        if (state != nullptr) {
            return state;
        }

        state = std::shared_ptr<ProcessLoggerState>(
            new ProcessLoggerState(),
            [](ProcessLoggerState *state_to_delete) {
                std::lock_guard<std::mutex> lock(ProcessLoggerState::instance_mutex());
                delete state_to_delete;
            });

        if (!state->start_locked()) {
            lock.unlock();
            state.reset();
            return nullptr;
        }

        weak_instance() = state;
        return state;
    }

    ProcessLoggerState(const ProcessLoggerState &) = delete;
    ProcessLoggerState &operator=(const ProcessLoggerState &) = delete;
    ProcessLoggerState(ProcessLoggerState &&) = delete;
    ProcessLoggerState &operator=(ProcessLoggerState &&) = delete;

    ~ProcessLoggerState()
    {
        stop();
    }

    uint64_t dropped() const
    {
        LogSharedMemory *active_memory = memory;
        if (active_memory == nullptr) {
            return 0;
        }

        return active_memory->dropped_by_client.load(std::memory_order_acquire);
    }

    LogSharedMemory *active_memory() const
    {
        return memory;
    }

    std::string shared_memory_name() const
    {
        std::lock_guard<std::mutex> lock(lifecycle_mutex);
        return memory_name;
    }

private:
    ProcessLoggerState() = default;

    static std::mutex &instance_mutex()
    {
        static std::mutex mutex;
        return mutex;
    }

    static std::weak_ptr<ProcessLoggerState> &weak_instance()
    {
        static std::weak_ptr<ProcessLoggerState> state;
        return state;
    }

    bool start_locked()
    {
        std::lock_guard<std::mutex> lock(lifecycle_mutex);
        memory_name = make_log_memory_name();
        fd = shm_open(memory_name.c_str(), O_CREAT | O_RDWR, 0666);
        if (fd < 0) {
            std::cerr << "logger_client: shm_open(" << memory_name
                      << ") failed: " << std::strerror(errno) << '\n';
            return false;
        }

        if (::ftruncate(fd, sizeof(LogSharedMemory)) < 0) {
            std::cerr << "logger_client: ftruncate failed: " << std::strerror(errno) << '\n';
            cleanup_locked();
            return false;
        }

        void *mapping =
            mmap(nullptr, sizeof(LogSharedMemory), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (mapping == MAP_FAILED) {
            std::cerr << "logger_client: mmap failed: " << std::strerror(errno) << '\n';
            cleanup_locked();
            return false;
        }

        memory = static_cast<LogSharedMemory *>(mapping);
        qnx_logger::internal::init_memory(memory, static_cast<uint32_t>(getpid()));

        monitor_channel_id = ChannelCreate(_NTO_CHF_COID_DISCONNECT);
        if (monitor_channel_id < 0) {
            std::cerr << "logger_client: ChannelCreate failed: " << std::strerror(errno) << '\n';
            cleanup_locked();
            return false;
        }

        stop_requested.store(false, std::memory_order_release);
        started = true;
        monitor_thread = std::thread(&ProcessLoggerState::monitor_connection_death, this);
        return true;
    }

    void stop()
    {
        std::lock_guard<std::mutex> lock(lifecycle_mutex);
        if (!started) {
            return;
        }

        started = false;
        stop_requested.store(true, std::memory_order_release);
        if (monitor_channel_id >= 0) {
            ChannelDestroy(monitor_channel_id);
        }

        if (monitor_thread.joinable()) {
            monitor_thread.join();
        }

        cleanup_locked();
    }

    int register_with_logger()
    {
        const int coid = name_open(LOGGER_SERVICE_NAME, 0);
        if (coid < 0) {
            return -1;
        }

        LoggerRegisterMessage message = make_registration_message(memory_name);
        LoggerRegisterReply reply{};
        const int rc = MsgSend(coid, &message, sizeof(message), &reply, sizeof(reply));

        if (rc < 0) {
            name_close(coid);
            return -1;
        }

        if (reply.status != EOK && reply.status != EALREADY) {
            name_close(coid);
            return -1;
        }

        return coid;
    }

    void monitor_connection_death()
    {
        int logger_coid = -1;
        auto next_registration_retry = std::chrono::steady_clock::now();

        while (!stop_requested.load(std::memory_order_acquire)) {
            if (logger_coid < 0) {
                const auto now = std::chrono::steady_clock::now();
                if (now >= next_registration_retry) {
                    logger_coid = register_with_logger();
                    next_registration_retry = now + std::chrono::seconds(1);
                }

                if (logger_coid < 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    continue;
                }
            }

            struct _pulse pulse {};
            const int rcvid = MsgReceive(monitor_channel_id, &pulse, sizeof(pulse), nullptr);
            if (rcvid == -1) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }

            if (rcvid == 0 && pulse.code == _PULSE_CODE_COIDDEATH) {
                name_close(logger_coid);
                logger_coid = -1;
                next_registration_retry = std::chrono::steady_clock::now();
            }
        }

        if (logger_coid >= 0) {
            name_close(logger_coid);
        }
    }

    void cleanup_locked()
    {
        if (memory != nullptr) {
            munmap(memory, sizeof(LogSharedMemory));
            memory = nullptr;
        }

        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }

        if (!memory_name.empty()) {
            shm_unlink(memory_name.c_str());
            memory_name.clear();
        }

        monitor_channel_id = -1;
    }

    mutable std::mutex lifecycle_mutex;
    bool started{false};
    std::atomic<bool> stop_requested{false};
    std::string memory_name;
    int fd{-1};
    int monitor_channel_id{-1};
    LogSharedMemory *memory{nullptr};
    std::thread monitor_thread;
};

} // namespace internal
} // namespace qnx_logger

namespace qnx_logger {

LoggerClient::Impl::Impl(const std::string &requested_context_id)
    : writer(requested_context_id)
{
}

LoggerClient::Impl::Impl(const std::string &requested_app_id,
                         const std::string &requested_context_id)
    : writer(requested_app_id, requested_context_id)
{
}

LoggerClient::Impl::~Impl()
{
    stop();
}

bool LoggerClient::Impl::start()
{
    if (process_logger_state != nullptr) {
        return true;
    }

    if (!writer.valid()) {
        std::cerr << "logger_client: app id and context id must be 1-4 alphanumeric chars\n";
        return false;
    }

    std::shared_ptr<internal::ProcessLoggerState> acquired_state =
        internal::ProcessLoggerState::acquire();
    if (acquired_state == nullptr) {
        return false;
    }

    process_logger_state = acquired_state;
    return true;
}

void LoggerClient::Impl::stop()
{
    process_logger_state.reset();
}

bool LoggerClient::Impl::log(const std::string &message)
{
    if (process_logger_state == nullptr) {
        return false;
    }

    LogSharedMemory *active_memory = process_logger_state->active_memory();
    if (active_memory == nullptr) {
        return false;
    }

    return writer.write(active_memory, message);
}

bool LoggerClient::Impl::running() const
{
    return process_logger_state != nullptr;
}

const std::string &LoggerClient::Impl::app() const
{
    return writer.app_id();
}

const std::string &LoggerClient::Impl::context() const
{
    return writer.context_id();
}

uint64_t LoggerClient::Impl::dropped() const
{
    if (process_logger_state == nullptr) {
        return 0;
    }

    return process_logger_state->dropped();
}

std::string LoggerClient::Impl::shared_memory_name() const
{
    if (process_logger_state == nullptr) {
        return {};
    }

    return process_logger_state->shared_memory_name();
}

} // namespace qnx_logger
