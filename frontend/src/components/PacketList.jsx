import React, { useEffect, useRef } from 'react';
import { formatBytes } from '../utils/format';

const PacketList = ({ packets }) => {
  const containerRef = useRef(null);
  const prevLength = useRef(packets.length);

  useEffect(() => {
    prevLength.current = packets.length;
  });

  return (
    <div className="panel-card">
      <div className="panel-header">
        <span className="panel-title">实时数据包</span>
        <span className="panel-count">最近 {packets.length} 条</span>
      </div>
      <div className="panel-body" style={{ padding: '12px' }}>
        <div className="packet-list-container" ref={containerRef}>
          {packets.length === 0 ? (
            <div style={{
              padding: '40px 20px', textAlign: 'center',
              color: '#94a3b8', fontSize: 13
            }}>
              暂无数据，等待抓包...
            </div>
          ) : (
            <ul className="packet-list">
              {packets.map((pkt, index) => {
                const isNew = index === 0 && packets.length > prevLength.current;
                return (
                  <li
                    key={`${pkt.timestamp_us}-${pkt.src_ip}-${pkt.src_port}-${index}`}
                    className={`packet-item${isNew ? ' new' : ''}`}
                  >
                    <div className="packet-meta">
                      <span className="packet-time">{pkt.time_str}</span>
                      <div style={{ display: 'flex', gap: 10, alignItems: 'center' }}>
                        <span className={`protocol-badge ${pkt.protocol}`}>{pkt.protocol}</span>
                        <span className="packet-size">{formatBytes(pkt.packet_size)}</span>
                      </div>
                    </div>
                    <div className="packet-flow">
                      <span className="ip-port">
                        {pkt.src_ip}
                        {pkt.src_port > 0 && (
                          <span className="port-badge">{pkt.src_port}</span>
                        )}
                      </span>
                      <span className="arrow">→</span>
                      <span className="ip-port">
                        {pkt.dst_ip}
                        {pkt.dst_port > 0 && (
                          <span className="port-badge">{pkt.dst_port}</span>
                        )}
                      </span>
                    </div>
                  </li>
                );
              })}
            </ul>
          )}
        </div>
      </div>
    </div>
  );
};

export default PacketList;
