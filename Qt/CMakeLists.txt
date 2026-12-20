# 将应用的 QML 扫描限定在 Qt 源码目录，避免遍历部署包和 Node 依赖。 资源、平台依赖和打包钩子由根目录配置完成后再统一结束目标初始化。
qt_add_executable(RhineMusicDatabase MANUAL_FINALIZATION ${RHINE_APP_SOURCES})
if(ANDROID AND RHINE_ANDROID_DIAG)
    target_compile_definitions(RhineMusicDatabase PRIVATE RHINE_ANDROID_DIAG=1)
endif()
include("${CMAKE_SOURCE_DIR}/cmake/CrashDiagnostics.cmake")
target_sources(RhineMusicDatabase PRIVATE src/Gamepad.cpp src/Gamepad.h)
set_target_properties(RhineMusicDatabase PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
if(ANDROID)
    target_sources(RhineMusicDatabase PRIVATE src/RhineSurface.h src/RhineSurface.cpp src/RhineBands.h)
endif()
set_source_files_properties(qml/RhineHudRoute.qml PROPERTIES QT_RESOURCE_ALIAS RhineHudRoute.qml)
set_source_files_properties(qml/Main.qml PROPERTIES QT_RESOURCE_ALIAS Main.qml)
set_source_files_properties(qml/Overlay.qml PROPERTIES QT_RESOURCE_ALIAS Overlay.qml)
set_source_files_properties(qml/TouchInput.qml PROPERTIES QT_RESOURCE_ALIAS TouchInput.qml)
set_source_files_properties(qml/LocalMusicDialogs.qml PROPERTIES QT_RESOURCE_ALIAS LocalMusicDialogs.qml)
set_source_files_properties(qml/PerformancePanel.qml PROPERTIES QT_RESOURCE_ALIAS PerformancePanel.qml)
set_source_files_properties(qml/WindowChrome.qml PROPERTIES QT_RESOURCE_ALIAS WindowChrome.qml)
set_source_files_properties(qml/Scene3D.qml PROPERTIES QT_RESOURCE_ALIAS Scene3D.qml)
qt_add_qml_module(
    RhineMusicDatabase
    URI
    RhineMusic
    VERSION
    1.0
    OUTPUT_DIRECTORY
    "${CMAKE_BINARY_DIR}/RhineMusic"
    QML_FILES
    qml/Main.qml
    qml/Overlay.qml
    qml/RhineHudRoute.qml
    qml/TouchInput.qml
    qml/LocalMusicDialogs.qml
    qml/PerformancePanel.qml
    qml/WindowChrome.qml
    qml/Scene3D.qml)
