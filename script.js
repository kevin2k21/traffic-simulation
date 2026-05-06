/* ============================================================
   CONFIG
   ============================================================ */
const BASE_POLL_MS  = 200;
const MAP_FILE      = 'http://localhost:8080/static_map.json';
const STATE_FILE    = 'http://localhost:8080/state.json';
const LOGICAL_W     = 1100;
const LOGICAL_H     = 500;
const ROAD_CAPACITY = 15;

/* ============================================================
   STATE
   ============================================================ */
let mapData      = null;
let currState    = null;
let prevState    = null;
let interpT      = 0;
let lastStateTs  = -1;
let simRunning   = false;
let simPaused    = false;
let simSpeed     = 1;
let pollTimer    = null;
let animId       = null;
let lastFrameMs  = 0;
let eventHistory = [];
let seenEventKeys = new Set();

/* ============================================================
   CANVAS
   ============================================================ */
const canvas  = document.getElementById('sim-canvas');
const ctx     = canvas.getContext('2d');
let canvasScale = 1;
let canvasOffX  = 0;
let canvasOffY  = 0;

function resizeCanvas() {
  const container = document.getElementById('canvas-container');
  canvas.width  = container.clientWidth;
  canvas.height = container.clientHeight;
  computeTransform();
}

function computeTransform() {
  const scaleX = canvas.width  / LOGICAL_W;
  const scaleY = canvas.height / LOGICAL_H;
  canvasScale  = Math.min(scaleX, scaleY) * 0.92;
  canvasOffX   = (canvas.width  - LOGICAL_W * canvasScale) / 2;
  canvasOffY   = (canvas.height - LOGICAL_H * canvasScale) / 2;
}

const resizeObserver = new ResizeObserver(() => { resizeCanvas(); });
resizeObserver.observe(document.getElementById('sim-panel'));

/* ============================================================
   CONTROLS
   ============================================================ */
const btnStart  = document.getElementById('btn-start');
const btnPause  = document.getElementById('btn-pause');
const btnReset  = document.getElementById('btn-reset');
const scenarioSelect = document.getElementById('scenario-select');
const scenarioNames = {
  downtown:  'Downtown Grid',
  spillback: 'Spillback Demo',
  highway:   'Highway Merge',
  emergency: 'Emergency Corridor',
  rush:      'Rush Hour',
};

function setStatus(status) {
  const badge = document.getElementById('status-badge');
  const text  = document.getElementById('status-text');
  badge.dataset.status = status;
  text.textContent     = status.toUpperCase();
}

async function startSim() {
  await loadMap();
  simRunning = true;
  simPaused  = false;
  setStatus('running');
  btnStart.disabled = true;
  btnPause.disabled = false;
  document.getElementById('canvas-overlay-idle').classList.add('hidden');
  schedulePoll();
}

function pauseSim() {
  simPaused = !simPaused;
  if (simPaused) {
    clearInterval(pollTimer);
    pollTimer = null;
    setStatus('paused');
    btnPause.textContent = 'Resume';
  } else {
    setStatus('running');
    btnPause.textContent = 'Pause';
    schedulePoll();
  }
}

function resetSim() {
  clearInterval(pollTimer);
  pollTimer    = null;
  simRunning   = false;
  simPaused    = false;
  currState    = null;
  prevState    = null;
  interpT      = 0;
  lastStateTs  = -1;
  eventHistory = [];
  seenEventKeys.clear();

  setStatus('idle');
  btnStart.disabled = false;
  btnPause.disabled = true;
  btnPause.textContent = 'Pause';
  document.getElementById('canvas-overlay-idle').classList.remove('hidden');

  clearMetrics();
  clearSignalMonitor();
  document.getElementById('alerts-list').innerHTML = '<div class="empty-state">No active alerts</div>';
  document.getElementById('events-list').innerHTML = '<div class="empty-state">Awaiting simulation data…</div>';
  document.getElementById('timeline-markers').innerHTML = '';
  document.getElementById('timeline-recent').innerHTML = '<div class="empty-state">No events recorded</div>';
  document.getElementById('sim-time').textContent  = 'T+0';
  document.getElementById('timeline-time-display').textContent = 'T+0';
  document.getElementById('vehicle-count-live').textContent = '0 vehicles active';
  setEmergencyIndicator(false);
  fetch('http://localhost:8080/reset', { method: 'POST' }).catch(() => {});
  mapData = null;
  loadMap();
}

function schedulePoll() {
  clearInterval(pollTimer);
  const interval = Math.max(50, Math.round(BASE_POLL_MS / simSpeed));
  pollTimer = setInterval(fetchState, interval);
}

btnStart.addEventListener('click', startSim);
btnPause.addEventListener('click', pauseSim);
btnReset.addEventListener('click', resetSim);

document.querySelectorAll('.speed-btn').forEach(btn => {
  btn.addEventListener('click', () => {
    document.querySelectorAll('.speed-btn').forEach(b => {
      b.classList.remove('active');
      b.setAttribute('aria-pressed', 'false');
    });
    btn.classList.add('active');
    btn.setAttribute('aria-pressed', 'true');
    simSpeed = parseFloat(btn.dataset.speed);
    if (simRunning && !simPaused) schedulePoll();
  });
});

scenarioSelect.addEventListener('change', () => {
  const key  = scenarioSelect.value;
  const name = scenarioNames[key] || key;
  document.getElementById('nav-scenario-name').textContent = name;
  document.getElementById('sim-map-label').textContent     = `ROAD NETWORK — ${name.toUpperCase()}`;
});

const spawnRateInput = document.getElementById('spawn-rate-input');

function sendSpawnRate(rate) {
  fetch(`http://localhost:8080/spawn-rate?rate=${rate}`, { method: 'POST' }).catch(() => {});
}

spawnRateInput.addEventListener('change', () => {
  let rate = parseFloat(spawnRateInput.value);
  if (isNaN(rate) || rate < 0) rate = 0;
  if (rate > 20) rate = 20;
  spawnRateInput.value = rate;
  sendSpawnRate(rate);
});

/* ============================================================
   DATA FETCHING
   ============================================================ */
async function loadMap() {
  try {
    const res = await fetch(`${MAP_FILE}?t=${Date.now()}`);
    if (res.ok) {
      mapData = await res.json();
      buildSignalMonitor();
    }
  } catch (_) {}
}

async function fetchState() {
  try {
    const res = await fetch(`${STATE_FILE}?t=${Date.now()}`);
    if (!res.ok) return;
    const snap = await res.json();
    if (snap.time === lastStateTs) return;

    prevState   = currState;
    currState   = snap;
    lastStateTs = snap.time;
    interpT     = 0;

    updateAnalytics(snap);
  } catch (_) {}
}

/* ============================================================
   RENDER LOOP
   ============================================================ */
function renderLoop(ms) {
  const dt  = ms - lastFrameMs;
  lastFrameMs = ms;

  if (currState && prevState) {
    const pollMs = Math.max(50, Math.round(BASE_POLL_MS / simSpeed));
    interpT = Math.min(interpT + dt / pollMs, 1);
  }

  renderFrame();
  animId = requestAnimationFrame(renderLoop);
}

function renderFrame() {
  ctx.clearRect(0, 0, canvas.width, canvas.height);

  if (!mapData) {
    drawPlaceholder();
    return;
  }

  ctx.setTransform(canvasScale, 0, 0, canvasScale, canvasOffX, canvasOffY);

  drawRoads();
  drawIntersections();
  if (currState) {
    drawSignals();
    drawVehicles();
  }

  ctx.setTransform(1, 0, 0, 1, 0, 0);
}

function drawPlaceholder() {
  ctx.fillStyle = '#1a2845';
  ctx.font = '14px Inter, sans-serif';
  ctx.textAlign = 'center';
  ctx.fillText('Loading map data…', canvas.width / 2, canvas.height / 2);
}

/* ============================================================
   DRAW: ROADS
   ============================================================ */
function congestionColor(level) {
  if (level < 0.2)  return '#10b981';
  if (level < 0.5)  return '#eab308';
  if (level < 0.8)  return '#f97316';
  if (level < 0.95) return '#ef4444';
  return '#7f1d1d';
}

function getRoadState(id) {
  if (!currState || !currState.roads) return null;
  return currState.roads.find(r => r.id === id) || null;
}

function drawRoads() {
  for (const road of mapData.roads) {
    if (!road.path || road.path.length < 2) continue;

    const p0 = road.path[0];
    const p1 = road.path[road.path.length - 1];
    const rs  = getRoadState(road.id);
    const cLevel = rs ? rs.congestion_level : 0;
    const cColor = congestionColor(cLevel);

    const dx  = p1.x - p0.x;
    const dy  = p1.y - p0.y;
    const len = Math.hypot(dx, dy);
    const ux  = dx / len;
    const uy  = dy / len;
    const nx  = -uy;
    const ny  =  ux;

    // Base road surface
    ctx.lineWidth  = 22;
    ctx.lineCap    = 'butt';
    ctx.strokeStyle = '#111d35';
    ctx.beginPath();
    ctx.moveTo(p0.x, p0.y);
    ctx.lineTo(p1.x, p1.y);
    ctx.stroke();

    // Congestion color fill
    ctx.lineWidth  = 16;
    ctx.globalAlpha = 0.72;
    ctx.strokeStyle = cColor;
    ctx.beginPath();
    ctx.moveTo(p0.x, p0.y);
    ctx.lineTo(p1.x, p1.y);
    ctx.stroke();
    ctx.globalAlpha = 1;

    // Road edge lines
    ctx.lineWidth   = 1;
    ctx.strokeStyle = 'rgba(255,255,255,0.07)';
    for (const side of [-1, 1]) {
      ctx.beginPath();
      ctx.moveTo(p0.x + nx * 10 * side, p0.y + ny * 10 * side);
      ctx.lineTo(p1.x + nx * 10 * side, p1.y + ny * 10 * side);
      ctx.stroke();
    }

    // Lane divider (dashed center line)
    ctx.setLineDash([6, 10]);
    ctx.lineWidth   = 1;
    ctx.strokeStyle = 'rgba(255,255,255,0.11)';
    ctx.beginPath();
    ctx.moveTo(p0.x, p0.y);
    ctx.lineTo(p1.x, p1.y);
    ctx.stroke();
    ctx.setLineDash([]);

    // Direction arrow at midpoint
    const mx   = (p0.x + p1.x) / 2;
    const my   = (p0.y + p1.y) / 2;
    const aLen = 8;
    const aW   = 3.5;
    ctx.fillStyle   = 'rgba(255,255,255,0.18)';
    ctx.beginPath();
    ctx.moveTo(mx + ux * aLen,       my + uy * aLen);
    ctx.lineTo(mx - ux * aLen + nx * aW, my - uy * aLen + ny * aW);
    ctx.lineTo(mx - ux * aLen - nx * aW, my - uy * aLen - ny * aW);
    ctx.closePath();
    ctx.fill();

    // Road ID label
    const labelX = mx + nx * 16;
    const labelY = my + ny * 16;
    ctx.font      = '9px JetBrains Mono, monospace';
    ctx.fillStyle = 'rgba(61,80,112,0.9)';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText(`R${road.id}`, labelX, labelY);
  }

  ctx.textBaseline = 'alphabetic';
}

/* ============================================================
   DRAW: INTERSECTIONS
   ============================================================ */
function drawIntersections() {
  for (const inter of mapData.intersections) {
    const hw = 14;

    // Box fill
    ctx.fillStyle   = '#182d50';
    ctx.strokeStyle = 'rgba(65,105,180,0.4)';
    ctx.lineWidth   = 1;
    ctx.beginPath();
    ctx.rect(inter.x - hw, inter.y - hw, hw * 2, hw * 2);
    ctx.fill();
    ctx.stroke();

    // Crosshatch center marking
    ctx.strokeStyle = 'rgba(255,255,255,0.05)';
    ctx.lineWidth   = 0.5;
    for (const d of [-4, 0, 4]) {
      ctx.beginPath();
      ctx.moveTo(inter.x + d, inter.y - hw);
      ctx.lineTo(inter.x + d, inter.y + hw);
      ctx.stroke();
      ctx.beginPath();
      ctx.moveTo(inter.x - hw, inter.y + d);
      ctx.lineTo(inter.x + hw, inter.y + d);
      ctx.stroke();
    }

    // Label
    ctx.font         = 'bold 8px JetBrains Mono, monospace';
    ctx.fillStyle    = 'rgba(106,160,240,0.7)';
    ctx.textAlign    = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText(`I${inter.id}`, inter.x, inter.y);
  }

  ctx.textBaseline = 'alphabetic';
}

/* ============================================================
   DRAW: SIGNALS
   ============================================================ */
function drawSignals() {
  if (!currState.signals || !mapData.intersections) return;

  const sigMap = new Map();
  for (const s of currState.signals) {
    sigMap.set(`${s.intersection}-${s.road}`, s.state);
  }

  for (const inter of mapData.intersections) {
    for (const roadId of inter.incoming) {
      const road = mapData.roads.find(r => r.id === roadId);
      if (!road || !road.path) continue;

      const pEnd   = road.path[road.path.length - 1];
      const pPrev  = road.path[road.path.length - 2];
      const dx     = pEnd.x - pPrev.x;
      const dy     = pEnd.y - pPrev.y;
      const len    = Math.hypot(dx, dy) || 1;
      const ux     = dx / len;
      const uy     = dy / len;
      const nx     = -uy;
      const ny     =  ux;

      // Position: pull back slightly from intersection edge, offset to right
      const sigX = pEnd.x - ux * 18 + nx * 8;
      const sigY = pEnd.y - uy * 18 + ny * 8;

      const state  = sigMap.get(`${inter.id}-${roadId}`) || 'RED';
      const isGreen = state === 'GREEN';

      // Halo
      if (isGreen) {
        ctx.beginPath();
        ctx.arc(sigX, sigY, 7, 0, Math.PI * 2);
        ctx.fillStyle = 'rgba(16,185,129,0.18)';
        ctx.fill();
      }

      // Signal body
      ctx.fillStyle = '#0a1a30';
      ctx.beginPath();
      ctx.arc(sigX, sigY, 4.5, 0, Math.PI * 2);
      ctx.fill();

      // Signal color
      ctx.fillStyle = isGreen ? '#10b981' : '#ef4444';
      ctx.beginPath();
      ctx.arc(sigX, sigY, 3, 0, Math.PI * 2);
      ctx.fill();
    }
  }
}

/* ============================================================
   DRAW: VEHICLES
   ============================================================ */
function getPointOnRoad(road, t) {
  const p0    = road.path[0];
  const p1    = road.path[road.path.length - 1];
  const clamT = Math.max(0, Math.min(1, t));
  return {
    x:     p0.x + (p1.x - p0.x) * clamT,
    y:     p0.y + (p1.y - p0.y) * clamT,
    angle: Math.atan2(p1.y - p0.y, p1.x - p0.x),
  };
}

function lerp(a, b, t) {
  return a + (b - a) * t;
}

function drawVehicles() {
  if (!currState.vehicles) return;

  const prevMap = new Map();
  if (prevState && prevState.vehicles) {
    for (const v of prevState.vehicles) prevMap.set(v.id, v);
  }

  const now = performance.now();

  for (const v of currState.vehicles) {
    const prev = prevMap.get(v.id);
    let roadId = v.road;
    let pos    = v.position;

    if (prev && prev.road === v.road) {
      pos = lerp(prev.position, v.position, interpT);
    }

    const road = mapData.roads.find(r => r.id === roadId);
    if (!road || !road.path || road.length <= 0) continue;

    const t = pos / road.length;
    const { x, y, angle } = getPointOnRoad(road, t);

    // Right-of-road perpendicular offset
    const nx = -Math.sin(angle);
    const ny =  Math.cos(angle);

    ctx.save();
    ctx.translate(x + nx * 4, y + ny * 4);
    ctx.rotate(angle);

    if (v.type === 'emergency') {
      // Strobe: alternates every 250 ms  →  red phase / blue phase
      const redPhase = Math.floor(now / 250) % 2 === 0;

      // ── Outer glow bloom ──────────────────────────────────────
      ctx.shadowColor = redPhase ? '#ff2222' : '#2244ff';
      ctx.shadowBlur  = 28;

      // ── Vehicle body (white, larger than a normal car) ────────
      ctx.fillStyle = '#f0f4ff';
      ctx.fillRect(-7, -3.5, 14, 7);

      // ── Red horizontal stripe ─────────────────────────────────
      ctx.shadowBlur = 0;
      ctx.fillStyle  = '#dc2626';
      ctx.fillRect(-7, -1.2, 14, 2.4);

      // ── Siren light bar across the roof ───────────────────────
      // Two domes: left = red, right = blue, they alternate on/off
      const redBright  = redPhase ? '#ff2020' : '#6b0000';
      const blueBright = redPhase ? '#0a1a6b' : '#2244ff';

      ctx.shadowColor = '#ff2020';
      ctx.shadowBlur  = redPhase ? 14 : 2;
      ctx.fillStyle   = redBright;
      ctx.beginPath();
      ctx.arc(-3.5, -3.5, 2, 0, Math.PI * 2);
      ctx.fill();

      ctx.shadowColor = '#2244ff';
      ctx.shadowBlur  = redPhase ? 2 : 14;
      ctx.fillStyle   = blueBright;
      ctx.beginPath();
      ctx.arc(3.5, -3.5, 2, 0, Math.PI * 2);
      ctx.fill();

      ctx.shadowBlur = 0;
    } else if (v.speed === 0) {
      ctx.fillStyle = '#f97316';
      ctx.fillRect(-4, -2, 8, 4);
    } else {
      ctx.fillStyle = '#bfdbfe';
      ctx.fillRect(-4, -2, 8, 4);
    }

    ctx.restore();
  }
}

/* ============================================================
   ANALYTICS PANEL
   ============================================================ */
function clearMetrics() {
  setText('val-vehicles',  '0');
  setText('val-completed', '0');
  setText('val-wait',      '0.0s');
  setText('val-congestion','0%');
  setText('val-queue',     '0');
  setText('val-emergency', '0');
  document.getElementById('congestion-bar').style.width = '0%';
  document.getElementById('vehicle-count-live').textContent = '0 vehicles active';
}

function setText(id, value) {
  const el = document.getElementById(id);
  if (el) el.textContent = value;
}

function animateCounter(id, newVal, suffix = '') {
  const el = document.getElementById(id);
  if (!el) return;
  const current = el.textContent.replace(suffix, '').trim();
  if (current === String(newVal)) return;
  el.textContent = newVal + suffix;
  el.classList.remove('flashing');
  void el.offsetWidth;
  el.classList.add('flashing');
  setTimeout(() => el.classList.remove('flashing'), 400);
}

function updateAnalytics(snap) {
  // Clock
  const timeStr = `T+${snap.time}`;
  setText('sim-time', timeStr);
  setText('timeline-time-display', timeStr);

  // Vehicles
  const activeCount = snap.vehicles ? snap.vehicles.length : 0;
  animateCounter('val-vehicles', activeCount);
  document.getElementById('vehicle-count-live').textContent = `${activeCount} vehicle${activeCount !== 1 ? 's' : ''} active`;

  // Emergency indicator
  const hasEmergency = snap.vehicles && snap.vehicles.some(v => v.type === 'emergency');
  setEmergencyIndicator(hasEmergency);

  // Metrics
  if (snap.metrics) {
    animateCounter('val-completed', snap.metrics.completed);
    setText('val-wait', snap.metrics.avg_waiting_time.toFixed(1) + 's');
    animateCounter('val-emergency', snap.metrics.emergency_handled);
  }

  // Congestion average + bar
  if (snap.roads && snap.roads.length > 0) {
    const avgCong = snap.roads.reduce((s, r) => s + r.congestion_level, 0) / snap.roads.length;
    const pct     = Math.round(avgCong * 100);
    setText('val-congestion', pct + '%');
    const bar = document.getElementById('congestion-bar');
    bar.style.width      = pct + '%';
    bar.style.background = congestionColor(avgCong);

    // Max queue
    const maxQueue = snap.roads.reduce((max, r) => Math.max(max, r.vehicle_count), 0);
    animateCounter('val-queue', maxQueue);
  }

  // Signals
  updateSignalMonitor(snap.signals);

  // Events
  if (snap.events && snap.events.length) {
    processEvents(snap.events, snap.time);
  }
}

function setEmergencyIndicator(active) {
  const el = document.getElementById('emergency-live');
  if (active) {
    el.textContent = '⚠ Emergency active';
    el.classList.add('active');
  } else {
    el.textContent = 'No emergencies';
    el.classList.remove('active');
  }
}

/* ============================================================
   SIGNAL MONITOR
   ============================================================ */
function buildSignalMonitor() {
  if (!mapData || !mapData.intersections) return;
  const monitor = document.getElementById('signal-monitor');
  monitor.innerHTML = '';

  for (const inter of mapData.intersections) {
    const row = document.createElement('div');
    row.className   = 'signal-row';
    row.id          = `sig-row-${inter.id}`;

    const idSpan = document.createElement('span');
    idSpan.className   = 'signal-row-id';
    idSpan.textContent = `I${inter.id}`;
    row.appendChild(idSpan);

    const dotsWrap = document.createElement('div');
    dotsWrap.className = 'signal-dots';

    for (const roadId of inter.incoming) {
      const entry = document.createElement('div');
      entry.className = 'signal-entry';

      const dot = document.createElement('span');
      dot.className = 'signal-dot';
      dot.id        = `sig-dot-${inter.id}-${roadId}`;

      const lbl = document.createElement('span');
      lbl.className   = 'signal-road-label';
      lbl.textContent = `R${roadId}`;

      entry.appendChild(dot);
      entry.appendChild(lbl);
      dotsWrap.appendChild(entry);
    }

    row.appendChild(dotsWrap);
    monitor.appendChild(row);
  }
}

function clearSignalMonitor() {
  document.getElementById('signal-monitor').innerHTML = '';
}

function updateSignalMonitor(signals) {
  if (!signals) return;
  for (const sig of signals) {
    const dot = document.getElementById(`sig-dot-${sig.intersection}-${sig.road}`);
    if (!dot) continue;
    if (sig.state === 'GREEN') {
      dot.classList.add('green');
    } else {
      dot.classList.remove('green');
    }
  }
}

/* ============================================================
   EVENT PROCESSING
   ============================================================ */
const EVENT_TYPE_ICONS = {
  emergency:  '🚨',
  spillback:  '🔴',
  congestion: '🟠',
  reroute:    '🔀',
};

function processEvents(events, simTime) {
  let hasNew = false;

  for (const ev of events) {
    const key = `${ev.time}_${ev.road}_${ev.type}`;
    if (seenEventKeys.has(key)) continue;
    seenEventKeys.add(key);
    eventHistory.unshift(ev);
    hasNew = true;
  }

  if (!hasNew) return;

  eventHistory = eventHistory.slice(0, 60);

  renderAlerts();
  renderEventFeed();
  renderTimeline(simTime);
  renderTimelineRecent();
}

function renderAlerts() {
  const critical = eventHistory.filter(
    e => e.severity === 'critical' || e.severity === 'high'
  ).slice(0, 4);

  const alertsEl   = document.getElementById('alerts-list');
  const badgeEl    = document.getElementById('alert-count-badge');
  badgeEl.textContent   = critical.length;
  badgeEl.dataset.count = critical.length;

  if (!critical.length) {
    alertsEl.innerHTML = '<div class="empty-state">No active alerts</div>';
    return;
  }

  alertsEl.innerHTML = critical.map(ev => `
    <div class="alert-item severity-${ev.severity}">
      <span class="alert-icon">${EVENT_TYPE_ICONS[ev.type] || '•'}</span>
      <div class="alert-body">
        <span class="alert-msg">${ev.message}</span>
        <span class="alert-time">T+${ev.time}</span>
      </div>
    </div>
  `).join('');
}

function renderEventFeed() {
  const feedEl = document.getElementById('events-list');
  const shown  = eventHistory.slice(0, 14);

  if (!shown.length) {
    feedEl.innerHTML = '<div class="empty-state">Awaiting simulation data…</div>';
    return;
  }

  feedEl.innerHTML = shown.map(ev => `
    <div class="event-item severity-${ev.severity}">
      <span class="event-type-tag type-${ev.type}">${ev.type}</span>
      <div class="event-body">
        <span class="event-msg">${ev.message}</span>
        <span class="event-time">T+${ev.time}</span>
      </div>
    </div>
  `).join('');
}

function renderTimeline(simTime) {
  if (!simTime) return;
  const markersEl = document.getElementById('timeline-markers');

  const markers = eventHistory.slice().reverse().map(ev => {
    const pct = Math.round((ev.time / simTime) * 100);
    const cls = ev.severity === 'critical' ? 'type-critical'
              : ev.severity === 'high'     ? 'type-high'
              : 'type-medium';
    return `<div class="timeline-marker ${cls}" style="left:${pct}%" title="${ev.message}"></div>`;
  });

  markersEl.innerHTML = markers.join('');
}

function renderTimelineRecent() {
  const recentEl = document.getElementById('timeline-recent');
  const recent   = eventHistory.slice(0, 3);

  if (!recent.length) {
    recentEl.innerHTML = '<div class="empty-state">No events recorded</div>';
    return;
  }

  const dotColors = {
    critical: 'var(--sev-critical)',
    high:     'var(--sev-high)',
    medium:   'var(--sev-medium)',
  };

  recentEl.innerHTML = recent.map(ev => `
    <div class="recent-event">
      <span class="recent-dot" style="background:${dotColors[ev.severity] || 'var(--text-muted)'}"></span>
      <span class="recent-text">${ev.message}</span>
    </div>
  `).join('');
}

/* ============================================================
   INIT
   ============================================================ */
async function init() {
  resizeCanvas();
  await loadMap();
  requestAnimationFrame(ts => {
    lastFrameMs = ts;
    renderLoop(ts);
  });
}

init();
