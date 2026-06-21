#include "log_shared_memory.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <mutex>
#include <string>
#include <sys/dispatch.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <thread>
#include <unordered_set>
#include <utility>
#include <unistd.h>
#include <vector>

#ifndef EOK
#define EOK 0
#endif

namespace {

std::atomic<bool> stop_requested{false};
std::mutex pending_events_mutex;

extern "C" {
    int close(int filedes);
}

void handle_signal(int)
{
    stop_requested.store(true, std::memory_order_release);
}

uint64_t start_sequence_for(LogSharedMemory *memory)
{
    return memory->read_sequence.load(std::memory_order_acquire);
}

std::string fixed_id_string(const char *id, size_t id_size)
{
    std::string value;
    for (size_t index = 0; index < id_size && id[index] != '\0'; ++index) {
        value.push_back(id[index]);
    }
    return value;
}

struct Source {
    std::string name;
    pid_t pid{};
    int scoid{-1};
    int fd{-1};
    LogSharedMemory *memory{nullptr};
    uint64_t next_sequence{0};
};

void detach(Source &source)
{
    if (source.memory != nullptr) {
        munmap(source.memory, sizeof(LogSharedMemory));
        source.memory = nullptr;
    }

    if (source.fd >= 0) {
        ::close(source.fd);
        source.fd = -1;
    }
}

int open_source(const LoggerRegisterMessage &message, int scoid, Source *source)
{
    const std::string name(message.shared_memory_name);
    if (name.empty()) {
        return EINVAL;
    }

    if (message.shared_memory_size != sizeof(LogSharedMemory)) {
        return EINVAL;
    }

    const int fd = shm_open(name.c_str(), O_RDWR, 0);
    if (fd < 0) {
        return errno;
    }

    void *mapping = mmap(nullptr, sizeof(LogSharedMemory), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mapping == MAP_FAILED) {
        const int error = errno;
        ::close(fd);
        return error;
    }

    auto *memory = static_cast<LogSharedMemory *>(mapping);
    if (memory->magic != LOG_SHM_MAGIC || memory->version != LOG_SHM_VERSION ||
        memory->capacity != LOG_RING_CAPACITY ||
        memory->slot_message_bytes != LOG_SLOT_MESSAGE_BYTES) {
        munmap(mapping, sizeof(LogSharedMemory));
        ::close(fd);
        return EINVAL;
    }

    source->name = name;
    source->pid = static_cast<pid_t>(message.pid);
    source->scoid = scoid;
    source->fd = fd;
    source->memory = memory;
    source->next_sequence = start_sequence_for(memory);
    return EOK;
}

void print_ready_logs(Source &source)
{
    LogSharedMemory *memory = source.memory;
    const uint64_t capacity = memory->capacity;
    const uint64_t write_sequence = memory->write_sequence.load(std::memory_order_acquire);

    while (source.next_sequence < write_sequence) {
        const size_t index = static_cast<size_t>(source.next_sequence % capacity);
        LogSlot &slot = memory->slots[index];
        const uint64_t slot_sequence = slot.sequence.load(std::memory_order_acquire);
        if (slot_sequence != source.next_sequence + 1) {
            break;
        }

        uint32_t length = slot.length;
        if (length > LOG_SLOT_MESSAGE_BYTES) {
            length = LOG_SLOT_MESSAGE_BYTES;
        }

        const std::string message(slot.message, slot.message + length);
        std::cout << "[pid=" << slot.pid
                  << " app=" << fixed_id_string(slot.app_id, LOG_APP_ID_BYTES)
                  << " ctx=" << fixed_id_string(slot.context_id, LOG_CONTEXT_ID_BYTES)
                  << " seq=" << source.next_sequence
                  << " time_ns=" << slot.timestamp_ns << "] " << message << '\n';

        ++source.next_sequence;
        memory->read_sequence.store(source.next_sequence, std::memory_order_release);
    }
}

void drain_pending_sources(std::vector<Source> *active_sources,
                           std::unordered_set<std::string> *active_source_names,
                           std::vector<Source> *pending_sources)
{
    std::vector<Source> newly_registered;
    {
        std::lock_guard<std::mutex> lock(pending_events_mutex);
        newly_registered.swap(*pending_sources);
    }

    for (Source &source : newly_registered) {
        auto [unused, inserted] = active_source_names->insert(source.name);
        if (!inserted) {
            detach(source);
            continue;
        }

        std::cout << "logger: registered pid=" << source.pid << " shm=" << source.name << '\n';
        active_sources->push_back(std::move(source));
    }
}

void drain_disconnected_sources(std::vector<Source> *active_sources,
                                std::unordered_set<std::string> *active_source_names,
                                std::vector<int> *pending_disconnect_scoids)
{
    std::vector<int> disconnected_scoids;
    {
        std::lock_guard<std::mutex> lock(pending_events_mutex);
        disconnected_scoids.swap(*pending_disconnect_scoids);
    }

    for (int scoid : disconnected_scoids) {
        active_sources->erase(
            std::remove_if(active_sources->begin(), active_sources->end(), [&](Source &source) {
                if (source.scoid != scoid) {
                    return false;
                }

                std::cout << "logger: disconnected pid=" << source.pid
                          << " shm=" << source.name << '\n';
                active_source_names->erase(source.name);
                detach(source);
                return true;
            }),
            active_sources->end());
    }
}

void receive_registrations(name_attach_t *attachment,
                           std::vector<Source> *pending_sources,
                           std::vector<int> *pending_disconnect_scoids)
{
    union ReceiveBuffer {
        struct _pulse pulse;
        LoggerRegisterMessage registration;
    };

    while (!stop_requested.load(std::memory_order_acquire)) {
        ReceiveBuffer receive_buffer{};
        struct _msg_info info{};
        const int rcvid =
            MsgReceive(attachment->chid, &receive_buffer, sizeof(receive_buffer), &info);

        if (rcvid == -1) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == ESRCH || stop_requested.load(std::memory_order_acquire)) {
                break; 
            }
            std::cerr << "logger: MsgReceive failed: " << std::strerror(errno) << '\n';
            continue;
        }

        if (rcvid == 0) {
            if (receive_buffer.pulse.code == _PULSE_CODE_DISCONNECT) {
                std::lock_guard<std::mutex> lock(pending_events_mutex);
                pending_disconnect_scoids->push_back(receive_buffer.pulse.scoid);
            }
            continue;
        }

        LoggerRegisterReply reply{};
        if (receive_buffer.registration.type != LOGGER_MSG_REGISTER) {
            reply.status = ENOSYS;
            MsgReply(rcvid, EOK, &reply, sizeof(reply));
            continue;
        }

        {
            Source source;
            reply.status = open_source(receive_buffer.registration, info.scoid, &source);
            if (reply.status == EOK) {
                std::lock_guard<std::mutex> lock(pending_events_mutex);
                pending_sources->push_back(std::move(source));
            }
        }

        MsgReply(rcvid, EOK, &reply, sizeof(reply));
    }
}

} // namespace

int main()
{
    std::cout.setf(std::ios::unitbuf);
    std::cerr.setf(std::ios::unitbuf);

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    name_attach_t *attachment = name_attach(nullptr, LOGGER_SERVICE_NAME, 0);
    if (attachment == nullptr) {
        std::cerr << "logger: name_attach(" << LOGGER_SERVICE_NAME
                  << ") failed: " << std::strerror(errno) << '\n';
        return 1;
    }

    std::vector<Source> sources;
    std::unordered_set<std::string> active_source_names;
    std::vector<Source> pending_sources;
    std::vector<int> pending_disconnect_scoids;
    sources.reserve(32);
    active_source_names.reserve(32);
    pending_sources.reserve(8);
    pending_disconnect_scoids.reserve(8);

    std::thread registration_thread(receive_registrations,
                                    attachment,
                                    &pending_sources,
                                    &pending_disconnect_scoids);

    std::cout << "logger: waiting for registrations on " << LOGGER_SERVICE_NAME << '\n';
    while (!stop_requested.load(std::memory_order_acquire)) {
        drain_pending_sources(&sources, &active_source_names, &pending_sources);
        drain_disconnected_sources(&sources, &active_source_names, &pending_disconnect_scoids);

        for (Source &source : sources) {
            print_ready_logs(source);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    name_detach(attachment, 0);
    if (registration_thread.joinable()) {
        registration_thread.join();
    }

    drain_pending_sources(&sources, &active_source_names, &pending_sources);
    drain_disconnected_sources(&sources, &active_source_names, &pending_disconnect_scoids);
    for (Source &source : sources) {
        detach(source);
    }

    return 0;
}
