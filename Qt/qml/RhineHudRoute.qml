import QtQuick
import Rhine.Native 1.0

RhineSurface {
    required property var backend
    engine: backend
    Component.onCompleted: console.info("RMD_V12 route A surface")
}
