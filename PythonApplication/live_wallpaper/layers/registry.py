"""图层注册表。

用途：
- 将配置字典中的 type 字段映射到对应的 Layer 配置类。
- 提供统一的 from_dict 工厂方法。

注意：
- 仅注册 Android 端未弃用的图层类型。
"""

from __future__ import annotations

from typing import Any

from live_wallpaper.layers.base_layer import BaseLayer
from live_wallpaper.layers.bitmap_layer import BitmapLayer
from live_wallpaper.layers.lightning_layer import LightningLayer
from live_wallpaper.layers.rain_layer import RainLayer


LAYER_KIND_TO_CLASS: dict[str, type[BaseLayer]] = {
    BitmapLayer.KIND: BitmapLayer,
    LightningLayer.KIND: LightningLayer,
    RainLayer.KIND: RainLayer,
}


def create_default_layer(kind: str) -> BaseLayer:
    """创建指定类型的默认图层配置。

    Args:
        kind: 图层类型字符串（例如 "Bitmap"）。

    Returns:
        BaseLayer: 图层配置实例。

    Raises:
        ValueError: 当 kind 不支持时。
    """

    normalized = str(kind).strip()
    cls = LAYER_KIND_TO_CLASS.get(normalized)
    if cls is None:
        allowed = ", ".join(sorted(LAYER_KIND_TO_CLASS.keys()))
        raise ValueError(f"不支持的图层类型：{kind}，允许值：{allowed}")
    # BaseLayer 要求每个图层配置类都提供 default() 工厂方法，因此不再使用反射探测。
    return cls.default()


def layer_from_dict(data: dict[str, Any]) -> BaseLayer:
    """根据 dict 创建图层配置实例。

    Args:
        data: 反序列化后的字典（要求包含 type 字段）。

    Returns:
        BaseLayer: 图层配置实例。

    Raises:
        ValueError: 当 type 缺失或不支持时。
    """

    if not isinstance(data, dict):
        raise ValueError("图层数据必须为 dict")

    kind = str(data.get("type", "")).strip()
    if not kind:
        raise ValueError("图层数据缺失 type 字段")

    cls = LAYER_KIND_TO_CLASS.get(kind)
    if cls is None:
        allowed = ", ".join(sorted(LAYER_KIND_TO_CLASS.keys()))
        raise ValueError(f"未知图层类型：{kind}，允许值：{allowed}")

    # 各子类负责解析自己的字段
    return cls.from_dict(data)
