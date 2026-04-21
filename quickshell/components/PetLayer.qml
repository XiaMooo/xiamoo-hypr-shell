import QtQuick
import "../scripts/snapshot.js" as Snapshot
import "../scripts/surface_registry.js" as SurfaceRegistry
import "../scripts/monitor_binding.js" as MonitorBinding

Item {
    id: root

    property string snapshotPath: ""
    property string statusText: "waiting bridge"
    property int monitorIndex: -1
    property int surfaceIndex: -1
    property string monitorName: ""
    property int monitorX: 0
    property int monitorY: 0
    property int monitorWidth: width
    property int monitorHeight: height
    property bool petVisible: false
    property real petGlobalX: 260
    property real petGlobalY: 260
    property bool dragActive: false
    property bool hoverActive: false
    property bool manualPet: false
    property int monitorDrawX: 0
    property int monitorDrawY: 0
    property int ownerMonitorId: -999
    property int monitorsCount: 0
    property int lastDragUpdateMs: 0

    property real petX: 260
    property real petY: 260
    property string petMode: "idle"
    property bool petHover: false
    property var clients: []

    signal beginDrag(real gx, real gy)
    signal updateDrag(real gx, real gy)
    signal endDrag()

    Component.onCompleted: {
        if (root.surfaceIndex < 0) {
            root.surfaceIndex = SurfaceRegistry.nextSurfaceIndex()
        }
    }

    function parseSnapshot(raw) {
        const parsed = Snapshot.parseSnapshot(raw)
        if (!parsed.ok) {
            statusText = parsed.error
            clients = []
            petVisible = false
            return
        }
        const s = parsed.value
        root.monitorsCount = s.monitors.length
        let localMonitor = null
        for (let i = 0; i < s.monitors.length; i++) {
            if (s.monitors[i].name === root.monitorName) {
                localMonitor = s.monitors[i]
                break
            }
        }
        if (localMonitor === null && s.monitors.length > 0) {
            for (let i = 0; i < s.monitors.length; i++) {
                const m = s.monitors[i]
                if (Math.abs(m.x - root.monitorX) < 2 && Math.abs(m.y - root.monitorY) < 2) {
                    localMonitor = m
                    break
                }
            }
        }
        if (localMonitor === null && s.monitors.length > 0 && root.monitorIndex >= 0) {
            const idx = Math.min(root.monitorIndex, s.monitors.length - 1)
            localMonitor = s.monitors[idx]
        }
        if (localMonitor === null && s.monitors.length > 0 && root.surfaceIndex >= 0) {
            const idx = Math.min(root.surfaceIndex, s.monitors.length - 1)
            localMonitor = s.monitors[idx]
        }
        if (localMonitor === null) {
            localMonitor = {
                id: -1,
                x: root.monitorX,
                y: root.monitorY,
                width: root.monitorWidth,
                height: root.monitorHeight
            }
        }
        root.monitorDrawX = localMonitor.x
        root.monitorDrawY = localMonitor.y
        MonitorBinding.bindSurface(root.surfaceIndex, localMonitor.id)

        const filtered = []
        for (let i = 0; i < s.clients.length; i++) {
            const c = s.clients[i]
            if (c.pinned || c.monitorId === localMonitor.id ||
                Snapshot.intersectsMonitorRect(c, localMonitor.x, localMonitor.y, localMonitor.width, localMonitor.height)) {
                filtered.push(c)
            }
        }
        clients = filtered

        const gx = root.dragActive ? root.petGlobalX : (root.manualPet ? root.petGlobalX : s.petX)
        const gy = root.dragActive ? root.petGlobalY : (root.manualPet ? root.petGlobalY : s.petY)
        const ownerMonitorId = root.dragActive
            ? Snapshot.monitorIdForPoint(s.monitors, gx, gy)
            : (s.petMonitorByPointId >= 0 ? s.petMonitorByPointId : s.petMonitorId)
        root.ownerMonitorId = ownerMonitorId
        petVisible = ownerMonitorId === localMonitor.id &&
                     MonitorBinding.isPrimarySurfaceForMonitor(root.surfaceIndex, localMonitor.id)
        if (ownerMonitorId < 0 || localMonitor.id < 0) {
            petVisible = false
        }
        if (s.monitors.length <= 1 && root.surfaceIndex > 0) {
            // Hard fallback: if bridge only sees one monitor, never duplicate pet on extra surfaces.
            petVisible = false
        }
        if (petVisible) {
            petX = Math.max(68, Math.min(root.monitorWidth - 68, gx - localMonitor.x))
            petY = Math.max(62, Math.min(root.monitorHeight - 62, gy - localMonitor.y))
        }
        petMode = root.dragActive ? "drag" : (root.hoverActive ? "hover" : s.petMode)
        statusText = "surf=" + root.surfaceIndex + " idx=" + root.monitorIndex + " mCount=" + s.monitors.length +
                     " local=" + localMonitor.id + " owner=" + ownerMonitorId +
                     " ws=" + s.activeWorkspaceId + " clients=" + filtered.length
    }

    function pollSnapshot() {
        if (!snapshotPath || snapshotPath.length === 0) {
            return
        }
        const xhr = new XMLHttpRequest()
        xhr.onreadystatechange = function() {
            if (xhr.readyState !== XMLHttpRequest.DONE) {
                return
            }
            if (xhr.status !== 200 && xhr.status !== 0) {
                statusText = "bridge offline (http=" + xhr.status + ")"
                return
            }
            if (!xhr.responseText || xhr.responseText.length < 2) {
                statusText = "waiting snapshot"
                return
            }
            parseSnapshot(xhr.responseText)
        }
        const isLocalFile = snapshotPath.startsWith("file:")
        const url = isLocalFile ? snapshotPath : (snapshotPath + "?t=" + Date.now())
        xhr.open("GET", url)
        xhr.send()
    }

    Timer {
        interval: 120
        repeat: true
        running: true
        triggeredOnStart: true
        onTriggered: root.pollSnapshot()
    }

    Timer {
        interval: 200
        repeat: true
        running: true
        onTriggered: {
            if (!root.dragActive) {
                return
            }
            const now = Date.now()
            if (root.lastDragUpdateMs > 0 && now - root.lastDragUpdateMs > 1200) {
                root.endDrag()
            }
        }
    }

    Repeater {
        model: root.clients
        delegate: Rectangle {
            required property var modelData
            x: Number(modelData.x) - root.monitorDrawX
            y: Number(modelData.y) - root.monitorDrawY
            width: Number(modelData.w)
            height: Number(modelData.h)
            color: "#68ccf5b3"
            border.color: "#a6e4ffa6"
            border.width: 1
        }
    }

    Rectangle {
        id: petBubble
        visible: root.petVisible
        x: root.petX - width * 0.5
        y: root.petY - height * 0.5
        width: 136
        height: 124
        radius: 62
        color: {
            if (root.petMode === "drag") return "#ff9d4a"
            if (root.petMode === "hover") return "#58d8ff"
            if (root.petMode === "fly") return "#f16dcb"
            if (root.petMode === "walk") return "#d2e74a"
            return "#39c9dd"
        }

        MouseArea {
            id: petMouse
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            cursorShape: Qt.OpenHandCursor

            onEntered: {
                root.petHover = true
            }
            onExited: {
                root.petHover = false
            }
            onPressed: function(mouse) {
                if (mouse.button === Qt.LeftButton) {
                    cursorShape = Qt.ClosedHandCursor
                    root.lastDragUpdateMs = Date.now()
                    root.beginDrag(root.monitorDrawX + root.petX, root.monitorDrawY + root.petY)
                    mouse.accepted = true
                    return
                }
                if (mouse.button === Qt.RightButton) {
                    root.petMode = "fly"
                    mouse.accepted = true
                }
            }
            onPositionChanged: function(mouse) {
                if (!root.dragActive) {
                    return
                }
                const nx = root.monitorDrawX + mouse.x + petBubble.x
                const ny = root.monitorDrawY + mouse.y + petBubble.y
                root.lastDragUpdateMs = Date.now()
                root.updateDrag(nx, ny)
                root.petX = Math.max(68, Math.min(root.monitorWidth - 68, nx - root.monitorDrawX))
                root.petY = Math.max(62, Math.min(root.monitorHeight - 62, ny - root.monitorDrawY))
            }
            onReleased: function(mouse) {
                if (mouse.button === Qt.LeftButton) {
                    cursorShape = Qt.OpenHandCursor
                    root.lastDragUpdateMs = 0
                    root.endDrag()
                }
            }
            onCanceled: {
                // Keep drag state; cross-surface handoff may cancel this area.
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        enabled: root.dragActive
        z: 10000
        hoverEnabled: false
        acceptedButtons: Qt.LeftButton
        preventStealing: true
        cursorShape: Qt.ClosedHandCursor

        onPositionChanged: function(mouse) {
            const nx = root.monitorDrawX + mouse.x
            const ny = root.monitorDrawY + mouse.y
            root.lastDragUpdateMs = Date.now()
            root.updateDrag(nx, ny)
        }
        onReleased: function(mouse) {
            if (mouse.button === Qt.LeftButton) {
                root.lastDragUpdateMs = 0
                root.endDrag()
            }
        }
        onCanceled: {
            // Keep drag state; other monitor surface may continue drag.
        }
    }

    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.margins: 44
        width: debugText.implicitWidth + 10
        height: debugText.implicitHeight + 8
        color: "#00000099"
        radius: 5
        z: 20000
        visible: true

        Text {
            id: debugText
            anchors.centerIn: parent
            color: "#f4f6ff"
            font.pixelSize: 11
            text: root.statusText
        }
    }
}
