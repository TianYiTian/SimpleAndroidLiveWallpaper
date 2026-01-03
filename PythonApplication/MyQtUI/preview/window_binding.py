"""主窗口与独立预览窗口的联动器。

该模块实现 `PreviewWindowBinder`，负责把主 QML 窗口（QQuickWindow/QWindow）与
独立预览窗口（Qt 窗口或 C++ Vulkan 预览窗）进行几何与可见性联动。

联动规则（来自 preview_window_detach_plan.md）：
- 预览窗优先贴在主窗左侧；贴不下时允许不贴边，但必须 clamp 到屏幕可用区域。
- 主窗最小化/隐藏时预览窗隐藏；恢复时预览窗显示并同步几何。
- 主窗激活时预览窗只 raise 不抢焦点（不主动 requestActivate）。
- 全屏切换时执行“立即 + 延迟”二次同步，提高跨平台（尤其 macOS）稳定性。

注意：
- 本类只负责窗口联动，不依赖 EditorState，也不关心渲染细节。
"""

from __future__ import annotations

from dataclasses import dataclass


try:
    from PySide6.QtCore import QEvent, QObject, QTimer, Qt
    from PySide6.QtGui import QGuiApplication, QScreen, QWindow
except ModuleNotFoundError as exc:  # pragma: no cover
    raise ModuleNotFoundError("未找到 PySide6 依赖，请先安装 PySide6 后再运行桌面端程序。") from exc


@dataclass(frozen=True, slots=True)
class _WindowBindingOptions:
    """联动参数。

    Args:
        gap_px: 预览窗与主窗之间的间距（像素）。
        width_ratio: 预览窗宽度 = 主窗宽度 * width_ratio。
        fullscreen_resync_delay_ms: 全屏切换时第二次同步延迟（毫秒）。
    """

    gap_px: int = 8
    width_ratio: float = 0.5
    fullscreen_resync_delay_ms: int = 150


class PreviewWindowBinder(QObject):
    """主窗与预览窗的联动器。"""

    def __init__(
        self,
        main_window: QWindow,
        preview_window: QWindow,
        *,
        gap_px: int = 8,
        width_ratio: float = 0.5,
        fullscreen_resync_delay_ms: int = 150,
    ) -> None:
        super().__init__()

        self._main_window: QWindow = main_window
        self._preview_window: QWindow = preview_window

        self._options: _WindowBindingOptions = _WindowBindingOptions(
            gap_px=int(gap_px),
            width_ratio=float(width_ratio),
            fullscreen_resync_delay_ms=int(fullscreen_resync_delay_ms),
        )
        self._enabled: bool = False
        self._sync_pending: bool = False
        self._user_visible: bool = True

    def enable(self) -> None:
        """启用联动器。"""

        if self._enabled:
            return

        self._enabled = True
        self._main_window.installEventFilter(self)

        # 尽量连接信号，减少 eventFilter 在某些平台的遗漏风险。
        self._connect_if_exists(self._main_window, "xChanged", self.schedule_sync)
        self._connect_if_exists(self._main_window, "yChanged", self.schedule_sync)
        self._connect_if_exists(self._main_window, "widthChanged", self.schedule_sync)
        self._connect_if_exists(self._main_window, "heightChanged", self.schedule_sync)
        self._connect_if_exists(self._main_window, "screenChanged", self._on_screen_changed)
        self._connect_if_exists(self._main_window, "visibilityChanged", self.schedule_sync)
        self._connect_if_exists(self._main_window, "activeChanged", self._on_active_changed)
        self._connect_if_exists(self._main_window, "windowStateChanged", self._on_window_state_changed)

        self.schedule_sync()

    def disable(self) -> None:
        """禁用联动器并隐藏预览窗。"""

        if not self._enabled:
            return

        self._enabled = False
        self._main_window.removeEventFilter(self)
        self._preview_window.hide()

    def set_enabled(self, enabled: bool) -> None:
        """设置是否启用。

        Args:
            enabled: 是否启用。
        """

        if enabled:
            self.enable()
        else:
            self.disable()

    def set_user_visible(self, visible: bool) -> None:
        """设置用户层面的显示开关。

        该开关用于菜单“显示/隐藏预览窗口”。当为 False 时，即使主窗可见也强制隐藏。

        Args:
            visible: 是否允许显示预览窗。
        """

        self._user_visible = bool(visible)
        self.schedule_sync()

    def schedule_sync(self, *, delayed_ms: int | None = None) -> None:
        """调度一次同步（合并节流）。

        Args:
            delayed_ms: 额外延迟同步的毫秒数。为 None 时使用 singleShot(0) 合并同一事件循环内的多次触发。
        """

        if not self._enabled:
            return

        if delayed_ms is not None:
            QTimer.singleShot(int(delayed_ms), self._sync_now)
            return

        if self._sync_pending:
            return

        self._sync_pending = True
        QTimer.singleShot(0, self._sync_now)

    def eventFilter(self, watched: QObject, event: QEvent) -> bool:  # noqa: N802
        if not self._enabled:
            return False

        if watched is not self._main_window:
            return False

        et = event.type()
        if et in (QEvent.Type.Move, QEvent.Type.Resize, QEvent.Type.Show, QEvent.Type.Hide):
            self.schedule_sync()
        elif et == QEvent.Type.WindowStateChange:
            self._on_window_state_changed()
        else:
            try:
                # 兼容不同 Qt 版本：某些版本没有 ScreenChangeInternal。
                screen_change_event = QEvent.Type.ScreenChangeInternal
            except AttributeError:
                screen_change_event = None

            if screen_change_event is not None and et == screen_change_event:
                self._on_screen_changed()

        return False

    def _on_screen_changed(self, *args) -> None:
        """主窗屏幕变化时重新同步。"""

        self.schedule_sync()

    def _on_active_changed(self, *args) -> None:
        """主窗激活变化时对预览窗执行 raise（不抢焦点）。"""

        if not self._enabled:
            return

        # 仅在主窗变为 active 时提高预览窗层级。
        try:
            is_active = bool(self._main_window.isActive())
        except Exception:
            is_active = False
        if is_active:
            self._raise_preview_window()

    def _on_window_state_changed(self, *args) -> None:
        """主窗进入/退出全屏等状态变化时进行双重同步。"""

        self.schedule_sync()
        self.schedule_sync(delayed_ms=self._options.fullscreen_resync_delay_ms)

    def _sync_now(self) -> None:
        """执行一次同步（被 schedule_sync 调度）。"""

        self._sync_pending = False

        if not self._user_visible:
            self._preview_window.hide()
            return

        if not self._main_window.isVisible() or self._is_main_window_minimized():
            self._preview_window.hide()
            return

        screen = self._get_effective_screen()
        if screen is None:
            # 没有屏幕信息时，退化为简单相对定位（尽量不崩溃）。
            self._preview_window.show()
            self._raise_preview_window()
            return

        avail = screen.availableGeometry()

        main_w = int(self._main_window.width())
        main_h = int(self._main_window.height())
        if main_w <= 0 or main_h <= 0:
            self._preview_window.hide()
            return

        preview_w = max(1, int(main_w * self._options.width_ratio))
        preview_h = max(1, int(main_h))

        # 若预览窗比可用区域更大，优先缩小以避免 clamp 后出现负值。
        preview_w = min(preview_w, max(1, int(avail.width())))
        preview_h = min(preview_h, max(1, int(avail.height())))

        target_x = int(self._main_window.x()) - preview_w - self._options.gap_px
        target_y = int(self._main_window.y())

        x = self._clamp_int(target_x, int(avail.x()), int(avail.x() + avail.width() - preview_w))
        y = self._clamp_int(target_y, int(avail.y()), int(avail.y() + avail.height() - preview_h))

        new_geometry = self._preview_window.geometry()
        if new_geometry.x() != x or new_geometry.y() != y or new_geometry.width() != preview_w or new_geometry.height() != preview_h:
            self._preview_window.setGeometry(x, y, preview_w, preview_h)

        self._preview_window.show()
        self._raise_preview_window()

    def _is_main_window_minimized(self) -> bool:
        """判断主窗是否最小化。"""

        try:
            return bool(self._main_window.windowState() & Qt.WindowMinimized)
        except Exception:
            return False

    def _get_effective_screen(self) -> QScreen | None:
        """获取用于 clamp 的屏幕对象。"""

        screen = self._main_window.screen()
        if screen is not None:
            return screen

        screen = self._preview_window.screen()
        if screen is not None:
            return screen

        return QGuiApplication.primaryScreen()

    def _raise_preview_window(self) -> None:
        """提高预览窗层级，但不抢焦点。"""

        # Qt/Python 绑定中通常使用 raise_()；但部分绑定/平台只有名为 "raise" 的方法。
        # 注意：由于 raise 是 Python 关键字，不能写成 self._preview_window.raise()，必须通过 getattr 调用。
        try:
            self._preview_window.raise_()
            return
        except AttributeError:
            pass
        except Exception:
            return

        raise_fn = getattr(self._preview_window, "raise", None)
        if callable(raise_fn):
            try:
                raise_fn()
            except Exception:
                pass

    @staticmethod
    def _clamp_int(value: int, min_value: int, max_value: int) -> int:
        """整数 clamp。

        Args:
            value: 输入值。
            min_value: 最小值。
            max_value: 最大值。

        Returns:
            clamp 后的值。
        """

        if max_value < min_value:
            # 极端情况下（例如预览窗宽高被缩到 0），避免异常。
            return int(min_value)
        return int(max(min_value, min(max_value, value)))

    @staticmethod
    def _connect_if_exists(obj: object, signal_name: str, slot) -> None:
        """若对象存在指定 signal，则连接到 slot。

        Args:
            obj: Qt 对象。
            signal_name: signal 属性名。
            slot: 槽函数。
        """

        sig = getattr(obj, signal_name, None)
        connect = getattr(sig, "connect", None)
        if callable(connect):
            try:
                connect(slot)
            except Exception:
                # 某些信号参数签名不匹配时，保持容错。
                pass


class PreviewWindowApiBinder(QObject):
    """主窗口与 Vulkan 预览窗口的联动器（C API 版）。"""

    def __init__(
        self,
        main_window: QWindow,
        controller,
        *,
        gap_px: int = 8,
        width_ratio: float = 0.5,
        fullscreen_resync_delay_ms: int = 150,
    ) -> None:
        super().__init__()

        self._main_window: QWindow = main_window
        self._controller = controller

        self._options: _WindowBindingOptions = _WindowBindingOptions(
            gap_px=int(gap_px),
            width_ratio=float(width_ratio),
            fullscreen_resync_delay_ms=int(fullscreen_resync_delay_ms),
        )
        self._enabled: bool = False
        self._sync_pending: bool = False
        self._user_visible: bool = True
        self._last_geometry: tuple[int, int, int, int] | None = None

    def enable(self) -> None:
        """启用联动器。"""

        if self._enabled:
            return

        self._enabled = True
        self._main_window.installEventFilter(self)

        # 尽量连接信号，减少 eventFilter 在某些平台的遗漏风险。
        self._connect_if_exists(self._main_window, "xChanged", self.schedule_sync)
        self._connect_if_exists(self._main_window, "yChanged", self.schedule_sync)
        self._connect_if_exists(self._main_window, "widthChanged", self.schedule_sync)
        self._connect_if_exists(self._main_window, "heightChanged", self.schedule_sync)
        self._connect_if_exists(self._main_window, "screenChanged", self._on_screen_changed)
        self._connect_if_exists(self._main_window, "visibilityChanged", self.schedule_sync)
        self._connect_if_exists(self._main_window, "activeChanged", self._on_active_changed)
        self._connect_if_exists(self._main_window, "windowStateChanged", self._on_window_state_changed)

        self.schedule_sync()

    def disable(self) -> None:
        """禁用联动器并隐藏预览窗。"""

        if not self._enabled:
            return

        self._enabled = False
        self._main_window.removeEventFilter(self)
        self._controller.set_visible(False)

    def set_enabled(self, enabled: bool) -> None:
        """设置是否启用。"""

        if enabled:
            self.enable()
        else:
            self.disable()

    def set_user_visible(self, visible: bool) -> None:
        """设置用户层面的显示开关。"""

        self._user_visible = bool(visible)
        self.schedule_sync()

    def schedule_sync(self, *, delayed_ms: int | None = None) -> None:
        """调度一次同步（合并节流）。"""

        if not self._enabled:
            return

        if delayed_ms is not None:
            QTimer.singleShot(int(delayed_ms), self._sync_now)
            return

        if self._sync_pending:
            return

        self._sync_pending = True
        QTimer.singleShot(0, self._sync_now)

    def eventFilter(self, watched: QObject, event: QEvent) -> bool:  # noqa: N802
        if not self._enabled:
            return False

        if watched is not self._main_window:
            return False

        et = event.type()
        if et in (QEvent.Type.Move, QEvent.Type.Resize, QEvent.Type.Show, QEvent.Type.Hide):
            self.schedule_sync()
        elif et == QEvent.Type.WindowStateChange:
            self._on_window_state_changed()
        else:
            try:
                screen_change_event = QEvent.Type.ScreenChangeInternal
            except AttributeError:
                screen_change_event = None

            if screen_change_event is not None and et == screen_change_event:
                self._on_screen_changed()

        return False

    def _on_screen_changed(self, *args) -> None:
        """主窗屏幕变化时重新同步。"""

        self.schedule_sync()

    def _on_active_changed(self, *args) -> None:
        """主窗激活变化时对预览窗执行 raise（不抢焦点）。"""

        if not self._enabled:
            return

        try:
            is_active = bool(self._main_window.isActive())
        except Exception:
            is_active = False
        if is_active:
            self._controller.raise_window()

    def _on_window_state_changed(self, *args) -> None:
        """主窗进入/退出全屏等状态变化时进行双重同步。"""

        self.schedule_sync()
        self.schedule_sync(delayed_ms=self._options.fullscreen_resync_delay_ms)

    def _sync_now(self) -> None:
        """执行一次同步（被 schedule_sync 调度）。"""

        self._sync_pending = False

        if not self._user_visible:
            self._controller.set_visible(False)
            return

        if not self._main_window.isVisible() or self._is_main_window_minimized():
            self._controller.set_visible(False)
            return

        screen = self._get_effective_screen()
        if screen is None:
            self._controller.set_visible(True)
            self._controller.raise_window()
            return

        avail = screen.availableGeometry()

        main_w = int(self._main_window.width())
        main_h = int(self._main_window.height())
        if main_w <= 0 or main_h <= 0:
            self._controller.set_visible(False)
            return

        preview_w = max(1, int(main_w * self._options.width_ratio))
        preview_h = max(1, int(main_h))

        preview_w = min(preview_w, max(1, int(avail.width())))
        preview_h = min(preview_h, max(1, int(avail.height())))

        target_x = int(self._main_window.x()) - preview_w - self._options.gap_px
        target_y = int(self._main_window.y())

        x = self._clamp_int(target_x, int(avail.x()), int(avail.x() + avail.width() - preview_w))
        y = self._clamp_int(target_y, int(avail.y()), int(avail.y() + avail.height() - preview_h))

        geometry = (x, y, preview_w, preview_h)
        if geometry != self._last_geometry:
            self._controller.set_geometry(x, y, preview_w, preview_h)
            self._last_geometry = geometry

        self._controller.set_visible(True)
        self._controller.raise_window()

    def _is_main_window_minimized(self) -> bool:
        """判断主窗是否最小化。"""

        try:
            return bool(self._main_window.windowState() & Qt.WindowMinimized)
        except Exception:
            return False

    def _get_effective_screen(self) -> QScreen | None:
        """获取用于 clamp 的屏幕对象。"""

        screen = self._main_window.screen()
        if screen is not None:
            return screen

        return QGuiApplication.primaryScreen()

    @staticmethod
    def _clamp_int(value: int, min_value: int, max_value: int) -> int:
        """整数 clamp。"""

        if max_value < min_value:
            return int(min_value)
        return int(max(min_value, min(max_value, value)))

    @staticmethod
    def _connect_if_exists(obj: object, signal_name: str, slot) -> None:
        """若对象存在指定 signal，则连接到 slot。"""

        sig = getattr(obj, signal_name, None)
        connect = getattr(sig, "connect", None)
        if callable(connect):
            try:
                connect(slot)
            except Exception:
                pass
