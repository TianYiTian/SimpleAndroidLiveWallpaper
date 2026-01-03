"""图层列表模型模块。

本模块提供一个可被 QML 直接使用的图层列表模型（QAbstractListModel）。

设计目标：
- 作为图层列表的单一数据源，供中间“图层管理面板”展示、排序与选择。
- 默认按 baseZ 从大到小排序（降序）。

关键约束：
- LayerListModel 与 EditorState 共享同一份底层数据列表（EditorLayer 列表），避免维护两套数据。
- roles 名称需要保持稳定，避免 QML 侧绑定频繁修改。
"""

from __future__ import annotations

import re
from typing import Any

from PySide6.QtCore import QAbstractListModel, QByteArray, QModelIndex, QObject, Qt

from live_wallpaper.layers import BaseLayer
from live_wallpaper.layers.editor_layer import EditorLayer
from live_wallpaper.layers.registry import layer_from_dict


def _camel_to_snake(name: str) -> str:
    """将驼峰命名转换为 snake_case。

    Args:
        name: 输入字段名。

    Returns:
        str: snake_case 字段名。
    """

    text = str(name)
    text = re.sub(r"([a-z0-9])([A-Z])", r"\1_\2", text)
    return text.lower()


class LayerListModel(QAbstractListModel):
    """图层列表模型。

    该模型持有一份 EditorLayer 列表的引用，并通过 roles 暴露给 QML。

    Roles:
        - layerId: 图层唯一标识（int）
        - name: 图层名称（str）
        - type: 图层类型（str）
        - baseZ: 图层基础 Z（float），用于排序与渲染层级
        - layerVisible: 是否可见（bool）

    注意：
        - get_layer_at() 会返回“完整配置字典 + id”，用于右侧 Inspector 展示/编辑。
    """

    ROLE_ID = Qt.ItemDataRole.UserRole + 1
    ROLE_NAME = Qt.ItemDataRole.UserRole + 2
    ROLE_TYPE = Qt.ItemDataRole.UserRole + 3
    ROLE_BASE_Z = Qt.ItemDataRole.UserRole + 4
    ROLE_LAYER_VISIBLE = Qt.ItemDataRole.UserRole + 5

    def __init__(self, layers: list[EditorLayer] | None = None, parent: QObject | None = None) -> None:
        super().__init__(parent)
        # 关键：保存引用，不复制。
        self._layers: list[EditorLayer] = layers if layers is not None else []

    def rowCount(self, parent: QModelIndex = QModelIndex()) -> int:  # noqa: N802
        if parent.isValid():
            return 0
        return len(self._layers)

    def data(self, index: QModelIndex, role: int = Qt.ItemDataRole.DisplayRole) -> Any:  # noqa: N802
        if not index.isValid():
            return None

        row = index.row()
        if row < 0 or row >= len(self._layers):
            return None

        entry = self._layers[row]
        layer = entry.layer

        if role in (Qt.ItemDataRole.DisplayRole, self.ROLE_NAME):
            return layer.name
        if role == self.ROLE_ID:
            return entry.layer_id
        if role == self.ROLE_TYPE:
            return layer.KIND
        if role == self.ROLE_BASE_Z:
            return layer.base_z
        if role == self.ROLE_LAYER_VISIBLE:
            return layer.visible

        return None

    def roleNames(self) -> dict[int, QByteArray]:  # noqa: N802
        return {
            self.ROLE_ID: QByteArray(b"layerId"),
            self.ROLE_NAME: QByteArray(b"name"),
            self.ROLE_TYPE: QByteArray(b"type"),
            self.ROLE_BASE_Z: QByteArray(b"baseZ"),
            self.ROLE_LAYER_VISIBLE: QByteArray(b"layerVisible"),
        }

    def get_layer_count(self) -> int:
        """获取图层数量。"""

        return len(self._layers)

    def get_layer_at(self, row: int) -> dict[str, Any] | None:
        """按行号获取图层数据（返回副本）。

        Returns:
            dict[str, Any] | None:
                - 返回包含完整配置字段的字典（BaseLayer.to_dict()）
                - 额外补充 id 字段（编辑器运行时 id）
        """

        if row < 0 or row >= len(self._layers):
            return None

        entry = self._layers[row]
        data = dict(entry.layer.to_dict())
        data["id"] = int(entry.layer_id)
        return data

    def find_row_by_id(self, layer_id: int) -> int:
        """按 id 查找图层所在行号。"""

        target_id = int(layer_id)
        for i, entry in enumerate(self._layers):
            if int(entry.layer_id) == target_id:
                return i
        return -1

    def sort_by_base_z_desc(self) -> None:
        """按 baseZ 从大到小排序（降序）。"""

        self.beginResetModel()
        self._layers.sort(key=lambda x: (float(x.layer.base_z), int(x.layer_id)), reverse=True)
        self.endResetModel()

    def add_layer(self, entry: EditorLayer) -> int:
        """新增图层条目。

        Args:
            entry: 图层条目。

        Returns:
            int: 新增图层在排序后的行号。
        """

        self.beginResetModel()
        self._layers.append(entry)
        self._layers.sort(key=lambda x: (float(x.layer.base_z), int(x.layer_id)), reverse=True)
        self.endResetModel()
        return self.find_row_by_id(entry.layer_id)

    def reset_layers(self, layers: list[EditorLayer]) -> None:
        """重置图层列表。

        Args:
            layers: 新的图层条目列表。
        """

        self.beginResetModel()
        self._layers.clear()
        self._layers.extend(layers)
        self.endResetModel()

    def remove_layer_by_id(self, layer_id: int) -> bool:
        """按 id 删除图层。"""

        row = self.find_row_by_id(layer_id)
        if row < 0:
            return False

        self.beginResetModel()
        self._layers.pop(row)
        self.endResetModel()
        return True

    def get_layer_config_by_id(self, layer_id: int) -> BaseLayer | None:
        """获取指定 id 对应的图层配置对象（返回引用）。"""

        row = self.find_row_by_id(layer_id)
        if row < 0:
            return None
        return self._layers[row].layer

    def update_layer_by_id(self, layer_id: int, changes: dict[str, Any]) -> bool:
        """按 id 更新图层字段。

        设计策略：
        - 通过「旧 layer.to_dict() + merge changes + layer_from_dict()」重建新对象并替换。
        - 优点：
          - 字段解析/类型转换复用各 Layer 的 from_dict 实现
          - 校验逻辑集中在配置模型层
          - 支持不同图层类型的特有字段更新

        Args:
            layer_id: 图层 id。
            changes: 变更字段。

        Returns:
            bool: 是否更新成功。
        """

        if not changes:
            return False

        row = self.find_row_by_id(layer_id)
        if row < 0:
            return False

        entry = self._layers[row]
        old_layer = entry.layer

        try:
            merged: dict[str, Any] = dict(old_layer.to_dict())
        except ValueError:
            # 理论上不会发生：模型内的 layer 应始终合法。
            return False

        normalized_changes: dict[str, Any] = {}
        for key, value in changes.items():
            if key == "type":
                normalized_changes["type"] = str(value)
                continue
            normalized_changes[_camel_to_snake(str(key))] = value

        merged.update(normalized_changes)

        # 重建新对象（包含校验）
        try:
            new_layer = layer_from_dict(merged)
        except ValueError:
            return False

        base_z_changed = float(new_layer.base_z) != float(old_layer.base_z)
        type_changed = str(new_layer.KIND) != str(old_layer.KIND)

        entry.layer = new_layer

        if base_z_changed:
            self.sort_by_base_z_desc()
            return True

        model_index = self.index(row, 0)
        roles: list[int] = []
        if "name" in normalized_changes:
            roles.append(self.ROLE_NAME)
        if "visible" in normalized_changes:
            roles.append(self.ROLE_LAYER_VISIBLE)
        if "base_z" in normalized_changes:
            roles.append(self.ROLE_BASE_Z)
        if type_changed:
            roles.append(self.ROLE_TYPE)

        self.dataChanged.emit(model_index, model_index, roles)
        return True
