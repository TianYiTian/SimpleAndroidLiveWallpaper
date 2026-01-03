"""编辑器图层与预览渲染的同步器。"""

from __future__ import annotations

from typing import Callable

from PySide6.QtCore import QObject, QTimer


class PreviewLayerSync(QObject):
    """把 EditorState 中的图层变化同步到 LayerManager。"""

    def __init__(
        self,
        editor_state,
        layer_manager,
        *,
        logger: Callable[[str], None] | None = None,
    ) -> None:
        super().__init__()

        self._editor_state = editor_state
        self._layer_manager = layer_manager
        self._logger = logger or (lambda msg: print(msg))
        self._sync_pending = False

        self._connect_signals()
        self.schedule_sync()

    def schedule_sync(self) -> None:
        """调度一次同步（合并同一事件循环内的多次触发）。"""

        if self._sync_pending:
            return

        self._sync_pending = True
        QTimer.singleShot(0, self._sync_now)

    def _connect_signals(self) -> None:
        if self._editor_state is None:
            return

        try:
            self._editor_state.layersChanged.connect(self.schedule_sync)
            self._editor_state.selectedLayerIdsChanged.connect(self.schedule_sync)
            self._editor_state.layerDataChanged.connect(self._on_layer_data_changed)
        except Exception:
            # 兼容：信号不存在或签名不匹配时不阻塞主流程。
            pass

    def _on_layer_data_changed(self, *args) -> None:
        self.schedule_sync()

    def _sync_now(self) -> None:
        self._sync_pending = False

        if self._editor_state is None or self._layer_manager is None:
            return

        try:
            snapshot = self._editor_state.get_preview_layers_snapshot()
            self._layer_manager.set_layers(snapshot)
        except Exception as exc:
            self._logger(f"PreviewLayerSync: 同步预览图层失败: {exc}")
