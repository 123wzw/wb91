#pragma once

#include <string>
#include <atomic>
#include <thread>
#include <memory>
#include <vector>
#include <array>
#include <condition_variable>
#include "common.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")
using socket_t = SOCKET;
#else
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <unistd.h>
#include <fcntl.h>
using socket_t = int;
#define INVALID_SOCKET (-1)
#endif

class IPCServer {
public:
    IPCServer();
    ~IPCServer();

    bool start(int port = 5555);
    void stop();
    void enqueue_packet(const PacketInfo& info);
    bool is_running() const { return running_.load(); }
    bool has_client() const { return client_connected_.load(); }

private:
    void accept_loop();
    void flush_loop();
    size_t drain_ring_buffer(PacketInfo* out, size_t max_count);
    bool send_all(const char* data, size_t len);
    void set_socket_non_blocking(socket_t sock);
    void cleanup();

    static constexpr uint16_t BATCH_MAGIC = 0xBEEF;
    static constexpr size_t RING_BUFFER_SIZE = 8192;
    static constexpr size_t MAX_BATCH_SIZE = 256;
    static constexpr int FLUSH_INTERVAL_MS = 50;

    socket_t server_socket_;
    socket_t client_socket_;
    int port_;
    std::atomic<bool> running_;
    std::atomic<bool> client_connected_;
    std::unique_ptr<std::thread> accept_thread_;
    std::unique_ptr<std::thread> flush_thread_;

    std::array<PacketInfo, RING_BUFFER_SIZE> ring_buffer_;
    std::atomic<size_t> ring_write_pos_;
    std::atomic<size_t> ring_read_pos_;
    std::atomic<uint64_t> dropped_count_;
    std::mutex flush_mutex_;
    std::condition_variable flush_cv_;
    std::atomic<size_t> pending_count_;

#ifdef _WIN32
    bool winsock_initialized_;
#endif
};
