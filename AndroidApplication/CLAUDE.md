# Claude AI 开发助手配置文档

## 重要说明

**请始终使用中文回复所有问题和代码注释。**

**本项目不需要编译测试，测试时只需要检查代码正确性即可。**

## 项目概述

本项目是一个 Android 动态壁纸应用程序，作者是tyt，具有以下核心功能：

### 核心功能

1. **动态壁纸服务**
   - 实现 Android Live Wallpaper 服务
   - 支持用户设置为系统壁纸

2. **LWP 配置文件加载**（已实现）
   - 从本地文件系统加载 `.lwp` 壁纸包文件
   - 配置文件由桌面端 Python 软件生成
   - **配置文件格式已确定**：加密的 ZIP 包（.lwp 格式）
   - 支持 AES-256-CBC 加密（PKCS7 填充）
   - 包含 manifest.json、config.json、纹理资源等
   - 默认加载路径：`assets/3.lwp`（测试用）
   - 详细说明见：[Android端LWP读取说明](develop_documents/Android端LWP读取说明.md)

3. **Vulkan 渲染**（已完成从 OpenGL ES 的迁移）
   - 使用 Vulkan API 进行高性能图形渲染
   - 支持复杂的视觉效果和动画（雨滴、闪电、位图等多层渲染）
   - 优化渲染性能以降低电量消耗
   - 原 OpenGL ES 代码已移至 `app/src/main/java/com/tyt/livewallpaperapplication/deprecated/` 目录归档

4. **交互功能**
   - **触摸交互**：响应用户的点击、滑动等触摸操作
   - **传感器交互**：响应手机的动态传感器数据
     - 加速度传感器
     - 陀螺仪
     - 重力传感器
     - 其他可用传感器

## 技术栈

- **语言**：Kotlin/Java（Kotlin 侧）、C++17（Native 渲染层）
- **图形渲染**：Vulkan 1.0+（主渲染管线）
- **架构模式**：MVVM 或 MVP
- **依赖注入**：建议使用 Hilt 或 Koin
- **异步处理**：Kotlin Coroutines
- **文件解析**：根据配置格式选择（JSON/XML/自定义格式）
- **Native 开发**：NDK、CMake、GLSL → SPIR-V 编译

## 项目结构

```
app/
├── src/
│   ├── main/
│   │   ├── java/com/tyt/livewallpaperapplication/
│   │   │   ├── activity/                # Activity 组件
│   │   │   │   └── TestActivity.kt      # 测试界面
│   │   │   ├── vulkan/                  # Vulkan 壁纸服务（主渲染管线）
│   │   │   │   ├── TestVulkanWallpaperService.kt  # Vulkan 壁纸服务入口
│   │   │   │   ├── VulkanRenderThread.kt          # Vulkan 渲染线程
│   │   │   │   ├── VulkanNative.kt                # JNI 接口
│   │   │   │   ├── LwpPackageReader.kt            # LWP 包解析器
│   │   │   │   └── LwpPathStore.kt                # LWP 路径管理
│   │   │   ├── deprecated/              # 废弃的 OpenGL ES 代码
│   │   │   │   ├── service/             # 旧 GLES 壁纸服务
│   │   │   │   ├── renderer/            # 旧 GLES 渲染器
│   │   │   │   ├── layer/               # 旧 GLES 图层
│   │   │   │   └── utils/               # 旧 GLES 工具类
│   │   │   └── GravitySensorManager.kt  # 传感器管理
│   │   ├── cpp/                         # Native 渲染核心
│   │   │   ├── platform/android/        # Android 平台适配层
│   │   │   │   ├── vulkan_shell.cpp     # Vulkan 渲染外壳
│   │   │   │   └── vulkan_renderer.cpp  # Vulkan 渲染器
│   │   │   └── render_core/             # 跨平台渲染核心
│   │   │       ├── include/render_core/ # 公共头文件
│   │   │       ├── shaders/             # GLSL 着色器源码（需编译为 SPIR-V）
│   │   │       └── src/                 # 核心渲染实现
│   │   │           └── layers/          # 各图层实现（雨滴、闪电、位图等）
│   │   ├── res/                         # 资源文件
│   │   │   └── xml/
│   │   │       └── vulkan_wallpaper.xml # Vulkan 壁纸服务配置
│   │   └── assets/                      # 资源文件
│   │       ├── 3.lwp                    # 测试用 LWP 包
│   │       └── lwp.key                  # AES-256 解密密钥（64位hex）
├── develop_documents/                   # 开发文档
│   ├── Android渲染流程.md               # 渲染流程说明（针对旧OpenGL版本）
│   ├── Android端LWP读取说明.md          # LWP 包格式与解析说明
│   └── 接入指南.md                      # render_core 接入指南
```

## 开发规范

### 代码规范

1. **命名规范**
   - 类名使用大驼峰命名法（PascalCase）
   - 方法和变量使用小驼峰命名法（camelCase）
   - 常量使用全大写加下划线（UPPER_SNAKE_CASE）
   - 使用有意义的中英文混合命名

2. **注释规范**
   - 所有公共类、方法必须添加中文注释
   - 复杂逻辑必须添加行内中文注释说明
   - 使用 KDoc/JavaDoc 格式编写文档注释

3. **代码风格**
   - 遵循 Kotlin 官方代码风格指南
   - 使用 4 空格缩进
   - 每行代码不超过 120 字符

### 性能要求

1. **渲染性能**
   - 保持 60 FPS 的流畅渲染
   - 避免在主线程进行耗时操作
   - 合理使用 GPU 资源

2. **电量消耗**
   - 优化传感器采样频率
   - 在屏幕关闭时降低渲染频率或暂停渲染
   - 避免内存泄漏

3. **资源管理**
   - 及时释放 Vulkan 资源（VkImage、VkBuffer、VkDeviceMemory 等）
   - 妥善管理纹理、缓冲区和描述符集
   - 注意传感器监听器的注册和注销
   - 遵循 Vulkan 对象生命周期管理最佳实践

## LWP 配置文件说明（已实现）

### LWP 文件格式

LWP（Live Wallpaper Package）是自定义的加密壁纸包格式，由桌面端 Python 软件生成。

#### 文件头结构

```
Offset  Size  描述
0       4     Magic = "LWPK"
4       2     Version (uint16, 大端)
6       2     Flags (uint16, 大端)；bit0=1 表示加密
8       16    IV（仅当 bit0=1 时存在，AES-256-CBC 初始向量）
...     N     Data（ZIP 明文或密文）
```

#### 加密方式

- **算法**：AES-256-CBC + PKCS7 填充
- **密钥长度**：32 字节（或 64 位 hex 字符串）
- **密钥文件**：`assets/lwp.key`（用于测试）或从安全存储/服务器获取

#### ZIP 内容结构

解密后为标准 ZIP 包，包含以下文件：

```
manifest.json       # 版本、生成信息等元数据
config.json         # 图层配置 {"layers": [...]}
textures/           # 位图资源目录
  embedded/
    xxx.png
    yyy.jpg
shaders/            # （可选）自定义着色器
```

#### 配置文件内容

1. **manifest.json**
   - 版本信息
   - 生成时间
   - 工具版本

2. **config.json**
   - 图层列表配置
   - 每个图层包含：
     - `kind`：图层类型（BITMAP、RAIN、LIGHTNING 等）
     - `bitmap_source`：位图来源（FILE 类型，路径如 "textures/embedded/xxx.png"）
     - 图层参数（位置、缩放、动画参数等）

### LWP 加载路径（优先级从高到低）

当前 `LwpPackageReader` 按以下顺序查找：

1. `getExternalFilesDir(null)/wallpaper.lwp`
2. `getExternalFilesDir(null)/current.lwp`
3. `filesDir/wallpaper.lwp`
4. `filesDir/current.lwp`
5. `assets/wallpaper.lwp`

**当前测试配置**：使用 `assets/3.lwp`

### 密钥加载路径

1. 与 `.lwp` 同目录的 `lwp.key`
2. `assets/lwp.key`（测试用）

详细实现见：[Android端LWP读取说明](develop_documents/Android端LWP读取说明.md)

## 开发优先级

1. **第一阶段**：基础框架（✅ 已完成）
   - ✅ 创建 Vulkan 壁纸服务（TestVulkanWallpaperService）
   - ✅ 实现 Vulkan 多层渲染管线（雨滴、闪电、位图）
   - ✅ 建立 LWP 配置文件加载机制（LwpPackageReader）
   - ✅ 实现 AES-256-CBC 解密支持
   - ✅ 实现 ZIP 包解析与资源提取

2. **第二阶段**：配置驱动渲染（🔄 进行中）
   - ✅ 从 LWP 包读取 config.json
   - ✅ 解析图层配置并加载位图资源
   - 🔲 根据配置动态创建图层
   - 🔲 实现触摸交互
   - 🔲 集成传感器支持（重力传感器）

3. **第三阶段**：优化和完善
   - 🔲 性能优化（帧率稳定性、内存占用）
   - 🔲 错误处理和日志记录完善
   - 🔲 用户设置界面
   - 🔲 支持热重载（监听文件变化）

## 注意事项

1. **权限管理**
   - 壁纸服务权限
   - 传感器访问权限
   - 存储读取权限（如需要）

2. **兼容性**
   - 支持 Android API 24 及以上版本
   - 考虑不同设备的屏幕尺寸和分辨率
   - 处理不同设备的传感器差异

3. **错误处理**
   - 配置文件缺失或损坏的处理
   - Vulkan 初始化失败的降级方案
   - 传感器不可用时的兼容处理
   - Vulkan 验证层错误的处理和调试

## 与桌面端协作

1. **LWP 文件格式规范**（已确定）
   - ✅ LWP 文件头格式（Magic、Version、Flags、IV）
   - ✅ AES-256-CBC 加密规范（PKCS7 填充）
   - ✅ ZIP 内容结构（manifest.json、config.json、textures/）
   - ✅ 密钥文件格式（32 字节或 64 位 hex）

2. **配置文件规范**
   - ✅ config.json 格式：`{"layers": [...]}`
   - ✅ 图层类型定义（BITMAP、RAIN、LIGHTNING 等）
   - ✅ 位图来源格式：`{"kind": "FILE", "value": "textures/embedded/xxx.png"}`
   - 🔲 更多图层参数规范（动画、交互等）

3. **测试与调试**
   - ✅ 当前测试文件：`assets/3.lwp`
   - ✅ 测试密钥：`assets/lwp.key`
   - 🔲 准备多个测试配置文件（不同图层组合）
   - 🔲 覆盖边界情况（加密/非加密、缺失文件等）

## 调试建议

1. 启用 Vulkan 验证层（Validation Layers）进行错误检查
2. 添加详细的日志输出（使用 Android Logcat）
3. 使用 Android Profiler 监控性能（GPU、内存、CPU）
4. 测试不同的传感器事件场景
5. 使用 RenderDoc 或 Android GPU Inspector 进行图形调试

## Vulkan Shader 源码维护

1. Vulkan 全屏管线的 GLSL 源码必须保留在 `app/src/main/cpp/render_core/shaders/`。
2. 修改 GLSL 后必须重新生成 SPIR-V，并同步更新 `app/src/main/cpp/render_core/src/fullscreen_shaders.cpp`。

## 核心技术实现

### LWP 包解析器（LwpPackageReader）

位置：`app/src/main/java/com/tyt/livewallpaperapplication/vulkan/LwpPackageReader.kt`

主要功能：
- 解析 LWP 文件头（Magic、Version、Flags）
- AES-256-CBC 解密（使用 javax.crypto）
- ZIP 包解压与资源提取
- manifest.json 和 config.json 解析

### LWP 路径管理（LwpPathStore）

位置：`app/src/main/java/com/tyt/livewallpaperapplication/vulkan/LwpPathStore.kt`

主要功能：
- 管理 LWP 文件的查找路径
- 管理解密密钥的查找路径
- 提供统一的文件访问接口

### Vulkan 渲染线程（VulkanRenderThread）

位置：`app/src/main/java/com/tyt/livewallpaperapplication/vulkan/VulkanRenderThread.kt`

主要功能：
- Vulkan 生命周期管理
- 渲染循环控制
- 与 Native 层通信
- LWP 资源加载与传递

## 相关文档

- [Android渲染流程](develop_documents/Android渲染流程.md) - 详细的渲染流程说明（基于旧 OpenGL ES 实现，部分概念仍适用）
- [Android端LWP读取说明](develop_documents/Android端LWP读取说明.md) - LWP 包格式与解析详细说明
- [render_core接入指南](app/src/main/cpp/render_core/接入指南.md) - Native 渲染核心使用说明

---

**记住：所有回复、代码注释、文档都必须使用中文！**

## 使用 Serena 查看代码
- 使用 `list_dir` 浏览目录，`get_symbols_overview`/`find_symbol` 定位类与方法，`read_file` 精读必要片段；避免无关文件全量读取。
- 项目根：`/Users/milos/IdeaProjects/LiveWallPaperProject/AndroidApplication`
- **主要代码路径**：
  - Kotlin 侧：`app/src/main/java/com/tyt/livewallpaperapplication/`
    - `vulkan/`：Vulkan 壁纸服务（主要实现）
      - `TestVulkanWallpaperService.kt`：壁纸服务入口
      - `VulkanRenderThread.kt`：渲染线程管理
      - `VulkanNative.kt`：JNI 接口
      - `LwpPackageReader.kt`：LWP 包解析器
      - `LwpPathStore.kt`：LWP 路径管理
    - `activity/`：主界面和测试界面（TestActivity.kt）
    - `GravitySensorManager.kt`：传感器管理（待集成）
    - `deprecated/`：**废弃的 OpenGL ES 代码**（service/layer/renderer/utils）
  - C++ 侧：`app/src/main/cpp/`
    - `platform/android/`：Android 平台 Vulkan 外壳
      - `vulkan_shell.cpp`：Vulkan 初始化与生命周期
      - `vulkan_renderer.cpp`：渲染器实现
    - `render_core/`：跨平台渲染核心
      - `include/render_core/`：公共头文件
      - `src/layers/`：各图层实现（bitmap_layer.cpp、rain_layer.cpp、lightning_layer.cpp 等）
      - `shaders/`：GLSL 着色器源码
  - 资源文件：
    - `app/src/main/assets/`：LWP 包和密钥文件
      - `3.lwp`：测试用 LWP 包
      - `lwp.key`：AES-256 解密密钥
    - `app/src/main/res/xml/`：壁纸服务配置
      - `vulkan_wallpaper.xml`：当前主服务配置
      - `my_wallpaper.xml`：已废弃的 GLES 服务配置
- 修改壁纸服务或 meta-data 时同步校验 `AndroidManifest.xml` 与 `res/xml/vulkan_wallpaper.xml`。
- 重要文档：
  - [Android端LWP读取说明](develop_documents/Android端LWP读取说明.md)：LWP 包格式与解析
  - [Android渲染流程](develop_documents/Android渲染流程.md)：渲染流程说明（基于旧 OpenGL 版本）
  - [render_core接入指南](app/src/main/cpp/render_core/接入指南.md)：Native 渲染核心使用说明
