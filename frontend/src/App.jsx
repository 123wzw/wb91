import React from 'react';
import { useWebSocket } from './hooks/useWebSocket';
import SankeyDiagram from './components/SankeyDiagram';
import PacketList from './components/PacketList';
import HttpRequestList from './components/HttpRequestList';
import { formatBytes, formatNumber } from './utils/format';

const StatCard = ({ label, value, className, icon }) => (
  <div className="stat-card">
    <div className="stat-label">{label}</div>
    <div className={`stat-value ${className || ''}`}>
      {icon && <span style={{ marginRight: 6 }}>{icon}</span>}
      {value}
    </div>
  </div>
);

const App = () => {
  const { packets, httpRequests, sankeyData, stats, connected, ipcConnected } = useWebSocket();

  const tcpBytes = stats.protocol_bytes?.TCP || 0;
  const udpBytes = stats.protocol_bytes?.UDP || 0;
  const icmpBytes = stats.protocol_bytes?.ICMP || 0;
  const otherBytes = stats.protocol_bytes?.OTHER || 0;

  const httpReqCount = httpRequests.filter(r => r.is_request).length;
  const httpRespCount = httpRequests.filter(r => !r.is_request).length;

  return (
    <div className="app-container">
      <header className="app-header">
        <div style={{ display: 'flex', alignItems: 'center', justifyContent: 'space-between', flexWrap: 'wrap', gap: 12 }}>
          <h1>
            <span style={{ fontSize: 26 }}>📡</span>
            网络数据包分析工具
          </h1>
          <div style={{ display: 'flex', gap: 10 }}>
            <span className={`status-indicator ${connected ? 'connected' : 'disconnected'}`}>
              <span className="status-dot"></span>
              {connected ? 'WebSocket 已连接' : 'WebSocket 未连接'}
            </span>
            <span className={`status-indicator ${ipcConnected ? 'connected' : 'disconnected'}`}>
              <span className="status-dot"></span>
              {ipcConnected ? 'C++ 抓包引擎已连接' : 'C++ 抓包引擎未连接'}
            </span>
          </div>
        </div>
      </header>

      <main className="app-content">
        <div className="left-panel">
          <div className="stats-grid">
            <StatCard
              label="总流量"
              value={formatBytes(stats.total_bytes || 0)}
              className="bytes"
              icon="📊"
            />
            <StatCard
              label="数据包总数"
              value={formatNumber(stats.total_packets || 0)}
              className="packets"
              icon="📦"
            />
            <StatCard
              label="HTTP 请求"
              value={formatNumber(httpReqCount)}
              className="tcp"
              icon="⬆️"
            />
            <StatCard
              label="HTTP 响应"
              value={formatNumber(httpRespCount)}
              className="udp"
              icon="⬇️"
            />
          </div>

          <div className="panel-card">
            <div className="panel-header">
              <span className="panel-title">流量流向桑基图</span>
              <span className="panel-count">
                {sankeyData.nodes?.length || 0} 节点 · {sankeyData.links?.length || 0} 连接
              </span>
            </div>
            <div className="panel-body" style={{ padding: 0 }}>
              <SankeyDiagram data={sankeyData} />
            </div>
          </div>

          <div className="panel-card">
            <div className="panel-header">
              <span className="panel-title">协议分布</span>
            </div>
            <div className="panel-body">
              <div style={{ display: 'flex', flexDirection: 'column', gap: 12 }}>
                {[
                  { name: 'TCP', value: tcpBytes, color: '#f59e0b' },
                  { name: 'UDP', value: udpBytes, color: '#8b5cf6' },
                  { name: 'ICMP', value: icmpBytes, color: '#10b981' },
                  { name: 'Other', value: otherBytes, color: '#94a3b8' }
                ].map(proto => {
                  const total = tcpBytes + udpBytes + icmpBytes + otherBytes;
                  const pct = total > 0 ? (proto.value / total) * 100 : 0;
                  return (
                    <div key={proto.name}>
                      <div style={{ display: 'flex', justifyContent: 'space-between', fontSize: 12, marginBottom: 6 }}>
                        <span style={{ fontWeight: 500, color: proto.color }}>{proto.name}</span>
                        <span style={{ color: '#94a3b8' }}>{formatBytes(proto.value)} · {pct.toFixed(1)}%</span>
                      </div>
                      <div style={{ height: 8, background: '#334155', borderRadius: 4, overflow: 'hidden' }}>
                        <div
                          style={{
                            height: '100%',
                            width: `${pct}%`,
                            background: proto.color,
                            borderRadius: 4,
                            transition: 'width 0.5s ease'
                          }}
                        />
                      </div>
                    </div>
                  );
                })}
              </div>
            </div>
          </div>
        </div>

        <div className="right-panel">
          <HttpRequestList httpRequests={httpRequests} />
          <PacketList packets={packets} />
        </div>
      </main>
    </div>
  );
};

export default App;
