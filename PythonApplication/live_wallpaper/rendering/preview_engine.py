"""桌面预览渲染引擎。

目标：
- 提供与 UI 解耦的“预览渲染主循环”与图层调度逻辑。
- 渲染流程参照 Android 端：
  - Color Pass
  - Brightness Pass（用于 Bloom，当前暂不实现模糊，仅预留概念）
  - Post Pass

当前阶段实现：
- LightningLayer：CPU 侧生成折线段并绘制（概念对齐 Android 的 intensity/frequency 等字段）。
- BitmapLayer：加载位图并绘制；边缘辉光/边框高亮用 CPU/SceneGraph 方式做预览近似实现
  （字段与 Android 对齐）。
- RainLayer：CPU 维护雨滴实体（对齐 Android 更新逻辑），
  输出雨滴 NDC 信息用于预览可视化近似（Post Pass 概念）。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any

from live_wallpaper.rendering.layer_renderers.bitmap_renderer import BitmapFrame, BitmapRenderer
from live_wallpaper.rendering.layer_renderers.lightning_renderer import LightningGeometry, LightningRenderer
from live_wallpaper.rendering.layer_renderers.rain_renderer import RainDropFrame, RainRenderer


@dataclass(slots=True)
class PreviewFrame:
    """预览帧输出。"""

    bitmaps: list[BitmapFrame]
    rain: list[RainDropFrame]

    lightning: LightningGeometry
    lightning_color: tuple[float, float, float]
    lightning_alpha: float


class PreviewEngine:
    """预览渲染引擎（CPU/SceneGraph 适配版）。

    说明：
        - 该类不直接依赖 QSGNode/QSGTexture。
        - 输出为“可渲染的中间结构”，由 PreviewItem 将其转换为 SceneGraph 节点。
    """

    def __init__(self) -> None:
        # 显式声明实例字段，避免隐式注入，便于维护与类型检查。
        self._initialized: bool = False
        self._lightning_renderers: dict[int, LightningRenderer] = {}
        self._bitmap_renderers: dict[int, BitmapRenderer] = {}
        self._rain_renderers: dict[int, RainRenderer] = {}

    def initialize_if_needed(self) -> None:
        """初始化（预留接口）。"""

        if self._initialized:
            return
        self._initialized = True

    def render_frame(
        self,
        dt: float,
        layers_snapshot: list[dict[str, Any]],
        viewport_width_px: float | None = None,
        viewport_height_px: float | None = None,
    ) -> PreviewFrame:
        """渲染一帧（生成几何/贴图快照）。

        Args:
            dt: 时间步长（秒）。
            layers_snapshot: EditorState 提供的图层快照（dict 列表）。
            viewport_width_px: 预览区域宽度（像素）。
                RainLayer 的参数使用像素单位，因此需要该值。
            viewport_height_px: 预览区域高度（像素）。
                RainLayer 的参数使用像素单位，因此需要该值。

        Returns:
            PreviewFrame: 输出帧快照。
        """

        self.initialize_if_needed()

        vw = float(viewport_width_px) if viewport_width_px is not None else 1.0
        vh = float(viewport_height_px) if viewport_height_px is not None else 1.0
        vw = max(1.0, vw)
        vh = max(1.0, vh)

        visible_layers = [l for l in layers_snapshot if isinstance(l, dict) and bool(l.get("visible", True))]
        visible_layers.sort(key=lambda x: float(x.get("base_z", 0.0)))

        # ==================== Bitmap（Color + Brightness 概念） ====================
        bitmap_frames: list[BitmapFrame] = []
        bitmap_alive_ids: set[int] = set()

        for layer in visible_layers:
            if str(layer.get("type", "")) != "Bitmap":
                continue

            layer_id = int(layer.get("id", -1))
            if layer_id < 0:
                continue

            bitmap_alive_ids.add(layer_id)

            renderer = self._bitmap_renderers.get(layer_id)
            if renderer is None:
                renderer = BitmapRenderer()
                self._bitmap_renderers[layer_id] = renderer

            bitmap_frames.append(renderer.update(layer))

        for stale in [k for k in self._bitmap_renderers.keys() if k not in bitmap_alive_ids]:
            self._bitmap_renderers.pop(stale, None)

        # ==================== Rain（Post Pass 概念） ====================
        rain_frames: list[RainDropFrame] = []
        rain_alive_ids: set[int] = set()

        for layer in visible_layers:
            if str(layer.get("type", "")) != "Rain":
                continue

            layer_id = int(layer.get("id", -1))
            if layer_id < 0:
                continue

            rain_alive_ids.add(layer_id)

            renderer = self._rain_renderers.get(layer_id)
            if renderer is None:
                # 使用 layer_id 作为种子，便于预览稳定复现。
                renderer = RainRenderer(seed=layer_id)
                self._rain_renderers[layer_id] = renderer

            rain_frames.extend(renderer.update(dt, layer, viewport_width_px=vw, viewport_height_px=vh))

        for stale in [k for k in self._rain_renderers.keys() if k not in rain_alive_ids]:
            self._rain_renderers.pop(stale, None)

        # ==================== Lightning（Brightness 重要） ====================
        lightning_layers: list[dict[str, Any]] = [l for l in visible_layers if str(l.get("type", "")) == "Lightning"]

        merged_segments = []
        max_alpha = 0.0
        color = (0.7, 0.9, 1.0)

        lightning_alive_ids: set[int] = set()

        for layer in lightning_layers:
            layer_id = int(layer.get("id", -1))
            if layer_id < 0:
                continue
            lightning_alive_ids.add(layer_id)

            renderer = self._lightning_renderers.get(layer_id)
            if renderer is None:
                renderer = LightningRenderer()
                self._lightning_renderers[layer_id] = renderer

            geom = renderer.update(dt, layer)
            merged_segments.extend(geom.segments)
            for s in geom.segments:
                if s.alpha > max_alpha:
                    max_alpha = float(s.alpha)

            # 颜色取最后一个的 lightning_color（若存在）
            if isinstance(layer.get("lightning_color"), (list, tuple)) and len(layer.get("lightning_color")) == 3:
                try:
                    color = (
                        float(layer["lightning_color"][0]),
                        float(layer["lightning_color"][1]),
                        float(layer["lightning_color"][2]),
                    )
                except Exception:
                    pass

        for stale in [k for k in self._lightning_renderers.keys() if k not in lightning_alive_ids]:
            self._lightning_renderers.pop(stale, None)

        return PreviewFrame(
            bitmaps=bitmap_frames,
            rain=rain_frames,
            lightning=LightningGeometry(segments=merged_segments),
            lightning_color=color,
            lightning_alpha=max_alpha,
        )
