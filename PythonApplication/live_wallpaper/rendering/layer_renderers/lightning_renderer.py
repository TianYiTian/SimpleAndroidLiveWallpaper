"""LightningLayer 渲染器（桌面端预览版）。

目标：
- 按 Android 端 LightningLayer 的配置字段生成闪电折线，并输出可渲染的三角形几何。

重要限制：
- Android 端使用计算着色器（Compute Shader）生成闪电；但桌面端目标为 OpenGL 3.2 Core Profile，
  在 macOS 上通常不支持计算着色器，因此这里采用 CPU 侧生成几何的方式做预览。

配置字段来源：
- live_wallpaper.layers.lightning_layer.LightningLayer.to_dict()

约定：
- 坐标系统一使用 NDC（-1 到 1），由上层根据 Item 尺寸换算到像素。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any


@dataclass(slots=True)
class LightningSegment:
    """闪电段（NDC 坐标）。"""

    x0: float
    y0: float
    x1: float
    y1: float
    width: float
    alpha: float


@dataclass(slots=True)
class LightningGeometry:
    """闪电几何输出（NDC）。"""

    segments: list[LightningSegment]


class LightningRenderer:
    """LightningLayer 的 CPU 预览渲染器。

    该渲染器维护自身的时间与生成状态，每帧根据配置生成可渲染几何。

    设计上参考 Android 端概念：
- intensity：控制并发闪电条数
- frequency：控制生成间隔
- branch_probability：控制分叉概率
    """

    def __init__(self) -> None:
        self._time: float = 0.0
        self._next_spawn_time: float = 0.0
        self._active: list[tuple[float, list[LightningSegment]]] = []

    def update(self, dt: float, config: dict[str, Any]) -> LightningGeometry:
        """推进时间并生成当前帧几何。

        Args:
            dt: 时间步长（秒）。
            config: LightningLayer 的配置字典。

        Returns:
            LightningGeometry: 当前帧需要渲染的几何。
        """

        dt = max(0.0, float(dt))
        self._time += dt

        frequency = float(config.get("frequency", 2.0))
        intensity = int(config.get("intensity", 2))
        intensity = max(1, min(5, intensity))

        trunk_width = float(config.get("trunk_width", 0.012))
        trunk_length_scale = float(config.get("trunk_length_scale", 0.8))
        branch_probability = float(config.get("branch_probability", 0.4))
        turbulence_strength = float(config.get("turbulence_strength", 0.2))

        # 预览阶段用固定生命周期，避免状态过多
        bolt_lifetime = 0.25

        # 到点生成
        if self._time >= self._next_spawn_time:
            self._next_spawn_time = self._time + max(0.05, frequency)
            for i in range(intensity):
                segments = self._spawn_bolt(
                    seed=int(self._time * 1000) + i,
                    trunk_width=trunk_width,
                    trunk_length_scale=trunk_length_scale,
                    branch_probability=branch_probability,
                    turbulence_strength=turbulence_strength,
                )
                self._active.append((self._time + bolt_lifetime, segments))

        # 清理过期
        alive: list[tuple[float, list[LightningSegment]]] = []
        output_segments: list[LightningSegment] = []

        for expire_time, segments in self._active:
            remaining = expire_time - self._time
            if remaining <= 0:
                continue
            alpha = max(0.0, min(1.0, remaining / bolt_lifetime))
            for s in segments:
                output_segments.append(
                    LightningSegment(
                        x0=s.x0,
                        y0=s.y0,
                        x1=s.x1,
                        y1=s.y1,
                        width=s.width,
                        alpha=alpha,
                    )
                )
            alive.append((expire_time, segments))

        self._active = alive
        return LightningGeometry(segments=output_segments)

    def _spawn_bolt(
        self,
        seed: int,
        trunk_width: float,
        trunk_length_scale: float,
        branch_probability: float,
        turbulence_strength: float,
    ) -> list[LightningSegment]:
        """生成一条闪电的段列表（极简 CPU 版本）。

        说明：
            - 这里不追求完全复刻 Android 端计算着色器效果，优先保证：
              1) 字段含义一致
              2) 生成结果可用于后续替换为 GPU 实现

        Returns:
            list[LightningSegment]: 段列表。
        """

        # 简单线性同余随机（避免引入 random.Random 的额外状态）
        state = seed & 0xFFFFFFFF

        def rnd01() -> float:
            nonlocal state
            state = (1664525 * state + 1013904223) & 0xFFFFFFFF
            return float(state) / 4294967295.0

        # 起点在屏幕上方，终点朝下
        x = (rnd01() * 1.6) - 0.8
        y = 1.1

        total_length = 2.2 * max(0.2, min(1.5, trunk_length_scale))
        end_y = y - total_length

        segments: list[LightningSegment] = []
        steps = 18
        step_y = (y - end_y) / steps

        prev_x, prev_y = x, y
        for i in range(steps):
            t = (i + 1) / steps

            # 横向扭曲：随高度变化，turbulence_strength 控制强度
            lateral = (rnd01() * 2.0 - 1.0) * (0.25 * turbulence_strength) * (1.0 - t)
            cur_x = max(-0.95, min(0.95, prev_x + lateral))
            cur_y = prev_y - step_y

            segments.append(
                LightningSegment(
                    x0=prev_x,
                    y0=prev_y,
                    x1=cur_x,
                    y1=cur_y,
                    width=trunk_width,
                    alpha=1.0,
                )
            )

            # 简化分叉：随机在中段生成短支路
            if 0.15 < t < 0.8 and rnd01() < branch_probability:
                bx0, by0 = prev_x, prev_y
                angle = (rnd01() * 2.0 - 1.0) * 0.8
                blen = step_y * (3 + int(rnd01() * 4))
                bx1 = max(-0.95, min(0.95, bx0 + angle * blen))
                by1 = by0 - blen
                segments.append(
                    LightningSegment(
                        x0=bx0,
                        y0=by0,
                        x1=bx1,
                        y1=by1,
                        width=trunk_width * 0.6,
                        alpha=1.0,
                    )
                )

            prev_x, prev_y = cur_x, cur_y

        return segments
