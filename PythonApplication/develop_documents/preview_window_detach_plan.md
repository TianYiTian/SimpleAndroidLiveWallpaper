# 独立预览窗口（QOpenGLWindow）联动方案计划

## 1. 背景与目标

### 背景
当前桌面端预览由 Qt Quick SceneGraph（`PreviewItem`）近似绘制，无法像 Android(EGL) 那样完全掌控：
- 上下文/交换链
- 多 Pass（Color/Brightness/Blur/Post）FBO 管线顺序
- 颜色空间/混合/格式等一致性关键点

### 目标
- 新增一个独立预览窗口：使用 `QOpenGLWindow`（自持 `QOpenGLContext`），渲染流程由我们完全控制。
- 预览窗口与主 QML 窗口绑定联动：
  - 固定尝试贴在主窗左侧
  - 当贴不下时允许不贴边（clamp 到屏幕可用区域即可）
  - 主窗最小化/隐藏时预览窗隐藏
  - 主窗全屏时预览窗尽量跟随并允许覆盖
  - 仅 `raise` 不抢焦点（不主动 requestActivate）
- 尺寸规则：预览窗宽度 = 主窗宽度 * 1/2，高度 = 主窗高度（后续可参数化）

### 非目标（本阶段不做）
- 不追求在 QML `Item` 树中“真嵌入”预览窗（避免原生子窗口与 scenegraph 混合带来的跨平台风险）
- 不在本阶段实现完整 Bloom/Blur/Post 的 GPU 管线细节（先搭好上下文、主循环、联动、占位渲染；后续迭代再补齐）

## 2. 现状与约束

- 主窗口为 `MyQtUI/Main.qml` 的 `ApplicationWindow`，Python 侧通过 `QQmlApplicationEngine.loadFromModule` 加载。
- Qt Quick 已强制使用 OpenGL 3.2 Core Profile（见 `MyQtUI/__init__.py`）。
- 仓库规则：
  - 禁止在未验证稳定性前引入/切换到 `QQuickFramebufferObject`
  - 必须保留 `MyQtUI/preview/preview_item.py` 的占位渲染路径作为 fallback（可通过开关隔离）

## 3. 方案概述

### 3.1 窗口联动器（核心）
新增一个 Python 侧联动器对象，绑定：
- `main_window`：QML 根对象（`QQuickWindow`/`QWindow`）
- `preview_window`：`QOpenGLWindow`

职责：
- 监听主窗 move/resize/state/screen/visibility 变化
- 计算目标几何并设置预览窗
- 根据主窗可见性/最小化状态隐藏或显示预览窗
- 主窗激活时对预览窗执行 `raise`（不抢焦点）

### 3.2 预览窗放置策略（贴左 + clamp）
- 期望贴左目标：
  - x = main.x - preview.width - gap
  - y = main.y
  - w = main.width * 0.5
  - h = main.height
- 再 clamp 到 `main.screen().availableGeometry()`：
  - x = clamp(x, avail.left, avail.right - w)
  - y = clamp(y, avail.top, avail.bottom - h)
- 全屏时仍按同一规则计算；因为主窗占满屏幕，clamp 后通常会落到屏幕左侧并覆盖主窗。

### 3.3 可见性同步策略
- 主窗 minimized 或 visible=false：`preview.hide()`
- 主窗 normal/maximized/fullscreen 且 visible=true：`preview.show()` + `sync_geometry()` + `preview.raise()`

### 3.4 全屏“尽量跟随”策略（容错）
- 在 `WindowStateChange`（进入/退出全屏）时：
  - 立即 schedule 一次 `sync`
  - 再延迟 schedule 一次 `sync`（例如 100~200ms），提高 macOS Spaces 切换期间同步成功率

## 4. 代码改动范围（文件级）

### 4.1 新增文件
- `MyQtUI/preview/preview_gl_window.py`
  - 定义 `PreviewGLWindow(QOpenGLWindow)`：包含占位渲染与未来管线接入口
- `MyQtUI/preview/window_binding.py`
  - 定义 `PreviewWindowBinder(QObject)`：负责事件过滤、节流、同步逻辑

### 4.2 修改文件
- `MyQtUI/__init__.py`
  - 在 QML 加载成功后获取主窗口引用（engine.rootObjects()[0]）
  - 创建 `PreviewGLWindow`，设置 transient parent（尽量同 Space）
  - 创建 `PreviewWindowBinder` 并启用
  - 绑定 app 退出时关闭预览窗
- `MyQtUI/Main.qml`
  - 把三栏拆为两栏（移除 `PreviewPane`）
  - `LayerManagerPane` 与 `LayerInspectorPane` 各占主窗 1/2 宽度
  - （可选）在菜单加“显示/隐藏预览窗”的入口（通过 backend/editorState 暴露 slot 或 signal）

- `MyQtUI/panes/PreviewPane.qml`
  - 若 Main.qml 移除该面板，可不再引用；保留文件但不影响运行
  - 或改为提示文本（可选）

### 4.3 兼容/回退
- 保留现有 `PreviewItem`（SceneGraph 预览）代码不删除
- 预览窗渲染未完成前，`PreviewGLWindow` 先做占位渲染（例如清屏 + 简单几何），确保窗口与联动稳定

## 5. 实施步骤（按依赖顺序）

1) 读取现有主窗对象并确认类型（`QQuickWindow/QWindow`），梳理其 windowState/可见性变化路径。
2) 新增 `PreviewGLWindow`（占位渲染、未来接入点、中文 docstring）。
3) 新增 `PreviewWindowBinder`：
   - eventFilter 监听 move/resize/state/screen/visibility
   - 节流合并（singleShot(0)）
   - clamp 到 availableGeometry
   - A 策略：只 raise 不抢焦点
   - 全屏状态变化双重 sync（立即 + 延迟）
4) 修改 `MyQtUI/__init__.py` 接入：
   - 创建预览窗 + binder
   - 设置 transient parent
   - app 退出时关闭预览窗
5) 修改 `MyQtUI/Main.qml`：
   - 三栏改两栏
   - 预览从主窗移出
6) 最小自检：
   - 运行 `python3 -m py_compile` 覆盖改动文件
   - 手动启动应用，验证联动：移动、缩放、最小化/恢复、最大化、全屏切换、跨屏

## 6. 验收标准

- 预览窗默认显示，宽度约为主窗 1/2，高度等于主窗高度。
- 主窗移动/缩放时，预览窗跟随并优先贴左；贴不下时不强制贴边但不出屏。
- 主窗最小化/隐藏时，预览窗隐藏；恢复时预览窗恢复显示并正确定位。
- 主窗进入/退出全屏时，预览窗尽量保持可见且位置合理；允许覆盖；不抢主窗焦点。
- 不破坏现有 UI 状态管理（`editorState` 仍作为单一状态源）。