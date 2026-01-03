"""RainLayer 渲染器（桌面端预览版）。

目标：
- 按 Android 端 RainLayer 的配置字段与更新逻辑，维护雨滴实体状态。
- 输出 NDC 坐标的雨滴中心与半径信息，供上层 SceneGraph 做预览绘制。

Android 对齐点：
- 参数：maxDrops / radiusRangePx / speedRangePx / edgeSoftness / renderScale / stretchFactor / tailAlpha
- 更新：delta 上限 0.05s；y 方向下落；轻微左右漂移；出界后从顶部重生
- 坐标：使用屏幕像素空间更新，再转换为 NDC（-1..1）

实现限制：
- Android 端在 Post Pass 输出“法线.xy + 遮罩.a”的纹理，供折射/扭曲。
- 桌面端预览目前仅做可视化近似：输出雨滴几何信息，由 PreviewItem 画点状/线状提示。
"""

from __future__ import annotations

from dataclasses import dataclass
from random import Random
from typing import Any


@dataclass(slots=True)
class RainDropFrame:
    """单个雨滴的预览输出（NDC）。"""

    layer_id: int

    # 中心位置（NDC）
    x: float
    y: float

    # 半径（NDC）。注意：Y 方向已包含 stretch_factor 的影响。
    radius_x: float
    radius_y: float

    tail_alpha: float


@dataclass(slots=True)
class _Drop:
    """雨滴实体（屏幕像素空间，renderScale 后）。"""

    x: float
    y: float
    radius: float
    speed: float


class RainRenderer:
    """RainLayer 的 CPU 预览渲染器。

    该渲染器维护每个 RainLayer 的雨滴实体，按 Android 端逻辑推进。
    """

    def __init__(self, seed: int | None = None) -> None:
        self._rng = Random(seed)
        self._screen_width: int = 0
        self._screen_height: int = 0
        self._render_scale: float = 1.0

        self._drops: list[_Drop] = []

    def update(
        self,
        dt: float,
        config: dict[str, Any],
        viewport_width_px: float,
        viewport_height_px: float,
    ) -> list[RainDropFrame]:
        """更新雨滴状态并输出当前帧的雨滴几何信息。

        Args:
            dt: 时间步长（秒）。
            config: RainLayer 的配置字典。
            viewport_width_px: 预览区域宽度（像素）。
            viewport_height_px: 预览区域高度（像素）。

        Returns:
            list[RainDropFrame]: 当前帧雨滴输出（NDC）。
        """

        layer_id = int(config.get("id", -1))

        max_drops = int(config.get("max_drops", config.get("maxDrops", 48)))
        max_drops = max(1, max_drops)

        radius_range = self._read_float_range(config.get("radius_range_px", config.get("radiusRangePx")), (12.0, 28.0))
        speed_range = self._read_float_range(config.get("speed_range_px", config.get("speedRangePx")), (120.0, 320.0))

        render_scale = float(config.get("render_scale", config.get("renderScale", 1.0)))
        render_scale = max(0.1, min(1.0, render_scale))

        stretch_factor = float(config.get("stretch_factor", config.get("stretchFactor", 1.6)))
        stretch_factor = max(0.1, min(10.0, stretch_factor))

        tail_alpha = float(config.get("tail_alpha", config.get("tailAlpha", 0.25)))
        tail_alpha = max(0.0, min(1.0, tail_alpha))

        screen_width = max(1, int(max(1.0, float(viewport_width_px)) * render_scale))
        screen_height = max(1, int(max(1.0, float(viewport_height_px)) * render_scale))

        size_changed = (
            (screen_width != self._screen_width)
            or (screen_height != self._screen_height)
            or (render_scale != self._render_scale)
        )
        if size_changed:
            self._screen_width = screen_width
            self._screen_height = screen_height
            self._render_scale = render_scale
            self._respawn_drops(max_drops=max_drops, radius_range=radius_range, speed_range=speed_range)

        if len(self._drops) != max_drops:
            # 配置中 max_drops 动态变化时，按“重生”策略简化处理，避免一堆边界问题。
            self._respawn_drops(max_drops=max_drops, radius_range=radius_range, speed_range=speed_range)

        # Android 端将 delta 上限限制为 0.05，避免后台切回来时跳跃过大。
        delta = max(0.0, min(0.05, float(dt)))
        if delta > 0.0:
            self._update_drops(delta=delta, radius_range=radius_range, speed_range=speed_range)

        frames: list[RainDropFrame] = []
        for d in self._drops:
            ndc_x = d.x / self._screen_width * 2.0 - 1.0
            ndc_y = d.y / self._screen_height * 2.0 - 1.0
            radius_x = d.radius / self._screen_width * 2.0
            radius_y = d.radius / self._screen_height * 2.0 * stretch_factor

            frames.append(
                RainDropFrame(
                    layer_id=layer_id,
                    x=float(ndc_x),
                    y=float(ndc_y),
                    radius_x=float(radius_x),
                    radius_y=float(radius_y),
                    tail_alpha=float(tail_alpha),
                )
            )

        return frames

    @staticmethod
    def _read_float_range(value: Any, default: tuple[float, float]) -> tuple[float, float]:
        if isinstance(value, (list, tuple)) and len(value) == 2:
            try:
                a = float(value[0])
                b = float(value[1])
            except Exception:
                return default
            if a > b:
                return b, a
            return a, b
        return default

    def _respawn_drops(
        self,
        max_drops: int,
        radius_range: tuple[float, float],
        speed_range: tuple[float, float],
    ) -> None:
        self._drops = [
            self._random_drop(radius_range=radius_range, speed_range=speed_range, spawn_from_top=True)
            for _ in range(max_drops)
        ]

    def _random_drop(
        self,
        radius_range: tuple[float, float],
        speed_range: tuple[float, float],
        spawn_from_top: bool,
    ) -> _Drop:
        radius = self._rng.uniform(float(radius_range[0]), float(radius_range[1]))
        x = self._rng.uniform(0.0, float(self._screen_width))
        y = (
            self._rng.uniform(float(self._screen_height) * 0.5, float(self._screen_height))
            if spawn_from_top
            else self._rng.uniform(0.0, float(self._screen_height))
        )
        speed = self._rng.uniform(float(speed_range[0]), float(speed_range[1]))
        return _Drop(x=float(x), y=float(y), radius=float(radius), speed=float(speed))

    def _update_drops(
        self,
        delta: float,
        radius_range: tuple[float, float],
        speed_range: tuple[float, float],
    ) -> None:
        for i, drop in enumerate(self._drops):
            drop.y -= drop.speed * delta
            # 轻微左右漂移，避免垂直单调（对齐 Android 端 rand(-0.5..0.5) * delta * 40）
            drop.x += self._rng.uniform(-0.5, 0.5) * delta * 40.0

            # 出界后重生
            if drop.y < -drop.radius or drop.x < -drop.radius or drop.x > self._screen_width + drop.radius:
                old_radius = float(drop.radius)
                new_drop = self._random_drop(
                    radius_range=radius_range,
                    speed_range=speed_range,
                    spawn_from_top=False,
                )
                # 对齐 Android：y 使用“旧雨滴半径”作为偏移（避免新雨滴立即可见）
                new_drop.y = float(self._screen_height) + old_radius
                self._drops[i] = new_drop
