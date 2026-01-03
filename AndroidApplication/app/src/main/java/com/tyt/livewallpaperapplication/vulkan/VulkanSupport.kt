package com.tyt.livewallpaperapplication.vulkan

import android.content.Context
import android.content.pm.PackageManager

/**
 * Vulkan 支持性检查工具（阶段1）。
 *
 * 备注：这里只做“是否具备 Vulkan 硬件特性”的粗粒度检测。最终能力合同（capability contract）
 * 将在阶段2落地并做更细的 format/queue/limits 检测。
 */
object VulkanSupport {

    /**
     * 判断设备是否声明支持 Vulkan。
     */
    fun isVulkanFeaturePresent(context: Context): Boolean {
        val pm = context.packageManager
        return pm.hasSystemFeature(PackageManager.FEATURE_VULKAN_HARDWARE_LEVEL) ||
            pm.hasSystemFeature(PackageManager.FEATURE_VULKAN_HARDWARE_VERSION)
    }
}

