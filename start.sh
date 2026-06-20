#!/usr/bin/env bash
# Linux / macOS 一键启动脚本
# 需要 sudo 权限抓包

set -e
PROJECT_ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$PROJECT_ROOT"

INTERFACE=""
FILTER=""
LIST=0
BUILD_ONLY=0
NO_FRONTEND=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        -i|--interface) INTERFACE="$2"; shift 2 ;;
        -f|--filter) FILTER="$2"; shift 2 ;;
        -l|--list) LIST=1; shift ;;
        -b|--build-only) BUILD_ONLY=1; shift ;;
        --no-frontend) NO_FRONTEND=1; shift ;;
        -h|--help)
            cat <<EOF
Usage: $0 [OPTIONS]
  -i, --interface <name>   Network interface name
  -f, --filter <expr>      BPF filter expression (e.g. "tcp port 80")
  -l, --list               List available interfaces and exit
  -b, --build-only         Build only, don't run
  --no-frontend            Don't start frontend dev server
  -h, --help               Show this message
EOF
            exit 0 ;;
        *) echo "Unknown option: $1"; exit 1 ;;
    esac
done

echo "============================================"
echo "  Network Packet Analyzer - *nix Start Script"
echo "============================================"
echo ""

# --- Check libpcap ---
check_cmd() { command -v "$1" &>/dev/null; }

if ! check_cmd cmake; then echo "[!] cmake not found"; exit 1; fi
if ! check_cmd g++ && ! check_cmd clang++; then echo "[!] C++ compiler not found"; exit 1; fi
if ! check_cmd python3; then echo "[!] python3 not found"; exit 1; fi
if ! check_cmd npm; then echo "[!] npm not found"; exit 1; fi

if ! ldconfig -p 2>/dev/null | grep -q libpcap && ! ls /usr/lib/x86_64-linux-gnu/libpcap* &>/dev/null && ! ls /usr/local/lib/libpcap* &>/dev/null && ! ls /opt/homebrew/lib/libpcap* &>/dev/null; then
    echo "[!] libpcap development files not found"
    echo "    Ubuntu/Debian: sudo apt-get install libpcap-dev"
    echo "    RHEL/CentOS:   sudo yum install libpcap-devel"
    echo "    macOS:         brew install libpcap"
    exit 1
fi
echo "[✓] Dependencies check passed"

# --- Build C++ ---
build_cpp() {
    echo ""
    echo "[1/4] Building C++ packet sniffer..."
    mkdir -p build && cd build
    cmake .. -DCMAKE_BUILD_TYPE=Release -Wno-dev > cmake.log 2>&1
    if ! make -j"$(nproc 2>/dev/null || echo 4)" > make.log 2>&1; then
        echo "[✗] Build failed, see build/make.log"
        tail -50 make.log
        return 1
    fi
    if [[ -x ./packet_sniffer ]]; then
        PACKET_EXE="$PWD/packet_sniffer"
        echo "[✓] C++ build succeeded: $PACKET_EXE"
        return 0
    fi
    echo "[✗] Binary not found"
    return 1
}

# --- List interfaces ---
if [[ $LIST -eq 1 ]]; then
    build_cpp || exit 1
    echo ""
    sudo "$PACKET_EXE" --list
    exit 0
fi

if [[ $BUILD_ONLY -eq 1 ]]; then
    build_cpp || exit 1
    echo ""
    echo "Build complete!"
    exit 0
fi

# --- Full run ---
build_cpp || exit 1

# --- Install Python deps ---
echo ""
echo "[2/4] Checking Python dependencies..."
cd "$PROJECT_ROOT/backend/python"
if ! python3 -c "import websockets" &>/dev/null; then
    echo "    Installing missing Python packages..."
    pip3 install -r requirements.txt
fi
echo "[✓] Python dependencies ready"

# --- Install frontend deps ---
if [[ $NO_FRONTEND -eq 0 ]]; then
    echo ""
    echo "[3/4] Checking frontend dependencies..."
    cd "$PROJECT_ROOT/frontend"
    if [[ ! -d node_modules ]]; then
        echo "    Installing npm dependencies (may take a while)..."
        npm install
    fi
    echo "[✓] Frontend dependencies ready"
fi

# --- Start everything ---
echo ""
echo "[4/4] Starting all services..."
echo ""

PIDS=()

# C++ sniffer (needs sudo)
if [[ -n "$INTERFACE" ]]; then
    sudo "$PACKET_EXE" -i "$INTERFACE" ${FILTER:+-f "$FILTER"} &
else
    sudo "$PACKET_EXE" ${FILTER:+-f "$FILTER"} &
fi
CPP_PID=$!
PIDS+=("$CPP_PID:C++ Packet Sniffer")
sleep 1
echo "    [PID $CPP_PID] C++ packet sniffer started"

# Python WebSocket server
cd "$PROJECT_ROOT/backend/python"
python3 server.py &
PY_PID=$!
PIDS+=("$PY_PID:Python WebSocket Server")
sleep 1
echo "    [PID $PY_PID] Python WebSocket server started (ws://localhost:8765)"

# Frontend dev server
if [[ $NO_FRONTEND -eq 0 ]]; then
    cd "$PROJECT_ROOT/frontend"
    npm run dev &
    FE_PID=$!
    PIDS+=("$FE_PID:Frontend Dev Server")
    sleep 2
    echo "    [PID $FE_PID] Frontend dev server started (http://localhost:3000)"
fi

echo ""
echo "============================================"
echo "  All services started!"
echo "  Frontend:    http://localhost:3000"
echo "  WebSocket:   ws://localhost:8765"
echo "  Press Ctrl+C to stop all services"
echo "============================================"
echo ""

cleanup() {
    echo ""
    echo "Stopping all services..."
    for entry in "${PIDS[@]}"; do
        pid="${entry%%:*}"
        name="${entry#*:}"
        if kill -0 "$pid" 2>/dev/null; then
            kill "$pid" 2>/dev/null || true
            sleep 0.5
            kill -9 "$pid" 2>/dev/null || true
            echo "    Stopped: $name (PID $pid)"
        fi
    done
    # Also kill sudo'd packet_sniffer by name
    pkill -f packet_sniffer 2>/dev/null || true
}

trap cleanup INT TERM EXIT

# Monitor processes
while true; do
    all_alive=1
    for entry in "${PIDS[@]}"; do
        pid="${entry%%:*}"
        name="${entry#*:}"
        if ! kill -0 "$pid" 2>/dev/null; then
            echo "[!] $name (PID $pid) has exited"
            all_alive=0
        fi
    done
    if [[ $all_alive -eq 0 ]]; then
        echo "One or more services exited. Shutting down..."
        break
    fi
    sleep 3
done
