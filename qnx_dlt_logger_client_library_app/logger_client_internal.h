#pragma once

#include "log_shared_memory.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <string>

namespace qnx_logger {
namespace internal {

inline uint64_t now_ns()
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

inline bool is_valid_dlt_id(const std::string &id)
{
    if (id.empty() || id.size() > 4) {
        return false;
    }

    for (char value : id) {
        if (!std::isalnum(static_cast<unsigned char>(value))) {
            return false;
        }
    }

    return true;
}

inline std::string normalize_dlt_id(const std::string &id)
{
    std::string normalized = id;
    for (char &value : normalized) {
        value = static_cast<char>(std::toupper(static_cast<unsigned char>(value)));
    }
    return normalized;
}

inline void copy_dlt_id(char *destination, size_t destination_size, const std::string &id)
{
    std::memset(destination, 0, destination_size);
    std::memcpy(destination, id.data(), std::min(id.size(), destination_size));
}

inline void init_memory(LogSharedMemory *memory, uint32_t pid)
{
    memory->magic = LOG_SHM_MAGIC;
    memory->version = LOG_SHM_VERSION;
    memory->pid = pid;
    memory->capacity = LOG_RING_CAPACITY;
    memory->slot_message_bytes = LOG_SLOT_MESSAGE_BYTES;
    memory->reserved = 0;
    memory->write_sequence.store(0, std::memory_order_relaxed);
    memory->read_sequence.store(0, std::memory_order_relaxed);
    memory->dropped_by_logger.store(0, std::memory_order_relaxed);
    memory->dropped_by_client.store(0, std::memory_order_relaxed);

    for (size_t index = 0; index < LOG_RING_CAPACITY; ++index) {
        memory->slots[index].sequence.store(0, std::memory_order_relaxed);
        memory->slots[index].timestamp_ns = 0;
        memory->slots[index].pid = pid;
        std::memset(memory->slots[index].app_id, 0, LOG_APP_ID_BYTES);
        std::memset(memory->slots[index].context_id, 0, LOG_CONTEXT_ID_BYTES);
        memory->slots[index].length = 0;
        std::memset(memory->slots[index].message, 0, LOG_SLOT_MESSAGE_BYTES);
    }
}

class LogRingWriter {
public:
    explicit LogRingWriter(const std::string &requested_context_id)
        : LogRingWriter("APP", requested_context_id)
    {
    }

    LogRingWriter(const std::string &requested_app_id, const std::string &requested_context_id)
        : app_id_(normalize_dlt_id(requested_app_id)),
          context_id_(normalize_dlt_id(requested_context_id)),
          valid_(is_valid_dlt_id(requested_app_id) && is_valid_dlt_id(requested_context_id))
    {
    }

    bool valid() const
    {
        return valid_;
    }

    const std::string &app_id() const
    {
        return app_id_;
    }

    const std::string &context_id() const
    {
        return context_id_;
    }

    bool write(LogSharedMemory *memory, const std::string &message) const
    {
        if (!valid_ || memory == nullptr) {
            return false;
        }

        uint64_t sequence = 0;
        if (!reserve_slot(memory, &sequence)) {
            return false;
        }

        LogSlot &slot = memory->slots[sequence % memory->capacity];
        const size_t length = std::min(message.size(), LOG_SLOT_MESSAGE_BYTES);

        slot.timestamp_ns = now_ns();
        slot.pid = memory->pid;
        copy_dlt_id(slot.app_id, LOG_APP_ID_BYTES, app_id_);
        copy_dlt_id(slot.context_id, LOG_CONTEXT_ID_BYTES, context_id_);
        slot.length = static_cast<uint32_t>(length);
        std::memcpy(slot.message, message.data(), length);
        slot.sequence.store(sequence + 1, std::memory_order_release);
        return true;
    }

private:
    bool reserve_slot(LogSharedMemory *memory, uint64_t *sequence) const
    {
        uint64_t current_write = memory->write_sequence.load(std::memory_order_acquire);

        for (;;) {
            const uint64_t current_read = memory->read_sequence.load(std::memory_order_acquire);
            if (current_write >= current_read + memory->capacity) {
                memory->dropped_by_client.fetch_add(1, std::memory_order_relaxed);
                return false;
            }

            if (memory->write_sequence.compare_exchange_weak(current_write,
                                                             current_write + 1,
                                                             std::memory_order_acq_rel,
                                                             std::memory_order_acquire)) {
                *sequence = current_write;
                return true;
            }
        }
    }

    std::string app_id_;
    std::string context_id_;
    bool valid_{false};
};

} // namespace internal
} // namespace qnx_logger
