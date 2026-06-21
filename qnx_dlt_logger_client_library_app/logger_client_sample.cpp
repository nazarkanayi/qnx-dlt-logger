#include "logger_client.h"

#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace {

void context_loop(qnx_logger::LoggerClient *logger,
                  int message_count,
                  std::chrono::milliseconds interval)
{
    uint64_t dropped = 0;
    const std::string app_id = logger->app_id();
    const std::string context_id = logger->context_id();

    for (int count = 0; count < message_count; ++count) {
        std::ostringstream stream;
        stream << "library sample log " << count << " from app " << app_id
               << " context " << context_id;
        if (!logger->log(stream.str())) {
            ++dropped;
        }

        std::ostringstream operator_stream;
        operator_stream << "operator<< log from " << context_id << " count=" << count;
        *logger << operator_stream.str();
        std::this_thread::sleep_for(interval);
    }

    if (dropped > 0) {
        std::cerr << "context " << context_id << " dropped " << dropped
                  << " log record(s)\n";
    }
}

int parse_positive_int(const char *value, int fallback)
{
    if (value == nullptr) {
        return fallback;
    }

    char *end = nullptr;
    const long parsed = std::strtol(value, &end, 10);
    if (end == value || *end != '\0' || parsed <= 0) {
        return fallback;
    }

    return static_cast<int>(parsed);
}

} // namespace

int main(int argc, char *argv[])
{
    std::cout.setf(std::ios::unitbuf);
    std::cerr.setf(std::ios::unitbuf);

    const int messages_per_context = parse_positive_int(argc > 1 ? argv[1] : nullptr, 250);
    const std::array<std::pair<std::string, std::string>, 3> log_ids = {
        {std::make_pair("HMI", "MAIN"),
         std::make_pair("NET", "CONN"),
         std::make_pair("DIAG", "DBG")}};

    std::vector<qnx_logger::LoggerClient> loggers;
    loggers.reserve(log_ids.size());

    for (const auto &ids : log_ids) {
        loggers.emplace_back(ids.first, ids.second);
        if (!loggers.back().running()) {
            std::cerr << "sample: failed to create logger client for app " << ids.first
                      << " context " << ids.second << '\n';
            return 1;
        }

        std::cout << "sample: app " << loggers.back().app_id()
                  << " context " << loggers.back().context_id()
                  << " using " << loggers.back().shared_memory_name() << '\n';
    }

    std::vector<std::thread> workers;
    workers.reserve(loggers.size());

    for (qnx_logger::LoggerClient &logger : loggers) {
        workers.emplace_back(context_loop,
                             &logger,
                             messages_per_context,
                             std::chrono::milliseconds(250));
    }

    for (std::thread &worker : workers) {
        if (worker.joinable()) {
            worker.join();
        }
    }

    if (!loggers.empty()) {
        std::cout << "sample: shared ring drops=" << loggers.front().dropped() << '\n';
    }

    return 0;
}
