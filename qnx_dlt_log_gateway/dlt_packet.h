#pragma once

#include "log_shared_memory.h"

#include <cstdint>
#include <string>
#include <vector>

struct DltConfig {
    std::string ecu_id{"QNX1"};
};

class DltPacketBuilder {
public:
    explicit DltPacketBuilder(DltConfig config);

    std::vector<uint8_t> build_text_packet(const LogSlot &slot, uint64_t sequence);

private:
    DltConfig config_;
    uint8_t message_counter_{0};
};
