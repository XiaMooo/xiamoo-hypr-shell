.pragma library

var _surfaceToMonitor = {}

function bindSurface(surfaceIndex, monitorId) {
  if (surfaceIndex < 0) {
    return
  }
  _surfaceToMonitor[String(surfaceIndex)] = monitorId
}

function isPrimarySurfaceForMonitor(surfaceIndex, monitorId) {
  if (monitorId < 0 || surfaceIndex < 0) {
    return surfaceIndex === 0
  }
  let best = null
  for (const key in _surfaceToMonitor) {
    if (!_surfaceToMonitor.hasOwnProperty(key)) {
      continue
    }
    if (_surfaceToMonitor[key] !== monitorId) {
      continue
    }
    const idx = Number(key)
    if (!Number.isFinite(idx)) {
      continue
    }
    if (best === null || idx < best) {
      best = idx
    }
  }
  if (best === null) {
    return surfaceIndex === 0
  }
  return surfaceIndex === best
}

function reset() {
  _surfaceToMonitor = {}
}
