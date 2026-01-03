"""图层类型枚举（对应 Android 端 LayerType）。

说明：
- Android 端的 LayerType 主要用于渲染器分组优化。
- 桌面端编辑器目前把它作为“图层大类标签”保存到配置中，便于后续渲染与校验。
"""

from __future__ import annotations

from enum import Enum


class LayerType(str, Enum):
    """图层类型。

    对应 Android 端：
    - CIRCLE
    - BITMAP
    - PARTICLE
    - CUSTOM
    """

    CIRCLE = "CIRCLE"
    BITMAP = "BITMAP"
    PARTICLE = "PARTICLE"
    CUSTOM = "CUSTOM"

    @classmethod
    def from_value(cls, value: str) -> "LayerType":
        """从字符串解析图层类型。

        Args:
            value: 类型字符串。

        Returns:
            LayerType: 解析后的枚举值。

        Raises:
            ValueError: 当 value 为空或无法解析时。
        """

        normalized = str(value).strip().upper()
        if not normalized:
            raise ValueError("图层类型不能为空")

        try:
            return cls(normalized)
        except ValueError as exc:
            allowed = ", ".join([t.value for t in cls])
            raise ValueError(f"未知图层类型：{value}，允许值：{allowed}") from exc
