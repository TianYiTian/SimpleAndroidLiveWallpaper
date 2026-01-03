# Claude AI 开发助手配置文档

## 重要说明

**请始终使用中文回复所有问题和代码注释。**

**本项目不需要编译测试,测试时只需要检查代码正确性即可。**

## 项目概述

本项目是 Android 动态壁纸应用的桌面端配套工具,作者是 tyt,用于编辑、创建和预览壁纸配置文件。

### 核心功能

1. **壁纸配置编辑器**
   - 基于图层的可视化编辑系统
   - 支持多种图层类型(BitmapLayer、RainLayer、LightningLayer 等)
   - 图层属性实时编辑(位置、大小、可见性、Z 序等)
   - 纹理资源管理(导入、预览、删除)

2. **实时预览引擎**
   - 使用 Vulkan 进行高性能渲染
   - 支持多 Pass 渲染管线
   - 图层级渲染器系统
   - 模拟触摸交互效果
   - 模拟传感器数据输入

3. **配置文件管理**
   - 导入/导出 `.lwp` 配置文件
   - 支持加密和非加密格式
   - 配置文件验证和错误检查

4. **跨平台支持**
   - Windows
   - macOS
   - Linux

## 技术栈

- **语言**：Python 3.13+
- **GUI 框架**：PySide6 (Qt6 + QML)
- **图形渲染**：Vulkan (已从 OpenGL 迁移至 Vulkan,使用 C++ Native Extension)
- **数值计算**：NumPy
- **加密库**：cryptography
- **配置格式**：自定义 `.lwp` 格式(ZIP + 可选 AES-256 加密)

## 项目结构(实际)

```
PythonApplication/
├── CLAUDE.md                      # 本文件
├── shrimp-rules.md                # AI Agent 开发守则(必读!)
├── lwp.key                        # LWP 加密密钥
├── _main_.py                      # 程序入口
├── develop_documents/             # 开发文档目录
│   ├── Android端LWP读取说明.md
│   ├── Android渲染流程.md
│   ├── desktop_preview_vulkan_plan.md
│   ├── vulkan_capability_contract_android.md
│   └── vulkan_render_migration_plan.md
├── MyQtUI/                        # Qt/QML 界面模块
│   ├── __init__.py                # QML 引擎初始化与 Python-QML 桥接
│   ├── Backend.py                 # 主后端对象(文件操作、对话框等)
│   ├── editor_state.py            # 编辑器状态管理(图层选择、属性同步)
│   ├── layer_list_model.py        # 图层列表模型(QAbstractListModel)
│   ├── Main.qml                   # 主窗口 QML
│   ├── CustomMessageDialog.qml    # 自定义消息对话框
│   ├── qmldir                     # QML 模块定义
│   ├── panes/                     # 三栏面板组件
│   │   ├── PreviewPane.qml        # 预览面板
│   │   ├── LayerManagerPane.qml   # 图层管理面板
│   │   └── LayerInspectorPane.qml # 图层属性检查器面板
│   └── preview/                   # 预览相关 Python 模块
│       ├── __init__.py
│       ├── window_binding.py      # QML 与预览窗口绑定
│       ├── preview_vulkan_controller.py  # Vulkan 预览控制器
│       ├── preview_vulkan_build.py       # Vulkan 构建工具
│       ├── layer_manager.py              # 图层管理器
│       ├── layer_preview_sync.py         # 图层预览同步
│       └── check_native_deps.py          # 原生依赖检查
├── live_wallpaper/                # 核心业务逻辑(与 UI 解耦)
│   ├── __init__.py
│   ├── layers/                    # 图层定义模块
│   │   ├── __init__.py
│   │   ├── base_layer.py          # 图层基类
│   │   ├── editor_layer.py        # 编辑器图层包装
│   │   ├── layer_type.py          # 图层类型枚举
│   │   ├── registry.py            # 图层类型注册表
│   │   ├── bitmap_layer.py        # 位图图层
│   │   ├── rain_layer.py          # 雨滴图层
│   │   └── lightning_layer.py     # 闪电图层
│   └── rendering/                 # 渲染引擎模块
│       ├── __init__.py
│       ├── preview_engine.py      # 预览引擎(与 Vulkan 后端交互)
│       ├── pipeline/              # 渲染管线
│       │   └── __init__.py
│       └── layer_renderers/       # 图层渲染器
│           ├── __init__.py
│           ├── bitmap_renderer.py
│           ├── rain_renderer.py
│           └── lightning_renderer.py
├── cpp/                           # C++ Vulkan Native Extension(构建产物)
└── build/                         # 构建临时目录
```

## 配置文件格式规范 (.lwp)

### 文件结构

`.lwp` 文件采用 ZIP 打包 + 可选外层 AES-256 加密的方案:

```
┌─────────────────────────────────────────┐
│ Magic Number (4 bytes): "LWPK"          │  ← 文件标识
│ Version (2 bytes): uint16, 大端序        │  ← 格式版本号
│ Flags (2 bytes): uint16, 大端序          │  ← 标志位
│   - bit 0: 是否加密 (1=加密, 0=明文)      │
│   - bit 1-15: 保留                       │
│ IV (16 bytes): 仅当加密时存在             │  ← AES 初始化向量
│ Data: ZIP 内容(加密或明文)                │  ← 实际数据
└─────────────────────────────────────────┘
```

### ZIP 内部结构

```
wallpaper.lwp (解压后)
├── manifest.json        # 清单文件(版本、元数据)
├── config.json          # 壁纸配置(图层配置)
├── textures/            # 纹理资源目录
│   └── embedded/        # 嵌入式纹理
│       └── *.png
└── shaders/             # 着色器目录(如需)
```

### config.json 结构(当前)

```json
{
    "layers": [
        {
            "id": "layer-uuid",
            "name": "图层名称",
            "type": "BITMAP",
            "visible": true,
            "base_z": 0,
            "bitmap_source": {
                "kind": "FILE",
                "value": "textures/embedded/xxx.png"
            },
            "transform": {
                "x": 0.0,
                "y": 0.0,
                "width": 1080,
                "height": 1920
            }
        }
    ]
}
```

### 加密方案

- **算法**：AES-256-CBC
- **密钥**：存储在项目根目录 `lwp.key` 文件中(32 字节)
- **IV**：每次加密随机生成 16 字节
- **Python 实现**：使用 `cryptography` 库
- **Android 实现**：使用 `javax.crypto.Cipher`

## Vulkan 渲染架构

### 为何迁移到 Vulkan

OpenGL 在现代桌面平台存在以下问题:
- macOS：OpenGL 已被 Apple 废弃,仅支持到 OpenGL 4.1
- 性能：Vulkan 提供更好的多线程支持和更低的 CPU 开销
- Android 兼容：Android 端已使用 Vulkan,桌面端统一可减少维护成本

因此本项目使用 **Vulkan** + **C++ Native Extension** 实现渲染:
- 桌面端使用 Vulkan C++ 扩展进行高性能渲染
- 与 Android 端共享相同的渲染逻辑和着色器
- 通过 Python C API 暴露简洁的 Python 接口

### Vulkan 实现要点

- 使用 C++ 编写 Vulkan 渲染后端(`cpp/` 目录)
- 通过 Python C Extension 暴露接口
- 支持多 Pass 渲染管线
- 图层级渲染器架构
- 资源管理(纹理、缓冲区、描述符集)

详见：
- [develop_documents/desktop_preview_vulkan_plan.md](develop_documents/desktop_preview_vulkan_plan.md)
- [develop_documents/vulkan_capability_contract_android.md](develop_documents/vulkan_capability_contract_android.md)
- [develop_documents/vulkan_render_migration_plan.md](develop_documents/vulkan_render_migration_plan.md)

## 开发规范

### 命名规范

1. **文件命名**
   - 使用小写字母和下划线(snake_case)
   - 例如：`main_window.py`、`config_editor.py`

2. **类命名**
   - 使用大驼峰命名法(PascalCase)
   - 例如：`MainWindow`、`ShaderManager`

3. **函数和变量命名**
   - 使用小写字母和下划线(snake_case)
   - 例如：`load_config()`、`texture_id`

4. **常量命名**
   - 使用全大写字母和下划线(UPPER_SNAKE_CASE)
   - 例如：`MAX_TEXTURE_SIZE`、`DEFAULT_FPS`

### 代码风格

- 遵循 PEP 8 规范
- 使用 Black 进行代码格式化
- 每行代码不超过 120 字符
- 使用 4 空格缩进

### 反射与类型标注

- **尽量少用** `getattr` / `setattr` / `hasattr` 来实现业务层"动态注入字段/动态调用方法"。优先使用显式字段、显式方法与明确的接口边界。
- 类的关键字段(尤其是跨模块共享、会被其他对象访问的字段)应在类中**显式声明类型**,并在 `__init__` 中完成初始化(即使初始化为 `None`)。
- 只有在跨平台/跨版本的可选能力探测时才使用反射：优先 `callable(getattr(obj, "someMethod", None))`,避免仅用 `hasattr()` 判断。
- 新增/修改代码时,优先为函数参数、返回值、以及重要实例字段补齐类型标注,便于 IDE 提示与静态检查。

### 注释规范

- **所有公共类、方法必须添加中文 docstring**
- 复杂逻辑必须添加行内中文注释
- 使用 Google 风格的 docstring 格式

```python
def load_texture(self, path: str) -> int:
    """
    从文件加载纹理并返回纹理 ID。

    Args:
        path: 纹理文件路径

    Returns:
        Vulkan 纹理 ID

    Raises:
        FileNotFoundError: 文件不存在时抛出
        ValueError: 图片格式不支持时抛出
    """
    pass
```

## 开发优先级

### 第一阶段：基础框架 ✅
- [x] 项目结构搭建
- [x] PySide6 + QML 主窗口框架
- [x] 三栏面板布局(预览、图层管理、属性检查器)
- [x] Python-QML 桥接(Backend、EditorState)

### 第二阶段：图层系统 ✅
- [x] 图层基类与类型系统
- [x] 图层注册表
- [x] BitmapLayer 实现
- [x] RainLayer、LightningLayer 基础实现
- [x] 图层列表模型(QAbstractListModel)
- [x] 图层选择与属性编辑

### 第三阶段：配置文件处理 🚧
- [x] .lwp 文件格式定义
- [ ] .lwp 文件读取实现
- [ ] .lwp 文件写入/导出实现
- [ ] AES 加密/解密功能
- [ ] manifest.json 和 config.json 解析
- [ ] 配置验证和错误处理

### 第四阶段：Vulkan 预览功能 🚧
- [x] Vulkan C++ 后端架构设计
- [x] Python C Extension 接口
- [ ] 基础渲染管线
- [ ] 图层渲染器实现
- [ ] 纹理加载与管理
- [ ] 实时预览更新
- [ ] 触摸交互模拟
- [ ] 传感器数据模拟

### 第五阶段：优化和完善
- [ ] 性能优化
- [ ] 错误处理完善
- [ ] 用户体验优化
- [ ] 文档完善
- [ ] 多语言支持(可选)

## 与 Android 端协作

### 配置文件规范

- **格式版本**：Python 端和 Android 端必须使用相同的格式版本
- **加密密钥**：两端必须使用相同的内置密钥(lwp.key)
- **图层配置**：图层配置格式必须在两端保持一致

### 渲染共享策略

1. Vulkan API 使用相同的版本和扩展
2. 着色器使用 SPIR-V 格式,两端共享
3. 渲染管线设计保持一致

### 测试配置文件

- 准备多个测试用的 `.lwp` 文件
- 覆盖加密和非加密两种情况
- 测试各种图层类型和复杂配置

## 跨平台注意事项

### Windows
- 确保 Vulkan 驱动正常(需要支持 Vulkan 1.1+)
- 文件路径使用 `pathlib.Path` 处理

### macOS
- Vulkan 需要通过 MoltenVK 转换层
- 注意 Retina 显示屏的 DPI 缩放
- 确保安装 Vulkan SDK

### Linux
- 可能需要安装 Vulkan 相关依赖
- 不同发行版的包名可能不同

### 通用建议
- 使用 `pathlib.Path` 处理所有文件路径
- 避免硬编码路径分隔符
- 测试时覆盖所有目标平台

## 依赖管理

### requirements.txt 建议内容

```
PySide6>=6.6.0
numpy>=1.26.0
cryptography>=41.0.0
```

### 安装命令

```bash
pip install -r requirements.txt
```

## 调试建议

1. **Vulkan 调试**
   - 启用 Vulkan 验证层
   - 使用 RenderDoc 等工具进行图形调试
   - 检查 Vulkan 扩展支持

2. **性能监控**
   - 监控帧率和渲染时间
   - 使用 Python profiler 分析性能瓶颈
   - 注意内存泄漏(尤其是 Vulkan 资源)

3. **日志记录**
   - 使用 Python `logging` 模块
   - 区分 DEBUG、INFO、WARNING、ERROR 级别
   - 记录关键操作和错误信息

4. **配置文件调试**
   - 保存未加密版本便于检查
   - 验证 JSON 格式正确性
   - 检查文件头魔数和版本号

---

**记住：所有回复、代码注释、文档都必须使用中文！**

## 使用 Serena 查看代码

在需要查看和分析代码时,推荐使用以下工作流程:

### 基本工作流程

1. **浏览目录结构**
   - 优先使用 `list_dir` 浏览目录结构
   - 了解项目的整体组织方式

2. **定位符号**
   - 使用 `get_symbols_overview` 获取文件中的类、函数、方法概览
   - 使用 `find_symbol` 精确定位特定的类、函数或方法

3. **确认调用关系**
   - 需要确认调用关系时使用 `find_referencing_symbols`
   - 需要按关键字搜索时使用 `search_for_pattern`

4. **精读代码**
   - 仅在定位到明确目标后再用 `read_file` 精读必要片段
   - 避免对无关文件进行全量读取

### 跨项目联动

- 桌面端项目位于：`PythonApplication/`
- Android 端项目位于：`../AndroidApplication/`
- 涉及跨项目联动时先确认当前活动项目

### 注意事项

- 避免一开始就大量读取文件
- 先定位、后精读,提高效率
- 使用符号级工具而非文本搜索(当可能时)

## 相关文档

- [develop_documents/Android渲染流程.md](develop_documents/Android渲染流程.md)：Android 端从壁纸服务到多 Pass 渲染的结构说明
- [develop_documents/Android端LWP读取说明.md](develop_documents/Android端LWP读取说明.md)：Android 端读取 `.lwp` 文件的详细说明
- [develop_documents/desktop_preview_vulkan_plan.md](develop_documents/desktop_preview_vulkan_plan.md)：桌面端 Vulkan 预览实现计划
- [develop_documents/vulkan_capability_contract_android.md](develop_documents/vulkan_capability_contract_android.md)：Vulkan 能力契约(Android)
- [develop_documents/vulkan_render_migration_plan.md](develop_documents/vulkan_render_migration_plan.md)：Vulkan 渲染迁移计划
