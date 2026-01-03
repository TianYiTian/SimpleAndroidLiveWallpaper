"""图层渲染实现模块。

说明：
- 渲染实现与配置模型分离：配置在 live_wallpaper.layers，渲染在 live_wallpaper.rendering。
- 当前实现为桌面端预览版，优先保证稳定性。

已支持：
- LightningRenderer：CPU 生成闪电段
- BitmapRenderer：位图加载 + 边缘辉光/边框高亮的预览近似
- RainRenderer：CPU 维护雨滴实体并输出 NDC 预览几何
"""

from live_wallpaper.rendering.layer_renderers.bitmap_renderer import BitmapFrame, BitmapRenderer
from live_wallpaper.rendering.layer_renderers.lightning_renderer import LightningGeometry, LightningRenderer
from live_wallpaper.rendering.layer_renderers.rain_renderer import RainDropFrame, RainRenderer

__all__ = [
    "BitmapFrame",
    "BitmapRenderer",
    "LightningGeometry",
    "LightningRenderer",
    "RainDropFrame",
    "RainRenderer",
]
