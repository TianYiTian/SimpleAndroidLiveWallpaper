# AGENTS 多智能体协作指引

## 重要说明

- **请始终使用中文回复所有问题、代码注释与文档输出；若引用其他语言内容，请同时附上中文说明。**
- **无需编写或运行自动化测试；如需验证，请以人工检视代码正确性为主。**

## 项目概述

本项目为 Android 动态壁纸应用，作者为 tyt，核心能力如下：

1. **动态壁纸服务**：实现 Android Live Wallpaper 服务，支持设置为系统壁纸。
2. **LWP 配置加载**（已实现）：从本地文件系统加载 `.lwp` 壁纸包，格式为加密 ZIP。
3. **Vulkan 渲染**（已完成从 OpenGL ES 迁移）：使用 Vulkan API 渲染雨滴、闪电、位图等多层动效，关注性能与耗电。
4. **交互功能**：触摸交互 + 传感器交互（加速度、陀螺仪、重力等）。

## 技术栈

- 语言：Kotlin / Java（Kotlin 侧）、C++17（Native 渲染层）
- 图形渲染：Vulkan 1.0+（主渲染管线）
- 架构：MVVM 或 MVP
- 依赖注入：建议 Hilt / Koin
- 异步：Kotlin Coroutines
- 解析：根据配置格式选择（JSON / XML / 自定义）
- Native：NDK、CMake、GLSL → SPIR-V 编译

## 项目结构

```
app/
├── src/
│   ├── main/
│   │   ├── java/com/tyt/livewallpaperapplication/
│   │   │   ├── activity/                # Activity 组件（TestActivity.kt）
│   │   │   ├── vulkan/                  # Vulkan 壁纸服务（主渲染管线）
│   │   │   │   ├── TestVulkanWallpaperService.kt
│   │   │   │   ├── VulkanRenderThread.kt
│   │   │   │   ├── VulkanNative.kt
│   │   │   │   ├── LwpPackageReader.kt
│   │   │   │   └── LwpPathStore.kt
│   │   │   ├── deprecated/              # 废弃的 OpenGL ES 代码
│   │   │   │   ├── service/
│   │   │   │   ├── renderer/
│   │   │   │   ├── layer/
│   │   │   │   └── utils/
│   │   │   └── GravitySensorManager.kt  # 传感器管理
│   │   ├── cpp/                         # Native 渲染核心
│   │   │   ├── platform/android/        # Android 平台 Vulkan 外壳
│   │   │   │   ├── vulkan_shell.cpp
│   │   │   │   └── vulkan_renderer.cpp
│   │   │   └── render_core/             # 跨平台渲染核心
│   │   │       ├── include/render_core/
│   │   │       ├── shaders/
│   │   │       └── src/
│   │   │           └── layers/
│   │   ├── res/
│   │   │   └── xml/
│   │   │       └── vulkan_wallpaper.xml # Vulkan 壁纸服务配置
│   │   └── assets/
│   │       ├── 3.lwp                    # 测试用 LWP 包
│   │       └── lwp.key                  # AES-256 解密密钥（64 位 hex）
├── develop_documents/
│   ├── Android渲染流程.md
│   ├── Android端LWP读取说明.md
│   └── 接入指南.md
```

## 开发规范

1. **命名规范**：类 PascalCase、方法与变量 camelCase、常量 UPPER_SNAKE_CASE，可中英文混合。
2. **注释规范**：所有公共类/方法必须中文 KDoc/JavaDoc；复杂逻辑补充中文行内注释。
3. **代码风格**：Kotlin 官方风格，4 空格缩进，单行不超过 120 字符。

## 性能与资源约束

- 目标 60 FPS，避免主线程耗时操作。
- 屏幕熄灭时降低渲染频率或暂停渲染。
- 及时释放 Vulkan 资源（VkImage、VkBuffer、VkDeviceMemory 等）。
- 妥善管理纹理、缓冲区、描述符集与传感器监听器生命周期。

## LWP 配置与加载（已实现）

### 文件格式

- 文件头：`Magic("LWPK") + Version(uint16, BE) + Flags(uint16, BE) + IV(16 bytes, 加密时存在)`
- 加密：AES-256-CBC + PKCS7 填充
- ZIP 内容：`manifest.json`、`config.json`、`textures/`、可选 `shaders/`

### 加载路径（优先级从高到低）

1. `getExternalFilesDir(null)/wallpaper.lwp`
2. `getExternalFilesDir(null)/current.lwp`
3. `filesDir/wallpaper.lwp`
4. `filesDir/current.lwp`
5. `assets/wallpaper.lwp`

**当前测试配置**：`assets/3.lwp`

### 密钥加载路径

1. 与 `.lwp` 同目录的 `lwp.key`
2. `assets/lwp.key`

## 研发阶段

1. **基础框架**（已完成）：Vulkan 壁纸服务、多层渲染管线、LWP 配置加载、AES 解密、ZIP 解析。
2. **配置驱动渲染**（进行中）：读取 `config.json` 与图层配置，动态创建图层、触摸交互待完善。
3. **优化完善**：性能与内存、错误处理、设置界面、热重载等。

## 注意事项

- 权限：壁纸服务、传感器、存储读取（如需）。
- 兼容性：最低 Android API 24；适配不同设备传感器与屏幕差异。
- 错误处理：配置缺失、Vulkan 初始化失败、传感器不可用等需记录日志。
- 调试建议：启用 Vulkan 验证层，配合 Logcat/Profiler/RenderDoc/GPU Inspector。

## Vulkan Shader 维护

- GLSL 源码保留在 `app/src/main/cpp/render_core/shaders/`。
- 修改 GLSL 后需重新生成 SPIR-V，并同步更新 `app/src/main/cpp/render_core/src/fullscreen_shaders.cpp`。

## 关键实现位置

- LWP 包解析：`app/src/main/java/com/tyt/livewallpaperapplication/vulkan/LwpPackageReader.kt`
- LWP 路径管理：`app/src/main/java/com/tyt/livewallpaperapplication/vulkan/LwpPathStore.kt`
- Vulkan 渲染线程：`app/src/main/java/com/tyt/livewallpaperapplication/vulkan/VulkanRenderThread.kt`

## 相关文档

- [Android渲染流程](develop_documents/Android渲染流程.md)
- [Android端LWP读取说明](develop_documents/Android端LWP读取说明.md)
- [render_core接入指南](app/src/main/cpp/render_core/接入指南.md)

---

**请牢记：所有回答与注释必须使用中文。**

## Serena 查看代码指引

- 优先使用 Serena 工具：`list_dir` 查目录、`get_symbols_overview`/`find_symbol` 定位类与方法、`read_file` 精读必要片段；避免无关文件的全量读取。
- 项目根路径：`/Users/milos/IdeaProjects/LiveWallPaperProject/AndroidApplication`
- **主要代码路径**：
  - Kotlin 侧：`app/src/main/java/com/tyt/livewallpaperapplication/`
    - `vulkan/`：Vulkan 壁纸服务（TestVulkanWallpaperService、VulkanRenderThread、VulkanNative、LwpPackageReader、LwpPathStore）
    - `activity/`：主界面与测试界面（TestActivity.kt）
    - `GravitySensorManager.kt`：传感器管理（待集成）
    - `deprecated/`：**废弃的 OpenGL ES 代码**（service/layer/renderer/utils）
  - C++ 侧：`app/src/main/cpp/`
    - `platform/android/`：Android 平台 Vulkan 外壳（vulkan_shell.cpp、vulkan_renderer.cpp）
    - `render_core/`：跨平台渲染核心（include/render_core、src/layers、shaders）
  - 资源文件：
    - `app/src/main/assets/`：`3.lwp`、`lwp.key`
    - `app/src/main/res/xml/`：`vulkan_wallpaper.xml`（主服务配置）
- 修改壁纸服务或 meta-data 时同步校验 `AndroidManifest.xml` 与 `res/xml/vulkan_wallpaper.xml`（主服务）或 `res/xml/my_wallpaper.xml`（已废弃的 GLES 服务）。
