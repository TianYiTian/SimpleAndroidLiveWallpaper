"""BitmapLayer 配置模型（对应 Android 端 BitmapLayer）。

说明：
- 本文件仅保存“配置字段”与序列化/校验逻辑。
- OpenGL 资源与渲染实现由渲染层负责。

Android 对应文件：
- ../AndroidApplication/app/src/main/java/com/tyt/livewallpaperapplication/layer/BitmapLayer.kt
"""

from __future__ import annotations

from dataclasses import dataclass
from enum import Enum
from pathlib import Path
from typing import Any

from live_wallpaper.layers.base_layer import BaseLayer, Color3, LayerPass, _as_color3, _as_float, _as_bool, _require_range
from live_wallpaper.layers.layer_type import LayerType


class EdgeMode(str, Enum):
    """边缘提取模式（对应 Android 端 EdgeMode）。"""

    SIMPLE = "SIMPLE"
    DETAILED = "DETAILED"


class BitmapSourceKind(str, Enum):
    """位图来源类型。

    说明：
        - Android 端支持 FromBitmap（无法持久化）与 FromAsset。
        - 桌面端编辑器更适合保存“可持久化”来源：文件路径/资源路径。
        - MEMORY 用于编辑器内存态，在导出 .lwp 时再落到 textures/。
    """

    FILE = "FILE"
    ASSET = "ASSET"
    MEMORY = "MEMORY"


@dataclass(frozen=True)
class BitmapSource:
    """位图来源（可序列化）。

    Args:
        kind: 来源类型。
        value: 来源值（FILE 为文件路径字符串；ASSET 为资源路径）。
    """

    kind: BitmapSourceKind
    value: str

    def to_dict(self) -> dict[str, Any]:
        """序列化为字典。"""

        return {"kind": self.kind.value, "value": self.value}

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> "BitmapSource":
        """从字典反序列化。

        Args:
            data: 字典数据。

        Returns:
            BitmapSource: 位图来源。

        Raises:
            ValueError: 数据不合法。
        """

        if not isinstance(data, dict):
            raise ValueError("bitmap_source 必须为 dict")

        kind_raw = str(data.get("kind", "")).strip().upper()
        value = str(data.get("value", "")).strip()
        if not kind_raw:
            raise ValueError("bitmap_source.kind 不能为空")
        if not value:
            raise ValueError("bitmap_source.value 不能为空")

        try:
            kind = BitmapSourceKind(kind_raw)
        except ValueError as exc:
            allowed = ", ".join([k.value for k in BitmapSourceKind])
            raise ValueError(f"未知 bitmap_source.kind：{kind_raw}，允许值：{allowed}") from exc

        return cls(kind=kind, value=value)

    @classmethod
    def from_file(cls, path: Path) -> "BitmapSource":
        """从本地文件路径构建来源。"""

        return cls(kind=BitmapSourceKind.FILE, value=str(Path(path).as_posix()))

    @classmethod
    def from_asset(cls, asset_path: str) -> "BitmapSource":
        """从资源路径构建来源（对齐 Android Assets 概念）。"""

        return cls(kind=BitmapSourceKind.ASSET, value=str(asset_path))


@dataclass
class BitmapLayer(BaseLayer):
    """位图图层配置。

    Android 构造参数对应：
    - bottom/top/left/right：NDC 空间矩形范围
    - enableEdgeGlow/edgeMode/edgeThreshold/edgeGlowIntensity：边缘辉光
    - highlightFrame/frameWidth/frameColor/frameGlowIntensity/frameOutside：边框高亮

    说明：
        - 本类默认参与 COLOR Pass。
        - 当 enable_edge_glow 或 highlight_frame 为真时，额外参与 BRIGHTNESS Pass。
    """

    KIND = "Bitmap"

    bitmap_source: BitmapSource | None

    bottom: float
    top: float
    left: float
    right: float

    enable_edge_glow: bool
    edge_mode: EdgeMode
    edge_threshold: float
    edge_glow_intensity: float

    highlight_frame: bool
    frame_width: float
    frame_color: Color3
    frame_glow_intensity: float
    frame_outside: bool

    @classmethod
    def default(cls) -> "BitmapLayer":
        """创建一个默认配置的 BitmapLayer（用于新建图层）。"""

        return cls(
            name="Bitmap图层",
            visible=True,
            base_z=0.0,
            parallax_factor=0.0,
            rotation_factor=0.0,
            layer_type=LayerType.BITMAP,
            bitmap_source=None,
            bottom=-1.0,
            top=1.0,
            left=-1.0,
            right=1.0,
            enable_edge_glow=False,
            edge_mode=EdgeMode.DETAILED,
            edge_threshold=0.1,
            edge_glow_intensity=1.0,
            highlight_frame=False,
            frame_width=0.02,
            frame_color=(1.0, 1.0, 1.0),
            frame_glow_intensity=1.5,
            frame_outside=False,
        )

    def required_passes(self) -> set[LayerPass]:
        passes: set[LayerPass] = {LayerPass.COLOR}
        if bool(self.enable_edge_glow) or bool(self.highlight_frame):
            passes.add(LayerPass.BRIGHTNESS)
        return passes

    def validate(self) -> None:
        super().validate()

        _require_range(float(self.bottom), -1.0, 1.0, "bottom")
        _require_range(float(self.top), -1.0, 1.0, "top")
        _require_range(float(self.left), -1.0, 1.0, "left")
        _require_range(float(self.right), -1.0, 1.0, "right")

        if self.bottom >= self.top:
            raise ValueError("bottom 必须小于 top")
        if self.left >= self.right:
            raise ValueError("left 必须小于 right")

        _require_range(float(self.edge_threshold), 0.0, 1.0, "edge_threshold")
        _require_range(float(self.edge_glow_intensity), 0.0, 2.0, "edge_glow_intensity")
        _require_range(float(self.frame_width), 0.0, 0.5, "frame_width")

        for i, c in enumerate(self.frame_color):
            _require_range(float(c), 0.0, 1.0, f"frame_color[{i}]")

        if self.bitmap_source is not None:
            if not isinstance(self.bitmap_source, BitmapSource):
                raise ValueError("bitmap_source 类型不正确")
            if self.bitmap_source.kind == BitmapSourceKind.FILE:
                path = Path(self.bitmap_source.value)
                if not str(path).strip():
                    raise ValueError("bitmap_source 文件路径为空")
            if self.bitmap_source.kind == BitmapSourceKind.MEMORY:
                if not str(self.bitmap_source.value).strip():
                    raise ValueError("bitmap_source 内存键为空")

    def to_dict(self) -> dict[str, Any]:
        data = super().to_dict()
        data.update(
            {
                "bitmap_source": self.bitmap_source.to_dict() if self.bitmap_source else None,
                "bottom": float(self.bottom),
                "top": float(self.top),
                "left": float(self.left),
                "right": float(self.right),
                "enable_edge_glow": bool(self.enable_edge_glow),
                "edge_mode": self.edge_mode.value,
                "edge_threshold": float(self.edge_threshold),
                "edge_glow_intensity": float(self.edge_glow_intensity),
                "highlight_frame": bool(self.highlight_frame),
                "frame_width": float(self.frame_width),
                "frame_color": [float(self.frame_color[0]), float(self.frame_color[1]), float(self.frame_color[2])],
                "frame_glow_intensity": float(self.frame_glow_intensity),
                "frame_outside": bool(self.frame_outside),
            }
        )
        return data

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> "BitmapLayer":
        """从字典反序列化。"""

        if not isinstance(data, dict):
            raise ValueError("BitmapLayer 数据必须为 dict")

        common = cls._read_common_fields(data)

        bitmap_source_raw = data.get("bitmap_source")
        bitmap_source = BitmapSource.from_dict(bitmap_source_raw) if isinstance(bitmap_source_raw, dict) else None

        edge_mode_raw = str(data.get("edge_mode", EdgeMode.DETAILED.value)).strip().upper()
        edge_mode = EdgeMode(edge_mode_raw)

        frame_color = (1.0, 1.0, 1.0)
        if data.get("frame_color") is not None:
            frame_color = _as_color3(data.get("frame_color"), "frame_color")

        obj = cls(
            **common,
            bitmap_source=bitmap_source,
            bottom=_as_float(data.get("bottom", -1.0), "bottom"),
            top=_as_float(data.get("top", 1.0), "top"),
            left=_as_float(data.get("left", -1.0), "left"),
            right=_as_float(data.get("right", 1.0), "right"),
            enable_edge_glow=_as_bool(data.get("enable_edge_glow", False)),
            edge_mode=edge_mode,
            edge_threshold=_as_float(data.get("edge_threshold", 0.1), "edge_threshold"),
            edge_glow_intensity=_as_float(data.get("edge_glow_intensity", 1.0), "edge_glow_intensity"),
            highlight_frame=_as_bool(data.get("highlight_frame", False)),
            frame_width=_as_float(data.get("frame_width", 0.02), "frame_width"),
            frame_color=frame_color,
            frame_glow_intensity=_as_float(data.get("frame_glow_intensity", 1.5), "frame_glow_intensity"),
            frame_outside=_as_bool(data.get("frame_outside", False)),
        )
        obj.validate()
        return obj
