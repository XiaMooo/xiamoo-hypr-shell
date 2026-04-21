const canvas = document.getElementById("stage");
const ctx = canvas.getContext("2d");
const statusEl = document.getElementById("status");

let latest = null;
let lastTs = 0;
let pet = { x: 260, y: 260, vx: 0, vy: 0 };
let eventSource = null;
let reconnectTimer = 0;

function pickMonitor(snapshot) {
  if (!snapshot || !Array.isArray(snapshot.monitors) || snapshot.monitors.length === 0) {
    return { width: 1280, height: 720, id: 0 };
  }
  return snapshot.monitors.find((m) => m.id === snapshot.activeMonitorId) || snapshot.monitors[0];
}

function fitCanvasToMonitor(m) {
  const w = Math.max(320, Number(m.width) || 1280);
  const h = Math.max(240, Number(m.height) || 720);
  if (canvas.width !== w || canvas.height !== h) {
    canvas.width = w;
    canvas.height = h;
  }
}

function toLocalClient(c, mon) {
  return {
    ...c,
    x: Number(c.x) - Number(mon.x || 0),
    y: Number(c.y) - Number(mon.y || 0),
    w: Number(c.w),
    h: Number(c.h),
  };
}

function intersectsMonitor(c, mon) {
  const cx = Number(c.x);
  const cy = Number(c.y);
  const cw = Number(c.w);
  const ch = Number(c.h);
  const mx = Number(mon.x || 0);
  const my = Number(mon.y || 0);
  const mw = Number(mon.width || 0);
  const mh = Number(mon.height || 0);
  return cx < mx + mw && cx + cw > mx && cy < my + mh && cy + ch > my;
}

function draw(snapshot) {
  const mon = pickMonitor(snapshot);
  fitCanvasToMonitor(mon);
  ctx.clearRect(0, 0, canvas.width, canvas.height);

  ctx.fillStyle = "#121633";
  ctx.fillRect(0, 0, canvas.width, canvas.height);

  const clients = (snapshot.clients || [])
    .filter((c) => c.mapped)
    .filter((c) => c.pinned || intersectsMonitor(c, mon))
    .map((c) => toLocalClient(c, mon));

  for (const c of clients) {
    ctx.fillStyle = "rgba(104, 204, 245, 0.70)";
    ctx.fillRect(c.x, c.y, c.w, c.h);
    ctx.strokeStyle = "rgba(166, 228, 255, 0.65)";
    ctx.strokeRect(c.x + 0.5, c.y + 0.5, c.w - 1, c.h - 1);
  }

  const petGlobalX = Number(snapshot.pet?.x || Number(mon.x || 0) + 260);
  const petGlobalY = Number(snapshot.pet?.y || Number(mon.y || 0) + 260);
  const targetX = Math.min(canvas.width - 90, Math.max(90, petGlobalX - Number(mon.x || 0)));
  const targetY = Math.min(canvas.height - 90, Math.max(90, petGlobalY - Number(mon.y || 0)));
  const k = 0.22;
  pet.vx = pet.vx * 0.7 + (targetX - pet.x) * k;
  pet.vy = pet.vy * 0.7 + (targetY - pet.y) * k;
  pet.x += pet.vx;
  pet.y += pet.vy;

  ctx.fillStyle = snapshot.pet?.mode === "fly" ? "#f16dcb" : snapshot.pet?.mode === "walk" ? "#d2e74a" : "#39c9dd";
  ctx.beginPath();
  ctx.ellipse(pet.x, pet.y, 68, 62, 0, 0, Math.PI * 2);
  ctx.fill();
}

function applySnapshot(snapshot) {
  latest = snapshot;
  lastTs = Date.now();
  statusEl.textContent = `live monitor=${latest.activeMonitorId} ws=${latest.activeWorkspaceId}`;
}

async function fetchBootstrapSnapshot() {
  try {
    const res = await fetch("./snapshot.json", { cache: "no-store" });
    if (!res.ok) {
      throw new Error(`http ${res.status}`);
    }
    applySnapshot(await res.json());
  } catch (err) {
    statusEl.textContent = `waiting bridge (${String(err)})`;
  }
}

function scheduleReconnect() {
  if (reconnectTimer !== 0) {
    return;
  }
  reconnectTimer = window.setTimeout(() => {
    reconnectTimer = 0;
    connectEvents();
  }, 800);
}

function connectEvents() {
  if (eventSource) {
    eventSource.close();
  }

  statusEl.textContent = "connecting event stream...";
  eventSource = new EventSource("./events");

  eventSource.addEventListener("snapshot", (event) => {
    try {
      applySnapshot(JSON.parse(event.data));
    } catch (err) {
      statusEl.textContent = `stream parse error (${String(err)})`;
    }
  });

  eventSource.onerror = () => {
    statusEl.textContent = "stream offline, retrying...";
    scheduleReconnect();
  };
}

function tick() {
  const stale = Date.now() - lastTs > 3000;
  if (stale) {
    statusEl.textContent = "stale snapshot";
  }
  draw(latest || { monitors: [{ width: 1280, height: 720, id: 0 }], clients: [], pet: { x: 260, y: 260 } });
  requestAnimationFrame(tick);
}

fetchBootstrapSnapshot();
connectEvents();
tick();
