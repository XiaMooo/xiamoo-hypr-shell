.pragma library

var _next = 0

function nextSurfaceIndex() {
  const v = _next
  _next += 1
  return v
}

function reset() {
  _next = 0
}
