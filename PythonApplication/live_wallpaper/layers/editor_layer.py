"""编辑器侧的图层条目结构。

说明：
- BaseLayer 表示“可序列化/可编辑”的图层配置。
- EditorLayer 在 BaseLayer 之上增加一个稳定的 layer_id，用于：
  - QML 列表的稳定主键（避免依赖 index）
  - 多选集合与主选中逻辑

注意：
- layer_id 是编辑器运行时标识，是否写入 config.json 取决于后续的序列化策略。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any

from live_wallpaper.layers.base_layer import BaseLayer


@dataclass(slots=True)
class EditorLayer:
    """编辑器侧图层条目。

    Args:
        layer_id: 稳定的图层 id。
        layer: 图层配置对象。
    """

    layer_id: int
    layer: BaseLayer

    def to_view_dict(self) -> dict[str, Any]:
        """转换为供 QML 使用的简化字典。

        Returns:
            dict[str, Any]: 包含 id/name/type/base_z/visible。
        """

        return {
            "id": int(self.layer_id),
            "name": str(self.layer.name),
            "type": str(self.layer.KIND),
            "base_z": float(self.layer.base_z),
            "visible": bool(self.layer.visible),
        }
