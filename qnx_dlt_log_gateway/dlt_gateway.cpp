#include "dlt_packet.h"
#include "dlt_socket_sender.h"
#include "log_shared_memory.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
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
#include <unistd.h>
#include <unordered_set>
#include <utility>
#include <vector>

#ifndef EOK
#define EOK 0
#endif

namespace {

std::atomic<bool> stop_requested{false};
std::mutex pending_events_mutex;

extern "C" int close(int filedes);

struct GatewayConfig {
    uint16_t port{3490};
    std::string host{"127.0.0.1"};
    DltConfig dlt;
};

struct Source {
    std::string name;
    pid_t pid{};
    int scoid{-1};
    int fd{-1};
    LogSharedMemory *memory{nullptr};
    uint64_t next_sequence{0};
};

void handle_signal(int)
{
    stop_requested.store(true, std::memory_order_release);
}

void print_usage(const char *program)
{
    std::cout << "usage: " << program
              << " [--host PC_IP] [--port 3490] [--ecu QNX1]\n";
}

bool parse_u16(const char *value, uint16_t *parsed)
{
    if (value == nullptr) {
        return false;
    }

    char *end = nullptr;
    const long number = std::strtol(value, &end, 10);
    if (end == value || *end != '\0' || number <= 0 || number > 65535) {
        return false;
    }

    *parsed = static_cast<uint16_t>(number);
    return true;
}

bool parse_args(int argc, char *argv[], GatewayConfig *config)
{
    for (int index = 1; index < argc; ++index) {
        const std::string arg = argv[index];
        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return false;
        }

        if (arg == "--port" && index + 1 < argc) {
            if (!parse_u16(argv[++index], &config->port)) {
                std::cerr << "dlt_gateway: invalid port\n";
                return false;
            }
            continue;
        }

        if ((arg == "--host" || arg == "--udp-host") && index + 1 < argc) {
            config->host = argv[++index];
            continue;
        }

        if (arg == "--ecu" && index + 1 < argc) {
            config->dlt.ecu_id = argv[++index];
            continue;
        }

        std::cerr << "dlt_gateway: unknown or incomplete argument: " << arg << '\n';
        print_usage(argv[0]);
        return false;
    }

    return true;
}

uint64_t start_sequence_for(LogSharedMemory *memory)
{
    return memory->read_sequence.load(std::memory_order_acquire);
}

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

void send_ready_logs(Source &source, DltPacketBuilder *packet_builder, DltSocketSender *sender)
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

        const std::vector<uint8_t> packet =
            packet_builder->build_text_packet(slot, source.next_sequence);
        if (!sender->send_packet(packet)) {
            memory->dropped_by_logger.fetch_add(1, std::memory_order_relaxed);
        }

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
        (void)unused;
        if (!inserted) {
            detach(source);
            continue;
        }

        std::cout << "dlt_gateway: registered pid=" << source.pid << " shm=" << source.name
                  << '\n';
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

                std::cout << "dlt_gateway: disconnected pid=" << source.pid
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
            std::cerr << "dlt_gateway: MsgReceive failed: " << std::strerror(errno) << '\n';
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

int main(int argc, char *argv[])
{
    std::cout.setf(std::ios::unitbuf);
    std::cerr.setf(std::ios::unitbuf);

    GatewayConfig config;
    if (!parse_args(argc, argv, &config)) {
        return 1;
    }

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    DltSocketSender sender;
    if (!sender.open_udp(config.host, config.port)) {
        return 1;
    }

    name_attach_t *attachment = name_attach(nullptr, LOGGER_SERVICE_NAME, 0);
    if (attachment == nullptr) {
        std::cerr << "dlt_gateway: name_attach(" << LOGGER_SERVICE_NAME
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

    DltPacketBuilder packet_builder(config.dlt);
    std::cout << "dlt_gateway: waiting for logger registrations on " << LOGGER_SERVICE_NAME
              << '\n';

    while (!stop_requested.load(std::memory_order_acquire)) {
        drain_pending_sources(&sources, &active_source_names, &pending_sources);
        drain_disconnected_sources(&sources, &active_source_names, &pending_disconnect_scoids);

        for (Source &source : sources) {
            send_ready_logs(source, &packet_builder, &sender);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(20));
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
