"""BitmapLayer 渲染器（桌面端预览版）。

目标：
- 将 live_wallpaper.layers.bitmap_layer.BitmapLayer 的配置字段按 Android 端语义映射到预览绘制。

Android 对齐点：
- 渲染阶段概念：Color Pass（绘制位图内容）+ Brightness Pass（边缘辉光/边框辉光）
- 坐标系统：NDC（-1..1）矩形由 left/right/bottom/top 定义
- 参数语义：
  - enable_edge_glow / edge_mode / edge_threshold / edge_glow_intensity
  - highlight_frame / frame_width / frame_color / frame_glow_intensity / frame_outside

实现限制与策略：
- 桌面端当前预览渲染使用 Qt Quick SceneGraph 节点绘制，为保证稳定性不直接依赖 OpenGL Shader。
- 边缘提取（SIMPLE/DETAILED）采用 CPU 近似实现，并做缓存，避免每帧重复计算。
"""

from __future__ import annotations

from dataclasses import dataclass
import hashlib
from pathlib import Path
from typing import Any

from PySide6.QtCore import Qt
from PySide6.QtGui import QImage


@dataclass(slots=True)
class BitmapFrame:
    """BitmapLayer 的预览输出。"""

    layer_id: int

    # 原始图层矩形（NDC）
    left: float
    right: float
    bottom: float
    top: float

    # 内容矩形（NDC），用于内部边框模式下缩小内容区域
    content_left: float
    content_right: float
    content_bottom: float
    content_top: float

    base_image: QImage | None
    edge_image: QImage | None

    frame_enabled: bool
    frame_outside: bool
    frame_width: float
    frame_color: tuple[float, float, float]
    frame_glow_intensity: float


class BitmapRenderer:
    """BitmapLayer 的 CPU 预览渲染器。

    该渲染器负责：
- 从 bitmap_source 加载图像
- 生成边缘辉光贴图（可选）
- 计算内部边框模式下的内容矩形
    """

    def __init__(self) -> None:
        self._last_source_key: str | None = None
        self._base_image: QImage | None = None

        self._last_edge_key: str | None = None
        self._edge_image: QImage | None = None

    def update(self, config: dict[str, Any]) -> BitmapFrame:
        """根据配置生成一帧 Bitmap 输出（带缓存）。"""

        layer_id = int(config.get("id", -1))

        left = float(config.get("left", -1.0))
        right = float(config.get("right", 1.0))
        bottom = float(config.get("bottom", -1.0))
        top = float(config.get("top", 1.0))

        highlight_frame = bool(config.get("highlight_frame", False))
        frame_outside = bool(config.get("frame_outside", False))
        frame_width = float(config.get("frame_width", 0.02))
        frame_color = self._read_color3(config.get("frame_color", [1.0, 1.0, 1.0]))
        frame_glow_intensity = float(config.get("frame_glow_intensity", 1.5))

        enable_edge_glow = bool(config.get("enable_edge_glow", False))
        edge_mode = str(config.get("edge_mode", "DETAILED")).strip().upper()
        edge_threshold = float(config.get("edge_threshold", 0.1))
        edge_glow_intensity = float(config.get("edge_glow_intensity", 1.0))

        # 计算内容矩形：内部边框模式时缩小内容区域
        content_left, content_right, content_bottom, content_top = left, right, bottom, top
        if highlight_frame and (not frame_outside) and frame_width > 0:
            w = (right - left)
            h = (top - bottom)
            content_left = left + w * frame_width
            content_right = right - w * frame_width
            content_bottom = bottom + h * frame_width
            content_top = top - h * frame_width

        # 加载/缓存基础图像
        base_image = self._load_base_image(config)

        # 生成/缓存边缘贴图
        edge_image: QImage | None = None
        if enable_edge_glow and base_image is not None and not base_image.isNull():
            edge_key = f"{self._last_source_key}|{edge_mode}|{edge_threshold:.4f}|{edge_glow_intensity:.4f}"
            if edge_key != self._last_edge_key:
                self._edge_image = self._build_edge_image(
                    base_image=base_image,
                    edge_mode=edge_mode,
                    threshold=edge_threshold,
                    intensity=edge_glow_intensity,
                )
                self._last_edge_key = edge_key
            edge_image = self._edge_image

        return BitmapFrame(
            layer_id=layer_id,
            left=left,
            right=right,
            bottom=bottom,
            top=top,
            content_left=content_left,
            content_right=content_right,
            content_bottom=content_bottom,
            content_top=content_top,
            base_image=base_image,
            edge_image=edge_image,
            frame_enabled=highlight_frame,
            frame_outside=frame_outside,
            frame_width=frame_width,
            frame_color=frame_color,
            frame_glow_intensity=frame_glow_intensity,
        )

    def _load_base_image(self, config: dict[str, Any]) -> QImage | None:
        bitmap_bytes = config.get("bitmap_bytes")
        if isinstance(bitmap_bytes, (bytes, bytearray, memoryview)):
            raw = bytes(bitmap_bytes)
            key = str(config.get("bitmap_bytes_key", "")).strip()
            if not key:
                key = hashlib.sha1(raw).hexdigest()

            if key == self._last_source_key and self._base_image is not None:
                return self._base_image

            image = QImage()
            if not image.loadFromData(raw):
                self._last_source_key = key
                self._base_image = None
                self._last_edge_key = None
                self._edge_image = None
                return None

            image = image.convertToFormat(QImage.Format.Format_RGBA8888_Premultiplied)
            self._last_source_key = key
            self._base_image = image
            self._last_edge_key = None
            self._edge_image = None
            return image

        bitmap_source = config.get("bitmap_source")
        if not isinstance(bitmap_source, dict):
            self._last_source_key = None
            self._base_image = None
            self._last_edge_key = None
            self._edge_image = None
            return None

        kind = str(bitmap_source.get("kind", "")).strip().upper()
        value = str(bitmap_source.get("value", "")).strip()
        if not kind or not value:
            return None

        path = self._resolve_source_path(kind, value)
        if path is None:
            return None

        try:
            mtime_ns = path.stat().st_mtime_ns
        except OSError:
            return None

        source_key = f"{kind}:{path.as_posix()}:{mtime_ns}"
        if source_key == self._last_source_key and self._base_image is not None:
            return self._base_image

        image = QImage(str(path))
        if image.isNull():
            self._last_source_key = source_key
            self._base_image = None
            self._last_edge_key = None
            self._edge_image = None
            return None

        # 统一格式：Qt Quick 通常偏好预乘 Alpha
        image = image.convertToFormat(QImage.Format.Format_RGBA8888_Premultiplied)

        self._last_source_key = source_key
        self._base_image = image
        self._last_edge_key = None
        self._edge_image = None
        return image

    @staticmethod
    def _project_root() -> Path:
        # live_wallpaper/rendering/layer_renderers/bitmap_renderer.py -> PythonApplication/
        return Path(__file__).resolve().parents[3]

    def _resolve_source_path(self, kind: str, value: str) -> Path | None:
        """解析 bitmap_source 的路径。

        Args:
            kind: FILE/ASSET。
            value: 路径字符串。

        Returns:
            Path | None: 可读取的路径。
        """

        raw = Path(value)
        if raw.is_absolute() and raw.exists():
            return raw

        # 相对路径：优先按项目根目录解析
        candidate = (self._project_root() / raw).resolve()
        if candidate.exists():
            return candidate

        # 兜底：按当前工作目录解析
        candidate2 = raw.resolve()
        if candidate2.exists():
            return candidate2

        return None

    @staticmethod
    def _read_color3(value: Any) -> tuple[float, float, float]:
        if isinstance(value, (list, tuple)) and len(value) == 3:
            try:
                r = float(value[0])
                g = float(value[1])
                b = float(value[2])
                return r, g, b
            except Exception:
                return 1.0, 1.0, 1.0
        return 1.0, 1.0, 1.0

    def _build_edge_image(self, base_image: QImage, edge_mode: str, threshold: float, intensity: float) -> QImage:
        """构建边缘辉光贴图（CPU 近似）。

        Args:
            base_image: 原始图像（预乘 RGBA）。
            edge_mode: SIMPLE 或 DETAILED。
            threshold: 0-1。
            intensity: 0-2。

        Returns:
            QImage: 边缘辉光贴图（预乘 RGBA）。
        """

        threshold = max(0.0, min(1.0, float(threshold)))
        intensity = max(0.0, min(2.0, float(intensity)))

        # 下采样：降低 CPU 成本
        max_side = 256
        src = base_image
        if src.width() > max_side or src.height() > max_side:
            src = src.scaled(max_side, max_side, Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation)
            src = src.convertToFormat(QImage.Format.Format_RGBA8888_Premultiplied)

        w = src.width()
        h = src.height()
        out = QImage(w, h, QImage.Format.Format_RGBA8888_Premultiplied)
        out.fill(0)

        # 读取像素缓冲（RGBA8888 Premultiplied）
        src_bytes = self._qimage_to_memoryview(src, w * h * 4)
        out_bytes = self._qimage_to_memoryview(out, w * h * 4)

        th = threshold * 255.0

        def alpha_at(x: int, y: int) -> int:
            i = (y * w + x) * 4
            return int(src_bytes[i + 3])

        def luma_at(x: int, y: int) -> int:
            i = (y * w + x) * 4
            r = int(src_bytes[i])
            g = int(src_bytes[i + 1])
            b = int(src_bytes[i + 2])
            a = int(src_bytes[i + 3])
            # 预乘：颜色已乘 alpha，因此这里直接用 rgb 做亮度即可
            # 同时把 alpha 影响纳入（a 越小亮度越小）
            return int((r * 0.299 + g * 0.587 + b * 0.114) * (a / 255.0))

        for y in range(1, h - 1):
            for x in range(1, w - 1):
                mask = 0.0

                if edge_mode == "SIMPLE":
                    a = alpha_at(x, y)
                    if a <= 0:
                        mask = 0.0
                    else:
                        # 只取最外轮廓：当前像素不透明且邻域存在透明
                        if (
                            alpha_at(x - 1, y) <= 0
                            or alpha_at(x + 1, y) <= 0
                            or alpha_at(x, y - 1) <= 0
                            or alpha_at(x, y + 1) <= 0
                        ):
                            mask = 1.0
                else:
                    # DETAILED：使用简化梯度（近似 Sobel）
                    c = luma_at(x, y)
                    gx = abs(luma_at(x + 1, y) - luma_at(x - 1, y))
                    gy = abs(luma_at(x, y + 1) - luma_at(x, y - 1))
                    mag = min(255, gx + gy)
                    _ = c

                    if mag <= th:
                        mask = 0.0
                    else:
                        mask = (mag - th) / max(1.0, (255.0 - th))

                # 强度与截断
                a_out = max(0.0, min(1.0, mask * intensity))
                alpha = int(a_out * 255)

                oi = (y * w + x) * 4
                # 白色辉光，预乘
                out_bytes[oi] = alpha
                out_bytes[oi + 1] = alpha
                out_bytes[oi + 2] = alpha
                out_bytes[oi + 3] = alpha

        return out

    @staticmethod
    def _qimage_to_memoryview(image: QImage, size: int) -> memoryview:
        """安全获取 QImage 的可读写内存视图。"""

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

        return view
