package com.tyt.livewallpaperapplication.deprecated.utils

import android.opengl.EGL14
import android.os.Build

/**
 * EGL/OpenGL 上下文工具类。
 *
 * 重要背景：
 * - 在动态壁纸场景中，“预览 Engine”与“真正壁纸 Engine”可能同时存在，
 *   并且各自使用独立的 GLThread/EGLContext。
 * - 因此任何 OpenGL 对象（program/vao/vbo/texture/fbo 等）都必须按 EGLContext 隔离，
 *   否则会出现跨上下文复用导致的渲染异常（例如 uniform 更新无效、矩阵不生效等）。
 */
object GlContextUtils {

    /**
     * 获取当前线程绑定的 EGLContext 句柄（用于判断是否发生了上下文切换）。
     *
     * 约定：
     * - 仅应在 GLThread 且 EGLContext 已经 makeCurrent 的情况下调用。
     * - API < 21 时返回 0（本项目 minSdk=24，主要用于防御性兼容）。
     */
    fun currentEglContextHandle(): Long {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.LOLLIPOP) {
            EGL14.eglGetCurrentContext().nativeHandle
        } else {
            0L
        }
    }
}

