# Android 动态壁纸应用

一个基于 Vulkan 的高性能 Android 动态壁纸应用，支持从加密配置文件动态加载多层渲染效果。

## 功能特性

- ✅ **Vulkan 高性能渲染**：使用 Vulkan API 实现流畅的 60 FPS 渲染
- ✅ **多层渲染系统**：支持位图、雨滴、闪电等多种特效图层
- ✅ **加密配置文件**：支持 AES-256-CBC 加密的 LWP 壁纸包格式
- ✅ **动态加载**：从配置文件动态创建和管理渲染图层
- 🔄 **触摸交互**：（开发中）响应用户触摸操作
- 🔄 **传感器支持**：（开发中）集成重力传感器和陀螺仪

## 技术栈

- **语言**：Kotlin/Java（应用层）、C++17（渲染核心）
- **图形 API**：Vulkan 1.0+
- **构建工具**：Gradle 8.10.2、CMake
- **最低 API 级别**：Android 7.0 (API 24)
- **目标 API 级别**：Android 14 (API 34)

## 项目结构

```
app/
├── src/main/
│   ├── java/com/tyt/livewallpaperapplication/
│   │   ├── vulkan/                      # Vulkan 壁纸服务（主要实现）
│   │   │   ├── TestVulkanWallpaperService.kt  # 壁纸服务入口
│   │   │   ├── VulkanRenderThread.kt          # 渲染线程管理
│   │   │   ├── VulkanNative.kt                # JNI 接口
│   │   │   ├── LwpPackageReader.kt            # LWP 包解析器
│   │   │   └── LwpPathStore.kt                # LWP 路径管理
│   │   ├── activity/                    # 测试界面
│   │   ├── deprecated/                  # 废弃的 OpenGL ES 代码
│   │   └── GravitySensorManager.kt      # 传感器管理（待集成）
│   ├── cpp/                             # Native 渲染核心
│   │   ├── platform/android/            # Android 平台适配层
│   │   │   ├── vulkan_shell.cpp         # Vulkan 初始化与生命周期
│   │   │   └── vulkan_renderer.cpp      # 渲染器实现
│   │   └── render_core/                 # 跨平台渲染核心
│   │       ├── include/render_core/     # 公共头文件
│   │       ├── src/layers/              # 各图层实现
│   │       └── shaders/                 # GLSL 着色器源码
│   ├── assets/                          # 资源文件
│   │   └── 3.lwp                        # 测试用 LWP 包
│   └── res/xml/
│       └── vulkan_wallpaper.xml         # 壁纸服务配置
└── develop_documents/                   # 开发文档
    ├── Android端LWP读取说明.md          # LWP 包格式说明
    └── 接入指南.md                      # render_core 使用指南
```

## LWP 配置文件格式

LWP (Live Wallpaper Package) 是本项目的自定义壁纸包格式：

### 文件结构

```
Offset  Size  描述
0       4     Magic = "LWPK"
4       2     Version (uint16, 大端)
6       2     Flags (uint16, 大端)；bit0=1 表示加密
8       16    IV（AES-256-CBC 初始向量，仅加密时存在）
...     N     ZIP 数据（明文或密文）
```

### 加密方式

- **算法**：AES-256-CBC + PKCS7 填充
- **密钥长度**：32 字节（64 位十六进制字符串）
- **密钥文件**：`lwp.key`（需自行提供，不包含在仓库中）

### ZIP 内容

解密后的 ZIP 包含：

```
manifest.json       # 版本信息、生成时间等元数据
config.json         # 图层配置 {"layers": [...]}
textures/           # 位图资源目录
  embedded/
    *.png
    *.jpg
```

## 构建说明

### 环境要求

- Android Studio 2024.1.1 或更高版本
- Android SDK (API 24-34)
- Android NDK r26 或更高版本
- CMake 3.22+
- 支持 Vulkan 的 Android 设备（API 24+）

### 构建步骤

1. **克隆仓库**

```bash
git clone <repository-url>
cd AndroidApplication
```

2. **配置密钥文件（重要）**

   本项目需要 AES-256 密钥文件来解密 LWP 壁纸包。请创建 `lwp.key` 文件：

```bash
# 在项目根目录创建密钥文件
echo "your_64_character_hex_key_here" > lwp.key
```

   **注意**：密钥文件已被 `.gitignore` 忽略，不会提交到仓库。

3. **同步 Gradle**

   在 Android Studio 中打开项目，等待 Gradle 同步完成。

4. **编译 SPIR-V 着色器（如有修改）**

   如果修改了 GLSL 着色器源码，需要重新编译为 SPIR-V：

```bash
cd app/src/main/cpp/render_core/shaders
glslangValidator -V fullscreen.vert -o fullscreen.vert.spv
glslangValidator -V fullscreen.frag -o fullscreen.frag.spv
# 更新 fullscreen_shaders.cpp 中的字节数组
```

5. **构建应用**

```bash
./gradlew assembleDebug
```

   或在 Android Studio 中点击 "Build > Make Project"。

## 安装和使用

### 安装

```bash
adb install app/build/outputs/apk/debug/app-debug.apk
```

### 设置为壁纸

1. 长按主屏幕
2. 选择"壁纸"
3. 找到"Test Vulkan Wallpaper"
4. 点击"设置壁纸"

### 加载自定义 LWP 包

将 `.lwp` 文件和 `lwp.key` 密钥文件放置在以下路径之一：

- `/sdcard/Android/data/com.tyt.livewallpaperapplication/files/wallpaper.lwp`
- `/sdcard/Android/data/com.tyt.livewallpaperapplication/files/current.lwp`
- `/data/data/com.tyt.livewallpaperapplication/files/wallpaper.lwp`

应用会自动加载并应用新的壁纸配置。

## 开发路线图

- [x] **第一阶段**：基础框架
  - [x] Vulkan 壁纸服务
  - [x] 多层渲染管线
  - [x] LWP 包解析和解密
  - [x] 位图、雨滴、闪电图层实现

- [ ] **第二阶段**：配置驱动渲染
  - [x] LWP 配置文件读取
  - [x] 资源提取和加载
  - [ ] 动态图层创建
  - [ ] 触摸交互
  - [ ] 传感器集成

- [ ] **第三阶段**：优化和完善
  - [ ] 性能优化（帧率、内存）
  - [ ] 错误处理完善
  - [ ] 用户设置界面
  - [ ] 热重载支持

## 注意事项

### 安全性

⚠️ **重要**：
- 本仓库**不包含**密钥文件（`lwp.key`）和测试 LWP 包（`3.lwp`）
- 请自行生成或获取密钥文件，**切勿在公开仓库中提交密钥**
- 生产环境应使用安全的密钥管理方案（Android Keystore、远程服务器等）

### 兼容性

- **最低系统版本**：Android 7.0 (API 24)
- **Vulkan 支持**：需要设备支持 Vulkan 1.0+
- 部分低端设备可能不支持 Vulkan，建议提供 OpenGL ES 降级方案

### 性能

- 目标帧率：60 FPS
- 建议在真实设备上测试性能（模拟器可能不支持 Vulkan）
- 注意电池消耗，在息屏时应降低渲染频率

## 调试

### 启用 Vulkan 验证层

在 `vulkan_shell.cpp` 中启用验证层：

```cpp
#define ENABLE_VALIDATION_LAYERS
```

### 查看日志

```bash
adb logcat -s VulkanShell VulkanRenderer RenderCore LwpPackageReader
```

### GPU 调试工具

- [RenderDoc](https://renderdoc.org/)
- [Android GPU Inspector](https://gpuinspector.dev/)

## 贡献

本项目为个人学习项目，暂不接受外部贡献。

## 许可证

本项目自有源码采用 MIT License。

### 第三方许可说明（摘录）

以下仅列出主要直接依赖，具体以 Gradle 依赖与 SDK 许可为准：

- AndroidX / Material / Kotlin Coroutines：Apache-2.0
- JUnit 4 / AndroidX Test / Espresso：Apache-2.0 与 EPL-1.0
- Vulkan SDK/Headers：Apache-2.0 或 MIT

## 作者

tyt

## 致谢

- Vulkan SDK
- Android NDK
- glslang (SPIR-V 编译器)
