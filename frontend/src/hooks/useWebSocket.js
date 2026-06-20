import { useState, useEffect, useRef, useCallback } from 'react';

const WS_URL = (() => {
  const host = window.location.hostname || 'localhost';
  return `ws://${host}:8765`;
})();

export const useWebSocket = () => {
  const [packets, setPackets] = useState([]);
  const [httpRequests, setHttpRequests] = useState([]);
  const [sankeyData, setSankeyData] = useState({ nodes: [], links: [] });
  const [stats, setStats] = useState({ total_bytes: 0, total_packets: 0, protocol_bytes: {} });
  const [connected, setConnected] = useState(false);
  const [ipcConnected, setIpcConnected] = useState(false);

  const wsRef = useRef(null);
  const reconnectTimer = useRef(null);
  const reconnectDelay = useRef(1000);
  const pendingPackets = useRef([]);
  const pendingHttp = useRef([]);
  const flushTimer = useRef(null);

  const MAX_PACKETS = 100;
  const MAX_HTTP = 100;
  const FLUSH_INTERVAL_MS = 100;

  const flushPending = useCallback(() => {
    if (pendingPackets.current.length > 0) {
      const batch = pendingPackets.current;
      pendingPackets.current = [];
      setPackets((prev) => {
        const next = [...batch, ...prev];
        return next.length > MAX_PACKETS ? next.slice(0, MAX_PACKETS) : next;
      });
    }
    if (pendingHttp.current.length > 0) {
      const batch = pendingHttp.current;
      pendingHttp.current = [];
      setHttpRequests((prev) => {
        const next = [...batch, ...prev];
        return next.length > MAX_HTTP ? next.slice(0, MAX_HTTP) : next;
      });
    }
  }, []);

  useEffect(() => {
    flushTimer.current = setInterval(flushPending, FLUSH_INTERVAL_MS);
    return () => {
      if (flushTimer.current) clearInterval(flushTimer.current);
    };
  }, [flushPending]);

  const connect = useCallback(() => {
    try {
      const ws = new WebSocket(WS_URL);
      wsRef.current = ws;

      ws.onopen = () => {
        setConnected(true);
        reconnectDelay.current = 1000;
      };

      ws.onclose = () => {
        setConnected(false);
        setIpcConnected(false);
        scheduleReconnect();
      };

      ws.onerror = () => {
        try { ws.close(); } catch (e) {}
      };

      ws.onmessage = (event) => {
        try {
          const msg = JSON.parse(event.data);
          handleMessage(msg);
        } catch (e) {
          console.error('Failed to parse WebSocket message:', e);
        }
      };
    } catch (e) {
      scheduleReconnect();
    }
  }, []);

  const scheduleReconnect = useCallback(() => {
    if (reconnectTimer.current) return;
    reconnectTimer.current = setTimeout(() => {
      reconnectTimer.current = null;
      reconnectDelay.current = Math.min(reconnectDelay.current * 2, 10000);
      connect();
    }, reconnectDelay.current);
  }, [connect]);

  const handleMessage = useCallback((msg) => {
    switch (msg.type) {
      case 'packet': {
        pendingPackets.current.push(msg.data);
        break;
      }
      case 'packet_batch': {
        if (Array.isArray(msg.data)) pendingPackets.current.push(...msg.data);
        break;
      }
      case 'packet_history': {
        if (Array.isArray(msg.data)) setPackets(msg.data.slice(-MAX_PACKETS).reverse());
        break;
      }
      case 'http_batch': {
        if (Array.isArray(msg.data)) pendingHttp.current.push(...msg.data);
        break;
      }
      case 'http_history': {
        if (Array.isArray(msg.data)) setHttpRequests(msg.data.slice(-MAX_HTTP).reverse());
        break;
      }
      case 'sankey_update': {
        setSankeyData(msg.data);
        setStats(msg.stats);
        break;
      }
      case 'ipc_status': {
        setIpcConnected(msg.connected);
        break;
      }
      default:
        break;
    }
  }, []);

  useEffect(() => {
    connect();
    return () => {
      if (reconnectTimer.current) clearTimeout(reconnectTimer.current);
      if (flushTimer.current) clearInterval(flushTimer.current);
      if (wsRef.current) wsRef.current.close();
    };
  }, [connect]);

  return { packets, httpRequests, sankeyData, stats, connected, ipcConnected };
};
