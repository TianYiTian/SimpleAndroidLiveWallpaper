package com.tyt.livewallpaperapplication.vulkan

import android.content.Context

/**
 * LWP 路径存储器，用于在 Activity 与壁纸服务之间传递已选择的配置文件路径。
 */
object LwpPathStore {

    private const val PREFS_NAME = "lwp_prefs"
    private const val KEY_SELECTED_PATH = "selected_lwp_path"

    /**
     * 保存用户选择的 LWP 路径。
     */
    fun saveSelectedPath(context: Context, path: String) {
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit()
            .putString(KEY_SELECTED_PATH, path)
            .apply()
    }

    /**
     * 读取用户选择的 LWP 路径，若无则返回 null。
     */
    fun getSelectedPath(context: Context): String? {
        return context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getString(KEY_SELECTED_PATH, null)
    }

    /**
     * 清空已保存的 LWP 路径。
     */
    fun clearSelectedPath(context: Context) {
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit()
            .remove(KEY_SELECTED_PATH)
            .apply()
    }
}
