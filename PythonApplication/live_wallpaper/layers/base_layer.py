"""图层配置基类（桌面端编辑器模型层）。

本模块用于承载“可编辑/可序列化”的图层配置数据。

设计原则：
- 本层不包含 OpenGL 资源与 draw 接口，渲染应放在 live_wallpaper.rendering。
- 提供稳定的序列化结构（dict），用于写入 .lwp 的 config.json。
"""

from __future__ import annotations

from abc import ABC, abstractmethod
from dataclasses import dataclass
from enum import Enum
from typing import Any, ClassVar, Iterable, Self

from live_wallpaper.layers.layer_type import LayerType


class LayerPass(str, Enum):
    """渲染 Pass 类型（与 Android 多 Pass 管线对齐）。"""

    COLOR = "COLOR"
    BRIGHTNESS = "BRIGHTNESS"
    POST = "POST"


Color3 = tuple[float, float, float]


def _require_range(value: float, min_value: float, max_value: float, name: str) -> None:
    if value < min_value or value > max_value:
        raise ValueError(f"{name} 超出范围：{value}，允许范围：[{min_value}, {max_value}]")


def _require_non_empty(value: str, name: str) -> None:
    if not str(value).strip():
        raise ValueError(f"{name} 不能为空")


def _as_float(value: Any, name: str) -> float:
    try:
        return float(value)
    except Exception as exc:  # noqa: BLE001
        raise ValueError(f"{name} 必须为数字，实际为：{value!r}") from exc


def _as_int(value: Any, name: str) -> int:
    try:
        return int(value)
    except Exception as exc:  # noqa: BLE001
        raise ValueError(f"{name} 必须为整数，实际为：{value!r}") from exc


def _as_bool(value: Any) -> bool:
    return bool(value)


def _as_color3(value: Any, name: str) -> Color3:
    """把输入解析为 RGB 三元组（0-1 浮点）。"""

    if isinstance(value, (list, tuple)) and len(value) == 3:
        r, g, b = value
        color = (float(r), float(g), float(b))
        for i, c in enumerate(color):
            _require_range(c, 0.0, 1.0, f"{name}[{i}]")
        return color

    raise ValueError(f"{name} 必须为长度为 3 的数组/元组，实际为：{value!r}")


@dataclass
class BaseLayer(ABC):
    """图层配置基类。

    字段说明：
    - base_z/parallax_factor/rotation_factor 对应 Android 端 BaseLayer 的同名字段。
    - name/visible 属于编辑器侧的通用字段。

    子类需要提供：
    - KIND：用于序列化的类型字符串（例如 "Bitmap"）。
    - layer_type：对齐 Android 端 LayerType。
    """

    KIND: ClassVar[str]

    name: str
    visible: bool

    base_z: float
    parallax_factor: float
    rotation_factor: float

    layer_type: LayerType

    @classmethod
    @abstractmethod
    def default(cls) -> Self:
        """创建一个默认配置对象（用于“新建图层”）。

        Returns:
            Self: 默认配置对象。
        """

        raise NotImplementedError

    @classmethod
    @abstractmethod
    def from_dict(cls, data: dict[str, Any]) -> Self:
        """从 dict 反序列化配置对象。

        Args:
            data: 输入字典（通常来自 config.json 解析结果）。

        Returns:
            Self: 解析后的配置对象。

        Raises:
            ValueError: 当数据类型或字段值非法时。
        """

        raise NotImplementedError

    def validate(self) -> None:
        """校验配置字段。

        Raises:
            ValueError: 当任一字段非法时。
        """

        _require_non_empty(self.name, "name")
        _ = self.visible

        # Android 端 baseZ 常用负值表示“离相机更远”，这里不强制范围，仅保证是数字。
        _ = float(self.base_z)

        # 视差与旋转系数在 Android 端没有硬范围，这里仅保证是数字。
        _ = float(self.parallax_factor)
        _ = float(self.rotation_factor)

        if not isinstance(self.layer_type, LayerType):
            raise ValueError("layer_type 必须为 LayerType")

    def required_passes(self) -> set[LayerPass]:
        """返回该图层在渲染管线中需要参与的 Pass。

        Returns:
            set[LayerPass]: Pass 集合。
        """

        return {LayerPass.COLOR}

    def to_dict(self) -> dict[str, Any]:
        """序列化为可写入 config.json 的字典。

        Returns:
            dict[str, Any]: 序列化结果。
        """

        self.validate()
        return {
            "type": self.KIND,
            "name": self.name,
            "visible": bool(self.visible),
            "base_z": float(self.base_z),
            "parallax_factor": float(self.parallax_factor),
            "rotation_factor": float(self.rotation_factor),
            "layer_type": self.layer_type.value,
        }

    @classmethod
    def _read_common_fields(cls, data: dict[str, Any]) -> dict[str, Any]:
        """读取通用字段（供子类 from_dict 使用）。

        Args:
            data: 输入字典。

        Returns:
            dict[str, Any]: 通用字段。

        Raises:
            ValueError: 当字段缺失或类型不正确时。
        """

        name = str(data.get("name", "")).strip() or f"{cls.KIND}图层"
        visible = _as_bool(data.get("visible", True))

        # 兼容外部输入：baseZ/base_z
        base_z = _as_float(data.get("base_z", data.get("baseZ", 0.0)), "base_z")
        parallax_factor = _as_float(data.get("parallax_factor", data.get("parallaxFactor", 0.0)), "parallax_factor")
        rotation_factor = _as_float(data.get("rotation_factor", data.get("rotationFactor", 0.0)), "rotation_factor")

        layer_type_value = data.get("layer_type", data.get("layerType", None))
        # 兼容旧数据：如果未提供 layer_type，则先按 CUSTOM 处理。
        # 说明：EditorState 早期仅存储 type/name/visible/base_z 等字段。
        if layer_type_value is None:
            layer_type = LayerType.CUSTOM
        else:
            layer_type = LayerType.from_value(str(layer_type_value))

        return {
            "name": name,
            "visible": visible,
            "base_z": base_z,
            "parallax_factor": parallax_factor,
            "rotation_factor": rotation_factor,
            "layer_type": layer_type,
        }


def validate_unique_layer_names(layers: Iterable[BaseLayer]) -> None:
    """校验图层名称是否唯一（可选工具函数）。

    Args:
        layers: 图层列表。

    Raises:
        ValueError: 当存在重复名称时。
    """

    seen: set[str] = set()
    for layer in layers:
        if layer.name in seen:
            raise ValueError(f"图层名称重复：{layer.name}")
        seen.add(layer.name)
