import React, { useEffect, useRef, useState, useCallback } from 'react';
import * as d3 from 'd3';
import { sankey, sankeyLinkHorizontal } from 'd3-sankey';
import { formatBytes, formatNumber, ipToColor } from '../utils/format';

const SankeyDiagram = ({ data }) => {
  const wrapperRef = useRef(null);
  const svgRef = useRef(null);
  const tooltipRef = useRef(null);
  const [hoveredLink, setHoveredLink] = useState(null);
  const resizeTimer = useRef(null);

  const showTooltip = useCallback((event, content) => {
    setHoveredLink(content);
    if (tooltipRef.current && wrapperRef.current) {
      const rect = wrapperRef.current.getBoundingClientRect();
      tooltipRef.current.style.left = `${event.clientX - rect.left + 14}px`;
      tooltipRef.current.style.top = `${event.clientY - rect.top + 14}px`;
      tooltipRef.current.style.display = 'block';
    }
  }, []);

  const hideTooltip = useCallback(() => {
    setHoveredLink(null);
    if (tooltipRef.current) {
      tooltipRef.current.style.display = 'none';
    }
  }, []);

  const renderSankey = useCallback(() => {
    if (!svgRef.current || !wrapperRef.current) return;
    if (!data.nodes || !data.links || data.nodes.length === 0) {
      d3.select(svgRef.current).selectAll('*').remove();
      return;
    }

    const container = wrapperRef.current;
    const width = container.clientWidth;
    const height = container.clientHeight;
    if (width < 100 || height < 100) return;

    const margin = { top: 20, right: 180, bottom: 20, left: 180 };

    const sankeyData = {
      nodes: data.nodes.map(n => ({ ...n })),
      links: data.links.map(l => ({ ...l }))
    };

    const generator = sankey()
      .nodeId(d => d.name)
      .nodeWidth(18)
      .nodePadding(12)
      .extent([
        [margin.left, margin.top],
        [Math.max(width - margin.right, margin.left + 100), Math.max(height - margin.bottom, margin.top + 100)]
      ]);

    let sankeyLayout;
    try {
      sankeyLayout = generator(sankeyData);
    } catch (e) {
      console.warn('Sankey layout error:', e);
      return;
    }

    const svg = d3.select(svgRef.current);
    svg.selectAll('*').remove();
    svg.attr('viewBox', [0, 0, width, height]);

    const defs = svg.append('defs');

    sankeyLayout.links.forEach((link, i) => {
      const gradient = defs
        .append('linearGradient')
        .attr('id', `link-gradient-${i}`)
        .attr('gradientUnits', 'userSpaceOnUse')
        .attr('x1', link.source.x1)
        .attr('x2', link.target.x0);
      gradient
        .append('stop')
        .attr('offset', '0%')
        .attr('stop-color', ipToColor(link.source.name));
      gradient
        .append('stop')
        .attr('offset', '100%')
        .attr('stop-color', ipToColor(link.target.name));
    });

    const linkGroup = svg.append('g').attr('class', 'links');
    linkGroup
      .selectAll('path')
      .data(sankeyLayout.links, (d, i) => `${d.source.name}-${d.target.name}-${i}`)
      .join('path')
      .attr('class', 'sankey-link')
      .attr('d', sankeyLinkHorizontal())
      .attr('stroke', (d, i) => `url(#link-gradient-${i})`)
      .attr('stroke-width', d => Math.max(1, d.width))
      .on('mousemove', function (event, d) {
        showTooltip(event, { type: 'link', source: d.source.name, target: d.target.name, value: d.value, packets: d.packets });
      })
      .on('mouseleave', hideTooltip);

    const nodeGroup = svg.append('g').attr('class', 'nodes');
    const node = nodeGroup
      .selectAll('g')
      .data(sankeyLayout.nodes, d => d.name)
      .join('g')
      .attr('class', 'sankey-node');

    node
      .append('rect')
      .attr('x', d => d.x0)
      .attr('y', d => d.y0)
      .attr('height', d => Math.max(1, d.y1 - d.y0))
      .attr('width', d => d.x1 - d.x0)
      .attr('fill', d => ipToColor(d.name))
      .attr('rx', 3)
      .on('mousemove', function (event, d) {
        showTooltip(event, { type: 'node', name: d.name, value: d.value || 0 });
      })
      .on('mouseleave', hideTooltip);

    node
      .append('text')
      .attr('x', d => (d.x0 < width / 2 ? d.x0 - 8 : d.x1 + 8))
      .attr('y', d => (d.y1 + d.y0) / 2)
      .attr('dy', '0.35em')
      .attr('text-anchor', d => (d.x0 < width / 2 ? 'end' : 'start'))
      .text(d => d.name);
  }, [data, showTooltip, hideTooltip]);

  useEffect(() => {
    renderSankey();
  }, [renderSankey]);

  useEffect(() => {
    if (!wrapperRef.current) return;

    const handleResize = () => {
      if (resizeTimer.current) clearTimeout(resizeTimer.current);
      resizeTimer.current = setTimeout(() => renderSankey(), 150);
    };

    window.addEventListener('resize', handleResize);
    let observer;
    if (typeof ResizeObserver !== 'undefined') {
      observer = new ResizeObserver(handleResize);
      observer.observe(wrapperRef.current);
    }

    return () => {
      window.removeEventListener('resize', handleResize);
      if (resizeTimer.current) clearTimeout(resizeTimer.current);
      if (observer) observer.disconnect();
    };
  }, [renderSankey]);

  return (
    <div className="sankey-wrapper" ref={wrapperRef}>
      <svg ref={svgRef} />
      <div ref={tooltipRef} className="tooltip" style={{ display: 'none' }}>
        {hoveredLink && hoveredLink.type === 'node' ? (
          <>
            <div className="tooltip-title">{hoveredLink.name}</div>
            <div className="tooltip-row">
              <span className="tooltip-label">总流量：</span>
              <span className="tooltip-value">{formatBytes(hoveredLink.value)}</span>
            </div>
          </>
        ) : hoveredLink && hoveredLink.type === 'link' ? (
          <>
            <div className="tooltip-title">
              {hoveredLink.source} → {hoveredLink.target}
            </div>
            <div className="tooltip-row">
              <span className="tooltip-label">流量：</span>
              <span className="tooltip-value">{formatBytes(hoveredLink.value)}</span>
            </div>
            {typeof hoveredLink.packets === 'number' && (
              <div className="tooltip-row">
                <span className="tooltip-label">数据包：</span>
                <span className="tooltip-value">{formatNumber(hoveredLink.packets)}</span>
              </div>
            )}
          </>
        ) : null}
      </div>
      {(!data.nodes || data.nodes.length === 0) && (
        <div style={{
          position: 'absolute', inset: 0, display: 'flex',
          alignItems: 'center', justifyContent: 'center',
          color: '#94a3b8', fontSize: 14
        }}>
          等待流量数据...
        </div>
      )}
    </div>
  );
};

export default SankeyDiagram;
