# 阶段三：高级特性使用示例

## 概述

本文档提供阶段三高级特性的完整使用示例，包括：
1. **计算着色器 + 粒子系统**
2. **MRT + 辉光效果**

---

## 1. 粒子系统使用示例

### 基础示例：添加粒子效果

```kotlin
// MyWallpaperService.kt

class MyWallpaperService : GLWallpaperService() {

    override fun createRenderer(): GLSurfaceView.Renderer {
        // 创建传感器管理器
        val gravitySensorManager = GravitySensorManager(this)

        // 创建粒子图层
        val particleLayer = ParticleLayer(
            particleCount = 5000,            // 5000 个粒子
            particleSize = 0.015f,           // 粒子大小
            particleColor = floatArrayOf(    // 白色粒子
                1.0f, 1.0f, 1.0f
            )
        )

        // 创建渲染器
        val layers = listOf(particleLayer)
        val renderer = ParticleRenderer(gravitySensorManager, layers)

        return renderer
    }

    inner class MyGLEngine : GLEngine() {
        // ... 其余代码
    }
}
```

### 自定义粒子渲染器

```kotlin
class ParticleRenderer(
    private val gravitySensorManager: GravitySensorManager,
    private val layers: List<BaseLayer>
) : GLSurfaceView.Renderer {

    private val projectionMatrix = FloatArray(16)
    private var screenWidth: Float = 0f
    private var screenHeight: Float = 0f

    // 粒子图层（单独处理）
    private val particleLayers: List<ParticleLayer> = layers.filterIsInstance<ParticleLayer>()
    // 其他图层
    private val otherLayers: List<BaseLayer> = layers.filter { it !is ParticleLayer }

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        GLES32.glClearColor(0.0f, 0.0f, 0.0f, 1.0f)
        GLES32.glEnable(GLES32.GL_DEPTH_TEST)
        GLES32.glEnable(GLES32.GL_BLEND)
        GLES32.glBlendFunc(GLES32.GL_ONE, GLES32.GL_ONE_MINUS_SRC_ALPHA)

        // 初始化所有图层
        layers.forEach { it.initialize() }

        RenderUtils.createPerspectiveMatrix(1.0f).copyInto(projectionMatrix)
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        GLES32.glViewport(0, 0, width, height)
        screenWidth = width.toFloat()
        screenHeight = height.toFloat()

        val aspectRatio = screenWidth / screenHeight
        RenderUtils.createPerspectiveMatrix(aspectRatio).copyInto(projectionMatrix)
    }

    override fun onDrawFrame(gl: GL10?) {
        GLES32.glClear(GLES32.GL_COLOR_BUFFER_BIT or GLES32.GL_DEPTH_BUFFER_BIT)

        // 获取重力数据
        val gravity = gravitySensorManager.getGravity()

        // 更新粒子物理
        particleLayers.forEach { it.updateParticles(gravity) }

        // 渲染所有图层
        val aspectRatio = screenWidth / screenHeight
        layers.forEach { layer ->
            layer.draw(projectionMatrix, 0f, 0f, aspectRatio)
        }
    }
}
```

### 高级示例：多种粒子效果

```kotlin
// 创建多种粒子效果
val layers = listOf(
    // 白色背景粒子（缓慢移动）
    ParticleLayer(
        particleCount = 3000,
        particleSize = 0.01f,
        particleColor = floatArrayOf(0.8f, 0.8f, 0.9f)
    ),

    // 金色前景粒子（响应重力）
    ParticleLayer(
        particleCount = 2000,
        particleSize = 0.02f,
        particleColor = floatArrayOf(1.0f, 0.8f, 0.3f)
    )
)
```

---

## 2. 辉光效果使用示例

### 基础示例：为圆形添加辉光

```kotlin
// MyWallpaperService.kt

class MyWallpaperService : GLWallpaperService() {

    override fun createRenderer(): GLSurfaceView.Renderer {
        val gravitySensorManager = GravitySensorManager(this)

        // 使用支持辉光的圆形图层
        val layers = listOf(
            BloomCircleLayer(
                color = floatArrayOf(1.0f, 0.5f, 0.2f),  // 橙色
                baseZ = -3.0f,
                radiusScale = 0.6f,
                parallaxFactor = 1.0f,
                glowIntensity = 1.5f                      // 高发光强度
            ),
            BloomCircleLayer(
                color = floatArrayOf(0.3f, 0.7f, 1.0f),  // 蓝色
                baseZ = -5.0f,
                radiusScale = 0.8f,
                parallaxFactor = 1.5f,
                glowIntensity = 1.0f
            )
        )

        val renderer = BloomCircleRenderer(gravitySensorManager, layers)
        return renderer
    }
}
```

### 辉光渲染器实现

```kotlin
class BloomCircleRenderer(
    private val gravitySensorManager: GravitySensorManager,
    private val layers: List<BaseLayer>
) : GLSurfaceView.Renderer {

    private val projectionMatrix = FloatArray(16)
    private var screenWidth: Int = 0
    private var screenHeight: Int = 0

    // 辉光渲染器
    private var bloomRenderer: BloomRenderer? = null

    // 视差偏移
    private var currentOffsetX = 0f
    private var currentOffsetY = 0f
    private val smoothFactor = 0.2f
    private val maxOffsetRange = 0.5f

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        GLES32.glClearColor(0.0f, 0.0f, 0.0f, 1.0f)
        GLES32.glEnable(GLES32.GL_DEPTH_TEST)
        GLES32.glEnable(GLES32.GL_BLEND)
        GLES32.glBlendFunc(GLES32.GL_ONE, GLES32.GL_ONE_MINUS_SRC_ALPHA)

        // 初始化所有图层
        layers.forEach { it.initialize() }

        RenderUtils.createPerspectiveMatrix(1.0f).copyInto(projectionMatrix)
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        screenWidth = width
        screenHeight = height

        val aspectRatio = width.toFloat() / height.toFloat()
        RenderUtils.createPerspectiveMatrix(aspectRatio).copyInto(projectionMatrix)

        // 初始化辉光渲染器
        bloomRenderer = BloomRenderer(
            bloomIntensity = 0.8f,      // 辉光强度
            brightThreshold = 0.7f       // 亮度阈值
        )
        bloomRenderer?.initialize(width, height)

        android.util.Log.i("BloomRenderer", "辉光效果已启用")
    }

    override fun onDrawFrame(gl: GL10?) {
        // 获取重力数据并更新视差
        val gravity = gravitySensorManager.getGravity()
        updateParallaxOffset(gravity)

        val aspectRatio = screenWidth.toFloat() / screenHeight.toFloat()

        // === 使用辉光渲染器 ===
        if (bloomRenderer != null) {
            // 第一遍：渲染场景到 FBO
            bloomRenderer?.beginScene()

            // 渲染所有图层
            layers.forEach { layer ->
                layer.draw(projectionMatrix, currentOffsetX, currentOffsetY, aspectRatio)
            }

            // 第二遍和第三遍：模糊高亮 + 合成到屏幕
            bloomRenderer?.endSceneAndApplyBloom()
        } else {
            // 降级方案：直接渲染（无辉光）
            GLES32.glClear(GLES32.GL_COLOR_BUFFER_BIT or GLES32.GL_DEPTH_BUFFER_BIT)
            layers.forEach { layer ->
                layer.draw(projectionMatrix, currentOffsetX, currentOffsetY, aspectRatio)
            }
        }
    }

    private fun updateParallaxOffset(gravity: FloatArray) {
        val offsetScale = maxOffsetRange / 9.8f
        val targetOffsetX = gravity[0] * offsetScale
        val targetOffsetY = -gravity[1] * offsetScale

        currentOffsetX += (targetOffsetX - currentOffsetX) * smoothFactor
        currentOffsetY += (targetOffsetY - currentOffsetY) * smoothFactor
    }
}
```

### 高级示例：调整辉光参数

```kotlin
// 动态调整辉光强度
bloomRenderer?.setBloomIntensity(1.2f)  // 0.0-2.0

// 动态调整亮度阈值
bloomRenderer?.setBrightThreshold(0.6f)  // 0.0-1.0
```

### 辉光效果的两级控制系统

辉光效果提供了**两级控制系统**，可以精细调整视觉效果：

#### 第一级：单个圆形的发光强度 (glowIntensity)

- **位置**：`BloomCircleLayer` 构造函数参数
- **作用范围**：单个圆形图层
- **控制内容**：该圆形提取到高亮纹理时的亮度倍率
- **推荐范围**：0.5 - 2.0
- **使用场景**：
  - 让特定圆形比其他圆形更亮/更暗
  - 创建层次感（前景圆形更亮）
  - 营造焦点（主体圆形高亮）

```kotlin
// 示例：不同的发光强度
val layers = listOf(
    BloomCircleLayer(
        color = floatArrayOf(1.0f, 0.3f, 0.3f),
        baseZ = -3.0f,
        radiusScale = 0.6f,
        parallaxFactor = 1.0f,
        glowIntensity = 1.8f  // 前景圆形：高发光强度
    ),
    BloomCircleLayer(
        color = floatArrayOf(0.3f, 0.3f, 1.0f),
        baseZ = -5.0f,
        radiusScale = 0.8f,
        parallaxFactor = 1.5f,
        glowIntensity = 0.8f  // 背景圆形：低发光强度
    )
)
```

#### 第二级：全局辉光强度和阈值

- **位置**：`BloomRenderer` 构造函数参数和方法
- **作用范围**：整个场景

**bloomIntensity（辉光叠加强度）**
- **推荐范围**：0.0 - 2.0
- **默认值**：0.8
- **效果**：
  - 0.0：无辉光效果（只显示原图）
  - 1.0：标准辉光效果
  - 2.0：强烈辉光效果（可能过曝）

```kotlin
bloomRenderer = BloomRenderer(
    bloomIntensity = 1.2f  // 辉光叠加强度
)
bloomRenderer?.initialize(width, height)

// 运行时动态调整
bloomRenderer?.setBloomIntensity(0.5f)
```

**brightThreshold（亮度阈值）**
- **推荐范围**：0.0 - 1.0
- **默认值**：0.6
- **效果**：
  - 0.0：所有非黑色区域都产生辉光
  - 0.5：中等亮度以上产生辉光
  - 0.9：仅最亮的区域产生辉光
- **亮度计算公式**：`brightness = 0.299 × R + 0.587 × G + 0.114 × B`（感知亮度）

```kotlin
bloomRenderer = BloomRenderer(
    bloomIntensity = 0.8f,
    brightThreshold = 0.6f  // 降低阈值，更多区域产生辉光
)
bloomRenderer?.initialize(width, height)

// 运行时动态调整
bloomRenderer?.setBrightThreshold(0.7f)
```

#### 两级控制的协同工作原理

```
[第一遍：MRT 渲染]
  ↓
BloomCircleLayer 绘制
  ├─ 输出1：原始颜色 → colorTexture
  └─ 输出2：高亮区域 → brightnessTexture
      ├─ 判断条件：brightness > brightThreshold  ← 全局阈值
      └─ 如果通过：color × glowIntensity        ← 单个圆形强度
  ↓
[第二遍：高斯模糊]
  ↓
对 brightnessTexture 进行水平+垂直模糊 → blurTexture
  ↓
[第三遍：合成]
  ↓
最终结果 = colorTexture + blurTexture × bloomIntensity  ← 全局叠加强度
```

#### 调参指南

**场景1：柔和梦幻效果**
```kotlin
// 单个圆形：中等发光
glowIntensity = 1.0f

// 全局设置：低阈值 + 中等叠加
brightThreshold = 0.5f
bloomIntensity = 0.6f
```

**场景2：强烈科技感**
```kotlin
// 单个圆形：高发光
glowIntensity = 2.0f

// 全局设置：高阈值 + 高叠加
brightThreshold = 0.8f
bloomIntensity = 1.5f
```

**场景3：微妙细腻光晕**
```kotlin
// 单个圆形：低发光
glowIntensity = 0.5f

// 全局设置：中阈值 + 低叠加
brightThreshold = 0.7f
bloomIntensity = 0.4f
```

#### 常见问题

**Q1: brightThreshold 和 glowIntensity 有什么区别？**
- `brightThreshold`：决定**是否产生辉光**（阈值判断）
- `glowIntensity`：决定**辉光的强度**（亮度倍率）

**Q2: 为什么调整 brightThreshold 后效果不明显？**
可能原因：
1. 圆形颜色太暗，亮度始终低于阈值
2. glowIntensity 太低，即使通过阈值也不明显
3. bloomIntensity 太低，合成时辉光被弱化

**Q3: 如何让特定圆形"不发光"？**
- 方法1：使用普通的 `CircleLayer` 而不是 `BloomCircleLayer`
- 方法2：设置 `glowIntensity = 0.0f`
- 方法3：使用深色（低亮度）颜色，配合高 `brightThreshold`

**Q4: 运行时可以调整哪些参数？**
- ✅ `bloomIntensity`（通过 `BloomRenderer.setBloomIntensity()`）
- ✅ `brightThreshold`（通过 `BloomRenderer.setBrightThreshold()`）
- ❌ `glowIntensity`（在 BloomCircleLayer 构造时固定）

---

## 3. 组合特性：粒子 + 辉光

### 完整示例：发光粒子壁纸

```kotlin
class MyWallpaperService : GLWallpaperService() {

    override fun createRenderer(): GLSurfaceView.Renderer {
        val gravitySensorManager = GravitySensorManager(this)

        // 创建图层
        val layers = listOf(
            // 背景圆形（有辉光）
            BloomCircleLayer(
                color = floatArrayOf(0.9f, 0.3f, 0.3f),
                baseZ = -5.0f,
                radiusScale = 0.8f,
                parallaxFactor = 1.5f,
                glowIntensity = 1.2f
            ),

            // 前景圆形（有辉光）
            BloomCircleLayer(
                color = floatArrayOf(0.3f, 0.6f, 0.9f),
                baseZ = -3.0f,
                radiusScale = 0.6f,
                parallaxFactor = 1.0f,
                glowIntensity = 1.0f
            ),

            // 粒子效果
            ParticleLayer(
                particleCount = 3000,
                particleSize = 0.015f,
                particleColor = floatArrayOf(1.0f, 1.0f, 0.8f)
            )
        )

        return CombinedRenderer(gravitySensorManager, layers)
    }
}

class CombinedRenderer(
    private val gravitySensorManager: GravitySensorManager,
    private val layers: List<BaseLayer>
) : GLSurfaceView.Renderer {

    private val projectionMatrix = FloatArray(16)
    private var screenWidth: Int = 0
    private var screenHeight: Int = 0

    private var bloomRenderer: BloomRenderer? = null

    private val particleLayers: List<ParticleLayer> = layers.filterIsInstance<ParticleLayer>()

    private var currentOffsetX = 0f
    private var currentOffsetY = 0f
    private val smoothFactor = 0.2f
    private val maxOffsetRange = 0.5f

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        GLES32.glClearColor(0.0f, 0.0f, 0.0f, 1.0f)
        GLES32.glEnable(GLES32.GL_DEPTH_TEST)
        GLES32.glEnable(GLES32.GL_BLEND)
        GLES32.glBlendFunc(GLES32.GL_ONE, GLES32.GL_ONE_MINUS_SRC_ALPHA)

        layers.forEach { it.initialize() }
        RenderUtils.createPerspectiveMatrix(1.0f).copyInto(projectionMatrix)
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        screenWidth = width
        screenHeight = height

        val aspectRatio = width.toFloat() / height.toFloat()
        RenderUtils.createPerspectiveMatrix(aspectRatio).copyInto(projectionMatrix)

        // 初始化辉光渲染器
        bloomRenderer = BloomRenderer(
            bloomIntensity = 0.9f,
            brightThreshold = 0.65f
        )
        bloomRenderer?.initialize(width, height)
    }

    override fun onDrawFrame(gl: GL10?) {
        val gravity = gravitySensorManager.getGravity()
        updateParallaxOffset(gravity)

        // 更新粒子物理
        particleLayers.forEach { it.updateParticles(gravity) }

        val aspectRatio = screenWidth.toFloat() / screenHeight.toFloat()

        // 使用辉光渲染
        bloomRenderer?.let { bloom ->
            bloom.beginScene()

            // 渲染所有图层
            layers.forEach { layer ->
                layer.draw(projectionMatrix, currentOffsetX, currentOffsetY, aspectRatio)
            }

            bloom.endSceneAndApplyBloom()
        }
    }

    private fun updateParallaxOffset(gravity: FloatArray) {
        val offsetScale = maxOffsetRange / 9.8f
        val targetOffsetX = gravity[0] * offsetScale
        val targetOffsetY = -gravity[1] * offsetScale

        currentOffsetX += (targetOffsetX - currentOffsetX) * smoothFactor
        currentOffsetY += (targetOffsetY - currentOffsetY) * smoothFactor
    }
}
```

---

## 4. 性能优化建议

### 粒子系统优化

```kotlin
// 根据设备性能调整粒子数量
fun detectParticleCount(): Int {
    val activityManager = getSystemService(Context.ACTIVITY_SERVICE) as ActivityManager
    val configInfo = activityManager.deviceConfigurationInfo

    return when {
        configInfo.reqGlEsVersion >= 0x00030002 -> {
            // 高端设备：10000 粒子
            10000
        }
        configInfo.reqGlEsVersion >= 0x00030000 -> {
            // 中端设备：5000 粒子
            5000
        }
        else -> {
            // 低端设备：不使用粒子
            0
        }
    }
}

// 使用示例
val particleCount = detectParticleCount()
if (particleCount > 0) {
    layers.add(ParticleLayer(particleCount = particleCount))
}
```

### 辉光效果优化

```kotlin
// 根据设备性能决定是否启用辉光
fun shouldEnableBloom(): Boolean {
    val glRenderer = GLES32.glGetString(GLES32.GL_RENDERER) ?: ""

    // 高端 GPU 才启用辉光
    return glRenderer.contains("Adreno 6") ||
           glRenderer.contains("Mali-G7") ||
           glRenderer.contains("Apple")
}

// 使用示例
override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
    // ...

    if (shouldEnableBloom()) {
        bloomRenderer = BloomRenderer(0.8f, 0.7f)
        bloomRenderer?.initialize(width, height)
        android.util.Log.i("Renderer", "辉光效果已启用")
    } else {
        android.util.Log.i("Renderer", "辉光效果已禁用（设备性能限制）")
    }
}
```

---

## 5. 常见问题

### Q1: 粒子数量上限是多少？
**A**: 取决于设备性能。推荐范围：
- 低端设备：1000-3000
- 中端设备：3000-5000
- 高端设备：5000-10000
- 旗舰设备：10000-20000

### Q2: 辉光效果为什么很卡？
**A**: 辉光需要多次渲染通道，性能开销较大。建议：
- 降低辉光强度
- 减少模糊次数
- 仅在高端设备启用

### Q3: 如何调试 OpenGL 错误？
**A**: 使用 `RenderUtils.checkGLError()`：
```kotlin
GLES32.glDrawArrays(...)
RenderUtils.checkGLError("绘制粒子")
```

### Q4: 粒子系统和辉光可以同时使用吗？
**A**: 可以！但注意性能：
- 粒子数量建议减半
- 辉光强度适当降低
- 在中高端设备上测试

### Q5: 如何让粒子响应触摸？
**A**: 在 `ParticleLayer` 中添加：
```kotlin
fun applyForce(x: Float, y: Float, strength: Float) {
    // 在计算着色器中添加外力支持
    // uniform vec2 uForcePosition;
    // uniform float uForceStrength;
}
```

---

## 6. 效果预览

### 粒子系统效果
- ✨ 5000 个粒子实时模拟
- 🌊 响应手机倾斜
- 💫 边界碰撞反弹
- ⏱️ 自动重生循环

### 辉光效果
- 🌟 发光圆形
- 💡 高亮提取
- 🌈 高斯模糊
- ✨ 自然叠加

### 组合效果
- 🎆 发光粒子雨
- 🌠 星空壁纸
- 🔮 梦幻泡泡
- 🌌 宇宙星云

---

## 7. 下一步

1. **测试运行**：在真机上测试效果
2. **性能分析**：使用 Android Profiler 监控
3. **用户设置**：添加粒子数量、辉光强度的设置选项
4. **更多效果**：尝试不同的颜色、大小、速度组合

---

**作者**: tyt
**项目**: Android 动态壁纸应用
**OpenGL ES 版本**: 3.2
