import React from 'react';

const methodColors = {
  GET:     { bg: 'rgba(16, 185, 129, 0.15)',  color: '#10b981' },
  POST:    { bg: 'rgba(59, 130, 246, 0.15)',  color: '#3b82f6' },
  PUT:     { bg: 'rgba(245, 158, 11, 0.15)',  color: '#f59e0b' },
  DELETE:  { bg: 'rgba(239, 68, 68, 0.15)',   color: '#ef4444' },
  PATCH:   { bg: 'rgba(139, 92, 246, 0.15)',  color: '#8b5cf6' },
  HEAD:    { bg: 'rgba(6, 182, 212, 0.15)',   color: '#06b6d4' },
  OPTIONS: { bg: 'rgba(236, 72, 153, 0.15)',  color: '#ec4899' },
};

const statusColors = (code) => {
  if (code >= 500) return { color: '#ef4444', label: '5xx' };
  if (code >= 400) return { color: '#f59e0b', label: '4xx' };
  if (code >= 300) return { color: '#3b82f6', label: '3xx' };
  if (code >= 200) return { color: '#10b981', label: '2xx' };
  return { color: '#94a3b8', label: '??' };
};

const HttpRequestList = ({ httpRequests }) => {
  return (
    <div className="panel-card">
      <div className="panel-header">
        <span className="panel-title">HTTP 请求实时列表</span>
        <span className="panel-count">{httpRequests.length} / 100</span>
      </div>
      <div className="panel-body" style={{ padding: '12px' }}>
        <div className="http-list-container">
          {httpRequests.length === 0 ? (
            <div style={{
              padding: '40px 20px', textAlign: 'center',
              color: '#94a3b8', fontSize: 13
            }}>
              暂无 HTTP 流量...
              <div style={{ marginTop: 8, fontSize: 11, opacity: 0.7 }}>
                打开浏览器访问一些网站即可看到捕获结果
              </div>
            </div>
          ) : (
            <ul className="http-list">
              {httpRequests.map((req, index) => {
                const isNew = index === 0;
                const isResponse = !req.is_request;
                const methodStyle = methodColors[req.method] || { bg: 'rgba(148,163,184,0.15)', color: '#94a3b8' };
                const st = isResponse ? statusColors(req.status_code) : null;

                const displayUrl = req.url && req.url.length > 70
                  ? req.url.substring(0, 70) + '…'
                  : req.url;

                const displayUA = req.user_agent && req.user_agent.length > 50
                  ? req.user_agent.substring(0, 50) + '…'
                  : req.user_agent;

                const fullUrl = req.host && req.url
                  ? `${req.host}${req.url}`
                  : (req.url || '');

                return (
                  <li
                    key={`${req.timestamp_us}-${index}`}
                    className={`http-item${isNew ? ' new' : ''}${isResponse ? ' response' : ''}`}
                    title={fullUrl}
                  >
                    <div className="http-row">
                      <div className="http-time">{req.time_str}</div>

                      {isResponse ? (
                        <span
                          className="http-status"
                          style={{ color: st?.color }}
                          title={`${req.status_code} ${req.status_text || ''}`}
                        >
                          {req.status_code || '?'}
                          {req.status_text ? ` ${req.status_text}` : ''}
                        </span>
                      ) : (
                        <span
                          className="http-method"
                          style={{ background: methodStyle.bg, color: methodStyle.color, borderColor: methodStyle.color }}
                        >
                          {req.method || 'HTTP'}
                        </span>
                      )}

                      <span className="http-ip">
                        {req.src_ip}:{req.src_port} → {req.dst_ip}:{req.dst_port}
                      </span>
                    </div>

                    {isResponse ? (
                      <div className="http-detail response">
                        <span className="http-type-label">响应</span>
                        {req.status_text ? (
                          <span className="http-status-text" style={{ color: st?.color }}>
                            {req.status_code} {req.status_text}
                          </span>
                        ) : (
                          <span className="http-status-text" style={{ color: st?.color }}>
                            状态码 {req.status_code}
                          </span>
                        )}
                      </div>
                    ) : (
                      <div className="http-detail request">
                        <span className="http-type-label">请求</span>
                        <span className="http-url">{displayUrl || '/'}</span>
                        {req.host && <span className="http-host"> @ {req.host}</span>}
                      </div>
                    )}

                    {displayUA && (
                      <div className="http-ua-row" title={req.user_agent}>
                        <span className="http-ua-label">UA:</span>
                        <span className="http-ua">{displayUA}</span>
                      </div>
                    )}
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

export default HttpRequestList;
