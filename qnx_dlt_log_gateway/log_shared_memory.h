#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#ifndef LOG_RING_CAPACITY
#define LOG_RING_CAPACITY 256
#endif

#ifndef LOG_MESSAGE_BYTES
#define LOG_MESSAGE_BYTES 512
#endif

static constexpr uint32_t LOG_SHM_MAGIC = 0x4c4f474d; // LOGM
static constexpr uint32_t LOG_SHM_VERSION = 6;
static constexpr size_t LOG_SLOT_MESSAGE_BYTES = LOG_MESSAGE_BYTES;
static constexpr size_t LOG_SHM_NAME_BYTES = 128;
static constexpr size_t LOG_APP_ID_BYTES = 4;
static constexpr size_t LOG_CONTEXT_ID_BYTES = 4;
static constexpr char LOGGER_SERVICE_NAME[] = "qnx_dlt_log_gateway";

enum LoggerMessageType : uint32_t {
    LOGGER_MSG_REGISTER = 1,
};

struct LoggerRegisterMessage {
    uint32_t type;
    uint32_t pid;
    uint64_t shared_memory_size;
    char shared_memory_name[LOG_SHM_NAME_BYTES];
};

struct LoggerRegisterReply {
    int32_t status;
};

struct LogSlot {
    std::atomic<uint64_t> sequence;
    uint64_t timestamp_ns;
    uint32_t pid;
    char app_id[LOG_APP_ID_BYTES];
    char context_id[LOG_CONTEXT_ID_BYTES];
    uint32_t length;
    char message[LOG_SLOT_MESSAGE_BYTES];
};

struct LogSharedMemory {
    uint32_t magic;
    uint32_t version;
    uint32_t pid;
    uint32_t capacity;
    uint32_t slot_message_bytes;
    uint32_t reserved;
    std::atomic<uint64_t> write_sequence;
    std::atomic<uint64_t> read_sequence;
    std::atomic<uint64_t> dropped_by_logger;
    std::atomic<uint64_t> dropped_by_client;
    LogSlot slots[LOG_RING_CAPACITY];
};
