import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Wayland
import Quickshell.Wayland._WlrLayerShell
import Quickshell.Hyprland
import Quickshell.Hyprland._Ipc as HyprIpc
import "scripts/snapshot.js" as Snapshot

ShellRoot {
    id: root

    property bool petInitialized: false
    property bool dragActive: false
    property bool petHovered: false
    property bool manualPet: false
    property real petGlobalX: 0
    property real petGlobalY: 0
    property real dragOffsetX: 0
    property real dragOffsetY: 0
    property var dragOriginMonitor: null
    property int dragGrabMonitorId: -1
    property string dragInputMode: "bubble"
    property real dragPreviewGlobalX: 0
    property real dragPreviewGlobalY: 0
    property var dragPreviewMonitor: null
    property int pinnedMonitorId: -1
    property var petScreen: null
    property var petMonitor: null
    property var dragGrabScreen: null
    property real petLocalX: 0
    property real petLocalY: 0
    property bool petAvoiding: false
    property int petAvoidUntilMs: 0
    property bool petVisible: false
    property bool sceneEditMode: false
    property real obstacleSize: 168
    property var sceneObstacles: []
    property string statusText: "hypr ipc"
    property bool persistenceReady: false
    property bool restoringPersistentState: false
    property bool hasRestoredPersistentState: false
    property string statePath: {
        const envPath = Quickshell.env("XM_QUICKSHELL_STATE")
        if (envPath && envPath.length > 0) {
            return envPath
        }
        const xdgStateHome = Quickshell.env("XDG_STATE_HOME")
        const homeDir = Quickshell.env("HOME")
        if (xdgStateHome && xdgStateHome.length > 0) {
            return xdgStateHome + "/xm-hypr-shell/quickshell-state.json"
        }
        if (homeDir && homeDir.length > 0) {
            return homeDir + "/.local/state/xm-hypr-shell/quickshell-state.json"
        }
        return "/tmp/xm-hypr-shell-quickshell-state.json"
    }
    property string bridgeSocketPath: {
        const envSock = Quickshell.env("XM_BRIDGE_STREAM_SOCKET")
        return (envSock && envSock.length > 0) ? envSock : "/tmp/xm_hypr_shell_bridge_stream.sock"
    }
    property bool showProjectionDebug: {
        const raw = Quickshell.env("XM_SHOW_PROJECTION_DEBUG")
        return raw === "1" || raw === "true" || raw === "on"
    }
    property bool bridgeConnected: false
    property int bridgeLastFrameMs: 0
    property int bridgeLastReconnectAttemptMs: 0
    property real bridgeCursorX: -1
    property real bridgeCursorY: -1
    property var bridgeSnapshot: ({
        timestampMs: 0,
        activeMonitorId: -1,
        activeWorkspaceId: -1,
        monitors: [],
        monitorById: ({}),
        clients: [],
        clientsByMonitorId: ({}),
        workspaceRectsByMonitorId: ({}),
        visibleClientCountByMonitorId: ({})
    })

    function persistentStateObject() {
        return {
            version: 1,
            petInitialized: petInitialized,
            manualPet: manualPet,
            petGlobalX: petGlobalX,
            petGlobalY: petGlobalY,
            pinnedMonitorId: pinnedMonitorId,
            sceneEditMode: sceneEditMode,
            sceneObstacles: sceneObstacles
        }
    }

    function persistentStateJson() {
        return JSON.stringify(persistentStateObject(), null, 2)
    }

    function schedulePersistentStateSave() {
        if (!persistenceReady || restoringPersistentState) {
            return
        }
        persistStateTimer.restart()
    }

    function flushPersistentState() {
        if (!persistenceReady || restoringPersistentState) {
            return
        }
        persistStateTimer.stop()
        persistentStateFile.setText(persistentStateJson())
    }

    function loadPersistentState() {
        if (hasRestoredPersistentState) {
            return
        }
        hasRestoredPersistentState = true
        restoringPersistentState = true

        let raw = ""
        try {
            raw = persistentStateFile.text()
        } catch (_) {
            raw = ""
        }

        if (raw && raw.length > 0) {
            try {
                const obj = JSON.parse(raw)
                if (typeof obj.petInitialized === "boolean") {
                    petInitialized = obj.petInitialized
                }
                if (typeof obj.manualPet === "boolean") {
                    manualPet = obj.manualPet
                }
                if (typeof obj.petGlobalX === "number") {
                    petGlobalX = obj.petGlobalX
                }
                if (typeof obj.petGlobalY === "number") {
                    petGlobalY = obj.petGlobalY
                }
                if (typeof obj.pinnedMonitorId === "number") {
                    pinnedMonitorId = obj.pinnedMonitorId
                }
                if (typeof obj.sceneEditMode === "boolean") {
                    sceneEditMode = obj.sceneEditMode
                }
                if (Array.isArray(obj.sceneObstacles)) {
                    sceneObstacles = obj.sceneObstacles
                }
            } catch (_) {
            }
        }

        restoringPersistentState = false
        persistenceReady = true
    }

    function allMonitors() {
        if (bridgeSnapshot && bridgeSnapshot.monitors && bridgeSnapshot.monitors.length > 0) {
            return bridgeSnapshot.monitors
        }
        const out = []
        if (!Quickshell.screens) {
            return out
        }
        for (let i = 0; i < Quickshell.screens.length; ++i) {
            const mon = HyprIpc.Hyprland.monitorFor(Quickshell.screens[i])
            if (!mon) {
                continue
            }
            let duplicate = false
            for (let j = 0; j < out.length; ++j) {
                if (out[j].id === mon.id) {
                    duplicate = true
                    break
                }
            }
            if (!duplicate) {
                out.push(mon)
            }
        }
        return out
    }

    function monitorForScreen(screenObj) {
        if (bridgeSnapshot && bridgeSnapshot.monitors && bridgeSnapshot.monitors.length > 0) {
            const hyprMon = screenObj ? HyprIpc.Hyprland.monitorFor(screenObj) : null
            if (hyprMon) {
                for (let i = 0; i < bridgeSnapshot.monitors.length; ++i) {
                    if (Number(bridgeSnapshot.monitors[i].id) === Number(hyprMon.id)) {
                        return bridgeSnapshot.monitors[i]
                    }
                }
                if (hyprMon.name) {
                    for (let i = 0; i < bridgeSnapshot.monitors.length; ++i) {
                        if (bridgeSnapshot.monitors[i].name === hyprMon.name) {
                            return bridgeSnapshot.monitors[i]
                        }
                    }
                }
            }
            if (screenObj && screenObj.name) {
                for (let i = 0; i < bridgeSnapshot.monitors.length; ++i) {
                    if (bridgeSnapshot.monitors[i].name === screenObj.name) {
                        return bridgeSnapshot.monitors[i]
                    }
                }
            }
            return null
        }
        return screenObj ? HyprIpc.Hyprland.monitorFor(screenObj) : null
    }

    function screenForMonitor(monitorObj) {
        if (!monitorObj || !Quickshell.screens) {
            return null
        }
        for (let i = 0; i < Quickshell.screens.length; ++i) {
            const screen = Quickshell.screens[i]
            const mon = HyprIpc.Hyprland.monitorFor(screen)
            if (mon && Number(mon.id) === Number(monitorObj.id)) {
                return screen
            }
            if (mon && mon.name && monitorObj.name && mon.name === monitorObj.name) {
                return screen
            }
        }
        if (bridgeSnapshot && bridgeSnapshot.monitors && bridgeSnapshot.monitors.length > 0) {
            for (let i = 0; i < bridgeSnapshot.monitors.length; ++i) {
                const mon = bridgeSnapshot.monitors[i]
                if (Number(mon.id) === Number(monitorObj.id) || (mon.name && monitorObj.name && mon.name === monitorObj.name)) {
                    if (i >= 0 && i < Quickshell.screens.length) {
                        return Quickshell.screens[i]
                    }
                }
            }
        }
        return null
    }

    function focusedMonitor() {
        if (bridgeSnapshot && bridgeSnapshot.monitors && bridgeSnapshot.monitors.length > 0) {
            for (let i = 0; i < bridgeSnapshot.monitors.length; ++i) {
                if (bridgeSnapshot.monitors[i].id === bridgeSnapshot.activeMonitorId) {
                    return bridgeSnapshot.monitors[i]
                }
            }
            return bridgeSnapshot.monitors[0]
        }
        if (HyprIpc.Hyprland.focusedMonitor) {
            return HyprIpc.Hyprland.focusedMonitor
        }
        const mons = allMonitors()
        return mons.length > 0 ? mons[0] : null
    }

    function monitorById(monitorId) {
        if (bridgeSnapshot && bridgeSnapshot.monitorById) {
            const cached = bridgeSnapshot.monitorById[String(Number(monitorId))]
            if (cached) {
                return cached
            }
        }
        const mons = allMonitors()
        for (let i = 0; i < mons.length; ++i) {
            if (Number(mons[i].id) === Number(monitorId)) {
                return mons[i]
            }
        }
        return null
    }

    function cursorMonitor() {
        if (bridgeCursorX < 0 || bridgeCursorY < 0) {
            return null
        }
        return nearestMonitorForPoint(bridgeCursorX, bridgeCursorY)
    }

    function dragOwnerMonitor(mon, nextGX, nextGY) {
        if (mon) {
            return mon
        }
        return nearestMonitorForPoint(nextGX, nextGY)
    }

    function pointInMonitor(mon, gx, gy) {
        return mon && gx >= mon.x && gx < mon.x + mon.width && gy >= mon.y && gy < mon.y + mon.height
    }

    function pointInsideAnyMonitor(gx, gy) {
        const mons = allMonitors()
        for (let i = 0; i < mons.length; ++i) {
            if (pointInMonitor(mons[i], gx, gy)) {
                return true
            }
        }
        return false
    }

    function clampPointToMonitor(mon, gx, gy) {
        if (!mon) {
            return { x: gx, y: gy }
        }
        return {
            x: Math.max(mon.x + 68, Math.min(mon.x + mon.width - 68, gx)),
            y: Math.max(mon.y + 62, Math.min(mon.y + mon.height - 62, gy))
        }
    }

    function monitorSurfaceScaleX(mon, surfaceWidth) {
        const logicalWidth = Number(mon && mon.width !== undefined ? mon.width : 0)
        const actualWidth = Number(surfaceWidth)
        if (!(logicalWidth > 0) || !(actualWidth > 0)) {
            return 1
        }
        return actualWidth / logicalWidth
    }

    function monitorSurfaceScaleY(mon, surfaceHeight) {
        const logicalHeight = Number(mon && mon.height !== undefined ? mon.height : 0)
        const actualHeight = Number(surfaceHeight)
        if (!(logicalHeight > 0) || !(actualHeight > 0)) {
            return 1
        }
        return actualHeight / logicalHeight
    }

    function globalRectToSurfaceRect(mon, surfaceWidth, surfaceHeight, x, y, w, h) {
        const scaleX = monitorSurfaceScaleX(mon, surfaceWidth)
        const scaleY = monitorSurfaceScaleY(mon, surfaceHeight)
        const monX = Number(mon && mon.x !== undefined ? mon.x : 0)
        const monY = Number(mon && mon.y !== undefined ? mon.y : 0)
        return {
            x: (Number(x) - monX) * scaleX,
            y: (Number(y) - monY) * scaleY,
            w: Number(w) * scaleX,
            h: Number(h) * scaleY
        }
    }

    function surfacePointToGlobalPoint(mon, surfaceWidth, surfaceHeight, x, y) {
        const scaleX = monitorSurfaceScaleX(mon, surfaceWidth)
        const scaleY = monitorSurfaceScaleY(mon, surfaceHeight)
        const monX = Number(mon && mon.x !== undefined ? mon.x : 0)
        const monY = Number(mon && mon.y !== undefined ? mon.y : 0)
        return {
            x: monX + Number(x) / scaleX,
            y: monY + Number(y) / scaleY
        }
    }

    function rectsIntersect(ax, ay, aw, ah, bx, by, bw, bh) {
        return ax < bx + bw && ax + aw > bx && ay < by + bh && ay + ah > by
    }

    function clientIntersectsMonitor(c, mon) {
        if (!c || !mon) {
            return false
        }
        return rectsIntersect(Number(c.x), Number(c.y), Number(c.w), Number(c.h),
                              Number(mon.x), Number(mon.y), Number(mon.width), Number(mon.height))
    }

    function clientVisibleOnMonitor(c, mon) {
        if (!c || !mon || !c.mapped) {
            return false
        }
        if (c.pinned) {
            return true
        }
        const intersects = clientIntersectsMonitor(c, mon)
        if (!intersects) {
            return false
        }
        if (c.floating || c.fullscreen) {
            const ownerMon = monitorById(c.monitorId)
            if (!ownerMon) {
                return false
            }
            const ownerWsId = Number(ownerMon.activeWorkspaceId !== undefined ? ownerMon.activeWorkspaceId : -1)
            return ownerWsId >= 0 && Number(c.workspaceId) === ownerWsId
        }
        const wsId = Number(mon.activeWorkspaceId !== undefined ? mon.activeWorkspaceId : -1)
        return wsId < 0 || Number(c.workspaceId) === wsId
    }

    function monitorCacheKey(monitorId) {
        return String(Number(monitorId))
    }

    function clientsForMonitor(mon) {
        if (!mon) {
            return []
        }
        const key = monitorCacheKey(mon.id)
        if (bridgeSnapshot && bridgeSnapshot.clientsByMonitorId && bridgeSnapshot.clientsByMonitorId[key]) {
            return bridgeSnapshot.clientsByMonitorId[key]
        }
        const out = []
        if (!bridgeSnapshot || !bridgeSnapshot.clients) {
            return out
        }
        for (let i = 0; i < bridgeSnapshot.clients.length; ++i) {
            const c = bridgeSnapshot.clients[i]
            if (clientVisibleOnMonitor(c, mon)) {
                out.push(c)
            }
        }
        return out
    }

    function sceneObstacleIntersectsMonitor(obj, mon) {
        if (!obj || !mon) {
            return false
        }
        return rectsIntersect(Number(obj.x), Number(obj.y), Number(obj.w), Number(obj.h),
                              Number(mon.x), Number(mon.y), Number(mon.width), Number(mon.height))
    }

    function sceneObstacleRects(mon) {
        const out = []
        for (let i = 0; i < sceneObstacles.length; ++i) {
            const obj = sceneObstacles[i]
            if (sceneObstacleIntersectsMonitor(obj, mon)) {
                out.push(obj)
            }
        }
        return out
    }

    function addSceneObstacle(mon, localX, localY) {
        if (!mon) {
            return
        }
        const w = obstacleSize
        const h = obstacleSize
        const gx = Number(mon.x) + Number(localX) - w * 0.5
        const gy = Number(mon.y) + Number(localY) - h * 0.5
        sceneObstacles = sceneObstacles.concat([{
            id: Date.now().toString() + "-" + Math.floor(Math.random() * 100000).toString(),
            x: gx,
            y: gy,
            w: w,
            h: h
        }])
        recomputePetPlacement()
    }

    function removeSceneObstacle(mon, localX, localY) {
        if (!mon) {
            return false
        }
        const gx = Number(mon.x) + Number(localX)
        const gy = Number(mon.y) + Number(localY)
        for (let i = sceneObstacles.length - 1; i >= 0; --i) {
            const obj = sceneObstacles[i]
            if (gx >= Number(obj.x) && gy >= Number(obj.y) &&
                gx <= Number(obj.x) + Number(obj.w) &&
                gy <= Number(obj.y) + Number(obj.h)) {
                const next = sceneObstacles.slice()
                next.splice(i, 1)
                sceneObstacles = next
                recomputePetPlacement()
                return true
            }
        }
        return false
    }

    function exitSceneEditMode() {
        sceneEditMode = false
        flushPersistentState()
    }

    function workspaceRects(mon) {
        const rects = []
        if (mon) {
            const key = monitorCacheKey(mon.id)
            if (bridgeSnapshot && bridgeSnapshot.workspaceRectsByMonitorId && bridgeSnapshot.workspaceRectsByMonitorId[key]) {
                const cachedRects = bridgeSnapshot.workspaceRectsByMonitorId[key]
                for (let i = 0; i < cachedRects.length; ++i) {
                    rects.push(cachedRects[i])
                }
            }
        }
        const obstacleRects = sceneObstacleRects(mon)
        for (let i = 0; i < obstacleRects.length; ++i) {
            rects.push({
                x: Number(obstacleRects[i].x),
                y: Number(obstacleRects[i].y),
                w: Number(obstacleRects[i].w),
                h: Number(obstacleRects[i].h)
            })
        }
        if (rects.length > 0) {
            return rects
        }

        if (!mon || !mon.activeWorkspace || !mon.activeWorkspace.toplevels || !mon.activeWorkspace.toplevels.values) {
            return rects
        }
        const values = mon.activeWorkspace.toplevels.values
        for (let i = 0; i < values.length; ++i) {
            const tl = values[i]
            const ipc = tl && tl.lastIpcObject ? tl.lastIpcObject : null
            if (!ipc || !ipc["at"] || !ipc["size"]) {
                continue
            }
            rects.push({
                x: Number(ipc["at"][0]),
                y: Number(ipc["at"][1]),
                w: Number(ipc["size"][0]),
                h: Number(ipc["size"][1])
            })
        }
        return rects
    }

    function petHitsWorkspace(mon, gx, gy) {
        const pw = 136
        const ph = 124
        const px = gx - pw * 0.5
        const py = gy - ph * 0.5
        const rects = workspaceRects(mon)
        for (let i = 0; i < rects.length; ++i) {
            const r = rects[i]
            if (rectsIntersect(px, py, pw, ph, r.x, r.y, r.w, r.h)) {
                return true
            }
        }
        return false
    }

    function findSafeSpot(mon, fromX, fromY) {
        if (!mon) {
            return null
        }
        const minX = mon.x + 68
        const maxX = mon.x + mon.width - 68
        const minY = mon.y + 62
        const maxY = mon.y + mon.height - 62
        if (minX > maxX || minY > maxY) {
            return null
        }
        if (!petHitsWorkspace(mon, fromX, fromY)) {
            return { x: fromX, y: fromY }
        }

        let best = null
        let bestScore = Number.MAX_VALUE
        const step = 88
        for (let y = minY; y <= maxY; y += step) {
            for (let x = minX; x <= maxX; x += step) {
                if (petHitsWorkspace(mon, x, y)) {
                    continue
                }
                const dx = x - fromX
                const dy = y - fromY
                const score = dx * dx + dy * dy
                if (score < bestScore) {
                    bestScore = score
                    best = { x: x, y: y }
                }
            }
        }

        const corners = [
            { x: minX, y: minY },
            { x: maxX, y: minY },
            { x: minX, y: maxY },
            { x: maxX, y: maxY }
        ]
        for (let i = 0; i < corners.length; ++i) {
            const c = corners[i]
            if (petHitsWorkspace(mon, c.x, c.y)) {
                continue
            }
            const dx = c.x - fromX
            const dy = c.y - fromY
            const score = dx * dx + dy * dy
            if (score < bestScore) {
                bestScore = score
                best = c
            }
        }

        return best
    }

    function nearestMonitorForPoint(gx, gy) {
        const mons = allMonitors()
        if (mons.length === 0) {
            return null
        }

        let best = null
        let bestDist = Number.MAX_VALUE
        for (let i = 0; i < mons.length; ++i) {
            const mon = mons[i]
            if (pointInMonitor(mon, gx, gy)) {
                return mon
            }

            const maxX = mon.x + mon.width
            const maxY = mon.y + mon.height
            const dx = gx < mon.x ? mon.x - gx : (gx > maxX ? gx - maxX : 0)
            const dy = gy < mon.y ? mon.y - gy : (gy > maxY ? gy - maxY : 0)
            const dist = dx * dx + dy * dy
            if (dist < bestDist) {
                bestDist = dist
                best = mon
            }
        }

        return best
    }

    function chooseOwnerMonitor(gx, gy) {
        if (dragActive) {
            return nearestMonitorForPoint(gx, gy)
        }

        const current = petMonitor ? monitorById(petMonitor.id) : null
        if (current) {
            return current
        }

        if (pinnedMonitorId >= 0) {
            const pinned = monitorById(pinnedMonitorId)
            if (pinned) {
                return pinned
            }
        }

        const cursorMon = cursorMonitor()
        if (cursorMon) {
            return cursorMon
        }

        return nearestMonitorForPoint(gx, gy)
    }

    function centerPetOnMonitor(mon) {
        if (!mon) {
            petVisible = false
            return
        }
        pinnedMonitorId = Number(mon.id)
        petGlobalX = mon.x + mon.width * 0.5
        petGlobalY = mon.y + mon.height * 0.5
        petInitialized = true
        recomputePetPlacement()
    }

    function markAvoiding(fromX, fromY, toX, toY) {
        const dx = toX - fromX
        const dy = toY - fromY
        if ((dx * dx + dy * dy) < (24 * 24)) {
            return
        }
        petAvoiding = true
        petAvoidUntilMs = Date.now() + 240
    }

    function ensurePetInitialized() {
        if (petInitialized) {
            return
        }
        const mon = cursorMonitor() || focusedMonitor()
        if (!mon) {
            petVisible = false
            return
        }
        centerPetOnMonitor(mon)
    }

    function applyPetPosition(owner, gx, gy) {
        if (!owner) {
            petVisible = false
            petMonitor = null
            return false
        }

        const clamped = clampPointToMonitor(owner, gx, gy)
        petMonitor = owner
        petGlobalX = clamped.x
        petGlobalY = clamped.y
        petLocalX = petGlobalX - owner.x
        petLocalY = petGlobalY - owner.y
        petVisible = true
        return true
    }

    function recomputePetPlacement() {
        ensurePetInitialized()
        const owner = chooseOwnerMonitor(petGlobalX, petGlobalY)
        if (!owner) {
            petVisible = false
            petMonitor = null
            if (!dragActive) {
                petScreen = null
            }
            return
        }

        if (pinnedMonitorId < 0 || !monitorById(pinnedMonitorId)) {
            pinnedMonitorId = Number(owner.id)
        }

        petMonitor = owner
        if (!dragActive || dragGrabScreen === null) {
            petScreen = screenForMonitor(owner)
        }
        if (!petScreen) {
            petVisible = false
            return
        }

        applyPetPosition(owner, petGlobalX, petGlobalY)

        if (!dragActive) {
            const beforeX = petGlobalX
            const beforeY = petGlobalY
            const safe = findSafeSpot(owner, petGlobalX, petGlobalY)
            if (safe) {
                markAvoiding(beforeX, beforeY, safe.x, safe.y)
                applyPetPosition(owner, safe.x, safe.y)
            }
        }

        const wsId = Number(owner && owner.activeWorkspaceId !== undefined ? owner.activeWorkspaceId : -1)
        const monitorCount = bridgeSnapshot && bridgeSnapshot.monitors ? bridgeSnapshot.monitors.length : 0
        const key = monitorCacheKey(owner.id)
        const toplevelCount =
            bridgeSnapshot && bridgeSnapshot.visibleClientCountByMonitorId && bridgeSnapshot.visibleClientCountByMonitorId[key] !== undefined
                ? Number(bridgeSnapshot.visibleClientCountByMonitorId[key])
                : clientsForMonitor(owner).length
        if (!dragActive) {
            statusText = "ipc monitors=" + monitorCount + " ws=" + wsId + " top=" + toplevelCount +
                         " drag=0 mon=" + owner.id + " bridge=" + (bridgeConnected ? "1" : "0") +
                         " age=" + Math.max(0, Date.now() - bridgeLastFrameMs)
        }
    }

    function reconnectBridgeSocket(force) {
        const now = Date.now()
        if (!force && (now - bridgeLastReconnectAttemptMs) < 250) {
            return
        }
        bridgeLastReconnectAttemptMs = now
        bridgeSocket.connected = false
        bridgeSocket.connected = true
    }

    function updateDragPreview(mon, localX, localY) {
        if (!dragActive || !mon) {
            return
        }
        const cursorGX = mon.x + localX
        const cursorGY = mon.y + localY
        const nextGX = cursorGX + dragOffsetX
        const nextGY = cursorGY + dragOffsetY
        const owner = nearestMonitorForPoint(cursorGX, cursorGY) || nearestMonitorForPoint(nextGX, nextGY)
        if (owner) {
            dragGrabMonitorId = Number(owner.id)
            dragGrabScreen = screenForMonitor(owner)
            const clamped = clampPointToMonitor(owner, nextGX, nextGY)
            dragPreviewMonitor = owner
            dragPreviewGlobalX = clamped.x
            dragPreviewGlobalY = clamped.y
        }
        manualPet = true
    }

    function releaseDrag() {
        let targetMonitor = dragPreviewMonitor
        if (!targetMonitor) {
            targetMonitor = nearestMonitorForPoint(bridgeCursorX, bridgeCursorY) || dragOriginMonitor || petMonitor || focusedMonitor()
        }
        if (targetMonitor) {
            const nextGX = dragPreviewMonitor ? dragPreviewGlobalX : (bridgeCursorX + dragOffsetX)
            const nextGY = dragPreviewMonitor ? dragPreviewGlobalY : (bridgeCursorY + dragOffsetY)
            const clamped = clampPointToMonitor(targetMonitor, nextGX, nextGY)
            applyPetPosition(targetMonitor, clamped.x, clamped.y)
        }
        dragActive = false
        dragOffsetX = 0
        dragOffsetY = 0
        dragOriginMonitor = null
        dragPreviewMonitor = null
        dragGrabMonitorId = -1
        dragInputMode = "bubble"
        dragGrabScreen = null
        if (petMonitor) {
            pinnedMonitorId = Number(petMonitor.id)
        }
        manualPet = true
        recomputePetPlacement()
    }

    Component.onCompleted: {
        loadPersistentState()
        if (!petInitialized) {
            ensurePetInitialized()
        } else {
            recomputePetPlacement()
        }
        flushPersistentState()
    }
    Component.onDestruction: flushPersistentState()

    onPetInitializedChanged: schedulePersistentStateSave()
    onManualPetChanged: schedulePersistentStateSave()
    onPetGlobalXChanged: schedulePersistentStateSave()
    onPetGlobalYChanged: schedulePersistentStateSave()
    onPinnedMonitorIdChanged: schedulePersistentStateSave()
    onSceneEditModeChanged: schedulePersistentStateSave()
    onSceneObstaclesChanged: schedulePersistentStateSave()

    FileView {
        id: persistentStateFile
        path: root.statePath
        preload: false
        blockLoading: true
        blockAllReads: true
        blockWrites: false
        atomicWrites: true
        printErrors: false
        watchChanges: false
    }

    Timer {
        id: persistStateTimer
        interval: 180
        repeat: false
        onTriggered: root.flushPersistentState()
    }

    Timer {
        interval: 50
        repeat: true
        running: true
        onTriggered: {
            if (root.petAvoiding && Date.now() >= root.petAvoidUntilMs) {
                root.petAvoiding = false
            }
            if (root.dragActive && root.bridgeCursorX >= 0 && root.bridgeCursorY >= 0 &&
                !root.pointInsideAnyMonitor(root.bridgeCursorX, root.bridgeCursorY)) {
                const fallbackMon = root.nearestMonitorForPoint(root.bridgeCursorX, root.bridgeCursorY) ||
                                    root.dragPreviewMonitor || root.dragOriginMonitor || root.petMonitor || root.focusedMonitor()
                if (fallbackMon) {
                    const clamped = root.clampPointToMonitor(
                        fallbackMon,
                        root.bridgeCursorX + root.dragOffsetX,
                        root.bridgeCursorY + root.dragOffsetY
                    )
                    root.dragPreviewMonitor = fallbackMon
                    root.dragPreviewGlobalX = clamped.x
                    root.dragPreviewGlobalY = clamped.y
                }
                root.releaseDrag()
            }
        }
    }

    Timer {
        interval: 120
        repeat: true
        running: true
        onTriggered: {
            const now = Date.now()
            if (!root.bridgeConnected) {
                root.reconnectBridgeSocket(false)
                return
            }
            if (root.bridgeLastFrameMs > 0 && (now - root.bridgeLastFrameMs) >= 320) {
                root.bridgeConnected = false
                root.reconnectBridgeSocket(false)
            }
        }
    }

    Socket {
        id: bridgeSocket
        path: root.bridgeSocketPath
        connected: true

        parser: SplitParser {
            splitMarker: "\n"

            onRead: function(data) {
                root.bridgeConnected = bridgeSocket.connected
                if (!data || data.length < 2) {
                    return
                }

                const parsed = Snapshot.parseSnapshot(data)
                if (!parsed.ok) {
                    return
                }
                root.bridgeSnapshot = parsed.value
                root.bridgeLastFrameMs = Date.now()
                root.bridgeCursorX = parsed.value.cursorX
                root.bridgeCursorY = parsed.value.cursorY

                if (!root.petInitialized && root.bridgeSnapshot && root.bridgeSnapshot.monitors && root.bridgeSnapshot.monitors.length > 0) {
                    root.centerPetOnMonitor(root.cursorMonitor() || root.focusedMonitor())
                } else if (!root.dragActive) {
                    root.recomputePetPlacement()
                }
            }
        }

        onConnectionStateChanged: {
            root.bridgeConnected = connected
            if (connected) {
                root.bridgeLastReconnectAttemptMs = Date.now()
            }
        }
    }

    Connections {
        target: HyprIpc.Hyprland

        function onRawEvent(event) {
            root.recomputePetPlacement()
        }

        function onFocusedMonitorChanged() {
            root.recomputePetPlacement()
        }
    }

    Variants {
        model: Quickshell.screens

        PanelWindow {
            id: bgSurface
            required property var modelData

            screen: modelData
            color: "transparent"
            exclusiveZone: -1
            focusable: false
            aboveWindows: false

            anchors {
                left: true
                right: true
                top: true
                bottom: true
            }

            WlrLayershell.layer: WlrLayer.Background
            WlrLayershell.keyboardFocus: WlrKeyboardFocus.None

            readonly property var hyprMonitor: root.monitorForScreen(screen)
            readonly property var hyprWorkspace: hyprMonitor ? hyprMonitor.activeWorkspace : null

            Rectangle {
                anchors.fill: parent
                color: "#121633"
            }

            Repeater {
                model: root.sceneObstacleRects(bgSurface.hyprMonitor)

                delegate: Rectangle {
                    required property var modelData
                    readonly property var mon: bgSurface.hyprMonitor
                    readonly property var rect: root.globalRectToSurfaceRect(
                        mon,
                        bgSurface.width,
                        bgSurface.height,
                        Number(modelData.x),
                        Number(modelData.y),
                        Number(modelData.w),
                        Number(modelData.h)
                    )

                    visible: mon !== null
                    x: rect.x
                    y: rect.y
                    width: rect.w
                    height: rect.h
                    radius: 20
                    color: "#d2e74a55"
                    border.color: "#d9f56d"
                    border.width: 2
                }
            }

            Repeater {
                visible: root.showProjectionDebug
                model: root.clientsForMonitor(bgSurface.hyprMonitor)

                delegate: Rectangle {
                    required property var modelData
                    readonly property var mon: bgSurface.hyprMonitor
                    readonly property var rect: root.globalRectToSurfaceRect(
                        mon,
                        bgSurface.width,
                        bgSurface.height,
                        Number(modelData.x),
                        Number(modelData.y),
                        Number(modelData.w),
                        Number(modelData.h)
                    )

                    visible: mon !== null
                    x: rect.x
                    y: rect.y
                    width: rect.w
                    height: rect.h
                    color: "#68ccf580"
                    border.color: "#a6e4ffa6"
                    border.width: 1
                }
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: 34
                color: "#0a0d1bbb"

                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#b7caf3"
                    font.pixelSize: 14
                    text: "xm quickshell hypr ipc"
                }

                Text {
                    anchors.right: parent.right
                    anchors.rightMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#8da7dd"
                    font.pixelSize: 11
                    text: root.statusText + (root.sceneEditMode ? " scene-edit=1" : "")
                }
            }
        }
    }

    Variants {
        model: Quickshell.screens

        PanelWindow {
            id: sceneEditSurface
            required property var modelData

            visible: root.sceneEditMode
            screen: modelData
            color: "transparent"
            exclusiveZone: -1
            focusable: false
            aboveWindows: true

            anchors {
                left: true
                right: true
                top: true
                bottom: true
            }

            WlrLayershell.layer: WlrLayer.Overlay
            WlrLayershell.keyboardFocus: WlrKeyboardFocus.None

            readonly property var hyprMonitor: root.monitorForScreen(screen)

            MouseArea {
                anchors.fill: parent
                enabled: root.sceneEditMode
                acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
                hoverEnabled: false

                onPressed: function(mouse) {
                    if (!sceneEditSurface.hyprMonitor) {
                        return
                    }
                    const globalPoint = root.surfacePointToGlobalPoint(
                        sceneEditSurface.hyprMonitor,
                        sceneEditSurface.width,
                        sceneEditSurface.height,
                        mouse.x,
                        mouse.y
                    )
                    const localX = globalPoint.x - Number(sceneEditSurface.hyprMonitor.x)
                    const localY = globalPoint.y - Number(sceneEditSurface.hyprMonitor.y)
                    if (mouse.button === Qt.LeftButton) {
                        root.addSceneObstacle(sceneEditSurface.hyprMonitor, localX, localY)
                        mouse.accepted = true
                        return
                    }
                    if (mouse.button === Qt.RightButton) {
                        root.removeSceneObstacle(sceneEditSurface.hyprMonitor, localX, localY)
                        mouse.accepted = true
                        return
                    }
                    if (mouse.button === Qt.MiddleButton) {
                        root.exitSceneEditMode()
                        mouse.accepted = true
                    }
                }
            }

            Rectangle {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.margins: 20
                radius: 12
                color: "#0a0d1bcc"
                border.color: "#d9f56d"
                border.width: 1
                width: hintRow.implicitWidth + 24
                height: hintRow.implicitHeight + 16

                Row {
                    id: hintRow
                    anchors.centerIn: parent
                    spacing: 12

                    Text {
                        id: hintText
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#eef7b4"
                        font.pixelSize: 14
                        text: "scene-edit: left add | right erase | middle or done exit"
                    }

                    Rectangle {
                        id: doneButton
                        anchors.verticalCenter: parent.verticalCenter
                        width: doneLabel.implicitWidth + 18
                        height: doneLabel.implicitHeight + 10
                        radius: height * 0.5
                        color: doneMouse.pressed ? "#d7ef70" : "#c7ea56"
                        border.color: "#f4ffd0"
                        border.width: 1

                        Text {
                            id: doneLabel
                            anchors.centerIn: parent
                            color: "#18210a"
                            font.pixelSize: 13
                            font.bold: true
                            text: "Done"
                        }

                        MouseArea {
                            id: doneMouse
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton
                            cursorShape: Qt.PointingHandCursor
                            onClicked: function(mouse) {
                                root.exitSceneEditMode()
                                mouse.accepted = true
                            }
                        }
                    }
                }
            }
        }
    }

    Variants {
        model: Quickshell.screens

        PanelWindow {
            id: dragSurface
            required property var modelData

            visible: root.dragActive
            screen: modelData
            color: "transparent"
            exclusiveZone: -1
            focusable: false
            aboveWindows: true

            anchors {
                left: true
                right: true
                top: true
                bottom: true
            }

            WlrLayershell.layer: WlrLayer.Overlay
            WlrLayershell.keyboardFocus: WlrKeyboardFocus.None

            readonly property var hyprMonitor: root.monitorForScreen(screen)

            MouseArea {
                anchors.fill: parent
                enabled: root.dragActive
                acceptedButtons: Qt.LeftButton
                hoverEnabled: true
                preventStealing: true
                cursorShape: Qt.ClosedHandCursor

                onPositionChanged: function(mouse) {
                    if (!dragSurface.hyprMonitor) {
                        return
                    }
                    if (root.dragInputMode === "bubble" &&
                        Number(dragSurface.hyprMonitor.id) === Number(root.dragGrabMonitorId)) {
                        return
                    }
                    root.dragInputMode = "surface"
                    root.updateDragPreview(dragSurface.hyprMonitor, mouse.x, mouse.y)
                }

                onReleased: function(mouse) {
                    if (mouse.button === Qt.LeftButton) {
                        root.releaseDrag()
                    }
                }
            }

            Rectangle {
                visible: root.dragActive && dragSurface.hyprMonitor !== null &&
                         root.dragPreviewMonitor !== null &&
                         Number(root.dragPreviewMonitor.id) === Number(dragSurface.hyprMonitor.id)
                x: root.dragPreviewGlobalX - Number(dragSurface.hyprMonitor ? dragSurface.hyprMonitor.x : 0) - width * 0.5
                y: root.dragPreviewGlobalY - Number(dragSurface.hyprMonitor ? dragSurface.hyprMonitor.y : 0) - height * 0.5
                width: 136
                height: 124
                radius: 62
                color: "#ff9d4a"
                border.width: 2
                border.color: "#ffd6a8"
                scale: 1.04
            }
        }
    }

    PanelWindow {
        id: petSurface

        visible: root.petVisible && root.petScreen !== null
        screen: root.petScreen
        color: "transparent"
        exclusiveZone: -1
        focusable: false
        aboveWindows: true

        anchors {
            left: true
            right: true
            top: true
            bottom: true
        }

        WlrLayershell.layer: WlrLayer.Overlay
        WlrLayershell.keyboardFocus: WlrKeyboardFocus.None
        mask: Region {
            item: petBubble
        }

        Rectangle {
            id: petBubble
            x: root.petLocalX - width * 0.5
            y: root.petLocalY - height * 0.5
            width: 136
            height: 124
            radius: 62
            opacity: root.dragActive ? 0.0 : 1.0
            color: root.dragActive ? "#ff9d4a" : (root.petHovered ? "#8cf26b" : (root.petAvoiding ? "#d2e74a" : "#39c9dd"))
            border.width: root.petHovered ? 3 : 1
            border.color: root.dragActive ? "#ffd6a8" : "#d7fbff"
            scale: root.dragActive ? 1.04 : (root.petHovered ? 1.02 : 1.0)

            Behavior on x {
                enabled: !root.dragActive
                SmoothedAnimation {
                    velocity: 1200
                    duration: 180
                    easing.type: Easing.OutCubic
                }
            }

            Behavior on y {
                enabled: !root.dragActive
                SmoothedAnimation {
                    velocity: 1200
                    duration: 180
                    easing.type: Easing.OutCubic
                }
            }

            Behavior on scale {
                NumberAnimation {
                    duration: 90
                    easing.type: Easing.OutCubic
                }
            }

            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                preventStealing: true
                cursorShape: root.dragActive ? Qt.ClosedHandCursor : Qt.OpenHandCursor

                onEntered: root.petHovered = true
                onExited: root.petHovered = false

                onPressed: function(mouse) {
                    if (mouse.button === Qt.RightButton) {
                        root.sceneEditMode = !root.sceneEditMode
                        mouse.accepted = true
                        return
                    }
                    if (mouse.button !== Qt.LeftButton) {
                        return
                    }
                    root.dragGrabScreen = root.petScreen
                    root.dragActive = true
                    root.manualPet = true

                    const mon = root.petMonitor
                    if (!mon) {
                        return
                    }
                    root.dragOriginMonitor = mon
                    root.dragGrabMonitorId = Number(mon.id)
                    root.dragInputMode = "bubble"

                    const cursorGlobalX = mon.x + petBubble.x + mouse.x
                    const cursorGlobalY = mon.y + petBubble.y + mouse.y
                    root.dragOffsetX = root.petGlobalX - cursorGlobalX
                    root.dragOffsetY = root.petGlobalY - cursorGlobalY
                    root.dragPreviewMonitor = mon
                    root.dragPreviewGlobalX = root.petGlobalX
                    root.dragPreviewGlobalY = root.petGlobalY
                    root.updateDragPreview(mon, petBubble.x + mouse.x, petBubble.y + mouse.y)
                }

                onPositionChanged: function(mouse) {
                    if (!root.dragActive) {
                        return
                    }
                    const mon = root.dragOriginMonitor || root.petMonitor
                    if (!mon) {
                        return
                    }
                    root.updateDragPreview(mon, petBubble.x + mouse.x, petBubble.y + mouse.y)
                }

                onReleased: function(mouse) {
                    if (mouse.button === Qt.LeftButton) {
                        root.releaseDrag()
                    }
                }
            }
        }
    }
}
