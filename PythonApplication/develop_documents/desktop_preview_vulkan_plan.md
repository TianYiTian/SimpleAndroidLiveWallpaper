# 桌面端预览 Vulkan（B 方案：同进程、无 IPC，SDL3 窗口）逐步计划

> 目标：在不使用 IPC 的前提下，将桌面端预览渲染迁移到 Vulkan/render_core，
> 由 C++ 共享库创建 SDL3 + Vulkan 预览窗口并渲染，Python 仅通过 C API 驱动。

## 0. 方案边界

- **不跨进程、不做 IPC**。
- **Python 不直接持有窗口对象**，仅通过 C API 控制窗口几何/可见性/配置。
- **render_core 仍保持不改动**（平台层负责 Vulkan 设备/交换链与输入转换）。
- **严禁改动 render_core 源码**（本阶段只做平台层与接入层改造）。
- OpenGL 路径可最终删除，但**建议在 Vulkan 路径稳定前保留**以便回滚。

## 1. 前置调研与基线确认

1) 确认本机与目标平台 Vulkan 运行时：
   - macOS：MoltenVK + Vulkan loader 是否可用
   - Windows：Vulkan Runtime/驱动是否可用
   - Linux：`libvulkan` 与驱动包是否可用（Wayland/X11 环境差异）

2) 确认 SDL3 开发包可用：
   - 头文件与动态库是否可用（`SDL3/SDL.h`、`libSDL3`）

3) 确认 render_core 的平台层接入方式：
   - 重点关注 `RenderContext`、`SwapchainInfo`、`FrameContext`、`PassConfig` 的构建逻辑

产出：
- Vulkan/SDL3 版本清单
- 平台运行时检查清单

## 2. C++ 共享库骨架

1) 在桌面端仓库新增 C++ 子工程（如 `cpp/preview_vulkan/`）。
2) 使用 CMake 生成共享库：
   - `preview_vulkan`（动态库）
   - 依赖：SDL3 / Vulkan
   - 链接 render_core（从 Android 侧移植到桌面端）
3) 明确构建与加载链路：
   - 产物命名规则（macOS `.dylib` / Windows `.dll` / Linux `.so`）
   - 输出目录与 Python 侧查找路径约定（debug/release）
   - macOS `@rpath`/`install_name` 与 Windows `PATH`/Linux `rpath` 策略

产出：
- `libpreview_vulkan.(dylib/so/dll)`
- 最小 CMakeLists

## 3. Vulkan 预览窗口（SDL3）

1) 初始化 SDL3（`SDL_Init(SDL_INIT_VIDEO)`）。
2) 创建 Vulkan 窗口：
   - `SDL_CreateWindow` + `SDL_WINDOW_VULKAN`
3) 创建 Vulkan surface：
   - `SDL_Vulkan_CreateSurface`
4) 处理事件循环：
   - `SDL_PollEvent`/`SDL_WaitEventTimeout`
   - 监听 resize/close/focus

关键点：
- macOS 必须启用 `VK_KHR_portability_enumeration` 与 `VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR`
- 交换链重建与窗口尺寸变化处理
- SDL 窗口与 Qt 主窗不同体系，联动靠 C API 驱动

产出：
- 能清屏 + present 的 Vulkan 预览窗口

## 4. render_core 接入

1) 封装平台层 Vulkan 初始化：
   - Instance / PhysicalDevice / Device / Queue / Swapchain
2) 构建并维护 render_core 关键结构：
   - `RenderContext`
   - `SwapchainInfo`
   - `FrameContext`
   - `PassConfig`
3) 先跑最小通路（清屏 + 空图层），再逐步接入 Bitmap/Rain/Lightning。

产出：
- render_core 稳定渲染一帧

## 5. C API 暴露（给 Python）

最小接口建议：
- `preview_create(int w, int h) -> void*`
- `preview_destroy(void* handle)`
- `preview_set_visible(void* handle, bool visible)`
- `preview_set_geometry(void* handle, int x, int y, int w, int h)`
- `preview_set_config_json(void* handle, const char* json)`
- `preview_update_texture_rgba(void* handle, int tex_id, const void* data, int w, int h, int stride)`
- `preview_request_update(void* handle)`

注意：
- SDL 事件循环必须持续驱动（可放到独立线程）

产出：
- 可从 Python 调用的 C API

## 6. Python 侧绑定（ctypes）

1) 新增 `MyQtUI/preview/preview_vulkan_bridge.py`：
   - 加载共享库
   - 定义 C API 参数与返回类型
2) 在 Python 侧维护一个“预览控制器”对象：
   - 持有 native handle
   - 封装 `set_geometry` / `set_visible` / `set_config`

产出：
- Python 可创建/控制预览窗口

## 7. 绑定主窗几何与可见性

1) 复用现有主窗几何计算逻辑
2) 将联动器改为“几何计算器 + C API 调用器”
   - 不再依赖 Qt 预览对象
3) C++ 侧用 SDL API 控制：
   - `SDL_SetWindowPosition` / `SDL_SetWindowSize`
   - `SDL_ShowWindow` / `SDL_HideWindow`
   - `SDL_RaiseWindow`

注意：
- macOS 的“同 Space/置顶”体验可能弱于 Qt，需要接受一定差异

产出：
- 预览窗口在三平台跟随主窗

## 8. 纹理与配置更新通路

1) EditorState 生成层快照（已有 `get_preview_layers_snapshot`）
2) Python 侧将快照转为 JSON（或结构体映射）
3) 纹理像素由 Python 提供 RGBA 原始数据
4) 明确纹理数据生命周期：
   - C API 内部必须拷贝数据或持有引用直到上传完成
   - 规定 `stride`/对齐与颜色空间（sRGB/Linear）

产出：
- 图层配置与纹理更新能驱动 render_core

## 9. 平台打包与运行时适配

- macOS：
  - MoltenVK + Vulkan loader 打包（确保 Finder 启动可找到 ICD）
  - 设置 `VK_ICD_FILENAMES` 或在 app bundle 内配置 loader 搜索路径
  - 启用 portability 扩展
- Windows：
  - Vulkan runtime 检测与错误提示
  - 明确 DLL 搜索路径策略（应用目录 / 系统路径）
- Linux：
  - Wayland/X11 兼容性评估
  - `libvulkan`/ICD 依赖检查（发行版差异）
  - 共享库依赖检查
- SDL3：
  - 动态库随应用一起分发（macOS `.dylib` / Windows `.dll` / Linux `.so`）

产出：
- 三平台可运行的预览库

## 9.5 最小自检清单（必须完成）

- 创建/销毁预览窗口 10 次不崩溃
- 主窗移动/缩放/最小化/恢复/全屏切换，预览窗行为一致
- Vulkan swapchain 重建（窗口尺寸变化）稳定
- 连续渲染 5 分钟无崩溃/黑屏

## 10. 清理与移除 OpenGL 路径

1) Vulkan 预览窗口稳定后，删除 `PreviewGLWindow` 与相关占位逻辑
2) 清理文档与注释中旧路径描述

产出：
- 仅保留 Vulkan 预览路径

## 验收标准

- 同进程运行，无 IPC 依赖
- 预览窗口 Vulkan 渲染稳定
- 主窗联动逻辑保持一致（允许 macOS 上略有差异）
- macOS/Windows/Linux 都可启动并输出至少一帧

## 风险提示

- SDL 窗口与 Qt 主窗是不同体系，联动体验可能不如 Qt 原生
- MoltenVK 可移植子集限制可能触发功能缺失
- Vulkan 交换链重建时机处理不当易闪退
