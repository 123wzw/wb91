#!/usr/bin/env python3
import asyncio
import json
import struct
import signal
import sys
import logging
import os
from collections import defaultdict, deque
from datetime import datetime
from typing import Dict, Set, List, Optional

import websockets

logging.basicConfig(
    level=logging.INFO,
    format='%(asctime)s - %(levelname)s - %(message)s'
)
logger = logging.getLogger("packet_ws")

PACKET_INFO_FORMAT = "<16s16sHHBIQ"
PACKET_HEADER_SIZE = struct.calcsize(PACKET_INFO_FORMAT)

HTTP_INFO_FORMAT = "<BBH16s256s128s128s64s"
HTTP_INFO_SIZE = struct.calcsize(HTTP_INFO_FORMAT)

PACKET_INFO_SIZE = PACKET_HEADER_SIZE + HTTP_INFO_SIZE

BATCH_HEADER_FORMAT = "<HH"
BATCH_HEADER_SIZE = struct.calcsize(BATCH_HEADER_FORMAT)
BATCH_MAGIC = 0xBEEF

PROTOCOL_MAP = {
    0: "TCP",
    1: "UDP",
    2: "ICMP",
    3: "OTHER"
}

IPC_HOST = os.environ.get("IPC_HOST", "127.0.0.1")
IPC_PORT = int(os.environ.get("IPC_PORT", "5555"))
WS_HOST = os.environ.get("WS_HOST", "0.0.0.0")
WS_PORT = int(os.environ.get("WS_PORT", "8765"))

PACKET_BROADCAST_HZ = 10
HTTP_BROADCAST_HZ = 5
SANKEY_BROADCAST_HZ = 2
PACKET_QUEUE_MAX = 4096
HTTP_QUEUE_MAX = 512
HTTP_HISTORY_MAX = 100


def format_timestamp_us(ts_us: int) -> str:
    ts_s = ts_us // 1_000_000
    us = ts_us % 1_000_000
    dt = datetime.fromtimestamp(ts_s)
    return dt.strftime("%H:%M:%S") + f".{us:06d}"


def _decode_str(raw: bytes) -> str:
    null = raw.find(b"\x00")
    if null >= 0:
        raw = raw[:null]
    return raw.decode("utf-8", errors="replace").strip()


def parse_packet_info(raw: bytes) -> Optional[dict]:
    if len(raw) < PACKET_INFO_SIZE:
        return None

    header_raw = raw[:PACKET_HEADER_SIZE]
    http_raw = raw[PACKET_HEADER_SIZE:PACKET_HEADER_SIZE + HTTP_INFO_SIZE]

    fields = struct.unpack(PACKET_INFO_FORMAT, header_raw)
    src_ip_raw, dst_ip_raw, src_port, dst_port, protocol = fields[:5]
    packet_size, timestamp_us = fields[5], fields[6]

    pkt = {
        "src_ip": _decode_str(src_ip_raw),
        "dst_ip": _decode_str(dst_ip_raw),
        "src_port": src_port,
        "dst_port": dst_port,
        "protocol": PROTOCOL_MAP.get(protocol, "OTHER"),
        "packet_size": packet_size,
        "timestamp_us": timestamp_us,
        "time_str": format_timestamp_us(timestamp_us)
    }

    http_fields = struct.unpack(HTTP_INFO_FORMAT, http_raw)
    is_http, is_request, status_code = http_fields[0], http_fields[1], http_fields[2]
    method, url, host, user_agent, status_text = http_fields[3], http_fields[4], http_fields[5], http_fields[6], http_fields[7]

    if is_http:
        http = {
            "is_request": bool(is_request),
            "status_code": status_code,
            "method": _decode_str(method),
            "url": _decode_str(url),
            "host": _decode_str(host),
            "user_agent": _decode_str(user_agent),
            "status_text": _decode_str(status_text)
        }
        pkt["http"] = http
    else:
        pkt["http"] = None

    return pkt


class PacketAggregator:
    def __init__(self):
        self.flow_bytes: Dict[str, Dict[str, int]] = defaultdict(lambda: defaultdict(int))
        self.flow_packets: Dict[str, Dict[str, int]] = defaultdict(lambda: defaultdict(int))
        self.flow_timestamps: Dict[str, Dict[str, int]] = defaultdict(lambda: defaultdict(int))
        self.protocol_bytes: Dict[str, int] = defaultdict(int)
        self.total_bytes = 0
        self.total_packets = 0

    def add_packets_batch(self, pkts: List[dict]):
        for pkt in pkts:
            src = pkt["src_ip"]
            dst = pkt["dst_ip"]
            size = pkt["packet_size"]
            proto = pkt["protocol"]
            ts = pkt["timestamp_us"]
            self.flow_bytes[src][dst] += size
            self.flow_packets[src][dst] += 1
            self.flow_timestamps[src][dst] = ts
            self.protocol_bytes[proto] += size
            self.total_bytes += size
            self.total_packets += 1

    def get_sankey_data(self) -> dict:
        nodes_set = set()
        links = []
        for src, dsts in self.flow_bytes.items():
            for dst, size in dsts.items():
                if size > 0:
                    nodes_set.add(src)
                    nodes_set.add(dst)
                    links.append({
                        "source": src,
                        "target": dst,
                        "value": size,
                        "packets": self.flow_packets[src][dst],
                        "last_ts": self.flow_timestamps[src][dst]
                    })
        nodes = list(nodes_set)
        node_index = {name: i for i, name in enumerate(nodes)}
        link_indexed = []
        for link in links:
            link_indexed.append({
                "source": node_index[link["source"]],
                "target": node_index[link["target"]],
                "value": link["value"],
                "packets": link["packets"],
                "last_ts": link["last_ts"]
            })
        return {
            "type": "sankey_update",
            "data": {
                "nodes": [{"name": n} for n in nodes],
                "links": sorted(link_indexed, key=lambda l: -l["value"])[:50]
            },
            "stats": {
                "total_bytes": self.total_bytes,
                "total_packets": self.total_packets,
                "protocol_bytes": dict(self.protocol_bytes)
            }
        }


class PacketBuffer:
    def __init__(self, maxsize: int = 100):
        self._packets: deque = deque(maxlen=maxsize)

    def add_packets_batch(self, pkts: List[dict]):
        self._packets.extend(pkts)

    def get_all(self) -> list:
        return list(self._packets)


class HttpBuffer:
    def __init__(self, maxsize: int = HTTP_HISTORY_MAX):
        self._http: deque = deque(maxlen=maxsize)

    def add_batch(self, http_items: List[dict]):
        self._http.extend(http_items)

    def get_all(self) -> list:
        return list(self._http)


class PacketServer:
    def __init__(self):
        self.clients: Set[websockets.WebSocketServerProtocol] = set()
        self.aggregator = PacketAggregator()
        self.buffer = PacketBuffer(maxsize=100)
        self.http_buffer = HttpBuffer(maxsize=HTTP_HISTORY_MAX)
        self.running = True
        self.ipc_connected = False

        self.packet_queue: asyncio.Queue = asyncio.Queue(maxsize=PACKET_QUEUE_MAX)
        self.http_queue: asyncio.Queue = asyncio.Queue(maxsize=HTTP_QUEUE_MAX)

    async def broadcast(self, message: dict):
        if not self.clients:
            return
        payload = json.dumps(message, ensure_ascii=False)
        disconnected = set()
        for ws in self.clients:
            try:
                await ws.send(payload)
            except (websockets.ConnectionClosed, Exception):
                disconnected.add(ws)
        for ws in disconnected:
            self.clients.discard(ws)

    def _drain_queue_batch(self, queue: asyncio.Queue, max_count: int) -> list:
        batch = []
        try:
            while len(batch) < max_count:
                item = queue.get_nowait()
                batch.append(item)
        except asyncio.QueueEmpty:
            pass
        return batch

    async def ipc_reader_loop(self):
        while self.running:
            try:
                reader, writer = await asyncio.open_connection(IPC_HOST, IPC_PORT)
                self.ipc_connected = True
                logger.info(f"Connected to C++ IPC on {IPC_HOST}:{IPC_PORT}")
                await self.broadcast({"type": "ipc_status", "connected": True})

                while self.running:
                    try:
                        header_raw = await reader.readexactly(BATCH_HEADER_SIZE)
                    except (asyncio.IncompleteReadError, ConnectionResetError, OSError):
                        break

                    magic, count = struct.unpack(BATCH_HEADER_FORMAT, header_raw)
                    if magic != BATCH_MAGIC:
                        break
                    if count == 0:
                        continue

                    batch_size = count * PACKET_INFO_SIZE
                    try:
                        batch_raw = await reader.readexactly(batch_size)
                    except (asyncio.IncompleteReadError, ConnectionResetError, OSError):
                        break

                    pkts = []
                    http_items = []
                    for i in range(count):
                        offset = i * PACKET_INFO_SIZE
                        pkt_raw = batch_raw[offset:offset + PACKET_INFO_SIZE]
                        pkt = parse_packet_info(pkt_raw)
                        if pkt:
                            pkts.append(pkt)
                            if pkt.get("http"):
                                http_item = {
                                    "time_str": pkt["time_str"],
                                    "timestamp_us": pkt["timestamp_us"],
                                    "src_ip": pkt["src_ip"],
                                    "src_port": pkt["src_port"],
                                    "dst_ip": pkt["dst_ip"],
                                    "dst_port": pkt["dst_port"],
                                    **pkt["http"]
                                }
                                http_items.append(http_item)

                    if not pkts:
                        continue

                    self.buffer.add_packets_batch(pkts)
                    self.aggregator.add_packets_batch(pkts)
                    if http_items:
                        self.http_buffer.add_batch(http_items)

                    for pkt in pkts:
                        try:
                            self.packet_queue.put_nowait(pkt)
                        except asyncio.QueueFull:
                            try:
                                self.packet_queue.get_nowait()
                                self.packet_queue.put_nowait(pkt)
                            except asyncio.QueueEmpty:
                                pass

                    for h in http_items:
                        try:
                            self.http_queue.put_nowait(h)
                        except asyncio.QueueFull:
                            try:
                                self.http_queue.get_nowait()
                                self.http_queue.put_nowait(h)
                            except asyncio.QueueEmpty:
                                pass

            except (ConnectionRefusedError, OSError) as e:
                self.ipc_connected = False
                logger.debug(f"IPC connection failed: {e}, retrying...")
                await self.broadcast({"type": "ipc_status", "connected": False})
                await asyncio.sleep(1)
            except Exception as e:
                self.ipc_connected = False
                logger.error(f"IPC reader error: {e}")
                await self.broadcast({"type": "ipc_status", "connected": False})
                await asyncio.sleep(1)
            finally:
                self.ipc_connected = False

    async def packet_broadcast_loop(self):
        interval = 1.0 / PACKET_BROADCAST_HZ
        while self.running:
            batch = self._drain_queue_batch(self.packet_queue, max_count=512)
            if batch:
                await self.broadcast({"type": "packet_batch", "data": batch})
            await asyncio.sleep(interval)

    async def http_broadcast_loop(self):
        interval = 1.0 / HTTP_BROADCAST_HZ
        while self.running:
            batch = self._drain_queue_batch(self.http_queue, max_count=128)
            if batch:
                await self.broadcast({"type": "http_batch", "data": batch})
            await asyncio.sleep(interval)

    async def sankey_broadcast_loop(self):
        interval = 1.0 / SANKEY_BROADCAST_HZ
        while self.running:
            try:
                sankey = self.aggregator.get_sankey_data()
                await self.broadcast(sankey)
            except Exception as e:
                logger.error(f"Error in sankey loop: {e}")
            await asyncio.sleep(interval)

    async def handle_client(self, websocket):
        logger.info(f"New client connected. Total: {len(self.clients) + 1}")
        self.clients.add(websocket)
        try:
            history = self.buffer.get_all()
            await websocket.send(json.dumps({
                "type": "packet_history",
                "data": history
            }, ensure_ascii=False))

            http_history = self.http_buffer.get_all()
            await websocket.send(json.dumps({
                "type": "http_history",
                "data": http_history
            }, ensure_ascii=False))

            sankey = self.aggregator.get_sankey_data()
            await websocket.send(json.dumps(sankey, ensure_ascii=False))

            await websocket.send(json.dumps({
                "type": "ipc_status",
                "connected": self.ipc_connected
            }, ensure_ascii=False))

            async for _ in websocket:
                pass
        except (websockets.ConnectionClosed, Exception):
            pass
        finally:
            self.clients.discard(websocket)
            logger.info(f"Client disconnected. Total: {len(self.clients)}")

    async def shutdown(self, signum=None, frame=None):
        logger.info("Shutting down...")
        self.running = False
        for ws in list(self.clients):
            try:
                await ws.close()
            except Exception:
                pass

    def install_signal_handlers(self):
        for sig in (signal.SIGINT, signal.SIGTERM):
            try:
                signal.signal(sig, lambda s, f: asyncio.create_task(self.shutdown(s, f)))
            except (ValueError, OSError):
                pass

    async def run(self):
        self.install_signal_handlers()
        tasks = [
            asyncio.create_task(self.ipc_reader_loop()),
            asyncio.create_task(self.packet_broadcast_loop()),
            asyncio.create_task(self.http_broadcast_loop()),
            asyncio.create_task(self.sankey_broadcast_loop())
        ]

        async with websockets.serve(
            self.handle_client, WS_HOST, WS_PORT,
            ping_interval=30, ping_timeout=60
        ):
            logger.info(f"WebSocket server started on ws://{WS_HOST}:{WS_PORT}")
            logger.info(f"  Packet broadcast: {PACKET_BROADCAST_HZ}Hz")
            logger.info(f"  HTTP broadcast:   {HTTP_BROADCAST_HZ}Hz")
            logger.info(f"  Sankey broadcast: {SANKEY_BROADCAST_HZ}Hz")
            try:
                await asyncio.gather(*tasks)
            except asyncio.CancelledError:
                logger.info("Tasks cancelled")


def main():
    server = PacketServer()
    try:
        asyncio.run(server.run())
    except KeyboardInterrupt:
        logger.info("Interrupted by user")
    except Exception as e:
        logger.critical(f"Fatal error: {e}")
        sys.exit(1)


if __name__ == "__main__":
    main()
