"""RainLayer 配置模型（对应 Android 端 RainLayer）。

说明：
- Android 端 RainLayer 仅在 Post Pass 绘制，用于生成雨滴法线/遮罩纹理，供后处理折射使用。
- 桌面端配置模型保留参数，用于编辑与后续渲染实现对接。

Android 对应文件：
- ../AndroidApplication/app/src/main/java/com/tyt/livewallpaperapplication/layer/RainLayer.kt
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any

from live_wallpaper.layers.base_layer import BaseLayer, LayerPass, _as_float, _as_int, _require_range
from live_wallpaper.layers.layer_type import LayerType


FloatRange = tuple[float, float]


def _as_float_range(value: Any, name: str) -> FloatRange:
    if isinstance(value, (list, tuple)) and len(value) == 2:
        a = float(value[0])
        b = float(value[1])
        if a > b:
            raise ValueError(f"{name} 的最小值不能大于最大值")
        return a, b
    raise ValueError(f"{name} 必须为长度为 2 的数组/元组，实际为：{value!r}")


@dataclass
class RainLayer(BaseLayer):
    """雨滴后处理输入层配置。"""

    KIND = "Rain"

    max_drops: int
    radius_range_px: FloatRange
    speed_range_px: FloatRange
    edge_softness: float
    render_scale: float
    stretch_factor: float
    tail_alpha: float

    @classmethod
    def default(cls) -> "RainLayer":
        """创建一个默认配置的 RainLayer（用于新建图层）。"""

        return cls(
            name="Rain图层",
            visible=True,
            base_z=0.0,
            parallax_factor=0.0,
            rotation_factor=0.0,
            layer_type=LayerType.CUSTOM,
            max_drops=48,
            radius_range_px=(12.0, 28.0),
            speed_range_px=(120.0, 320.0),
            edge_softness=0.5,
            render_scale=1.0,
            stretch_factor=1.6,
            tail_alpha=0.25,
        )

    def required_passes(self) -> set[LayerPass]:
        return {LayerPass.POST}

    def validate(self) -> None:
        super().validate()

        if int(self.max_drops) <= 0:
            raise ValueError("max_drops 必须大于 0")

        r0, r1 = self.radius_range_px
        s0, s1 = self.speed_range_px

        if r0 <= 0 or r1 <= 0:
            raise ValueError("radius_range_px 必须为正数")
        if s0 <= 0 or s1 <= 0:
            raise ValueError("speed_range_px 必须为正数")

        _require_range(float(self.edge_softness), 0.0, 1.0, "edge_softness")
        _require_range(float(self.render_scale), 0.1, 1.0, "render_scale")
        _require_range(float(self.stretch_factor), 0.1, 10.0, "stretch_factor")
        _require_range(float(self.tail_alpha), 0.0, 1.0, "tail_alpha")

    def to_dict(self) -> dict[str, Any]:
        data = super().to_dict()
        data.update(
            {
                "max_drops": int(self.max_drops),
                "radius_range_px": [float(self.radius_range_px[0]), float(self.radius_range_px[1])],
                "speed_range_px": [float(self.speed_range_px[0]), float(self.speed_range_px[1])],
                "edge_softness": float(self.edge_softness),
                "render_scale": float(self.render_scale),
                "stretch_factor": float(self.stretch_factor),
                "tail_alpha": float(self.tail_alpha),
            }
        )
        return data

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> "RainLayer":
        """从字典反序列化。

        兼容字段命名：
            - snake_case：max_drops / radius_range_px / speed_range_px ...
            - camelCase：maxDrops / radiusRangePx / speedRangePx ...（对齐 Android 侧参数命名）

        Args:
            data: 输入字典。

        Returns:
            RainLayer: 解析后的配置对象。

        Raises:
            ValueError: 当数据类型或字段值非法时。
        """

        if not isinstance(data, dict):
            raise ValueError("RainLayer 数据必须为 dict")

        common = cls._read_common_fields(data)
        if common.get("layer_type") == LayerType.CUSTOM:
            common["layer_type"] = LayerType.CUSTOM

        def _get(snake: str, camel: str, default: Any) -> Any:
            return data.get(snake, data.get(camel, default))

        obj = cls(
            **common,
            max_drops=_as_int(_get("max_drops", "maxDrops", 48), "max_drops"),
            radius_range_px=_as_float_range(_get("radius_range_px", "radiusRangePx", [12.0, 28.0]), "radius_range_px"),
            speed_range_px=_as_float_range(_get("speed_range_px", "speedRangePx", [120.0, 320.0]), "speed_range_px"),
            edge_softness=_as_float(_get("edge_softness", "edgeSoftness", 0.5), "edge_softness"),
            render_scale=_as_float(_get("render_scale", "renderScale", 1.0), "render_scale"),
            stretch_factor=_as_float(_get("stretch_factor", "stretchFactor", 1.6), "stretch_factor"),
            tail_alpha=_as_float(_get("tail_alpha", "tailAlpha", 0.25), "tail_alpha"),
        )
        obj.validate()
        return obj
