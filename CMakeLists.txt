cmake_minimum_required(VERSION 3.15)
project(PacketSniffer CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(WIN32)
    set(PCAP_ROOT_DIR "C:/npcap-sdk" CACHE PATH "Path to Npcap SDK")
    set(PCAP_INCLUDE_DIR "${PCAP_ROOT_DIR}/Include")
    set(PCAP_LIBRARY_DIR "${PCAP_ROOT_DIR}/Lib/x64")
    include_directories(${PCAP_INCLUDE_DIR})
    link_directories(${PCAP_LIBRARY_DIR})
else()
    find_package(PkgConfig REQUIRED)
    pkg_search_module(PCAP REQUIRED libpcap)
    include_directories(${PCAP_INCLUDE_DIRS})
    link_directories(${PCAP_LIBRARY_DIRS})
endif()

set(SOURCES
    backend/cpp/src/main.cpp
    backend/cpp/src/packet_sniffer.cpp
    backend/cpp/src/ipc_server.cpp
)

set(HEADERS
    backend/cpp/include/packet_sniffer.h
    backend/cpp/include/ipc_server.h
    backend/cpp/include/common.h
)

add_executable(packet_sniffer ${SOURCES} ${HEADERS})

if(WIN32)
    target_link_libraries(packet_sniffer Packet.lib Ws2_32.lib)
else()
    target_link_libraries(packet_sniffer pcap pthread)
endif()
