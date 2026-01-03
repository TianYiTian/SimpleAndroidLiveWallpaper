# Android Vulkan（1.0 基线）能力合同诊断文档

本文档用于指导在 Android 端引入 Vulkan 渲染时，如何在启动阶段输出必要的硬件能力信息（Capabilities），并据此实现 `requested/min -> actual clamp` 的动态裁剪策略。

目标：
- 支持你现有渲染流程的关键能力：Compute + Storage Buffer（SSBO）+ MRT + 多 Pass 后处理。
- 最低基线为 **Vulkan 1.0**，以“能力合同（capability contract）”做硬检测，而不是仅依赖版本号。
- 不保留 GLES fallback：不满足合同则明确提示“不支持/降级失败原因”。

---

## 1. 输出约定（建议）

### 1.1 日志约定

- 建议统一 Logcat Tag：`VulkanCaps`
- 输出格式建议采用扁平 `key=value`，便于复制到表格或检索。
- 每次启动至少输出一次“摘要块”，包含关键选型与判定结果。

### 1.2 可选：导出 JSON

建议将同样的信息序列化成 JSON（调试构建即可），用于：
- 后续桌面端预览的 Target Profile（模拟目标手机能力）
- 线上问题回收（如果你有日志采集）

---

## 2. 必须打印（第一阶段就实现）

不打印这些信息，你后续无法可靠做参数裁剪，也难以定位设备差异。

### 2.1 物理设备基本信息

打印以下字段（来自 `VkPhysicalDeviceProperties`）：

- `deviceName`
- `vendorID`, `deviceID`, `deviceType`
- `apiVersion`（设备支持的 Vulkan API 版本）
- `driverVersion`

建议额外打印（可读格式）：
- `apiVersionMajor.Minor.Patch`

### 2.2 Queue Family 能力（关键：简化同步）

对每个 queue family（`vkGetPhysicalDeviceQueueFamilyProperties`）打印：

- `queueFamilyIndex`
- `queueCount`
- `queueFlags`（是否包含 `GRAPHICS`/`COMPUTE`/`TRANSFER`）
- `supportsPresent`（针对当前 surface：`vkGetPhysicalDeviceSurfaceSupportKHR`）

在摘要里明确打印你最终选择：

- `graphicsQueueFamilyIndex`
- `computeQueueFamilyIndex`
- `presentQueueFamilyIndex`
- `isUnifiedGfxComputePresent`（是否同一 family 同时具备 GRAPHICS + COMPUTE + PRESENT）

建议第一阶段硬要求：
- `isUnifiedGfxComputePresent == true`

否则跨队列同步与 ownership 转移会显著增加复杂度，不利于“观感不变”的对齐。

### 2.3 Swapchain 能力（上屏必备）

打印 `vkGetPhysicalDeviceSurfaceCapabilitiesKHR`：

- `minImageCount`, `maxImageCount`
- `currentExtent`（或是否需要应用侧指定 extent）
- `supportedUsageFlags`（建议至少包含 `COLOR_ATTACHMENT_BIT`；如支持 `TRANSFER_SRC/DST` 更利于截图调试）
- `supportedTransforms`
- `supportedCompositeAlpha`

打印 `vkGetPhysicalDeviceSurfaceFormatsKHR`：

- 列出所有 `(format, colorSpace)`
- 标记最终选用项：`selectedSurfaceFormat`

打印 `vkGetPhysicalDeviceSurfacePresentModesKHR`：

- 列出所有 present mode
- 标记最终选用项：`selectedPresentMode`

### 2.4 MRT 相关 Limits

从 `VkPhysicalDeviceLimits` 打印：

- `maxColorAttachments`（必须 >= 2）
- `maxFragmentCombinedOutputResources`（建议打印，用于 sanity check）

### 2.5 Compute 相关 Limits（匹配现有 shader）

从 `VkPhysicalDeviceLimits` 打印：

- `maxComputeWorkGroupInvocations`
- `maxComputeWorkGroupSize[3]`
- `maxComputeWorkGroupCount[3]`

同时在摘要里打印判定：

- `supportsLocalSizeX256 = (maxComputeWorkGroupSize[0] >= 256 && maxComputeWorkGroupInvocations >= 256)`

说明：你现有 GLES shader 使用过 `layout(local_size_x = 256)`。如果该判定为 false：
- 你必须实现 workgroup 变体（256/128/64）或使用特化常量；否则该 shader 不能直接运行。

### 2.6 Storage Buffer（SSBO）相关 Limits + Features

从 `VkPhysicalDeviceLimits` 打印：

- `maxStorageBufferRange`
- `maxPerStageDescriptorStorageBuffers`
- `maxDescriptorSetStorageBuffers`
- `maxBoundDescriptorSets`

从 `VkPhysicalDeviceFeatures` 至少打印：

- `shaderStorageBufferArrayDynamicIndexing`
- `vertexPipelineStoresAndAtomics`（若未来 VS 写入 storage buffer）
- `fragmentStoresAndAtomics`（若未来 FS 写入 storage buffer）

备注：Vulkan 里 storage buffer 的基本读写属于核心模型，真正限制常来自 `maxStorageBufferRange` 与 descriptor/资源数量限制。

### 2.7 关键格式的可用性（Bloom/Post 一致性关键）

对每个候选格式，调用 `vkGetPhysicalDeviceFormatProperties` 并打印：

- `optimalTilingFeatures` 是否包含：
  - `VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT`
  - `VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT`

建议检查并按优先级打印以下格式（用于“格式降级链”）：

1. `VK_FORMAT_R16G16B16A16_SFLOAT`（中间 bloom/blur 首选）
2. `VK_FORMAT_B10G11R11_UFLOAT_PACK32`（备选）
3. `VK_FORMAT_R8G8B8A8_UNORM`（兜底）
4. `swapchain` 最终选用的颜色格式（例如 `VK_FORMAT_B8G8R8A8_UNORM`）

在摘要里明确输出：

- `selectedBloomIntermediateFormat = ...`

---

## 3. 强烈建议打印（很快就会用到）

### 3.1 内存信息（避免 requested 不限导致 OOM）

打印 `VkPhysicalDeviceMemoryProperties`：

- 每个 memory heap：`size`, `flags`
- 每个 memory type：`propertyFlags`

如果使用 VMA：
- 建议额外打印是否支持 budget 查询（不同设备/驱动差异较大）。

### 3.2 Device Extensions（先打印，不一定使用）

打印 `vkEnumerateDeviceExtensionProperties`，至少标记这些是否存在：

- 必须：`VK_KHR_swapchain`
- 调试：`VK_EXT_debug_utils`（调试构建强烈建议启用）
- 未来桌面/macOS 相关：`VK_KHR_portability_subset`（Android 通常不需要，但建议统一采集字段）

---

## 4. 建议统一的失败原因码（用于用户提示与日志归因）

建议在初始化或能力检测阶段，若不满足合同直接返回失败原因码：

- `NO_QUEUE_GRAPHICS_COMPUTE_PRESENT`
- `MRT_NOT_SUPPORTED`（`maxColorAttachments < 2`）
- `NO_SUPPORTED_BLOOM_FORMAT`（候选格式均不满足 `COLOR_ATTACHMENT + SAMPLED_IMAGE`）
- `COMPUTE_WORKGROUP_UNSUPPORTED`（不满足 256 且未启用变体策略）
- `STORAGE_BUFFER_RANGE_TOO_SMALL`（计算需要 X，设备只有 Y）
- `SWAPCHAIN_UNSUPPORTED`（format/presentMode/usage 不满足）

---

## 5. requested/min -> actual 的最小裁剪规则（落地建议）

你不需要提前写死粒子/段数上限。建议按以下策略动态计算：

- `device_max_particles = floor(maxStorageBufferRange / particle_stride_bytes)`
- `device_max_segments  = floor(maxStorageBufferRange / segment_stride_bytes)`

再乘以一个安全系数（例如 0.5），给其他 buffer/中间纹理留余量。

运行时：

- `actual = min(requested, device_max_*)`
- 若 `actual < min`：返回失败原因码，并给出清晰原因（range 不足/格式不支持等）。

说明：桌面端预览为了“复刻目标手机”，建议使用 Target Profile 的上限做 clamp，而非本机 GPU 上限。

---

## 6. 开发期调试增强（强烈推荐）

- Debug build 启用 validation layer + `VK_EXT_debug_utils` callback。
- 为关键资源打 debug name（image/buffer/pipeline）。
- 增加“截图/中间 pass dump”入口：
  - 最终输出
  - brightness attachment
  - blur H/V attachment

这能显著降低“观感对齐”的排查成本。
