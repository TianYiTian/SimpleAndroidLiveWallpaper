"""Vulkan 预览窗口控制器（ctypes 驱动）。

该模块负责：
- 构建/加载 C++ 动态库
- 暴露简单的 Python 控制接口

注意：
- 不暴露 Qt 窗口对象给 Python
- 由 C++ 侧创建 SDL3 Vulkan 窗口
"""

from __future__ import annotations

import ctypes
from pathlib import Path

from MyQtUI.preview.preview_vulkan_build import BuildError, ensure_preview_vulkan_built


PREVIEW_LAYER_BITMAP = 0
PREVIEW_LAYER_LIGHTNING = 1
PREVIEW_LAYER_RAIN = 2


class PreviewBitmapLayerConfig(ctypes.Structure):
    """Bitmap 图层配置（ctypes 映射）。"""

    _fields_ = [
        ("texture_id", ctypes.c_int),
        ("left", ctypes.c_float),
        ("right", ctypes.c_float),
        ("bottom", ctypes.c_float),
        ("top", ctypes.c_float),
        ("baseZ", ctypes.c_float),
        ("parallaxFactor", ctypes.c_float),
        ("rotationFactor", ctypes.c_float),
        ("enableEdgeGlow", ctypes.c_int),
        ("edgeMode", ctypes.c_int),
        ("edgeThreshold", ctypes.c_float),
        ("edgeGlowIntensity", ctypes.c_float),
        ("highlightFrame", ctypes.c_int),
        ("frameWidth", ctypes.c_float),
        ("frameColorR", ctypes.c_float),
        ("frameColorG", ctypes.c_float),
        ("frameColorB", ctypes.c_float),
        ("frameGlowIntensity", ctypes.c_float),
        ("frameOutside", ctypes.c_int),
    ]


class PreviewLayerConfig(ctypes.Structure):
    """通用图层配置（ctypes 映射）。"""

    _fields_ = [
        ("type", ctypes.c_int),
        ("texture_id", ctypes.c_int),
        ("left", ctypes.c_float),
        ("right", ctypes.c_float),
        ("bottom", ctypes.c_float),
        ("top", ctypes.c_float),
        ("baseZ", ctypes.c_float),
        ("parallaxFactor", ctypes.c_float),
        ("rotationFactor", ctypes.c_float),
        ("enableEdgeGlow", ctypes.c_int),
        ("edgeMode", ctypes.c_int),
        ("edgeThreshold", ctypes.c_float),
        ("edgeGlowIntensity", ctypes.c_float),
        ("highlightFrame", ctypes.c_int),
        ("frameWidth", ctypes.c_float),
        ("frameColorR", ctypes.c_float),
        ("frameColorG", ctypes.c_float),
        ("frameColorB", ctypes.c_float),
        ("frameGlowIntensity", ctypes.c_float),
        ("frameOutside", ctypes.c_int),
        ("intensity", ctypes.c_int),
        ("frequency", ctypes.c_float),
        ("trunkWidth", ctypes.c_float),
        ("branchProbability", ctypes.c_float),
        ("lightningColorR", ctypes.c_float),
        ("lightningColorG", ctypes.c_float),
        ("lightningColorB", ctypes.c_float),
        ("glowIntensity", ctypes.c_float),
        ("turbulenceStrength", ctypes.c_float),
        ("branchWidthScale", ctypes.c_float),
        ("glowColorR", ctypes.c_float),
        ("glowColorG", ctypes.c_float),
        ("glowColorB", ctypes.c_float),
        ("trunkLengthScale", ctypes.c_float),
        ("maxDrops", ctypes.c_int),
        ("radiusMinPx", ctypes.c_float),
        ("radiusMaxPx", ctypes.c_float),
        ("speedMinPx", ctypes.c_float),
        ("speedMaxPx", ctypes.c_float),
        ("edgeSoftness", ctypes.c_float),
        ("renderScale", ctypes.c_float),
        ("stretch", ctypes.c_float),
        ("tailAlpha", ctypes.c_float),
    ]

class PreviewVulkanController:
    """Vulkan 预览窗口控制器。"""

    def __init__(self, width: int, height: int) -> None:
        self._lib = _load_preview_vulkan_library()
        self._handle = self._lib.preview_create(int(width), int(height))
        if not self._handle:
            error = self.get_last_error()
            raise RuntimeError(f"创建 Vulkan 预览窗口失败：{error}")

    def close(self) -> None:
        """销毁预览窗口并释放资源。"""

        if not self._handle:
            return
        self._lib.preview_destroy(self._handle)
        self._handle = ctypes.c_void_p()

    def set_visible(self, visible: bool) -> None:
        """设置预览窗口可见性。"""

        if not self._handle:
            return
        self._lib.preview_set_visible(self._handle, bool(visible))

    def set_geometry(self, x: int, y: int, width: int, height: int) -> None:
        """设置预览窗口几何信息。"""

        if not self._handle:
            return
        self._lib.preview_set_geometry(self._handle, int(x), int(y), int(width), int(height))

    def request_update(self) -> None:
        """请求渲染下一帧。"""

        if not self._handle:
            return
        self._lib.preview_request_update(self._handle)

    def pump_events(self) -> None:
        """在主线程中泵 SDL 事件。"""

        if not self._handle:
            return
        self._lib.preview_pump_events(self._handle)

    def update_texture_rgba(
        self,
        texture_id: int,
        data: bytes | bytearray | memoryview,
        width: int,
        height: int,
        stride: int = 0,
    ) -> None:
        """上传 RGBA 纹理数据。

        Args:
            texture_id: 纹理编号。
            data: RGBA 像素数据。
            width: 纹理宽度。
            height: 纹理高度。
            stride: 行跨度（字节）。为 0 表示 width * 4。
        """

        if not self._handle:
            return
        if data is None:
            return

        view = memoryview(data)
        if view.readonly:
            view = memoryview(bytearray(view))
        if not view.contiguous:
            view = view.cast("B")

        ptr = ctypes.c_void_p(ctypes.addressof(ctypes.c_char.from_buffer(view)))
        self._lib.preview_update_texture_rgba(
            self._handle,
            int(texture_id),
            ptr,
            int(width),
            int(height),
            int(stride),
        )

    def set_bitmap_layers(self, layers: list[dict]) -> None:
        """设置 Bitmap 图层数组（Python 映射 -> C API）。"""

        if not self._handle:
            return

        configs: list[PreviewBitmapLayerConfig] = []
        for item in layers or []:
            cfg = PreviewBitmapLayerConfig()
            cfg.texture_id = int(item.get("texture_id", 0))
            cfg.left = float(item.get("left", -1.0))
            cfg.right = float(item.get("right", 1.0))
            cfg.bottom = float(item.get("bottom", -1.0))
            cfg.top = float(item.get("top", 1.0))
            cfg.baseZ = float(item.get("baseZ", -1.0))
            cfg.parallaxFactor = float(item.get("parallaxFactor", 0.0))
            cfg.rotationFactor = float(item.get("rotationFactor", 0.0))
            cfg.enableEdgeGlow = int(bool(item.get("enableEdgeGlow", False)))
            cfg.edgeMode = int(item.get("edgeMode", 0))
            cfg.edgeThreshold = float(item.get("edgeThreshold", 0.1))
            cfg.edgeGlowIntensity = float(item.get("edgeGlowIntensity", 1.0))
            cfg.highlightFrame = int(bool(item.get("highlightFrame", False)))
            cfg.frameWidth = float(item.get("frameWidth", 0.02))
            cfg.frameColorR = float(item.get("frameColorR", 1.0))
            cfg.frameColorG = float(item.get("frameColorG", 1.0))
            cfg.frameColorB = float(item.get("frameColorB", 1.0))
            cfg.frameGlowIntensity = float(item.get("frameGlowIntensity", 1.5))
            cfg.frameOutside = int(bool(item.get("frameOutside", False)))
            configs.append(cfg)

        count = len(configs)
        if count == 0:
            self._lib.preview_set_bitmap_layers(self._handle, None, 0)
            return

        array_type = PreviewBitmapLayerConfig * count
        config_array = array_type(*configs)
        self._lib.preview_set_bitmap_layers(self._handle, config_array, count)

    def set_layers(self, layers: list[dict]) -> None:
        """设置图层数组（支持 bitmap/lightning/rain）。"""

        if not self._handle:
            return

        configs: list[PreviewLayerConfig] = []
        for item in layers or []:
            if not isinstance(item, dict):
                continue
            layer_type = str(item.get("type", "bitmap"))
            cfg = PreviewLayerConfig()

            if layer_type == "bitmap":
                cfg.type = PREVIEW_LAYER_BITMAP
                cfg.texture_id = int(item.get("texture_id", 0))
                cfg.left = float(item.get("left", -1.0))
                cfg.right = float(item.get("right", 1.0))
                cfg.bottom = float(item.get("bottom", -1.0))
                cfg.top = float(item.get("top", 1.0))
                cfg.baseZ = float(item.get("baseZ", -1.0))
                cfg.parallaxFactor = float(item.get("parallaxFactor", 0.0))
                cfg.rotationFactor = float(item.get("rotationFactor", 0.0))
                cfg.enableEdgeGlow = int(bool(item.get("enableEdgeGlow", False)))
                cfg.edgeMode = int(item.get("edgeMode", 0))
                cfg.edgeThreshold = float(item.get("edgeThreshold", 0.1))
                cfg.edgeGlowIntensity = float(item.get("edgeGlowIntensity", 1.0))
                cfg.highlightFrame = int(bool(item.get("highlightFrame", False)))
                cfg.frameWidth = float(item.get("frameWidth", 0.02))
                cfg.frameColorR = float(item.get("frameColorR", 1.0))
                cfg.frameColorG = float(item.get("frameColorG", 1.0))
                cfg.frameColorB = float(item.get("frameColorB", 1.0))
                cfg.frameGlowIntensity = float(item.get("frameGlowIntensity", 1.5))
                cfg.frameOutside = int(bool(item.get("frameOutside", False)))
            elif layer_type == "lightning":
                cfg.type = PREVIEW_LAYER_LIGHTNING
                cfg.baseZ = float(item.get("baseZ", -1.0))
                cfg.intensity = int(item.get("intensity", 2))
                cfg.frequency = float(item.get("frequency", 2.0))
                cfg.trunkWidth = float(item.get("trunkWidth", 0.012))
                cfg.branchProbability = float(item.get("branchProbability", 0.4))
                cfg.lightningColorR = float(item.get("lightningColorR", 0.7))
                cfg.lightningColorG = float(item.get("lightningColorG", 0.9))
                cfg.lightningColorB = float(item.get("lightningColorB", 1.0))
                cfg.glowIntensity = float(item.get("glowIntensity", 3.0))
                cfg.turbulenceStrength = float(item.get("turbulenceStrength", 0.2))
                cfg.branchWidthScale = float(item.get("branchWidthScale", 0.5))
                cfg.glowColorR = float(item.get("glowColorR", 1.0))
                cfg.glowColorG = float(item.get("glowColorG", 1.0))
                cfg.glowColorB = float(item.get("glowColorB", 1.0))
                cfg.trunkLengthScale = float(item.get("trunkLengthScale", 0.8))
            elif layer_type == "rain":
                cfg.type = PREVIEW_LAYER_RAIN
                cfg.baseZ = float(item.get("baseZ", -1.0))
                cfg.maxDrops = int(item.get("maxDrops", 48))
                cfg.radiusMinPx = float(item.get("radiusMinPx", 12.0))
                cfg.radiusMaxPx = float(item.get("radiusMaxPx", 28.0))
                cfg.speedMinPx = float(item.get("speedMinPx", 120.0))
                cfg.speedMaxPx = float(item.get("speedMaxPx", 320.0))
                cfg.edgeSoftness = float(item.get("edgeSoftness", 0.5))
                cfg.renderScale = float(item.get("renderScale", 1.0))
                cfg.stretch = float(item.get("stretch", item.get("stretchFactor", 1.6)))
                cfg.tailAlpha = float(item.get("tailAlpha", item.get("tail_alpha", 0.25)))
            else:
                continue

            configs.append(cfg)

        count = len(configs)
        if count == 0:
            self._lib.preview_set_layers(self._handle, None, 0)
            return

        array_type = PreviewLayerConfig * count
        config_array = array_type(*configs)
        self._lib.preview_set_layers(self._handle, config_array, count)

    def raise_window(self) -> None:
        """提高预览窗口层级（当前为占位接口）。"""

        # C++ 侧暂未提供 raise 接口，保留空实现以便后续扩展。
        return

    def get_last_error(self) -> str:
        """获取最近一次错误信息。"""

        raw = self._lib.preview_get_last_error()
        if not raw:
            return ""
        return raw.decode("utf-8", errors="ignore")


def _load_preview_vulkan_library() -> ctypes.CDLL:
    """构建并加载预览 Vulkan 动态库。"""

    try:
        lib_path = ensure_preview_vulkan_built()
    except BuildError as exc:
        raise RuntimeError(str(exc)) from exc

    path = Path(lib_path)
    if not path.exists():
        raise RuntimeError(f"未找到动态库：{path}")

    lib = ctypes.CDLL(str(path))

    lib.preview_get_last_error.restype = ctypes.c_char_p

    lib.preview_create.argtypes = [ctypes.c_int, ctypes.c_int]
    lib.preview_create.restype = ctypes.c_void_p

    lib.preview_destroy.argtypes = [ctypes.c_void_p]
    lib.preview_destroy.restype = None

    lib.preview_set_visible.argtypes = [ctypes.c_void_p, ctypes.c_bool]
    lib.preview_set_visible.restype = None

    lib.preview_set_geometry.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int]
    lib.preview_set_geometry.restype = None

    lib.preview_set_config_json.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.preview_set_config_json.restype = None

    lib.preview_set_bitmap_layers.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(PreviewBitmapLayerConfig),
        ctypes.c_int,
    ]
    lib.preview_set_bitmap_layers.restype = None

    lib.preview_set_layers.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(PreviewLayerConfig),
        ctypes.c_int,
    ]
    lib.preview_set_layers.restype = None

    lib.preview_pump_events.argtypes = [ctypes.c_void_p]
    lib.preview_pump_events.restype = None

    lib.preview_update_texture_rgba.argtypes = [
        ctypes.c_void_p,
        ctypes.c_int,
        ctypes.c_void_p,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.c_int,
    ]
    lib.preview_update_texture_rgba.restype = None

    lib.preview_request_update.argtypes = [ctypes.c_void_p]
    lib.preview_request_update.restype = None

    return lib
