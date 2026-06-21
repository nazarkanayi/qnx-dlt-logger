#include "dlt_socket_sender.h"

#include <cerrno>
#include <cstring>
#include <iostream>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

extern "C" int close(int);

} // namespace

DltSocketSender::~DltSocketSender()
{
    close_all();
}

bool DltSocketSender::open_udp(const std::string &host, uint16_t port)
{
    close_all();

    socket_fd_ = socket(AF_INET, SOCK_DGRAM, 0);
    if (socket_fd_ < 0) {
        std::cerr << "dlt_gateway: socket failed: " << std::strerror(errno) << '\n';
        return false;
    }

    int enabled = 1;
    setsockopt(socket_fd_, SOL_SOCKET, SO_BROADCAST, &enabled, sizeof(enabled));

    destination_ = new sockaddr_in{};
    destination_->sin_family = AF_INET;
    destination_->sin_port = htons(port);
    if (inet_aton(host.c_str(), &destination_->sin_addr) == 0) {
        std::cerr << "dlt_gateway: invalid UDP host " << host << '\n';
        close_all();
        return false;
    }

    host_ = host;
    port_ = port;
    std::cout << "dlt_gateway: sending UDP DLT packets to " << host_ << ':' << port_ << '\n';
    return true;
}

void DltSocketSender::close_all()
{
    if (socket_fd_ >= 0) {
        close(socket_fd_);
        socket_fd_ = -1;
    }

    if (destination_ != nullptr) {
        delete destination_;
        destination_ = nullptr;
    }
}

bool DltSocketSender::send_packet(const std::vector<uint8_t> &packet)
{
    if (socket_fd_ < 0 || destination_ == nullptr) {
        return false;
    }

    const ssize_t sent = sendto(socket_fd_,
                                packet.data(),
                                packet.size(),
                                0,
                                reinterpret_cast<const sockaddr *>(destination_),
                                sizeof(*destination_));
    if (sent < 0) {
        std::cerr << "dlt_gateway: UDP sendto failed: " << std::strerror(errno) << '\n';
        return false;
    }

    return static_cast<size_t>(sent) == packet.size();
}
