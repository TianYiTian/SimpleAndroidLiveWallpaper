"""图层配置模型包（领域模型层）。

本包用于放置“可序列化/可编辑”的图层配置结构。

已转换（Android 端未弃用）：
- BaseLayer（通用字段与序列化约定）
- BitmapLayer
- LightningLayer
- RainLayer

注意：
- 这里不包含 OpenGL 渲染实现，渲染相关请放在 live_wallpaper.rendering。
"""

from live_wallpaper.layers.base_layer import BaseLayer, LayerPass
from live_wallpaper.layers.bitmap_layer import BitmapLayer, BitmapSource, BitmapSourceKind, EdgeMode
from live_wallpaper.layers.editor_layer import EditorLayer
from live_wallpaper.layers.layer_type import LayerType
from live_wallpaper.layers.lightning_layer import LightningLayer
from live_wallpaper.layers.rain_layer import RainLayer
from live_wallpaper.layers.registry import create_default_layer, layer_from_dict

__all__ = [
    "BaseLayer",
    "LayerPass",
    "LayerType",
    "EditorLayer",
    "BitmapLayer",
    "BitmapSource",
    "BitmapSourceKind",
    "EdgeMode",
    "LightningLayer",
    "RainLayer",
    "create_default_layer",
    "layer_from_dict",
]
