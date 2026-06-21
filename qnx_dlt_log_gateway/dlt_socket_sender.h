#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct sockaddr_in;

class DltSocketSender {
public:
    DltSocketSender() = default;
    ~DltSocketSender();

    DltSocketSender(const DltSocketSender &) = delete;
    DltSocketSender &operator=(const DltSocketSender &) = delete;

    bool open_udp(const std::string &host, uint16_t port);
    void close_all();
    bool send_packet(const std::vector<uint8_t> &packet);

private:
    int socket_fd_{-1};
    std::string host_;
    uint16_t port_{0};
    struct sockaddr_in *destination_{nullptr};
};
