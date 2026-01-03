package com.tyt.livewallpaperapplication.vulkan

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import android.util.Log
import android.view.Surface
import com.tyt.livewallpaperapplication.GravitySensorManager
import org.json.JSONObject
import java.io.File

/**
 * Vulkan 渲染线程（阶段1：清屏 + present）。
 *
 * 线程职责：
 * - 在独立线程中创建/驱动 native Vulkan 渲染器
 * - 处理可见性暂停、Surface 尺寸变更（触发 swapchain 重建）
 * - 在退出时可靠释放 native 资源
 */
class VulkanRenderThread(
    private val surface: Surface,
    private val context: Context,
    private val gravitySensorManager: GravitySensorManager?
) : Thread("VulkanRenderThread") {

    companion object {
        private const val TAG = "VulkanRenderThread"

        // Vulkan 致命错误码（不可恢复，需要停止渲染线程）
        private const val VK_ERROR_DEVICE_LOST = -4
        private const val VK_ERROR_OUT_OF_DEVICE_MEMORY = -6
        private const val VK_ERROR_OUT_OF_HOST_MEMORY = -7
        private const val VK_ERROR_INITIALIZATION_FAILED = -3
        private const val VK_ERROR_SURFACE_LOST_KHR = -1000000000

        /**
         * 目标 60 FPS 以提供流畅的重力感应响应（~16ms 每帧）
         */
        private const val FRAME_DELAY_MS_VISIBLE = 16L

        private const val FRAME_DELAY_MS_PAUSED = 200L
    }

    @Volatile
    private var running = true

    @Volatile
    private var paused = false

    @Volatile
    private var width = 0

    @Volatile
    private var height = 0

    @Volatile
    private var sizeChanged = false

    @Volatile
    private var nativeHandle: Long = 0L

    @Volatile
    private var pendingDebugView = VulkanNative.DEBUG_VIEW_FINAL

    @Volatile
    private var debugViewDirty = true

    /**
     * 通知线程暂停/恢复。
     */
    fun setPaused(paused: Boolean) {
        this.paused = paused
    }

    /**
     * 设置调试视图（线程安全，下一帧生效）。
     */
    fun setDebugView(mode: Int) {
        pendingDebugView = mode
        debugViewDirty = true
    }

    /**
     * 通知线程 Surface 尺寸变更。
     */
    fun onSurfaceChanged(width: Int, height: Int) {
        this.width = width
        this.height = height
        this.sizeChanged = true
    }

    /**
     * 请求线程退出并等待结束。
     */
    fun requestExitAndWait() {
        running = false
        interrupt()
        try {
            join()
        } catch (t: Throwable) {
            Log.w(TAG, "等待线程结束时发生异常", t)
        }
    }

    override fun run() {
        if (!surface.isValid) {
            Log.e(TAG, "Surface 无效，终止渲染线程")
            return
        }

        try {
            Log.i(TAG, "native 版本：${safeGetNativeVersion()}")
            nativeHandle = VulkanNative.nativeCreate(surface, width, height)
            if (nativeHandle == 0L) {
                Log.e(TAG, "nativeCreate 失败：${safeGetFailureReason()}，终止渲染线程")
                return
            }
            Log.i(TAG, "能力摘要：${safeGetCapabilitySummary()}")
            Log.i(TAG, "裁剪摘要：${safeGetClampSummary()}")

            // 默认关闭全屏 Bloom 亮度提取，避免无发光配置时出现误触发的蓝色光晕
            VulkanNative.nativeSetFullscreenBloomEnabled(nativeHandle, false)

            // 尝试从 .lwp 加载配置，失败则回退测试图层
            setupLayersFromLwpOrFallback()

            while (running) {
                if (paused) {
                    sleepSafely(FRAME_DELAY_MS_PAUSED)
                    continue
                }

                if (sizeChanged) {
                    sizeChanged = false
                    if (width > 0 && height > 0) {
                        VulkanNative.nativeResize(nativeHandle, width, height)
                    } else {
                        Log.w(TAG, "收到 onSurfaceChanged 但尺寸无效：${width}x${height}")
                    }
                }

                if (debugViewDirty) {
                    VulkanNative.nativeSetDebugView(nativeHandle, pendingDebugView)
                    debugViewDirty = false
                }

                // 每帧直接从传感器读取重力数据（参考 GLES CircleRenderer）
                // GravitySensorManager 使用 AtomicReference，线程安全
                gravitySensorManager?.let { sensor ->
                    val gravity = sensor.getGravity()
                    VulkanNative.nativeUpdateGravity(nativeHandle, gravity[0], gravity[1], gravity[2])
                }

                val result = VulkanNative.nativeDrawFrame(nativeHandle)
                if (result != 0) {
                    // 检查是否为致命错误，如果是则停止渲染线程
                    if (isFatalVkResult(result)) {
                        Log.e(TAG, "nativeDrawFrame 致命错误（VkResult=$result），停止渲染线程")
                        running = false
                        break
                    } else {
                        // 非致命错误（如 OUT_OF_DATE/SUBOPTIMAL）继续渲染
                        Log.w(TAG, "nativeDrawFrame 返回非 0（VkResult=$result），将继续尝试渲染")
                    }
                }

                sleepSafely(FRAME_DELAY_MS_VISIBLE)
            }
        } catch (t: Throwable) {
            Log.e(TAG, "渲染线程异常退出", t)
        } finally {
            val handleToDestroy = nativeHandle
            nativeHandle = 0L
            if (handleToDestroy != 0L) {
                try {
                    VulkanNative.nativeDestroy(handleToDestroy)
                } catch (t: Throwable) {
                    Log.w(TAG, "nativeDestroy 发生异常（已忽略）", t)
                }
            }
            Log.i(TAG, "渲染线程退出完成")
        }
    }

    private fun safeGetNativeVersion(): String {
        return try {
            VulkanNative.nativeGetNativeVersion()
        } catch (t: Throwable) {
            Log.w(TAG, "nativeGetNativeVersion 调用失败", t)
            "unknown"
        }
    }

    private fun safeGetCapabilitySummary(): String {
        return try {
            VulkanNative.nativeGetLastCapabilitySummary()
        } catch (t: Throwable) {
            Log.w(TAG, "nativeGetLastCapabilitySummary 调用失败", t)
            "unknown"
        }
    }

    private fun safeGetClampSummary(): String {
        return try {
            VulkanNative.nativeGetLastClampSummary()
        } catch (t: Throwable) {
            Log.w(TAG, "nativeGetLastClampSummary 调用失败", t)
            "unknown"
        }
    }

    private fun safeGetFailureReason(): String {
        return try {
            VulkanNative.nativeGetLastFailureReason()
        } catch (t: Throwable) {
            Log.w(TAG, "nativeGetLastFailureReason 调用失败", t)
            "unknown"
        }
    }

    /**
     * 检查 Vulkan 返回值是否为致命错误（不可恢复，需停止渲染）
     *
     * 致命错误包括：设备丢失、内存耗尽、Surface 丢失、初始化失败等。
     * OUT_OF_DATE 和 SUBOPTIMAL 是可恢复的，不视为致命错误。
     */
    private fun isFatalVkResult(result: Int): Boolean {
        return when (result) {
            VK_ERROR_DEVICE_LOST,
            VK_ERROR_OUT_OF_DEVICE_MEMORY,
            VK_ERROR_OUT_OF_HOST_MEMORY,
            VK_ERROR_INITIALIZATION_FAILED,
            VK_ERROR_SURFACE_LOST_KHR -> true
            else -> false
        }
    }

    private fun sleepSafely(ms: Long) {
        try {
            Thread.sleep(ms)
        } catch (_: InterruptedException) {
            // 允许被 interrupt，用于更快退出
        }
    }

    private data class ColorTriple(val r: Float, val g: Float, val b: Float)

    /**
     * 尝试从 .lwp 加载图层，失败时回退测试图层。
     */
    private fun setupLayersFromLwpOrFallback() {
        if (setupLayersFromLwp()) {
            return
        }
        Log.w(TAG, "LWP 配置加载失败，回退到测试图层")
        setupTestLayers()
    }

    /**
     * 从 .lwp 文件加载图层配置。
     */
    private fun setupLayersFromLwp(): Boolean {
        return try {
            val lwpPackage = loadLwpPackage() ?: return false
            val configText = lwpPackage.configJson ?: run {
                Log.w(TAG, "LWP 缺少 config.json")
                return false
            }
            val layers = JSONObject(configText).optJSONArray("layers")
            if (layers == null || layers.length() == 0) {
                Log.w(TAG, "config.json 中未找到 layers")
                return false
            }

            VulkanNative.nativeClearLayers(nativeHandle)
            var addedCount = 0
            for (i in 0 until layers.length()) {
                val layer = layers.optJSONObject(i) ?: continue
                val typeHint = layer.optString("type", layer.optString("kind", "")).lowercase()
                val hasBitmapSource = layer.has("bitmap_source") || layer.has("bitmapSource")
                val added = when {
                    typeHint == "bitmap" || hasBitmapSource -> addBitmapLayerFromLwp(layer, lwpPackage)
                    typeHint == "rain" -> addRainLayerFromLwp(layer)
                    typeHint == "lightning" || typeHint == "lightning_layer" -> addLightningLayerFromLwp(layer)
                    else -> {
                        Log.w(TAG, "未知图层类型：$typeHint")
                        false
                    }
                }
                if (added) {
                    addedCount++
                }
            }

            if (addedCount == 0) {
                Log.w(TAG, "未成功添加任何图层")
                return false
            }

            VulkanNative.nativeCommitLayers(nativeHandle)
            Log.i(TAG, "LWP 图层配置完成，图层数=$addedCount")
            true
        } catch (t: Throwable) {
            Log.e(TAG, "解析 LWP 配置失败", t)
            false
        }
    }

    private fun loadLwpPackage(): LwpPackage? {
        val selectedPath = LwpPathStore.getSelectedPath(context)
        if (!selectedPath.isNullOrBlank()) {
            val selectedFile = File(selectedPath)
            if (selectedFile.exists()) {
                LwpPackageReader.readFromFile(context, selectedFile)?.let {
                    Log.i(TAG, "使用用户选择的 LWP：${selectedFile.absolutePath}")
                    return it
                }
            } else {
                Log.w(TAG, "已保存的 LWP 路径不存在：${selectedFile.absolutePath}")
                LwpPathStore.clearSelectedPath(context)
            }
        }

        val candidates = ArrayList<File>()
        context.getExternalFilesDir(null)?.let { dir ->
            candidates += File(dir, "wallpaper.lwp")
            candidates += File(dir, "current.lwp")
        }
        candidates += File(context.filesDir, "wallpaper.lwp")
        candidates += File(context.filesDir, "current.lwp")

        for (file in candidates) {
            LwpPackageReader.readFromFile(context, file)?.let {
                Log.i(TAG, "使用 LWP 文件：${file.absolutePath}")
                return it
            }
        }

        val assetName = "wallpaper.lwp"
        LwpPackageReader.readFromAsset(context, assetName)?.let {
            Log.i(TAG, "使用 Assets LWP：$assetName")
            return it
        }

        Log.w(TAG, "未找到可用的 .lwp 包")
        return null
    }

    private fun addBitmapLayerFromLwp(layer: JSONObject, lwpPackage: LwpPackage): Boolean {
        val source = layer.optJSONObject("bitmap_source") ?: layer.optJSONObject("bitmapSource")
        if (source == null) {
            Log.w(TAG, "Bitmap 图层缺少 bitmap_source")
            return false
        }
        val kind = source.optString("kind", "FILE")
        if (!kind.equals("FILE", ignoreCase = true)) {
            Log.w(TAG, "不支持的 bitmap_source.kind：$kind")
            return false
        }
        val value = source.optString("value", "")
        if (value.isBlank()) {
            Log.w(TAG, "bitmap_source.value 为空")
            return false
        }

        val imageBytes = findEntryBytes(lwpPackage.entries, value)
        if (imageBytes == null) {
            Log.w(TAG, "ZIP 中未找到纹理文件：$value")
            return false
        }

        val options = BitmapFactory.Options().apply {
            inPreferredConfig = Bitmap.Config.ARGB_8888
        }
        val bitmap = BitmapFactory.decodeByteArray(imageBytes, 0, imageBytes.size, options)
            ?: run {
                Log.w(TAG, "无法解码 Bitmap：$value")
                return false
            }

        val rect = layer.optJSONObject("rect") ?: layer.optJSONObject("bounds")
        val left = rect?.optDouble("left", -1.0)?.toFloat() ?: optFloat(layer, -1f, "left")
        val right = rect?.optDouble("right", 1.0)?.toFloat() ?: optFloat(layer, 1f, "right")
        val bottom = rect?.optDouble("bottom", -1.0)?.toFloat() ?: optFloat(layer, -1f, "bottom")
        val top = rect?.optDouble("top", 1.0)?.toFloat() ?: optFloat(layer, 1f, "top")

        val baseZ = optFloat(layer, -1f, "base_z", "baseZ", "z")
        val parallaxFactor = optFloat(layer, 0f, "parallax_factor", "parallaxFactor")
        val rotationFactor = optFloat(layer, 0f, "rotation_factor", "rotationFactor")

        val edgeObj = layer.optJSONObject("edge_glow") ?: layer.optJSONObject("edgeGlow")
        val enableEdgeGlow = if (edgeObj != null) {
            optBoolean(edgeObj, false, "enable", "enabled")
        } else {
            optBoolean(layer, false, "enable_edge_glow", "enableEdgeGlow")
        }
        val edgeMode = if (edgeObj != null) {
            optInt(edgeObj, 0, "mode", "edgeMode")
        } else {
            optInt(layer, 0, "edge_mode", "edgeMode")
        }
        val edgeThreshold = if (edgeObj != null) {
            optFloat(edgeObj, 0f, "threshold", "edgeThreshold")
        } else {
            optFloat(layer, 0f, "edge_threshold", "edgeThreshold")
        }
        val edgeGlowIntensity = if (edgeObj != null) {
            optFloat(edgeObj, 1f, "intensity", "edgeGlowIntensity")
        } else {
            optFloat(layer, 1f, "edge_glow_intensity", "edgeGlowIntensity")
        }

        val frameObj = layer.optJSONObject("frame") ?: layer.optJSONObject("frame_style")
        val highlightFrame = if (frameObj != null) {
            optBoolean(frameObj, false, "highlight", "enabled")
        } else {
            optBoolean(layer, false, "highlight_frame", "highlightFrame")
        }
        val frameWidth = if (frameObj != null) {
            optFloat(frameObj, 0.1f, "width")
        } else {
            optFloat(layer, 0.1f, "frame_width", "frameWidth")
        }
        val frameGlowIntensity = if (frameObj != null) {
            optFloat(frameObj, 1f, "glow_intensity", "glowIntensity")
        } else {
            optFloat(layer, 1f, "frame_glow_intensity", "frameGlowIntensity")
        }
        val frameOutside = if (frameObj != null) {
            optBoolean(frameObj, true, "outside")
        } else {
            optBoolean(layer, true, "frame_outside", "frameOutside")
        }
        val frameColor = if (frameObj != null) {
            readColor(frameObj, "color", ColorTriple(1f, 1f, 1f))
        } else {
            readColor(layer, "frame_color", ColorTriple(1f, 1f, 1f))
        }

        return addBitmapLayerFromBitmap(
            bitmap = bitmap,
            sourceName = value,
            left = left,
            right = right,
            bottom = bottom,
            top = top,
            baseZ = baseZ,
            parallaxFactor = parallaxFactor,
            rotationFactor = rotationFactor,
            enableEdgeGlow = enableEdgeGlow,
            edgeMode = edgeMode,
            edgeThreshold = edgeThreshold,
            edgeGlowIntensity = edgeGlowIntensity,
            highlightFrame = highlightFrame,
            frameWidth = frameWidth,
            frameColorR = frameColor.r,
            frameColorG = frameColor.g,
            frameColorB = frameColor.b,
            frameGlowIntensity = frameGlowIntensity,
            frameOutside = frameOutside
        )
    }

    private fun addRainLayerFromLwp(layer: JSONObject): Boolean {
        return try {
            VulkanNative.nativeAddRainLayer(
                handle = nativeHandle,
                maxDrops = optInt(layer, 24, "max_drops", "maxDrops"),
                radiusMinPx = optFloat(layer, 10f, "radius_min_px", "radiusMinPx"),
                radiusMaxPx = optFloat(layer, 20f, "radius_max_px", "radiusMaxPx"),
                speedMinPx = optFloat(layer, 100f, "speed_min_px", "speedMinPx"),
                speedMaxPx = optFloat(layer, 220f, "speed_max_px", "speedMaxPx"),
                edgeSoftness = optFloat(layer, 0.5f, "edge_softness", "edgeSoftness"),
                stretch = optFloat(layer, 1.6f, "stretch"),
                tailAlpha = optFloat(layer, 0.25f, "tail_alpha", "tailAlpha"),
                renderScale = optFloat(layer, 0.5f, "render_scale", "renderScale"),
                baseZ = optFloat(layer, -0.5f, "base_z", "baseZ", "z")
            )
            true
        } catch (t: Throwable) {
            Log.e(TAG, "添加雨滴图层失败", t)
            false
        }
    }

    private fun addLightningLayerFromLwp(layer: JSONObject): Boolean {
        return try {
            val lightningColor = readColor(layer, "lightning_color", ColorTriple(0.6f, 0.8f, 1.0f))
            val glowColor = readColor(layer, "glow_color", ColorTriple(0.6f, 0.8f, 1.0f))
            VulkanNative.nativeAddLightningLayer(
                handle = nativeHandle,
                baseZ = optFloat(layer, -1.0f, "base_z", "baseZ", "z"),
                intensity = optInt(layer, 1, "intensity"),
                frequency = optFloat(layer, 1f, "frequency"),
                trunkWidth = optFloat(layer, 0.002f, "trunk_width", "trunkWidth"),
                branchProbability = optFloat(layer, 0.2f, "branch_probability", "branchProbability"),
                lightningColorR = lightningColor.r,
                lightningColorG = lightningColor.g,
                lightningColorB = lightningColor.b,
                glowIntensity = optFloat(layer, 5f, "glow_intensity", "glowIntensity"),
                turbulenceStrength = optFloat(layer, 0.5f, "turbulence_strength", "turbulenceStrength"),
                branchWidthScale = optFloat(layer, 0.5f, "branch_width_scale", "branchWidthScale"),
                glowColorR = glowColor.r,
                glowColorG = glowColor.g,
                glowColorB = glowColor.b,
                trunkLengthScale = optFloat(layer, 0.9f, "trunk_length_scale", "trunkLengthScale")
            )
            true
        } catch (t: Throwable) {
            Log.e(TAG, "添加闪电图层失败", t)
            false
        }
    }

    private fun addBitmapLayerFromBitmap(
        bitmap: Bitmap,
        sourceName: String,
        left: Float,
        right: Float,
        bottom: Float,
        top: Float,
        baseZ: Float,
        parallaxFactor: Float,
        rotationFactor: Float,
        enableEdgeGlow: Boolean,
        edgeMode: Int,
        edgeThreshold: Float,
        edgeGlowIntensity: Float,
        highlightFrame: Boolean,
        frameWidth: Float,
        frameColorR: Float,
        frameColorG: Float,
        frameColorB: Float,
        frameGlowIntensity: Float,
        frameOutside: Boolean
    ): Boolean {
        return try {
            val width = bitmap.width
            val height = bitmap.height
            val pixels = IntArray(width * height)
            bitmap.getPixels(pixels, 0, width, 0, 0, width, height)

            val rgbaData = ByteArray(width * height * 4)
            for (y in 0 until height) {
                val srcRow = height - 1 - y  // 垂直翻转：Vulkan v=0 在上，Bitmap v=0 在下
                val srcOffset = srcRow * width
                val dstOffset = y * width
                for (x in 0 until width) {
                    val color = pixels[srcOffset + x]
                    val dst = (dstOffset + x) * 4
                    // 从 ARGB 转换为 RGBA（修正 Android BGRA 字节序问题）
                    rgbaData[dst + 0] = ((color shr 16) and 0xFF).toByte()      // R
                    rgbaData[dst + 1] = ((color shr 8) and 0xFF).toByte()       // G
                    rgbaData[dst + 2] = (color and 0xFF).toByte()               // B
                    rgbaData[dst + 3] = ((color ushr 24) and 0xFF).toByte()     // A
                }
            }

            VulkanNative.nativeAddBitmapLayer(
                handle = nativeHandle,
                rgbaData = rgbaData,
                width = width,
                height = height,
                left = left,
                right = right,
                bottom = bottom,
                top = top,
                baseZ = baseZ,
                parallaxFactor = parallaxFactor,
                rotationFactor = rotationFactor,
                enableEdgeGlow = enableEdgeGlow,
                edgeMode = edgeMode,
                edgeThreshold = edgeThreshold,
                edgeGlowIntensity = edgeGlowIntensity,
                highlightFrame = highlightFrame,
                frameWidth = frameWidth,
                frameColorR = frameColorR,
                frameColorG = frameColorG,
                frameColorB = frameColorB,
                frameGlowIntensity = frameGlowIntensity,
                frameOutside = frameOutside
            )
            Log.i(TAG, "成功添加图层: $sourceName (${width}x$height)")
            true
        } catch (t: Throwable) {
            Log.e(TAG, "添加 Bitmap 图层失败: $sourceName", t)
            false
        } finally {
            bitmap.recycle()
        }
    }

    private fun findEntryBytes(entries: Map<String, ByteArray>, path: String): ByteArray? {
        val normalized = path.trim().trimStart('/').replace('\\', '/')
        return entries[normalized] ?: entries[path] ?: entries[path.replace('\\', '/')]
    }

    private fun optFloat(obj: JSONObject, default: Float, vararg keys: String): Float {
        for (key in keys) {
            if (obj.has(key)) {
                return obj.optDouble(key, default.toDouble()).toFloat()
            }
        }
        return default
    }

    private fun optInt(obj: JSONObject, default: Int, vararg keys: String): Int {
        for (key in keys) {
            if (obj.has(key)) {
                return obj.optInt(key, default)
            }
        }
        return default
    }

    private fun optBoolean(obj: JSONObject, default: Boolean, vararg keys: String): Boolean {
        for (key in keys) {
            if (obj.has(key)) {
                return obj.optBoolean(key, default)
            }
        }
        return default
    }

    private fun readColor(obj: JSONObject?, key: String, default: ColorTriple): ColorTriple {
        if (obj == null) {
            return default
        }
        val colorObj = obj.optJSONObject(key)
        if (colorObj != null) {
            return ColorTriple(
                optFloat(colorObj, default.r, "r", "red"),
                optFloat(colorObj, default.g, "g", "green"),
                optFloat(colorObj, default.b, "b", "blue")
            )
        }
        val colorArray = obj.optJSONArray(key)
        if (colorArray != null && colorArray.length() >= 3) {
            val r = colorArray.optDouble(0, default.r.toDouble()).toFloat()
            val g = colorArray.optDouble(1, default.g.toDouble()).toFloat()
            val b = colorArray.optDouble(2, default.b.toDouble()).toFloat()
            return ColorTriple(r, g, b)
        }
        return ColorTriple(
            optFloat(obj, default.r, "${key}_r", "${key}R"),
            optFloat(obj, default.g, "${key}_g", "${key}G"),
            optFloat(obj, default.b, "${key}_b", "${key}B")
        )
    }

    /**
     * 设置测试图层（用于验证 BitmapLayer 功能）。
     */
    private fun setupTestLayers() {
        try {
            VulkanNative.nativeClearLayers(nativeHandle)

            // 背景层：纯色 Bitmap（铺满全屏）
            val backgroundBitmap = createSolidBitmap(
                width = 512,
                height = 512,
                color = Color.rgb(18, 28, 40)
            )
            addBitmapLayerFromBitmap(
                bitmap = backgroundBitmap,
                sourceName = "solid_background",
                left = -1f,
                right = 1f,
                bottom = -1f,
                top = 1f,
                baseZ = -9f,
                parallaxFactor = 0.0f,
                rotationFactor = 1f,
                enableEdgeGlow = false,
                edgeMode = 0,  // EdgeMode.SIMPLE
                edgeThreshold = 0.0f,
                edgeGlowIntensity = 2f,
                highlightFrame = false,
                frameWidth = 0.1f,
                frameColorR = 1.0f,
                frameColorG = 1.0f,
                frameColorB = 1.0f,
                frameGlowIntensity = 1.0f,
                frameOutside = true
            )

            // 前景层：纯色 Bitmap（中央小图）
            val foregroundBitmap = createSolidBitmap(
                width = 256,
                height = 256,
                color = Color.rgb(200, 220, 255)
            )
            addBitmapLayerFromBitmap(
                bitmap = foregroundBitmap,
                sourceName = "solid_foreground",
                left = -0.4f,
                right = 0.4f,
                bottom = -0.25f,
                top = 0.25f,
                baseZ = -2f,
                parallaxFactor = 0.5f,
                rotationFactor = 3f,
                enableEdgeGlow = true,
                edgeMode = 1,  // EdgeMode.DETAILED
                edgeThreshold = 1f,
                edgeGlowIntensity = 0.2f,
                highlightFrame = false,
                frameWidth = 0.39f,
                frameColorR = 1.0f,
                frameColorG = 1.0f,
                frameColorB = 1.0f,
                frameGlowIntensity = 2.0f,
                frameOutside = true
            )

            VulkanNative.nativeAddRainLayer(
                handle = nativeHandle,
                maxDrops = 24,
                radiusMinPx = 10f,
                radiusMaxPx = 20f,
                speedMinPx = 100f,
                speedMaxPx = 220f,
                edgeSoftness = 0.5f,
                stretch = 1.6f,
                tailAlpha = 0.25f,
                renderScale = 0.5f,
                baseZ = -0.5f
            )

            // 闪电图层：冷蓝色短主干
            VulkanNative.nativeAddLightningLayer(
                handle = nativeHandle,
                baseZ = -1.0f,
                intensity = 1,
                frequency = 1f,
                trunkWidth = 0.002f,
                branchProbability = 0.2f,
                lightningColorR = 0.6f,
                lightningColorG = 0.8f,
                lightningColorB = 1.0f,
                glowIntensity = 5f,
                turbulenceStrength = 0.5f,
                branchWidthScale = 0.5f,
                glowColorR = 0.6f,
                glowColorG = 0.8f,
                glowColorB = 1.0f,
                trunkLengthScale = 0.9f
            )

            VulkanNative.nativeCommitLayers(nativeHandle)
            Log.i(TAG, "测试图层配置完成（纯色位图 + rain + lightning）")
        } catch (t: Throwable) {
            Log.e(TAG, "setupTestLayers 失败", t)
        }
    }

    /**
     * 创建纯色 Bitmap（用于测试图层回退）
     */
    private fun createSolidBitmap(width: Int, height: Int, color: Int): Bitmap {
        return Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888).apply {
            eraseColor(color)
        }
    }
}
