# 开发守则（面向 AI Agent）

## 0. 适用范围与硬性语言约束

- 仅对本仓库 `PythonApplication/` 生效。
- **所有对话回复必须使用中文。**
- **所有代码注释与 docstring 必须使用中文。**
- **新增或修改 QML 注释时必须使用中文**（历史注释不要求追溯性改造，除非你正在改动同一段内容）。

## 1. 仓库现状（必须按现状工作，禁止凭空扩建）

### 1.1 已递归扫描到的目录与文件（当前仓库快照）

- 入口与业务相关：
  - `_main_.py`
  - `MyQtUI/__init__.py`
  - `MyQtUI/Backend.py`
  - `MyQtUI/editor_state.py`
  - `MyQtUI/layer_list_model.py`
  - `MyQtUI/Main.qml`
  - `MyQtUI/CustomMessageDialog.qml`
  - `MyQtUI/qmldir`
- 三栏面板与预览接入层：
  - `MyQtUI/panes/PreviewPane.qml`
  - `MyQtUI/panes/LayerManagerPane.qml`
  - `MyQtUI/panes/LayerInspectorPane.qml`
  - `MyQtUI/preview/preview_item.py`
- 核心包（与 UI 解耦的骨架）：
  - `live_wallpaper/__init__.py`
  - `live_wallpaper/layers/__init__.py`
  - `live_wallpaper/rendering/__init__.py`
  - `live_wallpaper/rendering/preview_engine.py`
  - `live_wallpaper/rendering/pipeline/__init__.py`
  - `live_wallpaper/rendering/layer_renderers/__init__.py`
- 规范/说明：
  - `AGENTS.md`
  - `CLAUDE.md`
  - `Android渲染流程.md`
  - `ui_three_panel_plan.md`
- 工具/环境/IDE 产物（默认禁止改动）：
  - `.venv/`
  - `.idea/`
  - `.serena/`
  - `PythonApplication.iml`
  - `MyQtUI/__pycache__/`

### 1.2 程序加载链路（涉及 UI 时必须遵守）

- 必须保持以下链路一致：
  - `_main_.py` 调用 `MyQtUI.show_window()`
  - `MyQtUI/__init__.py` 创建 `QQmlApplicationEngine` 并注入 contextProperty：
    - `backend`
    - `editorState`
  - `MyQtUI/__init__.py` 通过 `qmlRegisterType(PreviewItem, "MyQtUI", 1, 0, "PreviewItem")` 注册预览项
  - `MyQtUI/__init__.py` 使用 `engine.loadFromModule("MyQtUI", "Main")` 加载入口 QML
  - `MyQtUI/qmldir` 定义 QML 模块 `MyQtUI` 与入口 `Main 1.0 Main.qml`
  - `MyQtUI/Main.qml` 为主窗口，并通过 `import "panes"` 引入三栏面板

## 2. 关键文件交互规则（改一处要同步改另一处）

### 2.1 Python ↔ QML 的桥接对象约束（backend / editorState / PreviewItem）

- **必须**通过 `engine.rootContext().setContextProperty("backend", backend)` 向 QML 暴露后端对象。
- **必须**通过 `engine.rootContext().setContextProperty("editorState", editor_state)` 向 QML 暴露编辑器状态对象。
- **禁止**在 QML 中直接 import/调用 Python 模块；QML 只能通过 `backend` / `editorState` / 已注册的 QML 类型交互。
- 若你修改 `MyQtUI/Backend.py`：
  - 变更 `Signal` 名称或参数时，**必须同步**修改 `MyQtUI/Main.qml` 中的 `Connections` 处理函数。
  - 变更/新增 `Slot`、`Property` 时，**必须**同步检查所有 QML 调用点（当前主要在 `MyQtUI/Main.qml`）。
- 若你修改 `MyQtUI/editor_state.py`：
  - 变更 `Signal` 名称或参数时，**必须同步**修改三栏面板中的 `Connections`（见 `MyQtUI/panes/*.qml`）。
  - 变更/新增 `Slot`、`Property` 时，**必须**同步检查 QML 调用点与绑定点（见 `MyQtUI/Main.qml` 与 `MyQtUI/panes/*.qml`）。
- 若你修改 `MyQtUI/__init__.py`：
  - 改动 `backend` / `editorState` 的 contextProperty 名称时，**必须同步**修改所有 QML 引用（例如 `target: backend`、`appState: editorState`）。
  - 改动 `qmlRegisterType` 的 URI/版本/类型名时，**必须同步**修改 `MyQtUI/panes/PreviewPane.qml` 中的 `import MyQtUI 1.0` 与 `PreviewItem { ... }` 使用方式。

可做示例：
- 在 `Backend` 增加 `@Slot(str)` 的方法，并在 QML 中通过 `backend.xxx("...")` 调用。
- 在 `EditorState` 增加 `@Slot()` 的方法，并在 QML 中通过 `editorState.xxx()` 调用。

不可做示例：
- 把 `backend` 改名为其他 contextProperty，且不更新 QML 里 `Connections { target: backend }`。

### 2.2 新增/重命名 QML 文件的联动规则（按“如何被导入”区分）

- 若你修改/替换入口 QML：
  - 重命名/移动 `MyQtUI/Main.qml` 时，**必须同步**更新 `MyQtUI/qmldir` 中的 `Main 1.0 ...` 行。
  - 修改 QML 模块名（`module MyQtUI`）时，**必须同步**更新 `MyQtUI/__init__.py` 的 `engine.loadFromModule("MyQtUI", "Main")`。
- 若你要让某个 QML 组件能通过 `import MyQtUI 1.0` 直接使用：
  - **必须**在 `MyQtUI/qmldir` 中导出该组件（QML 文件）或在 Python 侧通过 `qmlRegisterType` 注册（Python 类型）。
  - **必须**保持导出/注册的名称与 QML 使用处一致。
- 若你在 `MyQtUI/panes/` 下新增 QML 文件，并通过 `MyQtUI/Main.qml` 的 `import "panes"` 使用：
  - **禁止**为了“统一”去改 `MyQtUI/qmldir`；该目录 import 不依赖 `qmldir`。
  - 重命名/移动 `MyQtUI/panes/*.qml` 时，**必须同步**更新所有使用该组件的 QML（通常在 `MyQtUI/Main.qml`）。

可做示例：
- 新增 `MyQtUI/panes/TimelinePane.qml` 并在 `MyQtUI/Main.qml` 中使用 `TimelinePane { ... }`（无需更新 `qmldir`）。
- 新增 `MyQtUI/SomePanel.qml` 并在 `MyQtUI/qmldir` 中添加 `SomePanel 1.0 SomePanel.qml`，随后在任意 QML 用 `import MyQtUI 1.0` 引用该组件。

不可做示例：
- 将 `PreviewItem` 的注册类型名改掉（例如改为 `PreviewCanvas`），但不更新 `MyQtUI/panes/PreviewPane.qml` 中的 `PreviewItem { ... }`。
- 把 `MyQtUI/panes/` 下的组件加入 `qmldir` 并同时保留 `import "panes"`，造成两套导入方式并行且不可控。

### 2.3 LayerListModel roles 与 QML delegate 的强绑定规则

- 若你修改 `MyQtUI/layer_list_model.py`：
  - **必须**保持 `roleNames()` 输出的 role 名称稳定（当前为：`layerId`/`name`/`type`/`baseZ`/`layerVisible`）。
  - 若你确实要改 role 名称或新增 role：
    - **必须同步**修改 `MyQtUI/panes/LayerManagerPane.qml` 的 delegate `required property ...` 声明与使用处。
    - **必须**同步检查 `EditorState` 写入到模型的字段键名（`id/name/type/base_z/visible`）与 `data()` 读取逻辑的一致性。

可做示例：
- 在 `LayerListModel.roleNames()` 中新增 `layerOpacity`，并在 `LayerManagerPane.qml` delegate 增加 `required property real layerOpacity`，同时在 `data()` 中返回对应值。

不可做示例：
- 把 `roleNames()` 里的 `layerId` 改成 `id`，但不修改 `LayerManagerPane.qml` 的 `required property int layerId`（会导致运行期绑定失败）。

### 2.4 EditorState 字段键名与面板绑定规则

- `MyQtUI/editor_state.py` 当前约定：
  - `selectedLayer` 返回字典键名使用 snake_case（例如 `base_z`），右侧面板 `MyQtUI/panes/LayerInspectorPane.qml` 直接读取 `selectedLayer.base_z`。
  - 模型 roles 中 `baseZ` 是给列表展示用的名字；`EditorState.updateSelectedLayer()` 会把 QML 侧传入的 `baseZ` 归一化为 `base_z`。
- 若你调整这些键名/归一化策略：
  - **必须同步**修改 `MyQtUI/panes/LayerInspectorPane.qml`、`MyQtUI/panes/PreviewPane.qml`、`MyQtUI/panes/LayerManagerPane.qml` 的读取/写入逻辑。

### 2.5 反射属性（getattr/setattr）与类型标注规则

- **尽量少用** `getattr` / `setattr` / `hasattr` 来实现业务层动态属性注入或动态调用；优先通过显式字段/方法表达依赖关系。
- 若某个对象会被“跨模块持有/访问”（例如 `Backend`、`EditorState`、渲染管线对象等），其关键字段必须在类中**显式声明并初始化**（即使为 `None`），同时补齐类型标注。
- 对 `QObject` 子类尤其要避免“外部用 `setattr()` 挂私有字段”作为常规模式：这会降低可维护性，也会让 QML 侧的行为更难排查。
- 只有在跨平台/跨版本 Qt API 差异时，才允许做特性探测；推荐使用：`callable(getattr(obj, "someMethod", None))`，并用中文注释说明原因与适用范围。

可做示例：
- 在 `Backend.__init__()` 中显式初始化 `self._preview_window = None`，并添加 `self._preview_window: QWindow | None` 类型标注。
- 提供明确方法（例如 `Backend.attach_preview_window(window, binder)`）而不是在外部随意挂字段。

不可做示例：
- 通过 `setattr(backend, "_preview_window", window)` 作为长期依赖入口，且 `Backend` 类中没有任何字段声明与类型标注。

## 3. 路径与跨平台规则（仅在你触及文件路径相关逻辑时适用）

- 只要你新增/修改任何“文件路径处理”代码：
  - **必须**使用 `pathlib.Path`。
  - **禁止**硬编码路径分隔符（例如 `"/"`、`"\\"`）来拼接路径。

可做示例：
- `config_path = Path(base_dir) / "config.json"`

不可做示例：
- `config_path = base_dir + "/config.json"`

## 4. OpenGL 与 `.lwp` 相关硬约束（仅当你实现相关功能时启用）

- 若你要新增着色器或渲染相关代码：
  - **必须**只使用 OpenGL ES 3.2 兼容特性子集。
  - **必须**保持着色器源码使用 ES 语法（例如 `#version 320 es` + `precision`），并在 Python 侧加载时执行版本转换与移除 `precision`。
  - **禁止**引入以下特性：立即模式（`glBegin/glEnd`）、`GL_QUADS/GL_POLYGON`、固定管线、`glDrawPixels/glCopyPixels`、双精度类型、`GL_BGR` 等。

- 若你要把预览渲染从占位实现升级为真实 OpenGL：
  - **禁止**在未验证稳定性前引入/切换到 `QQuickFramebufferObject`（仓库内已记录该方案在 macOS 上可能触发崩溃）。
  - **必须**保留当前 `MyQtUI/preview/preview_item.py` 的占位渲染路径作为 fallback，并用显式开关隔离（例如 `PreviewPane.qml` 的 `useOpenGLPreview`）。
  - **必须**将 OpenGL 资源管理与多 Pass 逻辑放在 `live_wallpaper/rendering/`，禁止塞进 `live_wallpaper/layers/` 或直接塞进 QML。

- 若你要实现/修改 `.lwp`：
  - **必须**遵循 `AGENTS.md` 定义的文件头格式：`LWPK` + `Version(uint16, BE)` + `Flags(uint16, BE)` + 可选 `IV(16B)` + `Data(ZIP)`。
  - **必须**遵循 ZIP 内典型结构：`manifest.json`、`config.json`、`textures/`、`shaders/`。
  - 在动手实现前：**必须**先在仓库内搜索是否已有 `.lwp` 相关实现；没有再新增最小必要模块。

## 5. 代码改动边界（避免无关重构）

- **禁止**仅为了“更规范”而大范围重排/重命名现有结构。
  - 例如：`CLAUDE.md` 中提到的 `src/` 结构目前并不存在，**禁止**在没有用户明确要求时照抄创建整套目录。
- 若你在某一文件中做功能改动：
  - 允许顺手修正同一段附近的明显格式问题（例如漏空格），但**禁止**全文件格式化导致 diff 过大。

## 6. 默认禁止改动清单（除非用户明确要求）

- **禁止**提交/修改以下目录与产物：
  - `.venv/`
  - `.idea/`
  - `.serena/`
  - `MyQtUI/__pycache__/`
- **禁止**修改二进制/缓存文件（例如 `.pyc`）。

## 7. 最小自检要求（本项目不要求完整测试）

- 只要你改动了 Python 代码，必须至少做到以下之一：
  - `python3 -m py_compile _main_.py MyQtUI/__init__.py MyQtUI/Backend.py MyQtUI/editor_state.py MyQtUI/layer_list_model.py MyQtUI/preview/preview_item.py live_wallpaper/rendering/preview_engine.py`
  - 或在依赖齐全时运行：`python3 _main_.py` 并确认无立即崩溃

## 8. AI 决策规则（遇到模糊需求时按此顺序行动）

- 若用户需求涉及 UI/交互：优先检查 `MyQtUI/Main.qml` 与 `MyQtUI/Backend.py` 的现有交互点（Signals/Slots/Connections）。
- 若用户需求涉及“新增组件”：优先判断组件属于哪种导入方式：
  - `MyQtUI/panes/` 下的面板组件：通过 `import "panes"` 使用，默认不改 `MyQtUI/qmldir`
  - 需要通过 `import MyQtUI 1.0` 使用的模块级组件：更新 `MyQtUI/qmldir` 或用 `qmlRegisterType`
- 若用户需求涉及“文件读写/路径”：优先在现有入口链路中以最小侵入方式加入，并使用 `pathlib.Path`。
- 若你发现规范与代码不一致：以“用户指令/AGENTS.md”优先，保持最小变更，不要发散重构。
