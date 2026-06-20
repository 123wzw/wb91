#include <iostream>
#include <csignal>
#include <atomic>
#include <chrono>
#include <thread>
#include "packet_sniffer.h"
#include "ipc_server.h"
#include "common.h"

static std::atomic<bool> g_running(true);

void signal_handler(int signal) {
    (void)signal;
    g_running.store(false);
}

void print_usage(const char* prog) {
    std::cout << "Usage: " << prog << " [OPTIONS]" << std::endl;
    std::cout << "Options:" << std::endl;
    std::cout << "  -i, --interface <name>  Network interface name (default: auto-select)" << std::endl;
    std::cout << "  -f, --filter <expr>     BPF filter expression (default: none)" << std::endl;
    std::cout << "  -p, --port <port>       IPC server port (default: 5555)" << std::endl;
    std::cout << "  -l, --list              List available interfaces and exit" << std::endl;
    std::cout << "  -h, --help              Show this help message" << std::endl;
}

void list_interfaces() {
    auto ifaces = PacketSniffer::list_interfaces();
    std::cout << "Available network interfaces:" << std::endl;
    for (size_t i = 0; i < ifaces.size(); ++i) {
        std::cout << "  [" << i << "] " << ifaces[i].name
                  << " - " << ifaces[i].description
                  << " (" << ifaces[i].address << ")" << std::endl;
    }
}

int main(int argc, char* argv[]) {
    std::string interface_name;
    std::string filter;
    int ipc_port = 5555;
    bool list_only = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if ((arg == "-i" || arg == "--interface") && i + 1 < argc) {
            interface_name = argv[++i];
        } else if ((arg == "-f" || arg == "--filter") && i + 1 < argc) {
            filter = argv[++i];
        } else if ((arg == "-p" || arg == "--port") && i + 1 < argc) {
            ipc_port = std::atoi(argv[++i]);
        } else if (arg == "-l" || arg == "--list") {
            list_only = true;
        } else if (arg == "-h" || arg == "--help") {
            print_usage(argv[0]);
            return 0;
        }
    }

    if (list_only) {
        list_interfaces();
        return 0;
    }

    if (interface_name.empty()) {
        auto ifaces = PacketSniffer::list_interfaces();
        for (const auto& iface : ifaces) {
            if (iface.address != "0.0.0.0" && !iface.address.empty()) {
                interface_name = iface.name;
                std::cout << "Auto-selected interface: " << iface.name
                          << " (" << iface.address << ")" << std::endl;
                break;
            }
        }
        if (interface_name.empty() && !ifaces.empty()) {
            interface_name = ifaces[0].name;
        }
    }

    if (interface_name.empty()) {
        std::cerr << "No valid interface found. Use -l to list interfaces." << std::endl;
        return 1;
    }

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    IPCServer ipc_server;
    if (!ipc_server.start(ipc_port)) {
        std::cerr << "Failed to start IPC server" << std::endl;
        return 1;
    }

    uint64_t packet_count = 0;
    uint64_t last_print = 0;

    PacketSniffer sniffer;
    sniffer.set_packet_callback([&ipc_server, &packet_count, &last_print](const PacketInfo& info) {
        ipc_server.enqueue_packet(info);
        packet_count++;
        uint64_t now = current_timestamp_us();
        if (now - last_print > 5000000) {
            std::cout << "\rCaptured " << packet_count << " packets | "
                      << (ipc_server.has_client() ? "Client connected" : "Waiting for client")
                      << std::flush;
            last_print = now;
        }
    });

    std::cout << "Starting packet capture on " << interface_name << "..." << std::endl;
    if (!sniffer.start(interface_name, filter)) {
        std::cerr << "Failed to start packet capture" << std::endl;
        ipc_server.stop();
        return 1;
    }

    while (g_running.load() && sniffer.is_running()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }

    std::cout << std::endl << "Stopping packet capture..." << std::endl;
    sniffer.stop();
    ipc_server.stop();

    std::cout << "Total packets captured: " << packet_count << std::endl;
    return 0;
}
