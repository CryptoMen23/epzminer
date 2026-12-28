#pragma once

#include "core.h"
#include "msr.h"
#include "platform.h"
#include "stratum.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

namespace epz {

// Serveur HTTP local (127.0.0.1 uniquement) : /1/summary compatible XMRig et mmpOS.
class ApiServer {
public:
    ApiServer(Coordinator *coord, HashrateMeter *meter, Stats *stats, const MsrTuner *msr, int port, u64 start_ms);
    ~ApiServer();

    ApiServer(const ApiServer &) = delete;
    ApiServer &operator=(const ApiServer &) = delete;

    bool start();
    void stop();
    void join();
    int port() const { return port_; }
    bool listening() const { return listening_; }

    std::string summary_json() const;
    std::string cpu_brand();

private:
    void run();
    void handle_client(socket_t fd);
    std::string route(const std::string &method, const std::string &path, int &status) const;

    Coordinator *coord_ = nullptr;
    HashrateMeter *meter_ = nullptr;
    Stats *stats_ = nullptr;
    const MsrTuner *msr_ = nullptr;
    int port_ = 0;
    socket_t listen_fd_ = kInvalidSocket;
    u64 start_ms_ = 0;
    std::string host_;
    std::string brand_;
    std::atomic<bool> running_{false};
    bool listening_ = false;
    std::thread thread_;
};

} // namespace epz
