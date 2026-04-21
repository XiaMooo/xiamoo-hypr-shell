import QtQuick
import Quickshell
import Quickshell.Hyprland
import Quickshell.Hyprland._Ipc as HyprIpc

ShellRoot {
    id: root

    function dumpState(tag) {
        const mons = HyprIpc.Hyprland.monitors && HyprIpc.Hyprland.monitors.values ? HyprIpc.Hyprland.monitors.values : []
        console.log("[probe]", tag, "monitors=", mons.length)
        for (let i = 0; i < mons.length; ++i) {
            const m = mons[i]
            const ws = m.activeWorkspace
            const toplevels = ws && ws.toplevels && ws.toplevels.values ? ws.toplevels.values : []
            console.log("[probe] mon", m.id, m.name, "xy=", m.x + "," + m.y,
                        "wh=", m.width + "x" + m.height,
                        "ws=", ws ? ws.id : -1,
                        "tops=", toplevels.length,
                        "focused=", m.focused)
            for (let j = 0; j < toplevels.length; ++j) {
                const tl = toplevels[j]
                const ipc = tl && tl.lastIpcObject ? tl.lastIpcObject : null
                const at = ipc && ipc["at"] ? ipc["at"] : [0, 0]
                const size = ipc && ipc["size"] ? ipc["size"] : [0, 0]
                console.log("[probe]  tl", j, tl.title, "mon=", tl.monitor ? tl.monitor.id : -1,
                            "ws=", tl.workspace ? tl.workspace.id : -1,
                            "at=", at[0] + "," + at[1],
                            "size=", size[0] + "x" + size[1])
            }
        }
    }

    Component.onCompleted: dumpState("startup")

    Connections {
        target: HyprIpc.Hyprland

        function onRawEvent(event) {
            console.log("[probe] raw", event.name, event.data)
            root.dumpState("raw:" + event.name)
        }

        function onFocusedMonitorChanged() {
            root.dumpState("focusedMonitorChanged")
        }

        function onFocusedWorkspaceChanged() {
            root.dumpState("focusedWorkspaceChanged")
        }
    }

    Timer {
        interval: 10000
        running: true
        repeat: false
        onTriggered: Qt.quit()
    }
}
