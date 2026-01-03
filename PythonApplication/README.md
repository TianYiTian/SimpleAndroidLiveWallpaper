# Live Wallpaper Desktop Editor

Android 动态壁纸的桌面端编辑工具，用于创建和预览 `.lwp` 壁纸配置文件。

## 功能特性

- 🎨 **可视化图层编辑**：基于图层的壁纸配置系统
- ⚡ **Vulkan 实时预览**：高性能渲染引擎，所见即所得
- 🔐 **安全加密支持**：支持 AES-256 加密的配置文件
- 🌈 **多种图层类型**：位图、雨滴、闪电等特效图层
- 🖥️ **跨平台支持**：Windows、macOS、Linux

## 技术栈

- Python 3.13+
- PySide6 (Qt6 + QML)
- Vulkan (通过 C++ Extension)
- NumPy
- cryptography

## 安装

### 前置要求

- Python 3.13 或更高版本
- Vulkan SDK (用于预览功能)
- Qt 6.6+

### 安装步骤

1. 克隆仓库
```bash
git clone <repository-url>
cd PythonApplication
```

2. 创建虚拟环境
```bash
python -m venv .venv
source .venv/bin/activate  # Linux/macOS
# 或
.venv\Scripts\activate  # Windows
```

3. 安装依赖
```bash
pip install -r requirements.txt
```

4. 构建 Vulkan 扩展（如需预览功能）
```bash
cd cpp
# 构建脚本待补充
```

## 使用

```bash
python _main_.py
```

## 配置文件格式

本项目使用自定义的 `.lwp` 格式：

- **容器格式**：ZIP
- **加密方案**：AES-256-CBC (可选)
- **配置文件**：JSON 格式的图层配置
- **资源文件**：纹理、着色器等

详细格式说明见 [develop_documents/](develop_documents/) 目录。

## 项目结构

```
PythonApplication/
├── MyQtUI/                   # Qt/QML 界面
│   ├── panes/                # 三栏面板组件
│   └── preview/              # 预览相关模块
├── live_wallpaper/           # 核心业务逻辑
│   ├── layers/               # 图层定义
│   └── rendering/            # 渲染引擎
├── cpp/                      # Vulkan C++ 扩展
└── develop_documents/        # 开发文档

```

## 开发

### 代码规范

- 遵循 PEP 8
- 使用中文注释和文档字符串
- 类型注解必须完整

### 测试

```bash
# 测试脚本待补充
```

## 与 Android 端协作

本工具生成的 `.lwp` 文件可直接在 Android 动态壁纸应用中使用。两端共享相同的：

- 配置文件格式
- Vulkan 渲染管线
- SPIR-V 着色器
- 加密密钥（需自行配置）

## 许可证

本项目自有源码采用 MIT License。

### 第三方许可说明（摘录）

以下仅列出主要直接依赖，具体以 `requirements.txt` 与其原始许可为准：

- PySide6（Qt for Python）：LGPLv3（默认）/GPL/商业许可
- NumPy：BSD 许可
- cryptography：Apache-2.0 或 BSD-3-Clause
- 预览扩展依赖：SDL3（zlib 许可）、Vulkan SDK/Headers（Apache-2.0 或 MIT）

## 作者

tyt

## 贡献

本项目为个人学习项目，暂不接受外部贡献。
