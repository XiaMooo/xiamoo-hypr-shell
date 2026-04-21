function numOr(v, fallback) {
  const n = Number(v)
  return Number.isFinite(n) ? n : fallback
}

function normalizeClient(c) {
  return {
    x: numOr(c.x, 0),
    y: numOr(c.y, 0),
    w: Math.max(0, numOr(c.w, 0)),
    h: Math.max(0, numOr(c.h, 0)),
    mapped: c.mapped !== false,
    pinned: c.pinned === true,
    workspaceId: numOr(c.workspaceId, 0),
    monitorId: numOr(c.monitorId, -1),
    floating: c.floating === true,
    fullscreen: c.fullscreen === true,
    className: typeof c.className === "string" ? c.className : ""
  }
}

function normalizeMonitor(m) {
  return {
    id: numOr(m.id, -1),
    name: typeof m.name === "string" ? m.name : "",
    activeWorkspaceId: numOr(m.activeWorkspaceId, 0),
    x: numOr(m.x, 0),
    y: numOr(m.y, 0),
    width: Math.max(0, numOr(m.width, 0)),
    height: Math.max(0, numOr(m.height, 0))
  }
}

function intersectsMonitorRect(c, mx, my, mw, mh) {
  const cx1 = c.x
  const cy1 = c.y
  const cx2 = c.x + c.w
  const cy2 = c.y + c.h
  const mx1 = mx
  const my1 = my
  const mx2 = mx + mw
  const my2 = my + mh
  return cx1 < mx2 && cx2 > mx1 && cy1 < my2 && cy2 > my1
}

function monitorIdForPoint(monitors, x, y) {
  for (let i = 0; i < monitors.length; i++) {
    const m = monitors[i]
    if (x >= m.x && x < (m.x + m.width) && y >= m.y && y < (m.y + m.height)) {
      return m.id
    }
  }
  return -1
}

function monitorKey(monitorId) {
  return String(numOr(monitorId, -1))
}

function clientVisibleOnMonitor(c, mon, monitorMap) {
  if (!c || !mon || !c.mapped) {
    return false
  }
  if (c.pinned) {
    return true
  }
  if (!intersectsMonitorRect(c, mon.x, mon.y, mon.width, mon.height)) {
    return false
  }
  if (c.floating || c.fullscreen) {
    const ownerMon = monitorMap[monitorKey(c.monitorId)]
    if (!ownerMon) {
      return false
    }
    const ownerWsId = numOr(ownerMon.activeWorkspaceId, -1)
    return ownerWsId >= 0 && c.workspaceId === ownerWsId
  }
  const wsId = numOr(mon.activeWorkspaceId, -1)
  return wsId < 0 || c.workspaceId === wsId
}

function buildMonitorIndexes(monitors, clients) {
  const monitorMap = Object.create(null)
  const clientsByMonitorId = Object.create(null)
  const workspaceRectsByMonitorId = Object.create(null)
  const visibleClientCountByMonitorId = Object.create(null)

  for (let i = 0; i < monitors.length; i++) {
    const mon = monitors[i]
    const key = monitorKey(mon.id)
    monitorMap[key] = mon
    clientsByMonitorId[key] = []
    workspaceRectsByMonitorId[key] = []
    visibleClientCountByMonitorId[key] = 0
  }

  for (let i = 0; i < clients.length; i++) {
    const c = clients[i]
    for (let j = 0; j < monitors.length; j++) {
      const mon = monitors[j]
      if (!clientVisibleOnMonitor(c, mon, monitorMap)) {
        continue
      }
      const key = monitorKey(mon.id)
      clientsByMonitorId[key].push(c)
      workspaceRectsByMonitorId[key].push({
        x: c.x,
        y: c.y,
        w: c.w,
        h: c.h
      })
      visibleClientCountByMonitorId[key] += 1
    }
  }

  return {
    monitorMap,
    clientsByMonitorId,
    workspaceRectsByMonitorId,
    visibleClientCountByMonitorId
  }
}

function parseSnapshot(raw) {
  try {
    const obj = JSON.parse(raw)
    const monitors = Array.isArray(obj.monitors) ? obj.monitors.map(normalizeMonitor) : []
    const clients = Array.isArray(obj.clients)
      ? obj.clients.map(normalizeClient).filter((c) => c.mapped)
      : []
    const pet = obj.pet || {}
    const indexes = buildMonitorIndexes(monitors, clients)
    return {
      ok: true,
      value: {
        timestampMs: numOr(obj.timestampMs, 0),
        activeMonitorId: numOr(obj.activeMonitorId, 0),
        activeWorkspaceId: numOr(obj.activeWorkspaceId, 0),
        monitors: monitors,
        monitorById: indexes.monitorMap,
        clients: clients,
        clientsByMonitorId: indexes.clientsByMonitorId,
        workspaceRectsByMonitorId: indexes.workspaceRectsByMonitorId,
        visibleClientCountByMonitorId: indexes.visibleClientCountByMonitorId,
        cursorX: numOr(obj.cursorX, -1),
        cursorY: numOr(obj.cursorY, -1),
        petX: numOr(pet.x, 260),
        petY: numOr(pet.y, 260),
        petMonitorId: numOr(pet.monitorId, -1),
        petMonitorByPointId: monitorIdForPoint(monitors, numOr(pet.x, 260), numOr(pet.y, 260)),
        petMode: typeof pet.mode === "string" ? pet.mode : "idle"
      }
    }
  } catch (err) {
    return {
      ok: false,
      error: "snapshot parse error"
    }
  }
}
