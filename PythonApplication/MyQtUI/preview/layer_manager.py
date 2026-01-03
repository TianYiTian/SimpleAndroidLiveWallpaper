"""预览图层管理器。

负责在 Python 侧维护图层列表，并把可支持的图层快照下发到 C++。
当前版本仅支持 BitmapLayer，其他类型会被忽略并提示。
"""

from __future__ import annotations

import hashlib
from typing import Callable

from PySide6.QtGui import QImage


class LayerManager:
    """预览图层管理器（Python 侧）。"""

    def __init__(
        self,
        controller,
        *,
        logger: Callable[[str], None] | None = None,
    ) -> None:
        """创建图层管理器。

        Args:
            controller: PreviewVulkanController 实例。
            logger: 可选日志输出函数。
        """

        self._controller = controller
        self._logger = logger or (lambda msg: print(msg))
        self._layers: list[dict] = []
        self._bitmap_texture_keys: dict[int, str] = {}

    def set_layers(self, layers: list[dict]) -> None:
        """设置图层数组。

        说明：
            - Python 侧维护完整图层列表。
            - 当前支持 bitmap/lightning/rain 三种类型。
            - 纹理数据需提前通过 update_texture_rgba 上传（bitmap）。

        Args:
            layers: 图层字典数组。
        """

        self._layers = list(layers) if layers else []

        supported = {"bitmap", "lightning", "rain"}
        filtered: list[dict] = []
        unsupported: set[str] = set()

        for layer in self._layers:
            if not isinstance(layer, dict):
                unsupported.add("<invalid>")
                continue

            layer_type = str(layer.get("type", "bitmap")).lower()
            if layer_type not in supported:
                unsupported.add(layer_type)
                continue

            if layer_type == "bitmap":
                self._ensure_bitmap_texture(layer)

            filtered.append(layer)

        if unsupported:
            self._logger(f"LayerManager: 暂不支持的图层类型：{sorted(unsupported)}")

        try:
            self._controller.set_layers(filtered)
            self._controller.request_update()
        except Exception as exc:
            self._logger(f"LayerManager: 下发图层失败: {exc}")

    def _ensure_bitmap_texture(self, layer: dict) -> None:
        """确保 Bitmap 图层的纹理已上传。"""

        bitmap_bytes = layer.get("bitmap_bytes")
        if not isinstance(bitmap_bytes, (bytes, bytearray, memoryview)):
            return

        layer_id = int(layer.get("id", -1))
        if layer_id < 0:
            return

        raw = bytes(bitmap_bytes)
        key = str(layer.get("bitmap_bytes_key", "")).strip()
        if not key:
            key = hashlib.sha1(raw).hexdigest()

        if self._bitmap_texture_keys.get(layer_id) == key:
            layer["texture_id"] = layer_id
            return

        image = QImage()
        if not image.loadFromData(raw):
            self._logger("LayerManager: Bitmap 纹理解析失败。")
            return

        image = image.convertToFormat(QImage.Format.Format_RGBA8888_Premultiplied)
        width = int(image.width())
        height = int(image.height())
        if width <= 0 or height <= 0:
            self._logger("LayerManager: Bitmap 纹理尺寸无效。")
            return

        rgba = self._qimage_to_bytes(image)
        if not rgba:
            self._logger("LayerManager: Bitmap 纹理数据为空。")
            return

        try:
            self._controller.update_texture_rgba(layer_id, rgba, width, height, width * 4)
        except Exception as exc:
            self._logger(f"LayerManager: 上传 Bitmap 纹理失败: {exc}")
            return

        self._bitmap_texture_keys[layer_id] = key
        layer["texture_id"] = layer_id

    @staticmethod
    def _qimage_to_bytes(image: QImage) -> bytes:
        """安全读取 QImage 像素数据。"""

        size = int(image.sizeInBytes())
        if size <= 0:
            return b""

        ptr = image.bits()
        if isinstance(ptr, memoryview):
            view = ptr
        else:
            try:
                ptr.setsize(size)
            except Exception:
                pass
            view = memoryview(ptr)

        if view.nbytes < size:
            view = view[:size]

        return bytes(view)

    def setLayers(self, layers: list[dict]) -> None:  # noqa: N802
        """兼容调用：setLayers。"""

        self.set_layers(layers)

    def get_layers(self) -> list[dict]:
        """获取当前图层快照。"""

        return list(self._layers)
