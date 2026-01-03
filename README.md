# LiveWallPaper Project

一个跨平台的动态壁纸（Live Wallpaper）项目，支持 Python 端创建/编辑和 Android 端播放。

## 项目简介

本项目实现了一个完整的动态壁纸解决方案，包含创作端和播放端：

- **PythonApplication**: 桌面端应用，基于 PySide6/Qt，用于创建、编辑、预览 LWP 文件（目前仅在 macOS 测试）
- **AndroidApplication**: Android 应用，使用 Vulkan 渲染，将 LWP 文件作为动态壁纸播放
- **render_core**: 跨平台 Vulkan 渲染核心（C++），可被 Python 和 Android 端复用

## 项目状态

项目已初步完成核心功能：

- ✅ Python 端创建/读取/修改 LWP 文件
- ✅ Python 端实时预览
- ✅ Android 端打开 LWP 文件并用作动态壁纸
- ⚠️ 其他扩展功能暂不开发

## 项目结构

```
LiveWallPaperProject/
├── PythonApplication/          # Python 桌面端（创作工具）
│   ├── _main_.py              # 主入口
│   ├── MyQtUI/                # Qt/QML 界面
│   ├── .venv/                 # Python 虚拟环境
│   └── develop_documents/     # 开发文档
│
├── AndroidApplication/         # Android 端（播放器）
│   ├── app/                   # Android 应用代码
│   │   └── src/main/java/    # Kotlin 源码
│   ├── develop_documents/     # 开发文档
│   └── build.gradle.kts       # 构建配置
│
└── render_core/               # 跨平台渲染核心（重要！）
    ├── include/               # C++ 头文件
    ├── src/                   # C++ 源码
    ├── shaders/               # Vulkan 着色器（GLSL/SPIR-V）
    └── 接入指南.md            # 渲染核心集成文档
```

## 关键说明

### ⚠️ render_core 是两端通用的渲染核心

`render_core` 目录包含平台无关的 Vulkan 渲染逻辑，需要**复制到各端项目中使用**：

- **Python 端**: 将 `render_core` 复制到 `PythonApplication/` 目录，通过 C++ 绑定（如 pybind11）接入
- **Android 端**: 将 `render_core` 复制到 `AndroidApplication/app/src/main/cpp/` 目录，通过 JNI 接入

详细集成方法请参考：[render_core/接入指南.md](render_core/接入指南.md)

### 渲染技术栈

- **渲染 API**: Vulkan（跨平台）
  - Android 端：原生 Vulkan
  - macOS/Python 端：通过 MoltenVK（Vulkan → Metal）
- **着色器语言**: GLSL
- **渲染特性**:
  - Bitmap 图层（背景图片）
  - Rain 图层（雨滴效果）
  - Lightning 图层（闪电效果）
  - 辉光/模糊后处理

## 快速开始

### Python 端（创作工具）

> ⚠️ **平台兼容性说明**：Python 端目前仅在 **macOS** 上测试并正常工作。
> 如需在 Windows/Linux 上运行，可能需要额外的平台适配工作（Vulkan 初始化、窗口管理等）。

#### 环境要求

- Python 3.8+
- PySide6/Qt 6
- Vulkan SDK（macOS 需要 MoltenVK）
- **测试平台**: macOS

#### 运行

```bash
cd PythonApplication
python -m venv .venv
source .venv/bin/activate  # Windows: .venv\Scripts\activate
pip install -r requirements.txt  # 如果有
python _main_.py
```

### Android 端（播放器）

#### 环境要求

- Android Studio
- Android SDK (API 24+)
- NDK (C++ 支持)
- 设备支持 Vulkan

#### 构建与运行

1. 用 Android Studio 打开 `AndroidApplication` 目录
2. 同步 Gradle
3. 连接 Android 设备或启动模拟器（需支持 Vulkan）
4. 点击 Run

#### 设置为动态壁纸

1. 安装应用后
2. 长按桌面 → 壁纸 → 动态壁纸
3. 选择 "LiveWallpaper"
4. 设置壁纸

## 文件格式

### LWP 文件格式

`.lwp` 是本项目的动态壁纸文件格式，包含：

- 图层配置（bitmap/rain/lightning）
- 纹理资源（PNG/JPEG）
- 渲染参数（颜色、强度、重力等）
- 可能加密（参见代码中的密钥管理）

详细格式规范请参考各端的开发文档。

## 开发文档

### Python 端

参见 `PythonApplication/develop_documents/`（如果有）

### Android 端

- [IMPLEMENTATION_COMPLETE_SUMMARY.md](AndroidApplication/develop_documents/IMPLEMENTATION_COMPLETE_SUMMARY.md) - OpenGL ES 3.2 升级总结（已废弃，现使用 Vulkan）
- [OPENGL_ES_32_USAGE.md](AndroidApplication/develop_documents/OPENGL_ES_32_USAGE.md) - OpenGL 使用指南（历史文档）
- [LIGHTNING_USAGE.md](AndroidApplication/develop_documents/LIGHTNING_USAGE.md) - 闪电效果使用说明

### 渲染核心

- [render_core/接入指南.md](render_core/接入指南.md) - 如何在新平台集成 render_core

## 技术特点

### 跨平台架构

- 渲染核心（`render_core`）使用纯 C++ + Vulkan，平台无关
- 平台层（Python/Android）仅负责窗口管理、资源加载、输入处理
- 清晰的架构边界，易于移植到其他平台（Windows/Linux/macOS Desktop）

### Vulkan 渲染

- 使用现代图形 API Vulkan
- 支持计算着色器（粒子模拟）
- Multiple Render Targets（辉光效果）
- 高性能并行渲染

### 图层系统

- BitmapLayer: 背景图片
- RainLayer: 雨滴粒子效果
- LightningLayer: 闪电效果
- 支持图层叠加和混合

## 注意事项

### 安全提醒

- **不要提交密钥文件**：`.key`、`.pem`、`*.secret` 等文件已在 .gitignore 中排除
- **LWP 文件可能包含加密**：请妥善保管加密密钥

### 性能建议

- Android 设备建议使用中高端机型（支持 Vulkan 且 GPU 性能较好）
- 粒子数量可根据设备性能调整
- 辉光效果有一定性能开销，低端设备可选择关闭

## 许可证

本项目自有源码采用 MIT License。

### 第三方许可说明（摘录）

以下仅列出主要直接依赖，具体以各子项目依赖清单与其原始许可为准：

- PySide6（Qt for Python）：LGPLv3（默认）/GPL/商业许可
- NumPy：BSD 许可
- cryptography：Apache-2.0 或 BSD-3-Clause
- AndroidX / Material / Kotlin Coroutines：Apache-2.0
- JUnit 4：EPL-1.0
- SDL3：zlib 许可
- Vulkan SDK/Headers：Apache-2.0 或 MIT

## 作者

本项目由以下共同完成：

- **tyt** - 项目发起与核心开发
- **Claude (Anthropic)** - AI 辅助开发
- **GPT (OpenAI)** - AI 辅助开发

## 贡献

本项目为个人学习项目，暂不接受外部贡献。

---

**最后更新**: 2025
