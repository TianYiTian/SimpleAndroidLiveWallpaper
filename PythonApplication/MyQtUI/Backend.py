"""
Qt 后端桥接模块

此模块实现了 Qt/QML 前端与 Python 后端之间的桥接，处理核心业务逻辑。

作者: tyt
"""

from __future__ import annotations

from typing import Protocol, TYPE_CHECKING

from PySide6.QtCore import QObject, Property, Signal, Slot

class _PreviewVisibilityController(Protocol):
    """预览窗口可见性控制接口。"""

    def set_user_visible(self, visible: bool) -> None:
        """设置用户层面的显示开关。"""


if TYPE_CHECKING:
    from PySide6.QtGui import QWindow


class Backend(QObject):
    """Qt/QML 与 Python 的后端桥接对象。

    说明：
    - 当前后端仅提供少量能力（日志、菜单开关等）。
    - 预览窗口的渲染与联动逻辑不应放在本类中，本类仅作为“桥接入口”。
    """

    triggerMessageDialog = Signal(str)
    previewWindowVisibleChanged = Signal()

    def __init__(self, parent: QObject | None = None) -> None:
        super().__init__(parent)

        self._preview_window_visible: bool = True

        # 显式声明预览窗口相关引用，避免运行时通过 setattr/getattr 注入字段。
        self._preview_window: QWindow | None = None
        self._preview_window_binder: _PreviewVisibilityController | None = None

    def attach_preview_window(
        self,
        preview_window: QWindow | None,
        preview_window_binder: _PreviewVisibilityController,
    ) -> None:
        """绑定预览窗口与联动器。

        说明：
            - 该方法由应用入口在创建独立预览窗口后调用。
            - 本类仅保存引用与转发“显示/隐藏”控制，不负责窗口创建与联动逻辑。

        Args:
            preview_window: 独立预览窗口实例（B 方案下可为 None）。
            preview_window_binder: 主窗与预览窗的联动器（或控制器）。
        """

        self._preview_window = preview_window
        self._preview_window_binder = preview_window_binder

        # 绑定后立即同步当前可见性开关。
        try:
            self._preview_window_binder.set_user_visible(bool(self._preview_window_visible))
        except Exception:
            pass

    @Property(bool, notify=previewWindowVisibleChanged)
    def previewWindowVisible(self) -> bool:  # noqa: N802
        """独立预览窗口是否可见（菜单开关状态）。"""

        return bool(self._preview_window_visible)

    @Slot(bool)
    def setPreviewWindowVisible(self, visible: bool) -> None:  # noqa: N802
        """设置独立预览窗口显示状态。

        Args:
            visible: 是否显示。
        """

        visible = bool(visible)
        if visible == self._preview_window_visible:
            return

        self._preview_window_visible = visible
        self.previewWindowVisibleChanged.emit()

        binder = self._preview_window_binder
        if binder is None:
            return

        try:
            binder.set_user_visible(visible)
        except Exception:
            # 预览窗控制失败不应影响主程序。
            pass

    @Slot()
    def togglePreviewWindowVisible(self) -> None:  # noqa: N802
        """切换独立预览窗口显示状态。"""

        self.setPreviewWindowVisible(not self.previewWindowVisible)

    @Slot(str)
    def log(self, log: str) -> None:
        """输出一条日志到标准输出。

        Args:
            log: 日志内容。
        """

        print(log)
