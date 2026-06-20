#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <algorithm>
#include <cctype>

#pragma pack(push, 1)

enum class Protocol : uint8_t {
    TCP = 0,
    UDP = 1,
    ICMP = 2,
    OTHER = 3
};

static constexpr size_t HTTP_METHOD_LEN = 16;
static constexpr size_t HTTP_URL_LEN = 256;
static constexpr size_t HTTP_HOST_LEN = 128;
static constexpr size_t HTTP_UA_LEN = 128;
static constexpr size_t HTTP_STATUS_TEXT_LEN = 64;

struct HttpInfo {
    uint8_t  is_http;
    uint8_t  is_request;
    uint16_t status_code;
    char     method[HTTP_METHOD_LEN];
    char     url[HTTP_URL_LEN];
    char     host[HTTP_HOST_LEN];
    char     user_agent[HTTP_UA_LEN];
    char     status_text[HTTP_STATUS_TEXT_LEN];
};

struct PacketInfo {
    char     src_ip[16];
    char     dst_ip[16];
    uint16_t src_port;
    uint16_t dst_port;
    uint8_t  protocol;
    uint32_t packet_size;
    uint64_t timestamp_us;
    HttpInfo http;
};

#pragma pack(pop)

inline std::string protocol_to_string(Protocol p) {
    switch (p) {
        case Protocol::TCP:  return "TCP";
        case Protocol::UDP:  return "UDP";
        case Protocol::ICMP: return "ICMP";
        default:             return "OTHER";
    }
}

inline uint64_t current_timestamp_us() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::system_clock::now().time_since_epoch()
        ).count()
    );
}

inline std::string format_timestamp(uint64_t ts_us) {
    uint64_t ts_s = ts_us / 1000000;
    uint64_t us = ts_us % 1000000;
    std::time_t t = static_cast<std::time_t>(ts_s);
    std::tm tm_snapshot;
#ifdef _WIN32
    localtime_s(&tm_snapshot, &t);
#else
    localtime_r(&t, &tm_snapshot);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tm_snapshot, "%H:%M:%S")
        << "." << std::setw(6) << std::setfill('0') << us;
    return oss.str();
}

static inline void safe_copy_str(char* dest, const char* src, size_t dest_size) {
    if (dest_size == 0) return;
    size_t i = 0;
    while (i < dest_size - 1 && src[i] != '\0') {
        dest[i] = src[i];
        i++;
    }
    dest[i] = '\0';
}

static inline HttpInfo parse_http_payload(const uint8_t* payload, size_t payload_len) {
    HttpInfo h{};
    h.is_http = 0;
    h.is_request = 0;
    h.status_code = 0;
    h.method[0] = '\0';
    h.url[0] = '\0';
    h.host[0] = '\0';
    h.user_agent[0] = '\0';
    h.status_text[0] = '\0';

    if (payload_len < 16 || payload == nullptr) {
        return h;
    }

    size_t printable_len = 0;
    for (size_t i = 0; i < std::min(payload_len, static_cast<size_t>(2048)); ++i) {
        unsigned char c = payload[i];
        if (c == '\r' || c == '\n' || c == '\t') continue;
        if (c < 0x20 || c >= 0x7F) break;
        printable_len = i + 1;
    }

    if (printable_len < 12) {
        return h;
    }

    static const char* methods[] = {"GET ", "POST ", "PUT ", "DELETE ", "HEAD ",
                                     "OPTIONS ", "PATCH ", "CONNECT ", "TRACE "};
    static const size_t method_count = sizeof(methods) / sizeof(methods[0]);

    bool is_request_line = false;
    size_t method_len = 0;
    for (size_t m = 0; m < method_count; ++m) {
        size_t ml = strlen(methods[m]);
        if (printable_len >= ml && memcmp(payload, methods[m], ml) == 0) {
            is_request_line = true;
            method_len = ml;
            safe_copy_str(h.method, methods[m], HTTP_METHOD_LEN);
            size_t end = strlen(h.method);
            while (end > 0 && (h.method[end - 1] == ' ' || h.method[end - 1] == '\t')) {
                h.method[--end] = '\0';
            }
            break;
        }
    }

    bool is_response_line = false;
    if (!is_request_line && printable_len >= 9 && memcmp(payload, "HTTP/", 5) == 0) {
        is_response_line = true;
    }

    if (!is_request_line && !is_response_line) {
        return h;
    }

    h.is_http = 1;

    size_t line_end = 0;
    for (size_t i = 0; i < printable_len - 1; ++i) {
        if (payload[i] == '\r' && payload[i + 1] == '\n') {
            line_end = i;
            break;
        }
    }
    if (line_end == 0) {
        line_end = printable_len;
    }

    if (is_request_line) {
        size_t url_start = method_len;
        while (url_start < line_end && (payload[url_start] == ' ' || payload[url_start] == '\t')) {
            url_start++;
        }
        size_t url_end = url_start;
        while (url_end < line_end && payload[url_end] != ' ' && payload[url_end] != '\t') {
            url_end++;
        }
        size_t url_len = std::min(url_end - url_start, HTTP_URL_LEN - 1);
        if (url_len > 0) {
            memcpy(h.url, payload + url_start, url_len);
            h.url[url_len] = '\0';
        }
        h.is_request = 1;
    } else if (is_response_line) {
        size_t code_start = 5;
        while (code_start < line_end && (payload[code_start] == ' ' || payload[code_start] == '\t' ||
               (payload[code_start] >= '0' && payload[code_start] <= '9') == false && payload[code_start] != '.')) {
            code_start++;
        }
        int digits = 0;
        uint16_t code = 0;
        size_t p = code_start;
        while (p < line_end && digits < 3 && payload[p] >= '0' && payload[p] <= '9') {
            code = static_cast<uint16_t>(code * 10 + (payload[p] - '0'));
            p++;
            digits++;
        }
        if (digits == 3) {
            h.status_code = code;
        }
        while (p < line_end && (payload[p] == ' ' || payload[p] == '\t')) {
            p++;
        }
        size_t text_len = std::min(line_end - p, HTTP_STATUS_TEXT_LEN - 1);
        if (text_len > 0) {
            memcpy(h.status_text, payload + p, text_len);
            h.status_text[text_len] = '\0';
        }
        h.is_request = 0;
    }

    size_t header_start = 0;
    for (size_t i = 0; i < printable_len - 3; ++i) {
        if (payload[i] == '\r' && payload[i + 1] == '\n') {
            header_start = i + 2;
            break;
        }
    }
    if (header_start == 0 || header_start >= printable_len) {
        return h;
    }

    size_t pos = header_start;
    while (pos < printable_len - 1) {
        size_t line_start = pos;
        size_t line_end_pos = pos;
        bool found_crlf = false;
        while (line_end_pos < printable_len - 1) {
            if (payload[line_end_pos] == '\r' && payload[line_end_pos + 1] == '\n') {
                found_crlf = true;
                break;
            }
            if (payload[line_end_pos] == '\n') {
                found_crlf = true;
                break;
            }
            line_end_pos++;
        }

        if (line_start == line_end_pos) {
            break;
        }

        size_t colon_pos = line_start;
        while (colon_pos < line_end_pos && payload[colon_pos] != ':') {
            colon_pos++;
        }

        if (colon_pos < line_end_pos && colon_pos > line_start) {
            size_t key_len = colon_pos - line_start;
            size_t val_start = colon_pos + 1;
            while (val_start < line_end_pos && (payload[val_start] == ' ' || payload[val_start] == '\t')) {
                val_start++;
            }
            size_t val_len = line_end_pos - val_start;

            if (key_len == 4 &&
                ((payload[line_start] == 'H' || payload[line_start] == 'h')) &&
                ((payload[line_start + 1] == 'O' || payload[line_start + 1] == 'o')) &&
                ((payload[line_start + 2] == 'S' || payload[line_start + 2] == 's')) &&
                ((payload[line_start + 3] == 'T' || payload[line_start + 3] == 't'))) {
                size_t copy_len = std::min(val_len, HTTP_HOST_LEN - 1);
                if (copy_len > 0) {
                    memcpy(h.host, payload + val_start, copy_len);
                    h.host[copy_len] = '\0';
                }
            } else if (key_len >= 10 &&
                ((payload[line_start] == 'U' || payload[line_start] == 'u')) &&
                ((payload[line_start + 1] == 'S' || payload[line_start + 1] == 's')) &&
                ((payload[line_start + 2] == 'E' || payload[line_start + 2] == 'e')) &&
                ((payload[line_start + 3] == 'R' || payload[line_start + 3] == 'r')) &&
                ((payload[line_start + 4] == '-' || payload[line_start + 4] == '-'))) {
                size_t copy_len = std::min(val_len, HTTP_UA_LEN - 1);
                if (copy_len > 0) {
                    memcpy(h.user_agent, payload + val_start, copy_len);
                    h.user_agent[copy_len] = '\0';
                }
            }
        }

        if (found_crlf) {
            if (payload[line_end_pos] == '\r' && line_end_pos + 1 < printable_len && payload[line_end_pos + 1] == '\n') {
                pos = line_end_pos + 2;
            } else {
                pos = line_end_pos + 1;
            }
        } else {
            break;
        }

        if (pos + 1 < printable_len && payload[pos] == '\r' && payload[pos + 1] == '\n') {
            break;
        }
        if (pos < printable_len && payload[pos] == '\n') {
            break;
        }
    }

    return h;
}
