# LightningLayer 使用示例

## 基本使用

在 `MyWallpaperService.kt` 中添加 LightningLayer：

```kotlin
import com.tyt.livewallpaperapplication.layer.LightningLayer

override fun createRenderer(): GLSurfaceView.Renderer {
    val layers = listOf(
        // 其他图层...

        // 添加闪电层
        LightningLayer(
            baseZ = -2.0f,              // Z轴深度
            intensity = 3,              // 烈度：每次生成3条闪电
            frequency = 2.0f,           // 频率：每2秒生成一次
            trunkWidth = 0.015f,        // 主干宽度
            branchProbability = 0.5f,   // 分支概率50%
            lightningColor = floatArrayOf(0.6f, 0.8f, 1.0f),  // 冷蓝色
            glowIntensity = 4.0f,       // 强辉光
            turbulenceStrength = 0.3f   // 中等扭曲
        )
    )

    return CircleRenderer(gravitySensorManager, layers)
}
```

## 参数说明

### 基础参数
- **baseZ**: Z轴深度位置（负值，例如 -1.0 到 -5.0）
- **parallaxFactor**: 视差移动系数（闪电通常设为 0.0，不使用视差）
- **rotationFactor**: 旋转响应系数（闪电通常设为 0.0，不旋转）

### 生成控制参数
- **intensity**: 烈度，每次生成的闪电数量
  - 范围：1-5
  - 推荐：2-3（适中效果）

- **frequency**: 频率，生成间隔（秒）
  - 范围：0.5-5.0
  - 推荐：1.5-3.0（适中频率）

### 外观参数
- **trunkWidth**: 主干宽度（NDC空间）
  - 范围：0.008-0.02
  - 推荐：0.012（适中粗细）

- **branchWidthScale**: 分支宽度系数（相对主干）
  - 范围：0.3-0.7
  - 推荐：0.5（分支是主干的一半粗）

- **trunkLengthScale**: 主干长度（屏幕高度比例）
  - 范围：0.5-1.5
  - 推荐：0.8（从顶部延伸到80%屏幕高度）

- **branchProbability**: 分支概率
  - 范围：0.0-1.0
  - 推荐：0.4（40%的主干段会生成分支）

- **lightningColor**: 闪电颜色主色调（RGB）
  - 默认：`floatArrayOf(0.7f, 0.9f, 1.0f)` - 电蓝白色
  - 示例：
    - 冷蓝色：`floatArrayOf(0.6f, 0.8f, 1.0f)`
    - 暖黄色：`floatArrayOf(1.0f, 0.8f, 0.6f)`
    - 紫罗兰：`floatArrayOf(0.9f, 0.5f, 1.0f)`

- **glowIntensity**: 辉光强度倍数
  - 范围：1.0-5.0
  - 推荐：3.0-4.0（强烈辉光）

- **turbulenceStrength**: 扭曲动画强度
  - 范围：0.0-1.0
  - 推荐：0.2（轻微扭曲）

## 效果预设

### 1. 暴风闪电（频繁、强烈）
```kotlin
LightningLayer(
    baseZ = -2.0f,
    intensity = 5,              // 最大烈度
    frequency = 0.8f,           // 快速生成
    trunkWidth = 0.018f,        // 粗壮闪电
    branchProbability = 0.6f,   // 多分支
    lightningColor = floatArrayOf(0.9f, 0.9f, 1.0f),  // 纯白
    glowIntensity = 5.0f,       // 最强辉光
    turbulenceStrength = 0.4f   // 强烈扭曲
)
```

### 2. 优雅闪电（稀疏、细腻）
```kotlin
LightningLayer(
    baseZ = -3.0f,
    intensity = 1,              // 单条闪电
    frequency = 3.5f,           // 慢速生成
    trunkWidth = 0.008f,        // 细腻闪电
    branchProbability = 0.3f,   // 少分支
    lightningColor = floatArrayOf(0.7f, 0.85f, 1.0f),  // 淡蓝
    glowIntensity = 2.5f,       // 柔和辉光
    turbulenceStrength = 0.1f   // 轻微扭曲
)
```

### 3. 魔法闪电（紫色、梦幻）
```kotlin
LightningLayer(
    baseZ = -2.5f,
    intensity = 3,
    frequency = 2.0f,
    trunkWidth = 0.012f,
    branchProbability = 0.5f,
    lightningColor = floatArrayOf(0.9f, 0.5f, 1.0f),  // 紫罗兰
    glowIntensity = 4.0f,
    turbulenceStrength = 0.5f   // 魔法扭曲
)
```

### 4. 复古闪电（黄色、温暖）
```kotlin
LightningLayer(
    baseZ = -2.0f,
    intensity = 2,
    frequency = 2.5f,
    trunkWidth = 0.015f,
    branchProbability = 0.4f,
    lightningColor = floatArrayOf(1.0f, 0.85f, 0.5f),  // 暖黄
    glowIntensity = 3.0f,
    turbulenceStrength = 0.2f
)
```

## 多层闪电组合

可以同时使用多个 LightningLayer 创造更丰富的效果：

```kotlin
val layers = listOf(
    // 背景层：淡蓝闪电（远处、慢速）
    LightningLayer(
        baseZ = -4.0f,
        intensity = 1,
        frequency = 4.0f,
        trunkWidth = 0.01f,
        lightningColor = floatArrayOf(0.5f, 0.7f, 1.0f),
        glowIntensity = 2.0f
    ),

    // 前景层：强烈白色闪电（近处、快速）
    LightningLayer(
        baseZ = -1.5f,
        intensity = 3,
        frequency = 1.5f,
        trunkWidth = 0.018f,
        lightningColor = floatArrayOf(0.9f, 0.9f, 1.0f),
        glowIntensity = 5.0f,
        turbulenceStrength = 0.3f
    )
)
```

## 完整示例

将 LightningLayer 与其他图层组合使用：

```kotlin
override fun createRenderer(): GLSurfaceView.Renderer {
    val layers = listOf(
        // 1. 背景圆形
        BloomCircleLayer(
            color = floatArrayOf(0.1f, 0.1f, 0.3f),  // 深蓝色背景
            baseZ = -5.0f,
            radiusScale = 6f,
            parallaxFactor = 0.6f,
            glowIntensity = 1.0f
        ),

        // 2. 闪电特效
        LightningLayer(
            baseZ = -2.0f,
            intensity = 3,
            frequency = 2.0f,
            trunkWidth = 0.015f,
            branchProbability = 0.5f,
            lightningColor = floatArrayOf(0.6f, 0.8f, 1.0f),
            glowIntensity = 4.0f,
            turbulenceStrength = 0.3f
        ),

        // 3. 前景粒子
        ParticleLayer(
            particleCount = 3000,
            particleSize = 0.01f,
            particleColor = floatArrayOf(0.9f, 0.9f, 0.9f)
        )
    )

    return CircleRenderer(gravitySensorManager, layers)
}
```

## 性能说明

- **内存占用**：约 80KB（2500个闪电段）
- **计算开销**：约 0.5ms/帧（计算着色器）
- **渲染开销**：约 1.0ms/帧（绘制10000个顶点）
- **总开销**：约 1.5ms/帧（60fps下占用9%）

建议：
- 单个场景最多使用 2-3 个 LightningLayer
- 如果性能不足，降低 `intensity` 参数
- 增大 `frequency` 可以减少同时存在的闪电数量

## 注意事项

1. **OpenGL ES 3.2 要求**：LightningLayer 使用计算着色器，需要 Android 7.0+ 和 OpenGL ES 3.2 支持
2. **辉光效果**：LightningLayer 自动启用辉光渲染（needsBrightnessPass = true），确保 BloomRenderer 已初始化
3. **Z深度排序**：baseZ 值越小越远（例如：-5.0 < -2.0），渲染器会自动排序
4. **视差效果**：闪电通常不使用视差（parallaxFactor = 0.0），如需要可以设置为非零值

## 故障排查

### 闪电不显示
- 检查 OpenGL ES 版本是否支持（需要 3.2+）
- 查看 Logcat 是否有着色器编译错误
- 确认 baseZ 值在合理范围内（-1.0 到 -5.0）

### 闪电太细/太粗
- 调整 `trunkWidth` 参数（推荐范围：0.008-0.02）
- 调整 `branchWidthScale` 参数（推荐范围：0.3-0.7）

### 闪电生成太慢/太快
- 调整 `frequency` 参数（推荐范围：1.5-3.0秒）
- 调整 `intensity` 参数（推荐范围：2-3条）

### 辉光效果不明显
- 增大 `glowIntensity` 参数（推荐范围：3.0-5.0）
- 检查 BloomRenderer 的初始化设置
