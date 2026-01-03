# Android 渲染流程（结构文档）

本文档基于当前仓库 Android 端代码整理，目标是把“从壁纸服务到每帧 OpenGL ES 渲染”的结构与时序讲清楚，方便：

- 快速定位渲染入口与线程模型
- 理解多 Pass 管线（Bloom + 后处理）
- 新增/改造图层（Layer）时遵循统一接口与约束
- 排查 Wallpaper 预览/壁纸模式下的 EGLContext 与默认 FBO 差异问题

说明：本文件为 Android 端同名文档的镜像，Android 工程位于 `../AndroidApplication/`。

## 1. 关键入口与模块边界

### 1.1 壁纸服务入口（Service / Engine）

- `../AndroidApplication/app/src/main/java/com/tyt/livewallpaperapplication/service/MyWallpaperService.kt`
  - 继承 `GLWallpaperService`
  - `createRenderer()`：构造 `CircleRenderer(gravitySensorManager, layers)` 并返回
  - `onCreateEngine()`：返回自定义 `MyGLEngine()`，用于在可见性变化时注册/注销传感器

- `../AndroidApplication/app/src/main/java/com/tyt/livewallpaperapplication/service/GLWallpaperService.kt`
  - 继承 Android `WallpaperService`
  - 内部类 `GLEngine` 管理 `GLThread`
  - 内部类 `GLThread` 管理 EGL + 渲染循环（模拟 `GLSurfaceView` 的工作方式）

### 1.2 渲染器入口（Renderer）

- `../AndroidApplication/app/src/main/java/com/tyt/livewallpaperapplication/renderer/CircleRenderer.kt`
  - 实现 `GLSurfaceView.Renderer`
  - 管理：
    - 图层列表（`BaseLayer` 的实现类）
    - `BloomRenderer`（颜色/亮度分离 + 模糊）
    - `PostRenderer`（屏幕级合成 + 可选雨滴折射）
  - 在 `onDrawFrame()` 中组织多 Pass 流程

### 1.3 图层接口（Layer）

- `../AndroidApplication/app/src/main/java/com/tyt/livewallpaperapplication/layer/BaseLayer.kt`
  - 定义所有图层统一的生命周期与绘制接口：
    - `initialize()`：创建 GL 资源（Program / VAO / VBO / 纹理 / FBO 等）
    - `setAspectRatio(ratio)`：渲染器在 `onSurfaceChanged` 中下发宽高比
    - `onSurfaceSizeChanged(width, height)`：需要像素尺寸的图层（如 FBO）在此创建/重建
    - `drawColorPass(...)`：主场景颜色 Pass（预乘 Alpha）
    - `needsBrightnessPass` + `drawBrightnessPass(...)`：Bloom 的亮度 Pass（加法混合）
    - `needsPostPass` + `drawPostPass(postRenderer)`：场景完成后执行的后处理前置（例如生成雨滴纹理）
    - `release()`：释放 GL 资源（注意 EGLContext 生命周期）

## 2. 线程模型与数据流

### 2.1 线程划分

1. **主线程（UI/Service 线程）**
   - 创建/销毁壁纸 Engine
   - 接收可见性回调 `onVisibilityChanged`
   - 触发 `SurfaceHolder` 生命周期回调（由系统驱动）

2. **传感器回调线程（通常由系统调度，回调可能在主线程或专用线程）**
   - `GravitySensorManager.onSensorChanged()` 写入重力数据
   - 使用 `AtomicReference<floatArray>` 做线程安全共享

3. **GL 渲染线程（GLThread）**
   - EGL 初始化、创建上下文、绑定窗口 Surface
   - 调用 `Renderer.onSurfaceCreated/onSurfaceChanged/onDrawFrame`
   - 循环 `eglSwapBuffers`

### 2.2 传感器数据如何进入渲染

- `../AndroidApplication/app/src/main/java/com/tyt/livewallpaperapplication/GravitySensorManager.kt`
  - 传感器回调中写 `gravityDataRef`
  - 渲染线程每帧 `getGravity()` 读最新值

- `CircleRenderer.onDrawFrame()`：
  - `gravitySensorManager.getGravity()` -> `updateParallaxOffset()`（视差平滑）+ `updateRotationState()`（旋转平滑）
  - 将平滑后的 offset/rotation 作为参数传给各个图层的 draw 方法

## 3. EGL/Surface 生命周期与调用时序

### 3.1 Engine 生命周期（GLWallpaperService.GLEngine）

以 `../AndroidApplication/app/src/main/java/com/tyt/livewallpaperapplication/service/GLWallpaperService.kt` 为准：

1. `GLEngine.onCreate()`：创建 `renderer = createRenderer()`
2. `GLEngine.onSurfaceCreated(holder)`：
   - 创建 `GLThread(context, holder, renderer)` 并 `start()`
3. `GLEngine.onSurfaceChanged(width, height)`：
   - 透传到 `glThread.onSurfaceChanged(width, height)`（设置标记，交由 GLThread 在渲染循环中处理）
4. `GLEngine.onVisibilityChanged(visible)`：
   - 透传 `glThread.onResume()/onPause()`（控制渲染循环 sleep/continue）
5. `GLEngine.onSurfaceDestroyed/onDestroy()`：
   - `glThread.requestExitAndWait()`，等待线程退出并清理 EGL

### 3.2 GLThread 生命周期（EGL 初始化与渲染循环）

`GLThread.run()` 的关键点：

- `initGL()`：
  - 选择 EGLConfig
  - 调用 `RenderUtils.getSupportedGLVersion()` + `RenderUtils.createContextAttributesForEGL15(3, 2, supported)` 创建上下文属性
  - `eglCreateContext` + `eglCreateWindowSurface` + `eglMakeCurrent`
- 调用 `renderer.onSurfaceCreated(null, null)`
- **等待第一次有效的尺寸**：
  - Wallpaper 预览/壁纸模式初始化时序可能不同，GLThread 会等待 `sizeChanged` 被置位
  - 等到有 `width/height` 后再调用 `renderer.onSurfaceChanged(null, width, height)`
- 主循环（简化）：
  - 若 `paused`：sleep 并跳过渲染
  - 若 `sizeChanged`：调用 `renderer.onSurfaceChanged(...)`
  - 调用 `renderer.onDrawFrame(null)`
  - `eglSwapBuffers(display, surface)`
- finally：`cleanupGL()` 解绑上下文并销毁 EGL 资源

## 4. 渲染管线总览（CircleRenderer）

### 4.1 图层排序与分组

`CircleRenderer` 构造时做了两类处理：

- **按 Z 深度排序**：`sortedLayers = layers.sortedBy { it.baseZ }`
  - `baseZ` 为负数，越小越远（例如 `-9` 比 `-2` 更远）
- **按类型分组优化更新**：
  - `particleLayers = sortedLayers.filterIsInstance<ParticleLayer>()`
  - `lightningLayers = sortedLayers.filterIsInstance<LightningLayer>()`
  - 这些图层需要在 draw 前先做物理/生成更新（计算着色器）

### 4.2 onSurfaceCreated：状态准备（不创建图层资源）

`CircleRenderer.onSurfaceCreated()` 主要做“GL 状态初始化”，并刻意不初始化图层：

- `glClearColor(0, 0, 0, 1)`
- 启用深度测试：`GL_DEPTH_TEST`，`GL_LESS`
- 启用深度写入：`glDepthMask(true)`
- 启用混合（预乘 Alpha）：`glBlendFunc(ONE, ONE_MINUS_SRC_ALPHA)`
- **关键策略**：不在这里 `layer.initialize()`，因为此时可能还没有正确的宽高与宽高比

### 4.3 onSurfaceChanged：尺寸确定后初始化资源

`CircleRenderer.onSurfaceChanged(width, height)` 的关键步骤：

1. **保存系统默认 FBO**
   - `glGetIntegerv(GL_FRAMEBUFFER_BINDING)` 获取当前默认帧缓冲
   - 注意：在 `WallpaperService` 模式下，这个默认 FBO **不一定是 0**
2. 设置 viewport + 计算宽高比
3. **首次初始化图层 GL 资源**
   - `if (!layersInitialized) layers.forEach { it.initialize() }`
4. 给所有图层下发宽高比
   - `layer.setAspectRatio(aspectRatio)`
5. 初始化屏幕级后处理器：
   - `BloomRenderer.initialize(width, height)`
   - `PostRenderer.initialize(width, height)` + 设置折射/高光强度
6. **恢复系统默认 FBO**
   - `BloomRenderer.createFramebuffers()` 内部会 `glBindFramebuffer(..., 0)`
   - Wallpaper 场景下，这会导致后续渲染输出目标错误，因此必须恢复到 `systemDefaultFBO`
7. 通知需要像素尺寸的图层（典型是需要创建 FBO 的图层）
   - `layer.onSurfaceSizeChanged(width, height)`

### 4.4 onDrawFrame：每帧多 Pass 执行顺序

当前实现下，每帧的主要步骤如下（省略日志与保护分支）：

1. 将 `systemDefaultFBO` 下发给 `PostRenderer`（用于最终输出）
2. 清屏（颜色 + 深度）
3. 读取重力并更新视差/旋转（带平滑）
4. 更新需要计算着色器的图层
   - `ParticleLayer.updateParticles(gravity)`
   - `LightningLayer.updateLightning()`
5. **Bloom Pass 组（由 BloomRenderer 驱动）**
   - Pass 1：`bloomRenderer.beginColorPass()`
     - 渲染所有图层 `drawColorPass(...)`
   - Pass 2：`bloomRenderer.beginBrightnessPass()`
     - 仅对 `layer.needsBrightnessPass == true` 的图层调用 `drawBrightnessPass(...)`
     - 此 Pass 使用加法混合，叠加“会发光的部分”
   - Pass 3-5：`bloomRenderer.endSceneAndBlurOnly()`
     - 对亮度纹理执行多次水平/垂直高斯模糊迭代
6. **Post Pass（由 PostRenderer 驱动）**
   - `postRenderer.beginPostPass()`：绑定默认 FBO 并设置 viewport
   - 对 `layer.needsPostPass == true` 的图层调用 `drawPostPass(postRenderer)`
     - 典型：`RainLayer` 在此生成雨滴法线/遮罩纹理
   - `postRenderer.endPostPassAndScene(colorTexture, bloomTexture, rainTexture)`
     - 合成：场景颜色 + Bloom +（可选）雨滴折射
     - 输出到 `defaultFramebuffer`（即 `systemDefaultFBO`）

## 5. BloomRenderer：颜色/亮度分离与模糊

代码位置：`../AndroidApplication/app/src/main/java/com/tyt/livewallpaperapplication/renderer/BloomRenderer.kt`

### 5.1 渲染目标（纹理与 FBO）

- Color Pass 输出：`colorTexture`（RGBA8）
- Brightness / Blur 输出：使用 `RGBA16F`（半精度 HDR），避免辉光亮度被截断
- `depthRBO`：深度渲染缓冲，颜色与亮度 Pass 共享
  - 亮度 Pass 读取深度（只读），实现辉光遮挡关系一致

### 5.2 GL 状态约定

- Color Pass：
  - 预乘 Alpha 混合：`ONE, ONE_MINUS_SRC_ALPHA`
  - 深度测试启用，深度写入开启
- Brightness Pass：
  - 加法混合：`ONE, ONE`
  - 深度测试启用，但 `glDepthMask(false)`（只读深度）
- 模糊 Pass：
  - 禁用深度测试与混合

### 5.3 与图层的接口约定

`CircleRenderer` 只会在 Brightness Pass 调用 `layer.drawBrightnessPass()`，前提是：

- `layer.needsBrightnessPass == true`

典型需要亮度 Pass 的图层：

- `BitmapLayer`：启用边缘辉光或边框高亮时（`enableEdgeGlow || highlightFrame`）
- `BloomCircleLayer`：始终需要（`override val needsBrightnessPass = true`）
- `LightningLayer`：始终需要（`override val needsBrightnessPass = true`）

## 6. PostRenderer：最终合成与雨滴折射

代码位置：`../AndroidApplication/app/src/main/java/com/tyt/livewallpaperapplication/renderer/PostRenderer.kt`

### 6.1 默认 FBO 的特殊性

在 WallpaperService 场景下，“默认帧缓冲”可能不是 0。当前策略是：

- `CircleRenderer.onSurfaceChanged()` 记录 `systemDefaultFBO`
- `CircleRenderer.onDrawFrame()` 每帧调用 `postRenderer.setDefaultFramebuffer(systemDefaultFBO)`
- `PostRenderer.endPostPassAndScene()` 重新绑定 `defaultFramebuffer`，确保输出到正确目标

### 6.2 合成输入

`endPostPassAndScene(sceneColor, bloomTexture, rainNormalTexture)`：

- `uSceneColor`：Bloom 前的颜色输出（来自 `BloomRenderer.getColorTexture()`）
- `uBloomTex`：模糊后的高亮（来自 `BloomRenderer.getBloomTexture()`）
- `uRainNormal`：雨滴法线/遮罩纹理（可选，0 表示没有雨滴）
- `uScreenSize`：用于把“像素级折射强度”转换为纹理坐标偏移

## 7. RainLayer：雨滴法线/遮罩纹理的生成

代码位置：`../AndroidApplication/app/src/main/java/com/tyt/livewallpaperapplication/layer/RainLayer.kt`

### 7.1 为什么只在 Post Pass 绘制

雨滴层的产物不是“直接可见的颜色”，而是供后处理使用的“屏幕空间法线/遮罩”。因此：

- `drawColorPass()` / `drawBrightnessPass()` 空实现
- `override val needsPostPass = true`
- `drawPostPass(postRenderer)`：绘制到自己的 `rainFbo`，生成 `rainTexture`

### 7.2 输出纹理通道约定（非常重要）

雨滴输出 `RGBA8`，含义如下：

- **R,G**：法线 `normal.xy`，编码到 `[0,1]`（解码：`xy = rg * 2 - 1`）
- **B**：`fresnelCaustic`（当前实现只保留菲涅尔近似，用于边缘暗化/高光）
- **A**：遮罩 `mask`（0-1，表示折射混合权重）

清屏颜色使用：`(0.5, 0.5, 1.0, 0.0)`，代表“默认法线(0,0,1) 且 mask=0”。

### 7.3 分辨率缩放

`renderScale` 允许用较低分辨率生成雨滴纹理以省性能：

- `screenWidth = max(1, (width * renderScale).toInt())`
- `screenHeight = max(1, (height * renderScale).toInt())`

此时折射强度在 `PostRenderer` 会通过 `uScreenSize` 做自适应换算。

### 7.4 EGLContext 切换处理

预览与壁纸模式可能同时存在两个 Engine，各自有独立 EGLContext。`RainLayer` 通过：

- `GlContextUtils.currentEglContextHandle()`
- 记录 `eglContextHandle`

来判断是否发生上下文切换，并在切换时“丢弃旧句柄并重建”，避免跨上下文 `glDelete` 或复用错误的 program/vao/fbo。

## 8. 新增图层的接入清单（建议）

要新增一个图层并接入当前管线，建议按以下清单实现：

1. 继承 `BaseLayer`
2. 在 `initialize()` 创建所有依赖 EGLContext 的 GL 对象（program/vao/vbo/texture/fbo）
3. 若需要像素尺寸创建 FBO（或依赖真实分辨率的参数），实现 `onSurfaceSizeChanged(width, height)`
4. 在 `drawColorPass()` 实现主场景颜色绘制（建议遵循预乘 Alpha）
5. 若需要参与辉光：
   - `override val needsBrightnessPass = true`
   - 实现 `drawBrightnessPass()`，并使用加法混合假设（由 BloomRenderer 统一设置）
6. 若需要给后处理提供额外纹理（如法线/遮罩）：
   - `override val needsPostPass = true`
   - 在 `drawPostPass(postRenderer)` 里生成纹理
7. 若图层可能在多个 EGLContext 下被重复创建：
   - 参考 `RainLayer/ParticleLayer/BitmapLayer` 的“上下文句柄隔离策略”

## 9. 常见问题与排查指引（与本项目实现强相关）

1. **黑屏 / 不出图，但没有崩溃**
   - 优先检查默认 FBO 是否正确：Wallpaper 模式下默认 FBO 可能不是 0
   - 检查是否在创建/切换 FBO 后恢复了 `systemDefaultFBO`

2. **预览正常，设置为壁纸后异常（或反过来）**
   - 高概率是 EGLContext 不同导致“复用旧 program/uniform/vao 句柄”
   - 优先检查是否存在 `companion object` 静态缓存的 GL 句柄
   - 参考 `BitmapLayer` 的 ThreadLocal 共享资源策略

3. **图层大小/宽高比不对**
   - 确认图层是否依赖 `setAspectRatio()` 下发的宽高比
   - 确认图层是否正确使用 `projectionMatrix`

4. **雨滴折射效果不明显或出现条纹**
   - 检查雨滴纹理 RGBA 通道约定是否一致
   - 检查 `PostRenderer` 中 `uRefractionStrength` 与 `uScreenSize` 的组合是否合理