"""预览渲染模块（Qt Quick 接入层）。

本包用于放置与 Qt Quick 场景图直接交互的预览组件，例如：
- 基于 Qt Quick 的预览项

说明：
- 该层属于 UI 接入层，会依赖 PySide6/Qt。
- 真实的渲染管线与图层渲染实现建议放在独立的核心包中（例如 live_wallpaper.rendering）。
- 可使用 LayerManager 在 Python 侧维护图层列表并下发到 C++。
"""

from MyQtUI.preview.layer_manager import LayerManager
