import QtQuick
import Rhine.Native 1.0

Loader {
    id: route
    required property var backend
    readonly property bool direct: false
    readonly property bool useSurface: direct || (width < height &&
        backend.state.compactLayout === true && backend.state.modal === "discover")
    asynchronous: false
    sourceComponent: useSurface ? nextHud : oldHud
    Component { id: nextHud; RhineSurface { engine: route.backend } }
    Component { id: oldHud; Hud { engine: route.backend } }
    onLoaded: console.info("RMD_V12 route", direct ? "A" : "B", useSurface ? "surface" : "legacy")
}
