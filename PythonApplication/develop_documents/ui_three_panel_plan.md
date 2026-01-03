# QML 三栏主界面规划（可复用）

本文档用于记录 LiveWallpaperEditor 桌面端（PythonApplication）最外层 UI 的结构规划与通信约定，便于后续迭代时保持一致。

## 1. 总体目标

- 主窗口横向三等分：
  - 左侧：预览区域（未来接 OpenGL 多 Pass 渲染）
  - 中间：图层（Layer）列表与管理（添加/删除/选择/多选，后续支持排序拖拽）
  - 右侧：选中图层的属性编辑（后续按类型动态表单）
- 三个区域应可独立扩展，避免单文件膨胀。
- 面板之间不直接互调，通过共享状态对象完成通信。

## 2. 当前落地结构（已实现）

### 2.1 QML 文件

- `MyQtUI/Main.qml`
  - 使用 `SplitView` 组装三个面板
  - 通过 `appState` 依赖注入传递共享状态对象（QML 侧名为 `editorState`）

- `MyQtUI/panes/PreviewPane.qml`
  - 预览面板（已接入 PreviewItem 的 SceneGraph 预览渲染；占位文案后续可移除）
  - 展示多选信息：已选数量、已选名称列表
  - 监听状态信号（预留触发渲染刷新）

- `MyQtUI/panes/LayerManagerPane.qml`
  - 图层列表与添加/删除/选择
  - 图层类型下拉框只提供未弃用类型：Bitmap/Rain/Lightning
  - 增加 baseZ 列展示
  - 支持多选：勾选多少，预览展示多少
  - 仍维护“主选中”用于右侧属性编辑

- `MyQtUI/panes/LayerInspectorPane.qml`
  - 属性编辑（当前最小字段：name/visible/baseZ，baseZ 已支持编辑并触发排序）
  - 支持多选时提示：右侧只编辑主选中图层

### 2.2 Python 侧状态与模型

- `MyQtUI/editor_state.py`
  - `EditorState(QObject)`：QML 三栏的单一状态源（Single Source of Truth）
  - 维护：多选集合（selectedLayerIds）与主选中（selectedLayer）
  - **关键实现**：EditorState 与 LayerListModel 共享同一份底层数据列表（`EditorLayer` 列表），避免双份数据

- `MyQtUI/layer_list_model.py`
  - `LayerListModel(QAbstractListModel)`：图层列表模型
  - 支持更新各类型图层的特有字段（通过配置 dict merge + from_dict 校验重建）
  - 默认按 baseZ 从大到小排序（降序）
  - 数据结构使用 `live_wallpaper.layers.EditorLayer`（`layer_id + BaseLayer`）作为共享条目

- `live_wallpaper/layers/`
  - 图层配置模型层（不含渲染实现）
  - 已转换（Android 端未弃用）：`BitmapLayer` / `RainLayer` / `LightningLayer`
  - `registry.create_default_layer(kind)`：用于按类型创建默认图层配置

### 2.3 启动入口与上下文对象

- `MyQtUI/__init__.py`
  - 强制 Qt Quick 图形后端为 OpenGL（为后续渲染预览做准备）
  - 向 QML 暴露：
    - `backend`：保留现有日志/消息弹窗
    - `editorState`：三栏共享状态对象，负责图层增删改选

## 3. 面板间通信约定（强约束）

### 3.1 禁止的通信方式

- 禁止 `PreviewPane` 直接调用 `LayerManagerPane` 或 `LayerInspectorPane` 的方法。
- 禁止在 QML 内维护第二份“真实图层数据”（例如在 QML 里再放一个 ListModel 当主数据源）。
- 禁止在 delegate 内强依赖 `index` 作为稳定标识（在部分 QML 组合/版本下可能出现 `ReferenceError: index is not defined`）。
  - 推荐做法：用 `layerId` 作为稳定主键，需要行号时通过 `editorState.rowForLayerId(layerId)` 映射到当前排序后的行号。

### 3.2 推荐的通信方式

统一通过 `EditorState` 的 `Signals/Slots/Properties`：

- 多选集合（用于预览展示）
  - `selectedLayerIds`：多选 id 列表
  - `selectedLayerCount`：多选数量
  - `selectedLayerNames`：多选名称列表（用于预览展示文本）

- 主选中（用于属性编辑与列表高亮）
  - `selectedLayerIndex`：主选中在当前排序后的行号
  - `selectedLayer`：主选中图层数据（QVariantMap，包含完整配置字段 + id）

- 典型调用路径
  - 中间面板：
    - `addLayer(type)` / `removeSelectedLayer()`
    - `selectLayerByIndex(index)`（设置主选中，并确保加入多选集合）
    - `toggleLayerSelectionById(layerId, checked)`（勾选/取消勾选多选集合）
  - 右侧面板：
    - 读取 `selectedLayer`
    - 调用 `updateSelectedLayer({...})`
  - 左侧预览：
    - 读取 `selectedLayerIds/selectedLayerNames`
    - 监听 `layersChanged/selectedLayerChanged/selectedLayerIdsChanged/layerDataChanged`

## 4. 图层排序约定（强约束）

- 默认按 `baseZ` 从大到小排序（降序）。
- 排序应由 Python 侧模型保证（LayerListModel 内部重排），QML 不做二次排序。

## 5. 渲染对齐 Android 渲染流程（逐步落地）

参考 `Android渲染流程.md`，桌面端预览建议对齐以下接口形态：

- 生命周期（概念一致，具体实现随渲染接入方式调整）：
  - initialize：创建渲染资源
  - on_surface_size_changed：创建/重建中间缓冲
  - render（每帧）：执行多 Pass

- 多 Pass 管线（概念对齐）：
  - Color Pass：所有图层
  - Brightness Pass：仅需要辉光的图层（Lightning/Bitmap 边缘等）
  - Post Pass：仅需要后处理输入的图层（Rain 等）

### 5.1 当前实现状态（重要）

- 已实现：
  - 预览主循环（定时刷新，UI 线程采样 EditorState 快照）
  - LightningLayer：CPU 预览生成与绘制（字段与 Android 配置对齐）
  - BitmapLayer：位图加载与绘制（left/right/bottom/top），以及边缘辉光/边框高亮的预览近似实现（字段与 Android 配置对齐）
  - RainLayer：CPU 预览维护雨滴实体（对齐 Android 更新逻辑与像素参数），以点状/拖尾点方式做可视化近似（便于验证 Post Pass 链路）
- 当前绘制方式：
  - 为保证稳定性，预览区使用 Qt Quick SceneGraph 节点绘制：
    - 位图：`QSGSimpleTextureNode`
    - 闪电/雨滴/边框等叠加：`QSGSimpleRectNode`
  - 原因：在当前 PySide6/Qt/Python 组合下，直接使用 `QQuickFramebufferObject` / `QSGGeometryNode` 方案可能触发崩溃（SIGSEGV）。

### 5.2 关键注意事项：默认 FBO 不一定是 0

- Android Wallpaper 场景下默认 FBO 可能不是 0。
- Qt Quick 场景同样可能使用内部 FBO 做合成，因此默认 FBO 也不应假设为 0。
- 后续实现 Bloom/Post 时，需要在每帧记录并恢复系统默认 FBO（避免黑屏/输出到错误目标）。

## 6. 下一步任务建议（按里程碑）

1. 已完成：baseZ 可编辑（Inspector 支持修改 baseZ，并触发列表按 baseZ 重排与主选中同步）。
2. 多选操作：提供“全选/清空/反选”，以及批量操作（例如批量可见性）。
3. Inspector 动态表单：按 `type`（Bitmap/Rain/Lightning）决定显示哪些参数，支持校验与撤销/重做。
4. 预览渲染挂载：优先选择稳定的 Qt Quick SceneGraph 节点渲染方式，先跑通单色/简单几何，再接多 Pass。
5. 将 UI 操作映射到配置文件结构（为 `.lwp` 的 `config.json` 做准备）。
