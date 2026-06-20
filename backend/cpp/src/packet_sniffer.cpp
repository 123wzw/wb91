#include "packet_sniffer.h"
#include <cstring>
#include <iostream>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")
#include <iphlpapi.h>
#pragma comment(lib, "IPHLPAPI.lib")
#else
#include <arpa/inet.h>
#include <net/ethernet.h>
#include <netinet/ip.h>
#include <netinet/tcp.h>
#include <netinet/udp.h>
#include <netinet/ip_icmp.h>
#include <ifaddrs.h>
#endif

#ifdef _WIN32
#define ETHERTYPE_IP 0x0800
#define ETHERTYPE_ARP 0x0806
struct ether_header {
    uint8_t ether_dhost[6];
    uint8_t ether_shost[6];
    uint16_t ether_type;
};
struct iphdr {
    uint8_t ihl:4, version:4;
    uint8_t tos;
    uint16_t tot_len;
    uint16_t id;
    uint16_t frag_off;
    uint8_t ttl;
    uint8_t protocol;
    uint16_t check;
    uint32_t saddr;
    uint32_t daddr;
};
struct tcphdr {
    uint16_t source;
    uint16_t dest;
    uint32_t seq;
    uint32_t ack_seq;
    uint16_t res1:4, doff:4, fin:1, syn:1, rst:1, psh:1, ack:1, urg:1, ece:1, cwr:1;
    uint16_t window;
    uint16_t check;
    uint16_t urg_ptr;
};
struct udphdr {
    uint16_t source;
    uint16_t dest;
    uint16_t len;
    uint16_t check;
};
struct icmphdr {
    uint8_t type;
    uint8_t code;
    uint16_t checksum;
    union {
        struct { uint16_t id; uint16_t sequence; } echo;
        uint32_t gateway;
        struct { uint16_t __unused; uint16_t mtu; } frag;
    } un;
};
#endif

PacketSniffer::PacketSniffer()
    : handle_(nullptr), running_(false) {}

PacketSniffer::~PacketSniffer() {
    stop();
}

std::vector<NetworkInterface> PacketSniffer::list_interfaces() {
    std::vector<NetworkInterface> interfaces;
    char errbuf[PCAP_ERRBUF_SIZE];
    pcap_if_t* alldevs = nullptr;

    if (pcap_findalldevs(&alldevs, errbuf) == -1) {
        std::cerr << "pcap_findalldevs failed: " << errbuf << std::endl;
        return interfaces;
    }

    for (pcap_if_t* dev = alldevs; dev != nullptr; dev = dev->next) {
        NetworkInterface iface;
        iface.name = dev->name;
        iface.description = dev->description ? dev->description : "No description";
        for (pcap_addr_t* addr = dev->addresses; addr != nullptr; addr = addr->next) {
            if (addr->addr && addr->addr->sa_family == AF_INET) {
                struct sockaddr_in* sin = reinterpret_cast<struct sockaddr_in*>(addr->addr);
                char ip_str[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &(sin->sin_addr), ip_str, sizeof(ip_str));
                iface.address = ip_str;
                break;
            }
        }
        if (iface.address.empty()) {
            iface.address = "0.0.0.0";
        }
        interfaces.push_back(iface);
    }

    if (alldevs) {
        pcap_freealldevs(alldevs);
    }
    return interfaces;
}

bool PacketSniffer::start(const std::string& interface_name, const std::string& filter) {
    if (running_.load()) {
        return false;
    }

    char errbuf[PCAP_ERRBUF_SIZE];
    handle_ = pcap_open_live(interface_name.c_str(), 65536, 1, 1000, errbuf);
    if (!handle_) {
        std::cerr << "pcap_open_live failed: " << errbuf << std::endl;
        return false;
    }

    if (!filter.empty()) {
        struct bpf_program fp;
        bpf_u_int32 netp = 0, maskp = 0;
        if (pcap_compile(handle_, &fp, filter.c_str(), 0, netp) == -1) {
            std::cerr << "pcap_compile failed: " << pcap_geterr(handle_) << std::endl;
            pcap_close(handle_);
            handle_ = nullptr;
            return false;
        }
        if (pcap_setfilter(handle_, &fp) == -1) {
            std::cerr << "pcap_setfilter failed: " << pcap_geterr(handle_) << std::endl;
            pcap_freecode(&fp);
            pcap_close(handle_);
            handle_ = nullptr;
            return false;
        }
        pcap_freecode(&fp);
    }

    running_.store(true);
    capture_thread_ = std::make_unique<std::thread>([this]() {
        while (running_.load()) {
            struct pcap_pkthdr* header;
            const u_char* packet;
            int ret = pcap_next_ex(handle_, &header, &packet);
            if (ret == 1) {
                process_packet(header, packet);
            } else if (ret == -1 || ret == -2) {
                break;
            }
        }
    });

    return true;
}

void PacketSniffer::stop() {
    running_.store(false);
    if (handle_) {
        pcap_breakloop(handle_);
    }
    if (capture_thread_ && capture_thread_->joinable()) {
        capture_thread_->join();
    }
    capture_thread_.reset();
    if (handle_) {
        pcap_close(handle_);
        handle_ = nullptr;
    }
}

void PacketSniffer::set_packet_callback(PacketCallback callback) {
    callback_ = std::move(callback);
}

void PacketSniffer::process_packet(const struct pcap_pkthdr* header, const u_char* packet) {
    parse_ethernet(packet, header);
}

void PacketSniffer::parse_ethernet(const u_char* packet, const struct pcap_pkthdr* header) {
    if (header->caplen < sizeof(struct ether_header)) {
        return;
    }
    const struct ether_header* eth = reinterpret_cast<const struct ether_header*>(packet);
    uint16_t ether_type = ntohs(eth->ether_type);

    if (ether_type == ETHERTYPE_IP) {
        parse_ip(packet + sizeof(struct ether_header),
                 static_cast<uint32_t>(header->caplen - sizeof(struct ether_header)));
    }
}

void PacketSniffer::parse_ip(const u_char* packet, uint32_t len) {
    if (len < sizeof(struct iphdr)) {
        return;
    }

    const struct iphdr* ip = reinterpret_cast<const struct iphdr*>(packet);
    uint32_t total_len = ntohs(ip->tot_len);
    uint32_t ip_header_len = ip->ihl * 4;

    if (len < ip_header_len || total_len < ip_header_len) {
        return;
    }

    PacketInfo info{};
    info.timestamp_us = current_timestamp_us();
    info.packet_size = total_len;
    info.protocol = 3;

    char src_ip_buf[INET_ADDRSTRLEN];
    char dst_ip_buf[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &(ip->saddr), src_ip_buf, sizeof(src_ip_buf));
    inet_ntop(AF_INET, &(ip->daddr), dst_ip_buf, sizeof(dst_ip_buf));
    strncpy(info.src_ip, src_ip_buf, sizeof(info.src_ip) - 1);
    strncpy(info.dst_ip, dst_ip_buf, sizeof(info.dst_ip) - 1);
    info.src_ip[sizeof(info.src_ip) - 1] = '\0';
    info.dst_ip[sizeof(info.dst_ip) - 1] = '\0';

    uint8_t proto = ip->protocol;
    const u_char* transport = packet + ip_header_len;
    uint32_t transport_len = total_len - ip_header_len;

    info.src_port = 0;
    info.dst_port = 0;
    info.http.is_http = 0;

    switch (proto) {
        case 6: {
            if (transport_len >= sizeof(struct tcphdr)) {
                const struct tcphdr* tcp = reinterpret_cast<const struct tcphdr*>(transport);
                info.src_port = ntohs(tcp->source);
                info.dst_port = ntohs(tcp->dest);
                info.protocol = static_cast<uint8_t>(Protocol::TCP);

                uint32_t tcp_header_len = tcp->doff * 4;
                if (transport_len > tcp_header_len) {
                    uint32_t payload_len = transport_len - tcp_header_len;
                    const uint8_t* payload = transport + tcp_header_len;
                    if (payload_len > 0 && (info.src_port == 80 || info.dst_port == 80 ||
                        info.src_port == 8080 || info.dst_port == 8080 ||
                        info.src_port == 3000 || info.dst_port == 3000 ||
                        info.src_port == 8765 || info.dst_port == 8765 ||
                        payload_len >= 16)) {
                        info.http = parse_http_payload(payload, payload_len);
                    }
                }
            }
            break;
        }
        case 17: {
            if (transport_len >= sizeof(struct udphdr)) {
                const struct udphdr* udp = reinterpret_cast<const struct udphdr*>(transport);
                info.src_port = ntohs(udp->source);
                info.dst_port = ntohs(udp->dest);
                info.protocol = static_cast<uint8_t>(Protocol::UDP);
            }
            break;
        }
        case 1: {
            info.protocol = static_cast<uint8_t>(Protocol::ICMP);
            break;
        }
        default: {
            info.protocol = static_cast<uint8_t>(Protocol::OTHER);
            break;
        }
    }

    if (callback_) {
        callback_(info);
    }

    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        packet_queue_.push(info);
        if (packet_queue_.size() > 10000) {
            packet_queue_.pop();
        }
    }
    queue_cv_.notify_one();
}

PacketInfo PacketSniffer::get_next_packet() {
    std::unique_lock<std::mutex> lock(queue_mutex_);
    queue_cv_.wait(lock, [this]() { return !packet_queue_.empty(); });
    PacketInfo info = packet_queue_.front();
    packet_queue_.pop();
    return info;
}

bool PacketSniffer::has_packets() const {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    return !packet_queue_.empty();
}

void PacketSniffer::packet_handler(u_char* user_data, const struct pcap_pkthdr* header, const u_char* packet) {
    auto* sniffer = reinterpret_cast<PacketSniffer*>(user_data);
    sniffer->process_packet(header, packet);
}
