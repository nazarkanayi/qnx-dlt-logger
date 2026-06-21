#include "dlt_packet.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace {

constexpr uint8_t DLT_HTYP_UEH = 0x01;
constexpr uint8_t DLT_HTYP_MSBF = 0x02;
constexpr uint8_t DLT_HTYP_WEID = 0x04;
constexpr uint8_t DLT_HTYP_WTMS = 0x10;
constexpr uint8_t DLT_HTYP_VERSION_1 = 0x20;

constexpr uint8_t DLT_MSIN_VERBOSE = 0x01;
constexpr uint8_t DLT_MSIN_LOG_INFO = 0x40;
constexpr uint32_t DLT_TYPE_INFO_STRG = 0x00000200;
constexpr uint32_t DLT_TYPE_INFO_SCOD_ASCII = 0x00008000;

void append_u16_be(std::vector<uint8_t> *packet, uint16_t value)
{
    packet->push_back(static_cast<uint8_t>((value >> 8) & 0xff));
    packet->push_back(static_cast<uint8_t>(value & 0xff));
}

void append_u32_be(std::vector<uint8_t> *packet, uint32_t value)
{
    packet->push_back(static_cast<uint8_t>((value >> 24) & 0xff));
    packet->push_back(static_cast<uint8_t>((value >> 16) & 0xff));
    packet->push_back(static_cast<uint8_t>((value >> 8) & 0xff));
    packet->push_back(static_cast<uint8_t>(value & 0xff));
}

void append_fixed_ascii(std::vector<uint8_t> *packet, const std::string &value, size_t width)
{
    for (size_t index = 0; index < width; ++index) {
        const char ch = index < value.size() ? value[index] : '\0';
        packet->push_back(static_cast<uint8_t>(ch));
    }
}

std::string fixed_dlt_id(const char *id, size_t id_size)
{
    std::string value;
    for (size_t index = 0; index < id_size && id[index] != '\0'; ++index) {
        value.push_back(id[index]);
    }

    while (value.size() < 4) {
        value.push_back(' ');
    }
    return value.substr(0, 4);
}

std::string message_text(const LogSlot &slot)
{
    uint32_t length = slot.length;
    if (length > LOG_SLOT_MESSAGE_BYTES) {
        length = LOG_SLOT_MESSAGE_BYTES;
    }
    return std::string(slot.message, slot.message + length);
}

} // namespace

DltPacketBuilder::DltPacketBuilder(DltConfig config)
    : config_(std::move(config))
{
}

std::vector<uint8_t> DltPacketBuilder::build_text_packet(const LogSlot &slot, uint64_t sequence)
{
    (void)sequence;

    const std::string text = message_text(slot);
    const std::string app = fixed_dlt_id(slot.app_id, LOG_APP_ID_BYTES);
    const std::string context = fixed_dlt_id(slot.context_id, LOG_CONTEXT_ID_BYTES);
    const uint32_t timestamp_100us = static_cast<uint32_t>(slot.timestamp_ns / 100000);
    const uint32_t type_info = DLT_TYPE_INFO_STRG | DLT_TYPE_INFO_SCOD_ASCII;
    const uint16_t payload_length = static_cast<uint16_t>(4 + 2 + text.size() + 1);
    const uint16_t standard_header_length = 4 + 4 + 4;
    const uint16_t extended_header_length = 10;
    const uint16_t dlt_length =
        static_cast<uint16_t>(standard_header_length + extended_header_length + payload_length);

    std::vector<uint8_t> packet;
    packet.reserve(dlt_length);

    packet.push_back(DLT_HTYP_VERSION_1 | DLT_HTYP_UEH | DLT_HTYP_MSBF | DLT_HTYP_WEID |
                     DLT_HTYP_WTMS);
    packet.push_back(message_counter_++);
    append_u16_be(&packet, dlt_length);
    append_fixed_ascii(&packet, config_.ecu_id, 4);
    append_u32_be(&packet, timestamp_100us);

    packet.push_back(DLT_MSIN_VERBOSE | DLT_MSIN_LOG_INFO);
    packet.push_back(1);
    append_fixed_ascii(&packet, app, 4);
    append_fixed_ascii(&packet, context, 4);

    append_u32_be(&packet, type_info);
    append_u16_be(&packet, static_cast<uint16_t>(text.size() + 1));
    packet.insert(packet.end(), text.begin(), text.end());
    packet.push_back('\0');

    return packet;
}
