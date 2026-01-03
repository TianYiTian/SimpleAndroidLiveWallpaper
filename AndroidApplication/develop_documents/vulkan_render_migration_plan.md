# Vulkan 渲染迁移计划（Android 优先，桌面端用于预览编辑）

本文档用于规划将当前基于 OpenGL ES 3.2 的 Android 渲染流程迁移到 Vulkan，并在桌面端实现“独立预览窗口（上屏）”以 1:1 复刻 Android 渲染流程。

## 目标与约束

### 核心目标

1. Android 端迁移到 Vulkan 后，现有效果“观感不变”（以当前 GLES 输出为黄金标准对齐）。
2. 桌面端实现预览：尽可能复刻 Android 端渲染流程（同一套 Pass 拓扑、同一套 Shader、同一套资源格式策略、同一套同步语义）。
3. 配置表达采用 `requested/min` 模式：作者表达不写死上限，上限由设备能力动态裁剪（clamp）。

### 关键约束

- **Vulkan 最低基线：Vulkan 1.0**（覆盖面优先；以“能力合同（capability contract）”做硬检测，而不是只看版本号）。
- **不保留 GLES fallback**：不满足能力合同的设备可提示不支持或强降级（由产品策略决定）。
- 桌面端预览选择 **A 路线：独立窗口 + swapchain 上屏**，不做嵌入式 Qt Quick 纹理共享。
- 桌面端渲染核心实现语言：**C++**。

## 术语

- **Render Core**：跨平台共享的渲染核心（C++），包含 render graph、资源管理、同步、shader 管理、仿真更新（compute）。
- **Platform Shell**：平台壳层。Android：Wallpaper 生命周期、Surface、输入；Desktop：窗口/交换链、输入。
- **Capability Contract（能力合同）**：Render Core 运行前必须满足的 feature/format/limits 条件集合，用于决定是否允许运行以及如何降级。
- **Target Profile（目标设备档案）**：桌面端预览用于模拟 Android 目标设备能力的“上限集合”，避免桌面预览比手机更强导致观感不一致。

## 总体架构方案

### 渲染核心下沉（强烈建议）

为实现“流程不漂移”的长期目标，建议将渲染实现下沉为 C++ Render Core，并在 Android 与 Desktop 共用：

- 共用部分（Render Core）
  - 图层系统与参数解析（来自 `.lwp/config.json`）
  - Pass 编排（Color / Brightness / Blur / Composite / Post 等）
  - Vulkan 资源与同步（descriptor、pipeline barrier、image layout、队列/栅栏）
  - 仿真/更新（compute + storage buffer，对应粒子/闪电）
  - Shader 编译/加载（统一 SPIR-V 产物，尽量同一份源生成）
  - `requested/min` 动态裁剪策略与“目标设备 Profile”

- 平台差异（Platform Shell）
  - Android：Surface/Swapchain 创建、Wallpaper 生命周期、重力传感器输入、资源加载
  - Desktop：窗口创建、swapchain present、与编辑器 UI 的 IPC/联动

### 桌面端预览（A 路线）建议实现

由于当前 PySide6 环境未暴露 Qt Vulkan Window API（例如 `QVulkanWindow`），桌面端推荐：

- **独立预览进程**（C++ 可执行程序）创建窗口（GLFW/SDL 任一），Vulkan swapchain 上屏。
- Python/PySide6 主程序通过 IPC（本机 socket/管道）发送配置与输入，驱动预览进程更新。

优点：跨平台一致、与 Qt Quick 渲染后端隔离、最小化集成风险。

## 配置与运行时参数：requested/min 约定

### 设计原则

- 配置文件表达“期望值（requested）”与“最低可接受值（min）”；
- Render Core 根据设备能力计算 `max_allowed`，并对 requested 做 clamp：
  - `actual = clamp(requested, <= max_allowed)`
  - 若 `actual < min`：判定“不支持该效果/该壁纸配置”，或触发降级策略（按产品决策）。

### 示例（概念）

```json
{
  "effects": {
    "particles": { "requested_count": 12000, "min_count": 2000 },
    "lightning": { "requested_segments": 6000, "min_segments": 800 },
    "bloom": { "requested_enabled": true, "min_quality": 1 }
  }
}
```

说明：具体字段命名以现有 `.lwp/config.json` 结构为准，本文仅表达模式。

## 能力合同（Vulkan 1.0 基线下的硬检测项）

说明：Vulkan 版本号只能说明 API 入口存在，不代表你的渲染流程一定可跑。Render Core 必须在启动时执行硬检测，并输出可解释的失败原因。

### 队列能力（必须）

- 至少存在一个 queue family 同时支持：
  - `VK_QUEUE_GRAPHICS_BIT`
  - `VK_QUEUE_COMPUTE_BIT`

（若拆分队列可用，但同步与资源 ownership 复杂度显著上升，不建议作为第一阶段目标。）

### MRT（必须）

- `maxColorAttachments >= 2`
- 用于 MRT 的目标格式必须同时支持：
  - `COLOR_ATTACHMENT`
  - `SAMPLED_IMAGE`

### Compute（必须）

- `maxComputeWorkGroupInvocations`、`maxComputeWorkGroupSize` 满足当前 shader 的 `local_size_*` 需求。
- 建议实现“workgroup 变体/特化常量”以便在设备不满足时降级（例如 256 → 128 → 64），同时保持算法一致。

### Storage Buffer（必须）

- `maxStorageBufferRange` 足够容纳运行时计算出的 `actual_* * stride`。
- descriptor 数量与 stage 限制满足需求（具体按 Render Core 的 set/binding 规划检查）。

### 关键格式（建议优先保证一致性）

Bloom/后处理会对格式敏感，建议准备格式降级链（按可用性与性能从高到低）：

1. `RGBA16F`（优先，用于中间亮度/模糊）
2. `R11G11B10_UFLOAT`（若可用）
3. `RGBA8 UNORM`（兜底，可能造成观感差异，需要对齐调参）

## 迁移阶段划分（里程碑）

### 阶段 0：对齐基准（当前 GLES 输出）

- 明确“观感不变”的判定方式：截图对比 + 人眼验收。
- 构建最小“回放场景”：
  - 固定分辨率
  - 固定时间步进（dt）
  - 固定随机种子（粒子/闪电）
  - 固定输入（重力/交互可录制回放）
- 产出：基准用例集（若干配置 + 若干帧输出）。

### 阶段 1：Android Vulkan 壳层跑通（不追求效果）

- 创建 Vulkan instance/device/swapchain。
- 渲染一帧清屏并 present。
- 完成帧循环与生命周期管理（Wallpaper start/stop/resume）。
- 产出：稳定的 Vulkan 上屏管线骨架。

### 阶段 2：Render Core 能力探测 + requested/min 裁剪

- 实现启动时 capability 探测与日志输出。
- 将 `requested/min` 接入运行时裁剪流程：
  - 计算 `max_allowed`
  - clamp 并得到 `actual`
  - 若低于 `min`，给出明确原因（哪项能力不足/哪项格式不支持）
- 产出：可解释的“支持/不支持/降级结果”。

### 阶段 3：逐 Pass 迁移（从主渲染到后处理）

建议按以下顺序迁移，便于定位差异来源：

1. Color Pass（基础层绘制）
2. Brightness 提取（Bloom 输入）
3. Blur H/V（或多级模糊）
4. Composite（合成）
5. Post（色调映射/最终输出）

每一步都做截图对齐，必要时输出中间 attachment 便于调试。

### 阶段 4：Compute + Storage Buffer 迁移（粒子/闪电）

- 先实现“数据结构与更新逻辑 1:1”迁移：
  - storage buffer 布局与 stride 对齐
  - 同步语义对齐（barrier）
  - 时间步进与随机数对齐
- 然后再优化性能（避免一开始就改算法）。

### 阶段 5：桌面端预览（A 路线）落地

- 新增 `preview_renderer`（C++ 可执行）：
  - 创建窗口 + Vulkan swapchain present
  - 复用 Render Core
- Python 编辑器通过 IPC 驱动预览：
  - 配置变更 → 发送 config
  - 时间/输入变更 → 发送 input
- 支持“目标设备 Profile”：
  - 默认使用保守 Android Profile，让桌面预览不超过目标手机能力

## 风险清单与应对

### 风险 1：迁移后观感差异（即使流程一致）

来源：精度、颜色空间、格式、采样、混合、坐标系差异。

应对：
- 固定颜色空间策略（线性/伽马）、固定格式策略、固定采样策略。
- 逐 Pass 对齐输出，定位差异来源。

### 风险 2：设备能力分布导致桌面预览“看起来更强”

应对：
- 桌面端采用“目标设备 Profile”做 clamp，而不是使用本机上限。

### 风险 3：无 GLES fallback 导致覆盖面下降

应对：
- 明确产品策略：不支持设备提示原因；或允许用户启用“强降级模式”。

## 近期执行建议（你准备先改 Android 端）

建议你从 Android 端按以下顺序开工：

1. 先搭 Vulkan 上屏骨架（清屏 + present），确保 Wallpaper 生命周期稳定。
2. 加 capability 探测日志（队列、limits、formats），为后续 requested/min 裁剪提供数据基础。
3. 逐步迁移 Color → Brightness → Blur → Composite → Post。
4. 最后迁移 compute/storage buffer（粒子/闪电），并使用固定 seed + 固定 dt 做对齐。

---

后续扩展建议：可以把“能力合同”落成一份可序列化的 `TargetProfile.json`，用于桌面端选择目标设备并保证预览一致性。
