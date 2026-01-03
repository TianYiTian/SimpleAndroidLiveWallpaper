"""MyQtUI - PySide6 GUI 应用程序入口模块

此模块负责初始化和启动 PySide6/Qt Quick 应用程序。

主要功能：
- 初始化 QGuiApplication
- 初始化并暴露后端对象到 QML（backend / editorState）
- 加载 QML 主界面（Main.qml）

导出函数：
- show_window(): 启动并显示主窗口

作者: tyt
"""

from __future__ import annotations

import sys
from pathlib import Path

from PySide6.QtCore import QTimer
from PySide6.QtGui import QGuiApplication
from PySide6.QtQml import QQmlApplicationEngine, qmlRegisterType
from PySide6.QtQuickControls2 import QQuickStyle

from MyQtUI.Backend import Backend
from MyQtUI.editor_state import EditorState


def show_window() -> None:
    """启动并显示主窗口。"""

    # 创建 QGuiApplication 实例，管理应用程序级别的资源和设置
    app = QGuiApplication(sys.argv)

    # 使用 Material 风格，便于快速做出一致的 UI 观感
    QQuickStyle.setStyle("Material")

    # 创建 QQmlApplicationEngine 实例，用于加载和运行 QML 文件
    engine = QQmlApplicationEngine()


    # 暴露给 QML 的对象：
    # - backend：保留现有调试/消息弹窗等能力
    # - editorState：三栏 UI 的单一状态源，负责图层增删改选
    backend = Backend()
    editor_state = EditorState()
    engine.rootContext().setContextProperty("backend", backend)
    engine.rootContext().setContextProperty("editorState", editor_state)

    engine.addImportPath(sys.path[0])
    engine.loadFromModule("MyQtUI", "Main")

    # 检查 QML 文件是否加载成功，如果没有根对象（通常是窗口加载失败），则退出程序
    if not engine.rootObjects():
        print("load failed")
        sys.exit(-1)

    # 创建独立预览窗口（Vulkan）并与主窗口联动。
    _preview_controller = None
    _preview_binder = None
    _preview_event_timer = None

    try:
        main_window = engine.rootObjects()[0]

        from MyQtUI.preview.layer_manager import LayerManager
        from MyQtUI.preview.layer_preview_sync import PreviewLayerSync
        from MyQtUI.preview.preview_vulkan_controller import PreviewVulkanController
        from MyQtUI.preview.window_binding import PreviewWindowApiBinder

        init_w = int(main_window.width()) if main_window.width() > 0 else 640
        init_h = int(main_window.height()) if main_window.height() > 0 else 480
        _preview_controller = PreviewVulkanController(init_w, init_h)

        layer_manager = LayerManager(_preview_controller)
        _preview_layer_sync = PreviewLayerSync(editor_state, layer_manager)

        _preview_binder = PreviewWindowApiBinder(main_window, _preview_controller)
        _preview_binder.enable()

        # 允许后端（菜单开关）控制预览窗显示。
        backend.attach_preview_window(None, _preview_binder)

        _preview_event_timer = QTimer()
        _preview_event_timer.setInterval(16)
        _preview_event_timer.timeout.connect(_preview_controller.pump_events)
        _preview_event_timer.start()

        app.aboutToQuit.connect(_preview_controller.close)
    except Exception as exc:
        # 预览窗初始化失败不应影响主程序启动。
        print(f"init preview window failed: {exc}")

    # 进入应用程序的主事件循环，开始处理用户输入、绘图等事件
    exit_code = app.exec()

    # 在程序退出前清理引擎（虽然不是绝对必须，但是一个好习惯）
    del engine
    sys.exit(exit_code)
