#pragma once

#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <thread>
#include <functional>
#include <queue>
#include <mutex>
#include <condition_variable>
#include "common.h"

#ifdef _WIN32
#include <pcap.h>
#else
#include <pcap/pcap.h>
#endif

struct NetworkInterface {
    std::string name;
    std::string description;
    std::string address;
};

using PacketCallback = std::function<void(const PacketInfo&)>;

class PacketSniffer {
public:
    PacketSniffer();
    ~PacketSniffer();

    static std::vector<NetworkInterface> list_interfaces();

    bool start(const std::string& interface_name, const std::string& filter = "");
    void stop();
    void set_packet_callback(PacketCallback callback);

    bool is_running() const { return running_.load(); }

    PacketInfo get_next_packet();
    bool has_packets() const;

private:
    static void packet_handler(u_char* user_data, const struct pcap_pkthdr* header, const u_char* packet);
    void process_packet(const struct pcap_pkthdr* header, const u_char* packet);
    void parse_ethernet(const u_char* packet, const struct pcap_pkthdr* header);
    void parse_ip(const u_char* packet, uint32_t len);

    pcap_t* handle_;
    std::atomic<bool> running_;
    std::unique_ptr<std::thread> capture_thread_;
    PacketCallback callback_;

    std::queue<PacketInfo> packet_queue_;
    mutable std::mutex queue_mutex_;
    std::condition_variable queue_cv_;

    std::vector<uint8_t> interface_addr_;
};
