"""编辑器状态模块。

本模块提供 EditorState(QObject)，作为 QML 三个面板之间的单一状态源（Single Source of Truth）。

关键设计：
- EditorState 与 LayerListModel 共享同一份底层数据列表（EditorLayer 列表），避免双份数据。
- QML 侧仍只接触“用于展示的字典副本”（selectedLayer / LayerListModel roles），
  不直接操作 BaseLayer 配置对象。

后续扩展方向：
- 将 live_wallpaper.layers 的配置序列化到 .lwp 的 config.json。
- 在 Inspector 按图层类型动态生成参数表单。
- 预览渲染层读取 EditorState 的“快照”，驱动多 Pass 管线。
"""

from __future__ import annotations

import io
import json
import os
import uuid
import zipfile
from datetime import datetime
from pathlib import Path
from typing import Any

from PySide6.QtCore import QObject, Property, Signal, Slot, QUrl
from PySide6.QtGui import QImage
from PySide6.QtNetwork import QNetworkAccessManager, QNetworkReply, QNetworkRequest

from live_wallpaper.layers import BaseLayer, EditorLayer, create_default_layer, layer_from_dict

from MyQtUI.layer_list_model import LayerListModel


class EditorState(QObject):
    """编辑器共享状态对象。"""

    # baseZ 的可用范围与 UI/渲染端保持一致（避免新增图层默认值越界）。
    _BASE_Z_MIN: float = -20.0
    _BASE_Z_MAX: float = -0.1
    _BASE_Z_STEP: float = -1.0

    layersChanged = Signal()
    selectedLayerIndexChanged = Signal()
    selectedLayerChanged = Signal()
    selectedLayerIdsChanged = Signal()
    layerDataChanged = Signal(int, list)
    bitmapDownloadFinished = Signal(bool, str, str)

    def __init__(self, parent: QObject | None = None) -> None:
        super().__init__(parent)

        # 单一数据源：图层条目列表（模型与状态共享同一份引用）
        self._layers: list[EditorLayer] = []
        self._layer_model: LayerListModel = LayerListModel(self._layers, self)

        self._selected_layer_ids: list[int] = []
        self._primary_selected_layer_id: int = -1

        self._next_layer_id: int = 1
        # 新增图层默认从 -1.0 往远处递减。
        self._next_base_z: float = -1.0

        self._network_manager: QNetworkAccessManager = QNetworkAccessManager(self)
        self._pending_bitmap_replies: dict[QNetworkReply, str] = {}
        self._bitmap_memory: dict[str, bytes] = {}
        self._bitmap_name_hints: dict[str, str] = {}

        # 初始化默认图层，便于验证 UI 联动与排序。
        self._init_default_layers()

    def _init_default_layers(self) -> None:
        """初始化默认图层配置。"""

        defaults: list[dict[str, Any]] = [
            {
                "type": "Lightning",
                "base_z": -1.0,
                "intensity": 1,
                "frequency": 1.0,
                "trunk_width": 0.002,
                "branch_probability": 0.2,
                "lightning_color": [0.6, 0.8, 1.0],
                "glow_intensity": 5.0,
                "turbulence_strength": 0.5,
                "branch_width_scale": 0.5,
                "glow_color": [0.6, 0.8, 1.0],
                "trunk_length_scale": 0.7,
            },
            {
                "type": "Rain",
                "base_z": -0.5,
                "max_drops": 24,
                "radius_range_px": [10.0, 20.0],
                "speed_range_px": [100.0, 220.0],
                "edge_softness": 0.5,
                "render_scale": 0.5,
            },
        ]

        for data in defaults:
            self._add_layer_from_dict(data)

    def _clamp_base_z(self, value: float) -> float:
        """将 base_z 限制在可用范围内。"""

        return max(self._BASE_Z_MIN, min(self._BASE_Z_MAX, float(value)))

    @staticmethod
    def _make_memory_key(name_hint: str, default_suffix: str) -> str:
        """生成内存图片的逻辑路径键。"""

        suffix = Path(name_hint).suffix or default_suffix
        return f"textures/embedded/bitmap_{uuid.uuid4().hex}{suffix}"

    def _store_bitmap_bytes(self, data: bytes, name_hint: str) -> str:
        """保存图片字节到内存并返回键。"""

        key = self._make_memory_key(name_hint, ".png")
        self._bitmap_memory[key] = bytes(data)
        self._bitmap_name_hints[key] = str(name_hint)
        return key

    @staticmethod
    def _project_root() -> Path:
        """获取项目根目录。"""

        return Path(__file__).resolve().parents[1]

    def _lwp_key_path(self) -> Path:
        """获取 LWP 密钥文件路径。"""

        return self._project_root() / "lwp.key"

    def _load_lwp_key(self, *, create_if_missing: bool) -> bytes:
        """读取或生成 LWP 密钥。

        Args:
            create_if_missing: 不存在时是否生成。

        Returns:
            bytes: 32 字节密钥。

        Raises:
            ValueError: 密钥读取/格式错误。
        """

        key_path = self._lwp_key_path()
        if not key_path.exists():
            if not create_if_missing:
                raise ValueError("密钥文件不存在。")
            raw_key = os.urandom(32)
            try:
                key_path.write_text(raw_key.hex(), encoding="utf-8")
            except OSError as exc:
                raise ValueError("写入密钥文件失败。") from exc
            return raw_key

        try:
            raw = key_path.read_bytes()
        except OSError as exc:
            raise ValueError("读取密钥文件失败。") from exc

        text = raw.strip()
        if len(text) == 64:
            try:
                return bytes.fromhex(text.decode("utf-8"))
            except Exception as exc:  # noqa: BLE001
                raise ValueError("密钥文件不是有效的 hex。") from exc
        if len(text) == 32:
            return bytes(text)

        raise ValueError("密钥长度不正确（需要 32 字节或 64 位 hex）。")

    @staticmethod
    def _require_crypto() -> tuple[Any, Any, Any, Any]:
        """按需导入加密依赖。

        Returns:
            tuple: padding, Cipher, algorithms, modes

        Raises:
            ValueError: 当依赖缺失时。
        """

        try:
            from cryptography.hazmat.primitives import padding  # type: ignore
            from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes  # type: ignore
        except Exception as exc:  # noqa: BLE001
            raise ValueError("缺少加密依赖 cryptography，请先安装。") from exc
        return padding, Cipher, algorithms, modes

    @staticmethod
    def _encrypt_lwp_payload(data: bytes, key: bytes) -> tuple[bytes, bytes]:
        """使用 AES-256-CBC 加密 ZIP 数据。"""

        padding, Cipher, algorithms, modes = EditorState._require_crypto()
        iv = os.urandom(16)
        padder = padding.PKCS7(128).padder()
        padded = padder.update(data) + padder.finalize()
        cipher = Cipher(algorithms.AES(key), modes.CBC(iv))
        encryptor = cipher.encryptor()
        encrypted = encryptor.update(padded) + encryptor.finalize()
        return iv, encrypted

    @staticmethod
    def _decrypt_lwp_payload(data: bytes, key: bytes, iv: bytes) -> bytes:
        """使用 AES-256-CBC 解密 ZIP 数据。"""

        padding, Cipher, algorithms, modes = EditorState._require_crypto()
        cipher = Cipher(algorithms.AES(key), modes.CBC(iv))
        decryptor = cipher.decryptor()
        padded = decryptor.update(data) + decryptor.finalize()
        unpadder = padding.PKCS7(128).unpadder()
        return unpadder.update(padded) + unpadder.finalize()

    @staticmethod
    def _normalize_texture_path(path_text: str, fallback_name: str) -> str:
        """规范化纹理路径，确保落在 textures/ 下。"""

        text = str(path_text).replace("\\", "/").lstrip("/")
        if not text.startswith("textures/"):
            name = Path(text).name or fallback_name
            text = f"textures/embedded/{name}"
        return text

    def _unique_texture_path(self, textures: dict[str, bytes], desired: str) -> str:
        """确保纹理路径唯一。"""

        if desired not in textures:
            return desired

        base = Path(desired)
        stem = base.stem or "bitmap"
        suffix = base.suffix or ".png"
        folder = base.parent.as_posix()
        candidate = f"{folder}/{stem}_{uuid.uuid4().hex}{suffix}"
        return candidate

    def _build_lwp_payload(self) -> tuple[dict[str, Any], dict[str, bytes], str]:
        """构建 LWP 的配置与纹理数据。"""

        textures: dict[str, bytes] = {}
        layers_payload: list[dict[str, Any]] = []

        for entry in self._layers:
            layer_dict = entry.layer.to_dict()
            layer_type = str(layer_dict.get("type", ""))
            if layer_type == "Bitmap":
                bitmap_source = layer_dict.get("bitmap_source")
                if isinstance(bitmap_source, dict):
                    kind = str(bitmap_source.get("kind", "")).strip().upper()
                    value = str(bitmap_source.get("value", "")).strip()

                    if kind == "MEMORY":
                        if not value:
                            return {}, {}, "Bitmap 图层缺少内存键。"
                        data = self._bitmap_memory.get(value)
                        if data is None:
                            return {}, {}, f"Bitmap 图层内存数据缺失：{value}"
                        dest = self._normalize_texture_path(value, Path(value).name or "bitmap.png")
                        dest = self._unique_texture_path(textures, dest)
                        textures[dest] = data
                        layer_dict["bitmap_source"] = {"kind": "FILE", "value": dest}
                    elif kind in ("FILE", "ASSET"):
                        if not value:
                            return {}, {}, "Bitmap 图层缺少文件路径。"
                        src_path = Path(value)
                        if not src_path.is_absolute():
                            src_path = (Path.cwd() / src_path).resolve()
                        if not src_path.exists():
                            return {}, {}, f"Bitmap 文件不存在：{value}"
                        try:
                            data = src_path.read_bytes()
                        except OSError:
                            return {}, {}, f"读取 Bitmap 文件失败：{value}"
                        dest = self._normalize_texture_path(value, src_path.name or "bitmap.png")
                        dest = self._unique_texture_path(textures, dest)
                        textures[dest] = data
                        layer_dict["bitmap_source"] = {"kind": "FILE", "value": dest}

            layers_payload.append(layer_dict)

        manifest = {
            "version": 1,
            "generator": "LiveWallpaperEditor",
            "created_at": datetime.utcnow().isoformat() + "Z",
        }
        config = {"layers": layers_payload}
        payload = {"manifest": manifest, "config": config}
        return payload, textures, ""

    def _replace_layers(self, layers: list[BaseLayer]) -> None:
        """替换当前图层数据。"""

        entries: list[EditorLayer] = []
        next_layer_id = 1
        for layer in layers:
            entries.append(EditorLayer(layer_id=next_layer_id, layer=layer))
            next_layer_id += 1

        entries.sort(key=lambda x: (float(x.layer.base_z), int(x.layer_id)), reverse=True)

        self._layer_model.reset_layers(entries)

        self._selected_layer_ids = []
        if entries:
            primary_id = entries[0].layer_id
            self._primary_selected_layer_id = primary_id
            # 打开后默认全选，符合“选中多少预览多少”的交互预期。
            self._selected_layer_ids = [entry.layer_id for entry in entries]
        else:
            self._primary_selected_layer_id = -1

        self._next_layer_id = next_layer_id
        if entries:
            min_base_z = min(float(entry.layer.base_z) for entry in entries)
            self._next_base_z = min_base_z + self._BASE_Z_STEP
        else:
            self._next_base_z = -1.0

        self.layersChanged.emit()
        self.selectedLayerIdsChanged.emit()
        self.selectedLayerIndexChanged.emit()
        self.selectedLayerChanged.emit()

    def _add_layer_from_dict(self, data: dict[str, Any]) -> int:
        """根据配置字典创建并插入图层。"""

        try:
            layer = layer_from_dict(data)
        except ValueError:
            return -1

        return self._add_layer_entry(layer)

    def _add_layer_entry(self, layer: BaseLayer) -> int:
        """插入图层条目并更新选择状态。"""

        layer_id = self._next_layer_id
        self._next_layer_id += 1

        entry = EditorLayer(layer_id=layer_id, layer=layer)
        self._layer_model.add_layer(entry)

        self._set_primary_selected_layer_id(layer_id)
        self._add_to_selection_if_needed(layer_id)
        return layer_id

    @Property(QObject, constant=True)
    def layerModel(self) -> LayerListModel:  # noqa: N802
        """获取图层列表模型。"""

        return self._layer_model

    @Property(int, notify=layersChanged)
    def layerCount(self) -> int:  # noqa: N802
        """获取图层数量（便于 QML 展示）。"""

        return self._layer_model.get_layer_count()

    @Property("QVariantList", notify=selectedLayerIdsChanged)
    def selectedLayerIds(self) -> list[int]:  # noqa: N802
        """获取当前多选图层 id 列表（按内部顺序返回副本）。"""

        return list(self._selected_layer_ids)

    @Property(int, notify=selectedLayerIdsChanged)
    def selectedLayerCount(self) -> int:  # noqa: N802
        """获取当前多选数量。"""

        return len(self._selected_layer_ids)

    @Property("QStringList", notify=selectedLayerIdsChanged)
    def selectedLayerNames(self) -> list[str]:  # noqa: N802
        """获取当前多选图层名称列表（用于预览展示）。"""

        names: list[str] = []
        for layer_id in self._selected_layer_ids:
            row = self._layer_model.find_row_by_id(layer_id)
            layer = self._layer_model.get_layer_at(row) if row >= 0 else None
            if layer and "name" in layer:
                names.append(str(layer["name"]))
        return names

    @Property(int, notify=selectedLayerIndexChanged)
    def selectedLayerIndex(self) -> int:  # noqa: N802
        """获取主选中图层所在行号。"""

        if self._primary_selected_layer_id < 0:
            return -1
        return self._layer_model.find_row_by_id(self._primary_selected_layer_id)

    @Property("QVariantMap", notify=selectedLayerChanged)
    def selectedLayer(self) -> dict[str, Any] | None:  # noqa: N802
        """获取主选中图层数据（字典副本）。"""

        row = self.selectedLayerIndex
        if row < 0:
            return None
        return self._layer_model.get_layer_at(row)

    def _build_preview_layer_snapshot(self, data: dict[str, Any]) -> dict[str, Any] | None:
        """将编辑器图层数据转换为预览渲染所需的字典格式。"""

        if not isinstance(data, dict):
            return None

        if not bool(data.get("visible", True)):
            return None

        layer_type_raw = str(data.get("type", "")).strip()
        if not layer_type_raw:
            return None

        layer_type = layer_type_raw.lower()

        def _pick(keys: list[str], default: Any) -> Any:
            for key in keys:
                if key in data and data[key] is not None:
                    return data[key]
            return default

        def _as_float(value: Any, default: float) -> float:
            try:
                return float(value)
            except Exception:
                return float(default)

        def _as_int(value: Any, default: int) -> int:
            try:
                return int(value)
            except Exception:
                return int(default)

        result: dict[str, Any] = {
            "id": int(data.get("id", -1)) if "id" in data else -1,
            "type": layer_type,
            "baseZ": _as_float(_pick(["baseZ", "base_z"], -1.0), -1.0),
            "parallaxFactor": _as_float(_pick(["parallaxFactor", "parallax_factor"], 0.0), 0.0),
            "rotationFactor": _as_float(_pick(["rotationFactor", "rotation_factor"], 0.0), 0.0),
        }

        if layer_type == "bitmap":
            if "texture_id" in data or "textureId" in data:
                result["texture_id"] = _as_int(_pick(["texture_id", "textureId"], 0), 0)
            result["left"] = _as_float(_pick(["left"], -1.0), -1.0)
            result["right"] = _as_float(_pick(["right"], 1.0), 1.0)
            result["bottom"] = _as_float(_pick(["bottom"], -1.0), -1.0)
            result["top"] = _as_float(_pick(["top"], 1.0), 1.0)
            result["enableEdgeGlow"] = bool(_pick(["enableEdgeGlow", "enable_edge_glow"], False))

            edge_mode_raw = _pick(["edgeMode", "edge_mode"], 1)
            if isinstance(edge_mode_raw, str):
                result["edgeMode"] = 0 if edge_mode_raw.strip().upper() == "SIMPLE" else 1
            else:
                result["edgeMode"] = _as_int(edge_mode_raw, 1)

            result["edgeThreshold"] = _as_float(_pick(["edgeThreshold", "edge_threshold"], 0.1), 0.1)
            result["edgeGlowIntensity"] = _as_float(
                _pick(["edgeGlowIntensity", "edge_glow_intensity"], 1.0), 1.0
            )
            result["highlightFrame"] = bool(_pick(["highlightFrame", "highlight_frame"], False))
            result["frameWidth"] = _as_float(_pick(["frameWidth", "frame_width"], 0.02), 0.02)
            result["frameGlowIntensity"] = _as_float(
                _pick(["frameGlowIntensity", "frame_glow_intensity"], 1.5), 1.5
            )
            result["frameOutside"] = bool(_pick(["frameOutside", "frame_outside"], False))

            frame_color = _pick(["frame_color", "frameColor"], None)
            if isinstance(frame_color, (list, tuple)) and len(frame_color) >= 3:
                result["frameColorR"] = _as_float(frame_color[0], 1.0)
                result["frameColorG"] = _as_float(frame_color[1], 1.0)
                result["frameColorB"] = _as_float(frame_color[2], 1.0)
            else:
                result["frameColorR"] = _as_float(_pick(["frameColorR", "frame_color_r"], 1.0), 1.0)
                result["frameColorG"] = _as_float(_pick(["frameColorG", "frame_color_g"], 1.0), 1.0)
                result["frameColorB"] = _as_float(_pick(["frameColorB", "frame_color_b"], 1.0), 1.0)

            bitmap_source = data.get("bitmap_source")
            if isinstance(bitmap_source, dict):
                kind = str(bitmap_source.get("kind", "")).strip().upper()
                if kind == "MEMORY":
                    key = str(bitmap_source.get("value", "")).strip()
                    if key:
                        memory = self._bitmap_memory.get(key)
                        if memory is not None:
                            result["bitmap_bytes"] = memory
                            result["bitmap_bytes_key"] = key

        elif layer_type == "lightning":
            result["intensity"] = _as_int(_pick(["intensity"], 2), 2)
            result["frequency"] = _as_float(_pick(["frequency"], 2.0), 2.0)
            result["trunkWidth"] = _as_float(_pick(["trunkWidth", "trunk_width"], 0.012), 0.012)
            result["branchProbability"] = _as_float(
                _pick(["branchProbability", "branch_probability"], 0.4), 0.4
            )
            result["glowIntensity"] = _as_float(_pick(["glowIntensity", "glow_intensity"], 3.0), 3.0)
            result["turbulenceStrength"] = _as_float(
                _pick(["turbulenceStrength", "turbulence_strength"], 0.2), 0.2
            )
            result["branchWidthScale"] = _as_float(
                _pick(["branchWidthScale", "branch_width_scale"], 0.5), 0.5
            )
            result["trunkLengthScale"] = _as_float(
                _pick(["trunkLengthScale", "trunk_length_scale"], 0.8), 0.8
            )

            lightning_color = _pick(["lightning_color", "lightningColor"], None)
            if isinstance(lightning_color, (list, tuple)) and len(lightning_color) >= 3:
                result["lightningColorR"] = _as_float(lightning_color[0], 0.7)
                result["lightningColorG"] = _as_float(lightning_color[1], 0.9)
                result["lightningColorB"] = _as_float(lightning_color[2], 1.0)
            else:
                result["lightningColorR"] = _as_float(
                    _pick(["lightningColorR", "lightning_color_r"], 0.7), 0.7
                )
                result["lightningColorG"] = _as_float(
                    _pick(["lightningColorG", "lightning_color_g"], 0.9), 0.9
                )
                result["lightningColorB"] = _as_float(
                    _pick(["lightningColorB", "lightning_color_b"], 1.0), 1.0
                )

            glow_color = _pick(["glow_color", "glowColor"], None)
            if isinstance(glow_color, (list, tuple)) and len(glow_color) >= 3:
                result["glowColorR"] = _as_float(glow_color[0], 1.0)
                result["glowColorG"] = _as_float(glow_color[1], 1.0)
                result["glowColorB"] = _as_float(glow_color[2], 1.0)
            else:
                result["glowColorR"] = _as_float(_pick(["glowColorR", "glow_color_r"], 1.0), 1.0)
                result["glowColorG"] = _as_float(_pick(["glowColorG", "glow_color_g"], 1.0), 1.0)
                result["glowColorB"] = _as_float(_pick(["glowColorB", "glow_color_b"], 1.0), 1.0)

        elif layer_type == "rain":
            result["maxDrops"] = _as_int(_pick(["maxDrops", "max_drops"], 48), 48)

            radius_range = _pick(["radius_range_px", "radiusRangePx"], None)
            if isinstance(radius_range, (list, tuple)) and len(radius_range) >= 2:
                result["radiusMinPx"] = _as_float(radius_range[0], 12.0)
                result["radiusMaxPx"] = _as_float(radius_range[1], 28.0)
            else:
                result["radiusMinPx"] = _as_float(_pick(["radiusMinPx"], 12.0), 12.0)
                result["radiusMaxPx"] = _as_float(_pick(["radiusMaxPx"], 28.0), 28.0)

            speed_range = _pick(["speed_range_px", "speedRangePx"], None)
            if isinstance(speed_range, (list, tuple)) and len(speed_range) >= 2:
                result["speedMinPx"] = _as_float(speed_range[0], 120.0)
                result["speedMaxPx"] = _as_float(speed_range[1], 320.0)
            else:
                result["speedMinPx"] = _as_float(_pick(["speedMinPx"], 120.0), 120.0)
                result["speedMaxPx"] = _as_float(_pick(["speedMaxPx"], 320.0), 320.0)

            result["edgeSoftness"] = _as_float(_pick(["edgeSoftness", "edge_softness"], 0.5), 0.5)
            result["renderScale"] = _as_float(_pick(["renderScale", "render_scale"], 1.0), 1.0)
            result["stretch"] = _as_float(_pick(["stretch", "stretchFactor", "stretch_factor"], 1.6), 1.6)
            result["tailAlpha"] = _as_float(_pick(["tailAlpha", "tail_alpha"], 0.25), 0.25)

        return result

    def get_preview_layers_snapshot(self) -> list[dict[str, Any]]:
        """获取用于预览渲染的图层快照（Python 内部接口）。

        说明：
            - 该接口用于 PreviewItem/PreviewEngine 每帧读取一份“纯 dict 快照”。
            - 不暴露给 QML（避免 QML 侧依赖内部结构）。
            - 只返回当前多选集合中的图层（符合“选中多少预览多少”的交互约定）。
            - 会将编辑器内部字段转换为预览渲染所需的命名与结构。

        Returns:
            list[dict[str, Any]]: 图层配置快照列表（已转换为预览渲染需要的字段）。
        """

        snapshot: list[dict[str, Any]] = []
        for layer_id in self._selected_layer_ids:
            row = self._layer_model.find_row_by_id(layer_id)
            data = self._layer_model.get_layer_at(row) if row >= 0 else None
            if data:
                converted = self._build_preview_layer_snapshot(dict(data))
                if converted:
                    snapshot.append(converted)
        return snapshot

    @Slot(str, result=int)
    def addLayer(self, layer_type: str) -> int:  # noqa: N802
        """新增一个图层。

        Args:
            layer_type: 图层类型字符串（例如 "Bitmap" / "Rain" / "Lightning"）。

        Returns:
            int: 新增图层的 id；失败返回 -1。
        """

        try:
            layer = create_default_layer(layer_type)
        except ValueError:
            # 只允许未弃用的图层类型；未知类型直接拒绝（避免生成不可控的数据）。
            return -1

        layer_id = self._next_layer_id
        self._next_layer_id += 1

        base_z = self._clamp_base_z(self._next_base_z)
        self._next_base_z = base_z + self._BASE_Z_STEP

        layer.name = f"{layer.KIND}图层{layer_id}"
        layer.base_z = float(base_z)
        layer.visible = True

        entry = EditorLayer(layer_id=layer_id, layer=layer)
        self._layer_model.add_layer(entry)

        # 新增图层：默认纳入多选集合，并设置为主选中。
        self._set_primary_selected_layer_id(layer_id)
        self._add_to_selection_if_needed(layer_id)

        self.layersChanged.emit()
        return layer_id

    @Slot(str, result=str)
    def saveLwp(self, path: str) -> str:  # noqa: N802
        """保存为 .lwp 文件。

        Args:
            path: 目标文件路径。

        Returns:
            str: 错误信息；成功为空字符串。
        """

        target = Path(str(path).strip())
        if not str(target):
            return "保存路径为空。"
        if target.suffix.lower() != ".lwp":
            target = target.with_suffix(".lwp")

        payload, textures, error = self._build_lwp_payload()
        if error:
            return error

        buffer = io.BytesIO()
        try:
            try:
                manifest_text = json.dumps(payload["manifest"], ensure_ascii=False, indent=2)
                config_text = json.dumps(payload["config"], ensure_ascii=False, indent=2)
                print("[LWP] manifest.json\n" + manifest_text)
                print("[LWP] config.json\n" + config_text)
            except Exception:
                pass
            with zipfile.ZipFile(buffer, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                manifest = payload["manifest"]
                config = payload["config"]
                zf.writestr("manifest.json", json.dumps(manifest, ensure_ascii=False, indent=2))
                zf.writestr("config.json", json.dumps(config, ensure_ascii=False, indent=2))
                for path_in_zip, data in textures.items():
                    zf.writestr(path_in_zip, data)
        except Exception:
            return "写入 ZIP 失败。"

        zip_bytes = buffer.getvalue()
        try:
            key = self._load_lwp_key(create_if_missing=True)
        except ValueError as exc:
            return str(exc)

        try:
            iv, encrypted = self._encrypt_lwp_payload(zip_bytes, key)
        except ValueError as exc:
            return str(exc)
        except Exception:
            return "加密 LWP 失败。"

        header = b"LWPK" + (1).to_bytes(2, "big") + (1).to_bytes(2, "big") + iv
        try:
            target.write_bytes(header + encrypted)
        except OSError:
            return "写入文件失败。"

        return ""

    @Slot(str, result=str)
    def loadLwp(self, path: str) -> str:  # noqa: N802
        """读取 .lwp 文件并替换当前图层。

        Args:
            path: .lwp 文件路径。

        Returns:
            str: 错误信息；成功为空字符串。
        """

        source = Path(str(path).strip())
        if not source.exists():
            return "文件不存在。"

        try:
            raw = source.read_bytes()
        except OSError:
            return "读取文件失败。"

        if len(raw) < 8:
            return "文件格式不正确。"

        if raw[:4] != b"LWPK":
            return "文件头不正确。"

        version = int.from_bytes(raw[4:6], "big")
        flags = int.from_bytes(raw[6:8], "big")
        if version != 1:
            return f"不支持的版本：{version}"
        if flags & 0x1:
            if len(raw) < 24:
                return "加密头长度不正确。"
            iv = raw[8:24]
            encrypted = raw[24:]
            try:
                key = self._load_lwp_key(create_if_missing=False)
            except ValueError as exc:
                return str(exc)
            try:
                zip_bytes = self._decrypt_lwp_payload(encrypted, key, iv)
            except ValueError as exc:
                return str(exc)
            except Exception:
                return "解密失败，请检查密钥文件。"
        else:
            zip_bytes = raw[8:]
        try:
            with zipfile.ZipFile(io.BytesIO(zip_bytes), "r") as zf:
                if "manifest.json" in zf.namelist():
                    try:
                        manifest_data = json.loads(zf.read("manifest.json"))
                        print("[LWP] manifest.json\n" + json.dumps(manifest_data, ensure_ascii=False, indent=2))
                    except Exception:
                        pass
                if "config.json" not in zf.namelist():
                    return "缺少 config.json。"
                config = json.loads(zf.read("config.json"))
                try:
                    print("[LWP] config.json\n" + json.dumps(config, ensure_ascii=False, indent=2))
                except Exception:
                    pass

                if isinstance(config, dict):
                    layers_data = config.get("layers", [])
                elif isinstance(config, list):
                    layers_data = config
                else:
                    return "config.json 格式不正确。"

                if not isinstance(layers_data, list):
                    return "config.json.layers 格式不正确。"

                self._bitmap_memory.clear()
                self._bitmap_name_hints.clear()

                layers: list[BaseLayer] = []
                for item in layers_data:
                    if not isinstance(item, dict):
                        return "图层数据格式不正确。"

                    layer_dict = dict(item)
                    if str(layer_dict.get("type", "")) == "Bitmap":
                        bitmap_source = layer_dict.get("bitmap_source")
                        if isinstance(bitmap_source, dict):
                            kind = str(bitmap_source.get("kind", "")).strip().upper()
                            value = str(bitmap_source.get("value", "")).strip()
                            if kind in ("FILE", "ASSET") and value:
                                path_in_zip = value.replace("\\", "/").lstrip("/")
                                if path_in_zip in zf.namelist():
                                    data = zf.read(path_in_zip)
                                    if data:
                                        key = path_in_zip
                                        self._bitmap_memory[key] = data
                                        self._bitmap_name_hints[key] = Path(path_in_zip).name
                                        layer_dict["bitmap_source"] = {"kind": "MEMORY", "value": key}

                    layer = layer_from_dict(layer_dict)
                    layers.append(layer)

        except zipfile.BadZipFile:
            return "ZIP 内容损坏。"
        except ValueError as exc:
            return f"图层数据解析失败：{exc}"
        except Exception:
            return "读取 LWP 失败。"

        self._replace_layers(layers)
        return ""

    @Slot(str, result=str)
    def importBitmapFromLocal(self, path: str) -> str:  # noqa: N802
        """导入本地图片到内存。

        Args:
            path: 本地图片路径。

        Returns:
            str: 内存图片键；失败时返回空字符串。
        """

        raw = Path(str(path).strip())
        if not raw.exists() or not raw.is_file():
            return ""

        try:
            data = raw.read_bytes()
        except OSError:
            return ""

        image = QImage()
        if not image.loadFromData(data):
            return ""

        return self._store_bitmap_bytes(data, raw.name)

    @Slot(str)
    def requestBitmapDownload(self, url: str) -> None:  # noqa: N802
        """从网络异步下载图片。

        Args:
            url: 图片链接（仅支持 http/https）。
        """

        url_text = str(url).strip()
        if not url_text:
            self.bitmapDownloadFinished.emit(False, "", "图片链接为空。")
            return

        qurl = QUrl(url_text)
        if not qurl.isValid() or qurl.scheme() not in ("http", "https"):
            self.bitmapDownloadFinished.emit(False, "", "图片链接格式不正确。")
            return

        request = QNetworkRequest(qurl)
        request.setHeader(QNetworkRequest.UserAgentHeader, "LiveWallpaperEditor/1.0")
        reply = self._network_manager.get(request)
        self._pending_bitmap_replies[reply] = Path(qurl.path()).name or "download.png"
        reply.finished.connect(lambda: self._handle_bitmap_download_finished(reply))

    def _handle_bitmap_download_finished(self, reply: QNetworkReply) -> None:
        name_hint = self._pending_bitmap_replies.pop(reply, "")
        if reply.error() != QNetworkReply.NetworkError.NoError:
            message = reply.errorString() or "网络请求失败。"
            reply.deleteLater()
            self.bitmapDownloadFinished.emit(False, "", f"下载失败：{message}")
            return

        data = bytes(reply.readAll())
        reply.deleteLater()
        if not data:
            self.bitmapDownloadFinished.emit(False, "", "下载内容为空。")
            return

        image = QImage()
        if not image.loadFromData(data):
            self.bitmapDownloadFinished.emit(False, "", "下载内容不是有效图片。")
            return

        key = self._store_bitmap_bytes(data, name_hint)
        self.bitmapDownloadFinished.emit(True, key, "")

    @Slot()
    def removeSelectedLayer(self) -> None:  # noqa: N802
        """删除主选中图层。"""

        if self._primary_selected_layer_id < 0:
            return

        layer_id = int(self._primary_selected_layer_id)
        removed = self._layer_model.remove_layer_by_id(layer_id)
        if not removed:
            return

        if layer_id in self._selected_layer_ids:
            self._selected_layer_ids.remove(layer_id)
            self.selectedLayerIdsChanged.emit()

        # 删除后：优先保持已有多选中的一个为主选中，否则清空。
        new_primary_id = self._selected_layer_ids[0] if self._selected_layer_ids else -1
        self._set_primary_selected_layer_id(new_primary_id)

        self.layersChanged.emit()

    @Slot(int)
    def selectLayerByIndex(self, index: int) -> None:  # noqa: N802
        """按行号设置主选中，并确保该图层进入多选集合。"""

        if index < 0:
            self._set_primary_selected_layer_id(-1)
            return

        layer = self._layer_model.get_layer_at(index)
        if not layer or "id" not in layer:
            self._set_primary_selected_layer_id(-1)
            return

        layer_id = int(layer["id"])
        self._set_primary_selected_layer_id(layer_id)
        self._add_to_selection_if_needed(layer_id)

    @Slot(int, bool)
    def toggleLayerSelectionById(self, layer_id: int, selected: bool) -> None:  # noqa: N802
        """切换指定图层是否被选中（多选集合）。"""

        layer_id = int(layer_id)

        if selected:
            if layer_id not in self._selected_layer_ids:
                self._selected_layer_ids.append(layer_id)
                self.selectedLayerIdsChanged.emit()

            # 勾选意味着用户关注该层：如没有主选中，则把它设为主选中。
            if self._primary_selected_layer_id < 0:
                self._set_primary_selected_layer_id(layer_id)
            return

        if layer_id in self._selected_layer_ids:
            self._selected_layer_ids.remove(layer_id)
            self.selectedLayerIdsChanged.emit()

        # 若移除的是主选中，则尝试选择剩余中的一个。
        if self._primary_selected_layer_id == layer_id:
            new_primary_id = self._selected_layer_ids[0] if self._selected_layer_ids else -1
            self._set_primary_selected_layer_id(new_primary_id)

    @Slot("QVariantMap")
    def updateSelectedLayer(self, changes: dict[str, Any]) -> None:  # noqa: N802
        """更新主选中图层字段。"""

        if self._primary_selected_layer_id < 0:
            return

        if not changes:
            return

        layer_id = int(self._primary_selected_layer_id)
        normalized_changes = dict(changes)

        # 兼容 QML 侧传入 baseZ（驼峰），统一落到 base_z。
        if "baseZ" in normalized_changes and "base_z" not in normalized_changes:
            normalized_changes["base_z"] = normalized_changes.pop("baseZ")

        updated = self._layer_model.update_layer_by_id(layer_id, normalized_changes)
        if not updated:
            return

        self.layerDataChanged.emit(layer_id, list(normalized_changes.keys()))
        self.selectedLayerChanged.emit()

        # 名称变化会影响预览展示的 selectedLayerNames。
        if "name" in normalized_changes:
            self.selectedLayerIdsChanged.emit()

        # base_z 变化可能触发重排，主选中的 index 也会变化。
        if "base_z" in normalized_changes:
            self.layersChanged.emit()
            self.selectedLayerIndexChanged.emit()

    @Slot(int, result=int)
    def rowForLayerId(self, layer_id: int) -> int:  # noqa: N802
        """根据图层 id 获取其在当前排序后的行号。"""

        return self._layer_model.find_row_by_id(int(layer_id))

    @Slot()
    def resetPreview(self) -> None:  # noqa: N802
        """重置预览（占位实现）。"""

        self.layerDataChanged.emit(-1, ["preview_reset"])

    def _set_primary_selected_layer_id(self, layer_id: int) -> None:
        layer_id = int(layer_id)

        if layer_id == self._primary_selected_layer_id:
            return

        self._primary_selected_layer_id = layer_id
        self.selectedLayerIndexChanged.emit()
        self.selectedLayerChanged.emit()

    def _add_to_selection_if_needed(self, layer_id: int) -> None:
        layer_id = int(layer_id)
        if layer_id in self._selected_layer_ids:
            return
        self._selected_layer_ids.append(layer_id)
        self.selectedLayerIdsChanged.emit()
