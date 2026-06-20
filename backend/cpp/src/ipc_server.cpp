#include "ipc_server.h"
#include <cstring>
#include <iostream>
#include <algorithm>

IPCServer::IPCServer()
    : server_socket_(INVALID_SOCKET)
    , client_socket_(INVALID_SOCKET)
    , port_(5555)
    , running_(false)
    , client_connected_(false)
    , ring_write_pos_(0)
    , ring_read_pos_(0)
    , dropped_count_(0)
    , pending_count_(0)
#ifdef _WIN32
    , winsock_initialized_(false)
#endif
{}

IPCServer::~IPCServer() {
    stop();
}

void IPCServer::set_socket_non_blocking(socket_t sock) {
#ifdef _WIN32
    u_long mode = 1;
    ioctlsocket(sock, FIONBIO, &mode);
#else
    int flags = fcntl(sock, F_GETFL, 0);
    fcntl(sock, F_SETFL, flags | O_NONBLOCK);
#endif
}

bool IPCServer::start(int port) {
    if (running_.load()) {
        return false;
    }
    port_ = port;

#ifdef _WIN32
    WSADATA wsaData;
    int result = WSAStartup(MAKEWORD(2, 2), &wsaData);
    if (result != 0) {
        std::cerr << "WSAStartup failed: " << result << std::endl;
        return false;
    }
    winsock_initialized_ = true;
#endif

    server_socket_ = socket(AF_INET, SOCK_STREAM, 0);
    if (server_socket_ == INVALID_SOCKET) {
        std::cerr << "Failed to create server socket" << std::endl;
        cleanup();
        return false;
    }

    int opt = 1;
#ifdef _WIN32
    setsockopt(server_socket_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
#else
    setsockopt(server_socket_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#endif

    int send_buf_size = 256 * 1024;
    setsockopt(server_socket_, SOL_SOCKET, SO_SNDBUF,
               reinterpret_cast<const char*>(&send_buf_size), sizeof(send_buf_size));

    struct sockaddr_in server_addr;
    std::memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    server_addr.sin_port = htons(static_cast<uint16_t>(port_));

    if (bind(server_socket_, reinterpret_cast<struct sockaddr*>(&server_addr), sizeof(server_addr)) == -1) {
        std::cerr << "Failed to bind to port " << port_ << std::endl;
        cleanup();
        return false;
    }

    if (listen(server_socket_, 5) == -1) {
        std::cerr << "Failed to listen" << std::endl;
        cleanup();
        return false;
    }

    running_.store(true);
    accept_thread_ = std::make_unique<std::thread>(&IPCServer::accept_loop, this);
    flush_thread_ = std::make_unique<std::thread>(&IPCServer::flush_loop, this);

    std::cout << "IPC Server listening on 127.0.0.1:" << port_ << std::endl;
    return true;
}

void IPCServer::stop() {
    running_.store(false);
    flush_cv_.notify_all();

    if (client_socket_ != INVALID_SOCKET) {
#ifdef _WIN32
        closesocket(client_socket_);
#else
        close(client_socket_);
#endif
        client_socket_ = INVALID_SOCKET;
    }

    if (accept_thread_ && accept_thread_->joinable()) {
        accept_thread_->join();
    }
    accept_thread_.reset();

    if (flush_thread_ && flush_thread_->joinable()) {
        flush_thread_->join();
    }
    flush_thread_.reset();

    cleanup();
}

void IPCServer::enqueue_packet(const PacketInfo& info) {
    size_t write_pos = ring_write_pos_.load(std::memory_order_relaxed);
    size_t next_pos = (write_pos + 1) % RING_BUFFER_SIZE;
    size_t read_pos = ring_read_pos_.load(std::memory_order_acquire);

    if (next_pos == read_pos) {
        dropped_count_.fetch_add(1, std::memory_order_relaxed);
        ring_read_pos_.store((read_pos + 1) % RING_BUFFER_SIZE, std::memory_order_release);
    }

    ring_buffer_[write_pos] = info;
    ring_write_pos_.store(next_pos, std::memory_order_release);

    size_t pending = pending_count_.fetch_add(1, std::memory_order_relaxed) + 1;
    if (pending >= MAX_BATCH_SIZE) {
        flush_cv_.notify_one();
    }
}

size_t IPCServer::drain_ring_buffer(PacketInfo* out, size_t max_count) {
    size_t count = 0;
    size_t read_pos = ring_read_pos_.load(std::memory_order_relaxed);
    size_t write_pos = ring_write_pos_.load(std::memory_order_acquire);

    while (count < max_count && read_pos != write_pos) {
        out[count] = ring_buffer_[read_pos];
        read_pos = (read_pos + 1) % RING_BUFFER_SIZE;
        count++;
    }

    ring_read_pos_.store(read_pos, std::memory_order_release);
    if (count > 0) {
        size_t old_pending = pending_count_.exchange(0, std::memory_order_relaxed);
        (void)old_pending;
    }
    return count;
}

bool IPCServer::send_all(const char* data, size_t len) {
    if (!client_connected_.load() || client_socket_ == INVALID_SOCKET) {
        return false;
    }

    size_t sent = 0;
    while (sent < len) {
        fd_set write_fds;
        FD_ZERO(&write_fds);
        FD_SET(client_socket_, &write_fds);
        struct timeval tv = {0, 10000};

        int select_ret;
#ifdef _WIN32
        select_ret = select(0, nullptr, &write_fds, nullptr, &tv);
#else
        select_ret = select(client_socket_ + 1, nullptr, &write_fds, nullptr, &tv);
#endif

        if (select_ret <= 0) {
            if (select_ret == 0) {
                if (sent == 0) return false;
                continue;
            }
            return false;
        }

        ssize_t ret = ::send(client_socket_, data + sent, static_cast<int>(len - sent), 0);
        if (ret <= 0) {
            return false;
        }
        sent += static_cast<size_t>(ret);
    }
    return true;
}

void IPCServer::flush_loop() {
    std::vector<PacketInfo> batch_buffer;
    batch_buffer.reserve(MAX_BATCH_SIZE);

    struct BatchHeader {
        uint16_t magic;
        uint16_t count;
    };

    while (running_.load()) {
        {
            std::unique_lock<std::mutex> lock(flush_mutex_);
            flush_cv_.wait_for(lock, std::chrono::milliseconds(FLUSH_INTERVAL_MS), [this]() {
                return pending_count_.load(std::memory_order_relaxed) >= MAX_BATCH_SIZE || !running_.load();
            });
        }

        if (!client_connected_.load() || client_socket_ == INVALID_SOCKET) {
            if (pending_count_.load(std::memory_order_relaxed) > 0) {
                PacketInfo discard[MAX_BATCH_SIZE];
                drain_ring_buffer(discard, MAX_BATCH_SIZE);
            }
            continue;
        }

        batch_buffer.clear();
        size_t available = 0;
        {
            size_t wp = ring_write_pos_.load(std::memory_order_acquire);
            size_t rp = ring_read_pos_.load(std::memory_order_relaxed);
            available = (wp >= rp) ? (wp - rp) : (RING_BUFFER_SIZE - rp + wp);
        }

        size_t to_drain = std::min(available, MAX_BATCH_SIZE);
        if (to_drain == 0) continue;

        batch_buffer.resize(to_drain);
        size_t count = drain_ring_buffer(batch_buffer.data(), to_drain);
        if (count == 0) continue;

        BatchHeader header;
        header.magic = BATCH_MAGIC;
        header.count = static_cast<uint16_t>(count);

        std::vector<char> send_buf;
        send_buf.reserve(sizeof(BatchHeader) + count * sizeof(PacketInfo));
        send_buf.insert(send_buf.end(),
                        reinterpret_cast<const char*>(&header),
                        reinterpret_cast<const char*>(&header) + sizeof(BatchHeader));
        send_buf.insert(send_buf.end(),
                        reinterpret_cast<const char*>(batch_buffer.data()),
                        reinterpret_cast<const char*>(batch_buffer.data()) + count * sizeof(PacketInfo));

        if (!send_all(send_buf.data(), send_buf.size())) {
            client_connected_.store(false);
#ifdef _WIN32
            closesocket(client_socket_);
#else
            close(client_socket_);
#endif
            client_socket_ = INVALID_SOCKET;
            uint64_t dropped = dropped_count_.exchange(0);
            if (dropped > 0) {
                std::cerr << "\nIPC client disconnected. Dropped " << dropped << " packets during session." << std::endl;
            }
        }
    }
}

void IPCServer::accept_loop() {
    while (running_.load()) {
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);

#ifdef _WIN32
        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(server_socket_, &read_fds);
        struct timeval tv = {0, 100000};
        int select_ret = select(0, &read_fds, nullptr, nullptr, &tv);
        if (select_ret <= 0) continue;
        if (!FD_ISSET(server_socket_, &read_fds)) continue;
#endif

        socket_t client = accept(server_socket_, reinterpret_cast<struct sockaddr*>(&client_addr), &client_len);
        if (client != INVALID_SOCKET) {
            {
                socket_t old = client_socket_;
                client_socket_ = client;
                client_connected_.store(true);
                if (old != INVALID_SOCKET) {
#ifdef _WIN32
                    closesocket(old);
#else
                    close(old);
#endif
                }
            }
            ring_write_pos_.store(0);
            ring_read_pos_.store(0);
            pending_count_.store(0);
            dropped_count_.store(0);
            std::cout << "Python client connected" << std::endl;
        } else {
#ifndef _WIN32
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
#endif
        }
    }
}

void IPCServer::cleanup() {
    if (server_socket_ != INVALID_SOCKET) {
#ifdef _WIN32
        closesocket(server_socket_);
#else
        close(server_socket_);
#endif
        server_socket_ = INVALID_SOCKET;
    }

#ifdef _WIN32
    if (winsock_initialized_) {
        WSACleanup();
        winsock_initialized_ = false;
    }
#endif
}
