# 网络数据包分析工具 (Network Packet Analyzer)

一个基于 C++ (libpcap) + Python (WebSocket) + React (D3) 的实时网络抓包分析工具。

## 功能特性

- **实时抓包**: 使用 libpcap/Npcap 从网卡抓取原始数据包
- **五元组提取**: 源 IP、目的 IP、源端口、目的端口、协议 (TCP/UDP/ICMP)
- **统计信息**: 包大小、时间戳、累计流量、按协议统计
- **进程通信**: C++ 与 Python 通过本地 TCP Socket (127.0.0.1:5555) 传递二进制数据
- **实时推送**: Python WebSocket 服务向所有前端客户端广播数据
- **桑基图可视化**: D3 动态桑基图展示 IP 之间的流量流向
- **实时包列表**: 显示最近 100 条数据包的详细信息

## 架构图

```
┌─────────────────────────┐      TCP 5555      ┌─────────────────────────┐
│  C++ packet_sniffer     │ ─────────────────▶ │  Python server.py       │
│  (libpcap 抓包+解析)    │  二进制 PacketInfo  │  (WebSocket 服务器)     │
└─────────────────────────┘                    └─────────────────────────┘
                                                         │
                                                         │ WebSocket 8765
                                                         ▼ JSON
                                              ┌─────────────────────────┐
                                              │  React Frontend         │
                                              │  D3 Sankey + 包列表     │
                                              └─────────────────────────┘
```

## 目录结构

```
wb91/
├── CMakeLists.txt              # C++ CMake 构建配置
├── backend/
│   ├── cpp/
│   │   ├── include/            # C++ 头文件
│   │   │   ├── common.h        # 通用数据结构 (PacketInfo)
│   │   │   ├── packet_sniffer.h# 抓包类声明
│   │   │   └── ipc_server.h    # IPC TCP 服务端
│   │   └── src/                # C++ 源文件
│   │       ├── main.cpp        # 入口 & 参数解析
│   │       ├── packet_sniffer.cpp
│   │       └── ipc_server.cpp
│   └── python/
│       ├── requirements.txt    # Python 依赖
│       └── server.py           # WebSocket + IPC 客户端
├── frontend/
│   ├── package.json
│   ├── vite.config.js
│   ├── index.html
│   └── src/
│       ├── main.jsx
│       ├── App.jsx             # 主应用
│       ├── index.css           # 样式
│       ├── hooks/
│       │   └── useWebSocket.js # WebSocket 数据 Hook
│       ├── components/
│       │   ├── SankeyDiagram.jsx  # D3 桑基图
│       │   └── PacketList.jsx     # 实时包列表
│       └── utils/
│           └── format.js       # 格式化工具
├── start.ps1                   # Windows 一键启动脚本 (推荐)
└── start.sh                    # Linux / macOS 一键启动脚本
```

## 环境依赖

### 通用依赖
- Python 3.8+
- Node.js 18+ / npm 9+
- CMake 3.15+
- C++17 编译器 (MSVC 2022 / GCC 9+ / Clang 11+)

### Windows 专用
- **Npcap** (运行时): https://npcap.com/#download  (抓包驱动)
- **Npcap SDK** (编译时): https://npcap.com/#download ，解压到 `C:\npcap-sdk`
- Visual Studio 2022 (带 CMake 工具)

### Linux / macOS 专用
- **libpcap-dev**: `sudo apt-get install libpcap-dev` / `brew install libpcap`

## 快速开始

### Windows (推荐)

```powershell
# 1. 安装好 Npcap 和 Npcap SDK

# 2. 查看可用网卡
powershell -ExecutionPolicy Bypass -File start.ps1 -ListInterfaces

# 3. 一键启动所有服务 (需管理员权限)
powershell -ExecutionPolicy Bypass -File start.ps1

# 4. 指定网卡 + 过滤器
powershell -ExecutionPolicy Bypass -File start.ps1 -Interface "\Device\NPF_{XXXX}" -Filter "tcp port 443"

# 5. 访问前端
# 浏览器打开 http://localhost:3000
```

### Linux / macOS

```bash
# 1. 安装依赖
# Ubuntu/Debian:
sudo apt-get install build-essential cmake libpcap-dev python3 python3-pip nodejs npm

# 2. 查看网卡
chmod +x start.sh
sudo ./start.sh --list

# 3. 一键启动
sudo ./start.sh

# 4. 指定网卡 + BPF 过滤器
sudo ./start.sh -i eth0 -f "tcp and port 80"
```

## 手动启动 (进阶)

### 步骤 1: 编译 C++ 抓包模块

```bash
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . --config Release

# 列出网卡 (Windows/Linux 均需要管理员/root)
./packet_sniffer --list

# 开始抓包
sudo ./packet_sniffer -i eth0
```

命令行参数:
| 参数 | 说明 |
|------|------|
| `-i, --interface <name>` | 指定网卡名 |
| `-f, --filter <expr>` | BPF 过滤表达式，如 `"tcp port 80"` |
| `-p, --port <port>` | IPC 服务端口，默认 5555 |
| `-l, --list` | 列出网卡后退出 |

### 步骤 2: 启动 Python WebSocket 服务

```bash
cd backend/python
pip install -r requirements.txt
python server.py
# 默认监听:
#   IPC 客户端连 127.0.0.1:5555
#   WebSocket 服务 0.0.0.0:8765
```

环境变量:
| 变量 | 默认值 | 说明 |
|------|--------|------|
| `IPC_HOST` | 127.0.0.1 | C++ IPC 服务地址 |
| `IPC_PORT` | 5555 | C++ IPC 服务端口 |
| `WS_HOST` | 0.0.0.0 | WebSocket 监听地址 |
| `WS_PORT` | 8765 | WebSocket 监听端口 |

### 步骤 3: 启动前端

```bash
cd frontend
npm install
npm run dev
# 访问 http://localhost:3000
```

## WebSocket 协议

服务端向客户端推送 4 类 JSON 消息:

### 1. `packet` - 实时单包
```json
{
  "type": "packet",
  "data": {
    "src_ip": "192.168.1.100",
    "dst_ip": "8.8.8.8",
    "src_port": 51234,
    "dst_port": 443,
    "protocol": "TCP",
    "packet_size": 1420,
    "timestamp_us": 1718871234567890,
    "time_str": "12:34:56.789012"
  }
}
```

### 2. `packet_history` - 连接时的历史缓冲
```json
{
  "type": "packet_history",
  "data": [ /* 最多 100 条 packet */ ]
}
```

### 3. `sankey_update` - 桑基图聚合数据 (每 0.5s 推送)
```json
{
  "type": "sankey_update",
  "data": {
    "nodes": [ { "name": "192.168.1.100" }, ... ],
    "links": [ { "source": 0, "target": 1, "value": 1048576, "packets": 42, "last_ts": ... }, ... ]
  },
  "stats": {
    "total_bytes": 12345678,
    "total_packets": 9876,
    "protocol_bytes": { "TCP": 8000000, "UDP": 3000000, ... }
  }
}
```

### 4. `ipc_status` - C++ 连接状态
```json
{ "type": "ipc_status", "connected": true }
```

## IPC 二进制协议

C++ 与 Python 通过本地 TCP Socket 传输二进制 `PacketInfo` 结构体。

**布局 (64 字节, 1 字节对齐):**
| 偏移 | 字段 | 类型 | 说明 |
|------|------|------|------|
| 0-15 | `src_ip` | `char[16]` | 源 IP (ASCII, 以 '\0' 结尾) |
| 16-31 | `dst_ip` | `char[16]` | 目的 IP |
| 32-33 | `src_port` | `uint16, LE` | 源端口 |
| 34-35 | `dst_port` | `uint16, LE` | 目的端口 |
| 36 | `protocol` | `uint8` | 0=TCP, 1=UDP, 2=ICMP, 3=OTHER |
| 37-40 | `packet_size` | `uint32, LE` | IP 总长度 (字节) |
| 41-48 | `timestamp_us` | `uint64, LE` | Unix 时间戳 (微秒) |

Python 端用 `struct.unpack("<16s16sHHB2I", raw)` 解析。

## 常见问题

**Q: 抓不到包？**
A: 确认以管理员/root 运行，且 Npcap (Win) / libpcap (Linux) 已正确安装。

**Q: 桑基图没数据？**
A: 桑基图需要至少一次源/目的 IP 对的通信。打开浏览器访问几个网站即可。

**Q: 前端连接不上 WebSocket？**
A: 确认 Python 服务已启动 (端口 8765)，浏览器 DevTools 查看具体报错。

## License

MIT
