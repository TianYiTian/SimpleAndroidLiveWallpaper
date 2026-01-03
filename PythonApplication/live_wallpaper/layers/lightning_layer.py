"""LightningLayer 配置模型（对应 Android 端 LightningLayer）。

说明：
- 本文件仅保存“配置字段”与序列化/校验逻辑。
- Android 端 LightningLayer 使用计算着色器生成闪电并在颜色/亮度 Pass 渲染。
- 桌面端配置模型保留参数，用于编辑与后续渲染实现对接。

Android 对应文件：
- ../AndroidApplication/app/src/main/java/com/tyt/livewallpaperapplication/layer/LightningLayer.kt
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any

from live_wallpaper.layers.base_layer import BaseLayer, Color3, LayerPass, _as_color3, _as_float, _as_int, _require_range
from live_wallpaper.layers.layer_type import LayerType


@dataclass
class LightningLayer(BaseLayer):
    """全屏闪电特效图层配置。

    Android 构造参数对应（仅列配置相关部分）：
    - intensity：每次生成的闪电数量（1-5）
    - frequency：生成间隔（秒）
    - trunk_width/branch_width_scale/trunk_length_scale：几何尺度
    - branch_probability：分支概率（0-1）
    - lightning_color/glow_color：颜色
    - glow_intensity：辉光强度倍数
    - turbulence_strength：扭曲动画强度（0-1）
    - branch_count_min/max、branch_length_min/max、min_branch_segments、max_branch_depth：分支控制

    说明：
        - Android 端该图层通常总是参与 BRIGHTNESS Pass（用于 Bloom）。
        - parallax_factor/rotation_factor 在 Android 端固定为 0；桌面端仍保留字段，便于扩展。
    """

    KIND = "Lightning"

    intensity: int
    frequency: float

    trunk_width: float
    branch_width_scale: float
    trunk_length_scale: float
    branch_probability: float

    lightning_color: Color3
    glow_intensity: float
    glow_color: Color3

    turbulence_strength: float

    branch_count_min: int
    branch_count_max: int
    branch_length_min: float
    branch_length_max: float
    min_branch_segments: int
    max_branch_depth: int

    @classmethod
    def default(cls) -> "LightningLayer":
        """创建一个默认配置的 LightningLayer（用于新建图层）。"""

        return cls(
            name="Lightning图层",
            visible=True,
            base_z=-1.0,
            parallax_factor=0.0,
            rotation_factor=0.0,
            layer_type=LayerType.PARTICLE,
            intensity=2,
            frequency=2.0,
            trunk_width=0.012,
            branch_width_scale=0.5,
            trunk_length_scale=0.8,
            branch_probability=0.4,
            lightning_color=(0.7, 0.9, 1.0),
            glow_intensity=3.0,
            glow_color=(1.0, 1.0, 1.0),
            turbulence_strength=0.2,
            branch_count_min=1,
            branch_count_max=2,
            branch_length_min=0.5,
            branch_length_max=0.7,
            min_branch_segments=3,
            max_branch_depth=3,
        )

    def required_passes(self) -> set[LayerPass]:
        return {LayerPass.COLOR, LayerPass.BRIGHTNESS}

    def validate(self) -> None:
        super().validate()

        _require_range(float(self.intensity), 1.0, 5.0, "intensity")
        _require_range(float(self.frequency), 0.1, 60.0, "frequency")

        _require_range(float(self.trunk_width), 0.0001, 0.2, "trunk_width")
        _require_range(float(self.branch_width_scale), 0.0, 2.0, "branch_width_scale")
        _require_range(float(self.trunk_length_scale), 0.1, 5.0, "trunk_length_scale")
        _require_range(float(self.branch_probability), 0.0, 1.0, "branch_probability")

        _require_range(float(self.glow_intensity), 0.0, 20.0, "glow_intensity")
        _require_range(float(self.turbulence_strength), 0.0, 1.0, "turbulence_strength")

        for i, c in enumerate(self.lightning_color):
            _require_range(float(c), 0.0, 1.0, f"lightning_color[{i}]")
        for i, c in enumerate(self.glow_color):
            _require_range(float(c), 0.0, 1.0, f"glow_color[{i}]")

        if int(self.branch_count_min) < 0:
            raise ValueError("branch_count_min 不能小于 0")
        if int(self.branch_count_max) < int(self.branch_count_min):
            raise ValueError("branch_count_max 不能小于 branch_count_min")

        _require_range(float(self.branch_length_min), 0.0, 2.0, "branch_length_min")
        _require_range(float(self.branch_length_max), 0.0, 2.0, "branch_length_max")
        if float(self.branch_length_max) < float(self.branch_length_min):
            raise ValueError("branch_length_max 不能小于 branch_length_min")

        if int(self.min_branch_segments) < 1:
            raise ValueError("min_branch_segments 不能小于 1")
        if int(self.max_branch_depth) < 0:
            raise ValueError("max_branch_depth 不能小于 0")

    def to_dict(self) -> dict[str, Any]:
        data = super().to_dict()
        data.update(
            {
                "intensity": int(self.intensity),
                "frequency": float(self.frequency),
                "trunk_width": float(self.trunk_width),
                "branch_width_scale": float(self.branch_width_scale),
                "trunk_length_scale": float(self.trunk_length_scale),
                "branch_probability": float(self.branch_probability),
                "lightning_color": [
                    float(self.lightning_color[0]),
                    float(self.lightning_color[1]),
                    float(self.lightning_color[2]),
                ],
                "glow_intensity": float(self.glow_intensity),
                "glow_color": [float(self.glow_color[0]), float(self.glow_color[1]), float(self.glow_color[2])],
                "turbulence_strength": float(self.turbulence_strength),
                "branch_count_min": int(self.branch_count_min),
                "branch_count_max": int(self.branch_count_max),
                "branch_length_min": float(self.branch_length_min),
                "branch_length_max": float(self.branch_length_max),
                "min_branch_segments": int(self.min_branch_segments),
                "max_branch_depth": int(self.max_branch_depth),
            }
        )
        return data

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> "LightningLayer":
        """从字典反序列化。"""

        if not isinstance(data, dict):
            raise ValueError("LightningLayer 数据必须为 dict")

        common = cls._read_common_fields(data)
        # 若外部未提供 layer_type，则按 Android 端固定值补齐
        if common.get("layer_type") == LayerType.CUSTOM:
            common["layer_type"] = LayerType.PARTICLE

        obj = cls(
            **common,
            intensity=_as_int(data.get("intensity", 2), "intensity"),
            frequency=_as_float(data.get("frequency", 2.0), "frequency"),
            trunk_width=_as_float(data.get("trunk_width", 0.012), "trunk_width"),
            branch_width_scale=_as_float(data.get("branch_width_scale", 0.5), "branch_width_scale"),
            trunk_length_scale=_as_float(data.get("trunk_length_scale", 0.8), "trunk_length_scale"),
            branch_probability=_as_float(data.get("branch_probability", 0.4), "branch_probability"),
            lightning_color=_as_color3(data.get("lightning_color", [0.7, 0.9, 1.0]), "lightning_color"),
            glow_intensity=_as_float(data.get("glow_intensity", 3.0), "glow_intensity"),
            glow_color=_as_color3(data.get("glow_color", [1.0, 1.0, 1.0]), "glow_color"),
            turbulence_strength=_as_float(data.get("turbulence_strength", 0.2), "turbulence_strength"),
            branch_count_min=_as_int(data.get("branch_count_min", 1), "branch_count_min"),
            branch_count_max=_as_int(data.get("branch_count_max", 2), "branch_count_max"),
            branch_length_min=_as_float(data.get("branch_length_min", 0.5), "branch_length_min"),
            branch_length_max=_as_float(data.get("branch_length_max", 0.7), "branch_length_max"),
            min_branch_segments=_as_int(data.get("min_branch_segments", 3), "min_branch_segments"),
            max_branch_depth=_as_int(data.get("max_branch_depth", 3), "max_branch_depth"),
        )
        obj.validate()
        return obj
