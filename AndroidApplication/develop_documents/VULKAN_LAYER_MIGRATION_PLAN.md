# Vulkan 图层迁移计划

将 RainLayer 和 LightningLayer 从 Kotlin/OpenGL ES 3.2 迁移到 C++/Vulkan。

## 技术决策

| 决策项 | 选择 | 理由 |
|--------|------|------|
| 任务顺序 | 基础设施优先 | 先 Storage Buffer + Compute Pipeline，再 Lightning，最后 Rain |
| SSBO 策略 | 单一 SSBO + Pipeline Barrier | 320KB 数据量，双缓冲内存开销大；barrier 同步足够 |
| Descriptor 布局 | set=0 通用，set=1 图层自定义 | 统一规范，减少管线切换成本 |
| RainLayer 渲染 | Instanced Rendering | 性能优于逐个绘制 |
| Lightning Uniform | Push Constants (时间) + UBO (配置) | 小参数用 push constants 更高效 |
| JNI 范围 | 仅配置参数更新 | 初期简化，后续可扩展 |

## 执行顺序

```
阶段 1（并行）：
├── 集成 BitmapLayer 到 PassRecorder
├── 创建 Storage Buffer 系统封装
├── 创建 Compute Pipeline 管理器
├── 创建 Rain Target 离屏纹理
└── 创建 Rain Shader + SPIR-V

阶段 2：
├── 创建 Lightning Compute Shader
└── 创建 Lightning Graphics Shader

阶段 3：
└── 创建 LightningLayer C++ 类

阶段 4：
└── 集成 LightningLayer 到 PassRecorder

阶段 5：
└── 创建 RainLayer C++ 类

阶段 6：
└── 集成 RainLayer 到 PassRecorder

阶段 7：
└── 创建 JNI 接口
```

## 任务详情

### 1. 集成 BitmapLayer 到 PassRecorder

**ID:** `a7bb1046-83f2-4998-9161-56c635fc1d7c`

**描述:** 修改 PassRecorder 持有 `std::vector<BaseLayer*>`，在 recordColorPass/recordBrightnessPass 中循环调用各图层。

**实现要点:**
- PassRecorder 添加 `setLayers()` 方法
- recordColorPass: begin → 遍历 layer->recordColorPass() → end
- recordBrightnessPass: 先检查是否有图层需要，再遍历调用
- LayerRenderParams 包含: projection, offset, rotation, frameIndex

**相关文件:**
- `app/src/main/cpp/render_core/src/pass_recorder.cpp` (修改)
- `app/src/main/cpp/render_core/include/render_core/pass_recorder.h` (修改)

**验收标准:** BitmapLayer 在 Color/Brightness Pass 中正确渲染

---

### 2. 创建 Storage Buffer 系统封装

**ID:** `f83531c4-c5f6-4d1f-a993-ac7bbc706082`

**描述:** 创建通用 StorageBuffer 类，封装 VkBuffer 创建、内存分配、映射操作。

**接口设计:**
```cpp
class StorageBuffer {
public:
    bool create(VkDevice, VkPhysicalDevice, VkDeviceSize size,
                VkBufferUsageFlags, VkMemoryPropertyFlags);
    void* map();
    void unmap();
    void flush(VkDeviceSize offset = 0, VkDeviceSize size = VK_WHOLE_SIZE);
    void invalidate(VkDeviceSize offset = 0, VkDeviceSize size = VK_WHOLE_SIZE);
    void cleanup();
    VkBuffer buffer() const;
    VkDeviceSize size() const;
    bool isHostVisible() const;
};
```

**相关文件:**
- `app/src/main/cpp/render_core/include/render_core/storage_buffer.h` (新建)
- `app/src/main/cpp/render_core/src/storage_buffer.cpp` (新建)

**验收标准:** 支持 DEVICE_LOCAL 和 HOST_VISIBLE 两种内存类型

---

### 3. 创建 Compute Pipeline 管理器

**ID:** `9e0b9f00-e0ec-4a24-81e7-086ce956c43e`

**描述:** 创建 ComputePipelineManager 类，由 VulkanResources 持有。

**接口设计:**
```cpp
class ComputePipelineManager {
public:
    void initialize(VkDevice, VkPipelineCache);
    VkPipeline createPipeline(VkPipelineLayout, VkShaderModule);
    void cleanup();
};
```

**相关文件:**
- `app/src/main/cpp/render_core/include/render_core/compute_pipeline_manager.h` (新建)
- `app/src/main/cpp/render_core/src/compute_pipeline_manager.cpp` (新建)
- `app/src/main/cpp/render_core/include/render_core/vulkan_resources.h` (修改)

**验收标准:** 能成功创建 Compute Pipeline

---

### 4. 创建 Lightning Compute Shader

**ID:** `905f3cb3-2f2e-487f-822d-802e01144041`

**描述:** 迁移 Kotlin 计算着色器到 GLSL，编译 SPIR-V。

**SSBO 结构 (std430, 40 bytes):**
```glsl
struct LightningSegment {
    vec2 startPos;      // 8 bytes
    vec2 endPos;        // 8 bytes
    float lifetime;     // 4 bytes
    float width;        // 4 bytes
    float intensity;    // 4 bytes
    float branchLevel;  // 4 bytes
    float globalProgress;     // 4 bytes
    float globalProgressEnd;  // 4 bytes
};
```

**相关文件:**
- `app/src/main/cpp/render_core/shaders/lightning.comp` (新建)
- 参考: `LightningLayer.kt:191-692`

**验收标准:** SPIR-V 编译成功，无错误警告

---

### 5. 创建 Lightning Graphics Shader

**ID:** `0ecd2946-452f-40f3-8f46-055327b95644`

**描述:** 创建 4 个着色器文件（颜色/亮度各一套）。

**实现要点:**
- 顶点着色器: 每段 6 顶点，gl_VertexID/6 计算段索引，miter join 修复缝隙
- 片段着色器: 4 层径向渐变 (core/inner/outer/scatter)
- 颜色 Pass 宽度系数 0.5，亮度 Pass 宽度系数 10.0

**相关文件:**
- `app/src/main/cpp/render_core/shaders/lightning.vert` (新建)
- `app/src/main/cpp/render_core/shaders/lightning.frag` (新建)
- `app/src/main/cpp/render_core/shaders/lightning_brightness.vert` (新建)
- `app/src/main/cpp/render_core/shaders/lightning_brightness.frag` (新建)

**验收标准:** 4 个着色器编译为 SPIR-V 成功

---

### 6. 创建 LightningLayer C++ 类

**ID:** `4459c414-3da6-417f-9e2f-96904afda977`

**描述:** 实现 LightningLayer，管理 SSBO、Compute/Graphics Pipeline。

**C++ 结构体:**
```cpp
struct alignas(8) LightningSegment {
    float startX, startY;
    float endX, endY;
    float lifetime, width, intensity, branchLevel;
    float globalProgress, globalProgressEnd;
};
static_assert(sizeof(LightningSegment) == 40);
```

**Barrier 模板:**
```cpp
VkBufferMemoryBarrier barrier{};
barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
barrier.buffer = segmentBuffer_.buffer();
barrier.size = segmentBuffer_.size();

vkCmdPipelineBarrier(cmd,
    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
    VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
    0, 0, nullptr, 1, &barrier, 0, nullptr);
```

**相关文件:**
- `app/src/main/cpp/render_core/include/render_core/layers/lightning_layer.h` (新建)
- `app/src/main/cpp/render_core/src/layers/lightning_layer.cpp` (新建)
- `app/src/main/cpp/render_core/include/render_core/layers/lightning_types.h` (新建)

**验收标准:** 能初始化、创建管线、执行 compute/graphics pass

---

### 7. 集成 LightningLayer 到 PassRecorder

**ID:** `d44ca8eb-1ea8-4dab-b15e-357be384846e`

**描述:** PassRecorder 支持 Compute Pass，在 Color Pass 之前执行。

**Pass 顺序:**
```
Compute Pass (Lightning) → Color Pass → Brightness Pass → Blur → Composite → Post
```

**相关文件:**
- `app/src/main/cpp/render_core/src/pass_recorder.cpp` (修改)

**验收标准:** 闪电正确渲染，分支和辉光效果正常

---

### 8. 创建 Rain Target 离屏纹理

**ID:** `cf05bcc7-d51d-4342-9b4e-79fd192b18c1`

**描述:** OffscreenTargets 添加 Rain Target (VK_FORMAT_R8G8B8A8_UNORM)。

**实现要点:**
- 添加 rain 成员 (image, view, sampler)
- 创建 Rain Render Pass (LOAD_OP_CLEAR, STORE_OP_STORE)
- 清屏颜色: (0.5, 0.5, 1.0, 0.0) = 默认法线(0,0,1) + mask=0

**相关文件:**
- `app/src/main/cpp/render_core/include/render_core/offscreen_targets.h` (修改)
- `app/src/main/cpp/render_core/src/vulkan_resources.cpp` (修改)

**验收标准:** Rain Target 纹理和 Framebuffer 创建成功

---

### 9. 创建 Rain Shader + SPIR-V

**ID:** `0c5bef4e-bec8-446e-b977-bd5c2b19ebd3`

**描述:** 创建雨滴着色器，使用 Instanced Rendering。

**输出格式 (RGBA8):**
- R: normal.x (编码到 [0,1])
- G: normal.y (编码到 [0,1])
- B: fresnelCaustic
- A: mask

**相关文件:**
- `app/src/main/cpp/render_core/shaders/rain.vert` (新建)
- `app/src/main/cpp/render_core/shaders/rain.frag` (新建)

**验收标准:** Rain shader 编译为 SPIR-V 成功

---

### 10. 创建 RainLayer C++ 类

**ID:** `aa37db76-e3be-4273-bf63-f192a9f2ca6c`

**描述:** 使用 Instanced Rendering 实现 RainLayer。

**实现要点:**
- CPU 更新雨滴位置 (std::vector<RainDrop>)
- 创建 quad VBO (6 顶点) + instance buffer
- update(): 更新位置，边界重生
- recordPostPass(): 渲染到 Rain Target

**相关文件:**
- `app/src/main/cpp/render_core/include/render_core/layers/rain_layer.h` (新建)
- `app/src/main/cpp/render_core/src/layers/rain_layer.cpp` (新建)

**验收标准:** RainLayer 渲染雨滴到 Rain Target，格式正确

---

### 11. 集成 RainLayer 到 PassRecorder

**ID:** `94933572-75a0-4904-8d05-d719e8a05b04`

**描述:** PassRecorder 支持 Rain Pass，输出作为 Post Pass 输入。

**Pass 顺序:**
```
Compute → Color → Brightness → Blur → Composite → Rain Pass → Post Pass
```

**相关文件:**
- `app/src/main/cpp/render_core/src/pass_recorder.cpp` (修改)
- `app/src/main/cpp/render_core/shaders/post.frag` (修改，添加折射)

**验收标准:** 雨滴折射效果在最终输出中可见

---

### 12. 创建 JNI 接口

**ID:** `ba8f0dd6-5382-4a7b-8183-654bdc9c9c7f`

**描述:** 暴露图层配置参数给 Kotlin。

**Native 方法:**
```cpp
JNIEXPORT void JNICALL nativeSetBitmapLayerConfig(JNIEnv*, jobject, jlong handle, ...);
JNIEXPORT void JNICALL nativeSetRainLayerConfig(JNIEnv*, jobject, jlong handle, ...);
JNIEXPORT void JNICALL nativeSetLightningLayerConfig(JNIEnv*, jobject, jlong handle, ...);
```

**相关文件:**
- `app/src/main/cpp/render_core/src/layer_manager_jni.cpp` (新建)
- `app/src/main/java/.../layer/NativeLayerManager.kt` (新建)

**验收标准:** Kotlin 能调用 native 方法更新配置

---

## 依赖关系图

```
                    ┌─────────────────┐
                    │  BitmapLayer    │
                    │  集成到 Pass    │
                    └────────┬────────┘
                             │
    ┌────────────────────────┼────────────────────────┐
    │                        │                        │
    ▼                        ▼                        ▼
┌─────────┐           ┌─────────────┐          ┌─────────────┐
│ Storage │           │  Compute    │          │ Rain Target │
│ Buffer  │           │  Pipeline   │          │   离屏纹理   │
└────┬────┘           └──────┬──────┘          └──────┬──────┘
     │                       │                        │
     ▼                       │                        ▼
┌─────────────┐              │                 ┌─────────────┐
│  Lightning  │              │                 │    Rain     │
│  Compute    │◄─────────────┘                 │   Shader    │
│  Shader     │                                └──────┬──────┘
└──────┬──────┘                                       │
       │                                              │
       ▼                                              │
┌─────────────┐                                       │
│  Lightning  │                                       │
│  Graphics   │                                       │
│  Shader     │                                       │
└──────┬──────┘                                       │
       │                                              │
       ▼                                              ▼
┌─────────────┐                                ┌─────────────┐
│ Lightning   │                                │  RainLayer  │
│ Layer C++   │                                │    C++      │
└──────┬──────┘                                └──────┬──────┘
       │                                              │
       ▼                                              │
┌─────────────┐                                       │
│ Lightning   │                                       │
│ 集成 Pass   │◄──────────────────────────────────────┘
└──────┬──────┘
       │
       ▼
┌─────────────┐
│  RainLayer  │
│  集成 Pass  │
└──────┬──────┘
       │
       ▼
┌─────────────┐
│    JNI      │
│   接口      │
└─────────────┘
```

## 进度追踪

| 任务 | 状态 | 完成日期 |
|------|------|----------|
| 集成 BitmapLayer 到 PassRecorder | 待开始 | |
| 创建 Storage Buffer 系统封装 | 待开始 | |
| 创建 Compute Pipeline 管理器 | 待开始 | |
| 创建 Lightning Compute Shader | 待开始 | |
| 创建 Lightning Graphics Shader | 待开始 | |
| 创建 LightningLayer C++ 类 | 待开始 | |
| 集成 LightningLayer 到 PassRecorder | 待开始 | |
| 创建 Rain Target 离屏纹理 | 待开始 | |
| 创建 Rain Shader + SPIR-V | 待开始 | |
| 创建 RainLayer C++ 类 | 待开始 | |
| 集成 RainLayer 到 PassRecorder | 待开始 | |
| 创建 JNI 接口 | 待开始 | |
