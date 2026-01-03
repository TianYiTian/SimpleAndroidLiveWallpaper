package com.tyt.livewallpaperapplication.deprecated.service

import android.content.Context
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.EGLDisplay
import android.opengl.EGLSurface
import android.opengl.GLES32
import android.opengl.GLSurfaceView
import android.service.wallpaper.WallpaperService
import android.util.Log
import android.view.SurfaceHolder
import com.tyt.livewallpaperapplication.deprecated.utils.RenderUtils

/**
 * OpenGL 动态壁纸服务基类
 * 提供 GLSurfaceView 类似的功能用于壁纸服务
 */
abstract class GLWallpaperService : WallpaperService() {

    /**
     * 创建 GLSurfaceView.Renderer 实例
     * 子类必须实现此方法来提供自定义渲染器
     */
    abstract fun createRenderer(): GLSurfaceView.Renderer

    override fun onCreateEngine(): Engine {
        return GLEngine()
    }

    /**
     * OpenGL 壁纸引擎
     * 管理 OpenGL 上下文和渲染线程
     */
    open inner class GLEngine : Engine() {

        private var glThread: GLThread? = null
        private var renderer: GLSurfaceView.Renderer? = null

        override fun onCreate(surfaceHolder: SurfaceHolder?) {
            super.onCreate(surfaceHolder)
            renderer = createRenderer()
        }

        override fun onVisibilityChanged(visible: Boolean) {
            super.onVisibilityChanged(visible)
            if (visible) {
                glThread?.onResume()
            } else {
                glThread?.onPause()
            }
        }

        override fun onSurfaceCreated(holder: SurfaceHolder?) {
            super.onSurfaceCreated(holder)
            glThread = GLThread(this@GLWallpaperService, holder!!, renderer!!)
            glThread?.start()
        }

        override fun onSurfaceChanged(holder: SurfaceHolder?, format: Int, width: Int, height: Int) {
            super.onSurfaceChanged(holder, format, width, height)
            glThread?.onSurfaceChanged(width, height)
        }

        override fun onSurfaceDestroyed(holder: SurfaceHolder?) {
            super.onSurfaceDestroyed(holder)
            glThread?.requestExitAndWait()
            glThread = null
        }

        override fun onDestroy() {
            super.onDestroy()
            glThread?.requestExitAndWait()
            glThread = null
        }
    }

    /**
     * OpenGL 渲染线程
     * 管理 EGL 上下文和渲染循环
     */
    private class GLThread(
        private val context: Context,
        private val holder: SurfaceHolder,
        private val renderer: GLSurfaceView.Renderer
    ) : Thread() {

        private var eglDisplay: EGLDisplay? = null
        private var eglConfig: EGLConfig? = null
        private var eglContext: EGLContext? = null
        private var eglSurface: EGLSurface? = null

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

        /**
         * 主渲染循环
         */
        override fun run() {
            try {
                initGL()
                renderer.onSurfaceCreated(null, null)

                // 等待第一次 onSurfaceChanged，确保有正确的尺寸后再开始渲染
                // 这解决了预览与壁纸模式初始化时序差异的问题
                var waitCount = 0
                while (running && !sizeChanged && waitCount < 100) {
                    sleep(10)
                    waitCount++
                }

                // 确保在第一帧渲染前调用 onSurfaceChanged
                if (sizeChanged && width > 0 && height > 0) {
                    Log.i("GLWallpaperService", "首次 onSurfaceChanged: ${width}x${height}")
                    renderer.onSurfaceChanged(null, width, height)
                    sizeChanged = false
                }

                while (running) {
                    if (paused) {
                        sleep(100)
                        continue
                    }

                    if (sizeChanged) {
                        renderer.onSurfaceChanged(null, width, height)
                        sizeChanged = false
                    }

                    renderer.onDrawFrame(null)

                    eglDisplay?.let { display ->
                        eglSurface?.let { surface ->
                            if (!EGL14.eglSwapBuffers(display, surface)) {
                                val error = EGL14.eglGetError()
                                Log.w(
                                    "GLWallpaperService",
                                    "eglSwapBuffers failed, error: 0x${error.toString(16)}"
                                )
                            }
                        }
                    }
                }
            } catch (e: Exception) {
                e.printStackTrace()
            } finally {
                cleanupGL()
            }
        }

        /**
         * 初始化 OpenGL ES 环境
         */
        private fun initGL() {
            // 1. 获取 EGL Display
            eglDisplay = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
            if (eglDisplay == EGL14.EGL_NO_DISPLAY) {
                val error = EGL14.eglGetError()
                throw RuntimeException("eglGetDisplay failed, error: 0x${error.toString(16)}")
            }

            // 2. 初始化 EGL
            val version = IntArray(2)
            if (!EGL14.eglInitialize(eglDisplay, version, 0, version, 1)) {
                val error = EGL14.eglGetError()
                throw RuntimeException("eglInitialize failed, error: 0x${error.toString(16)}")
            }
            Log.i("GLWallpaperService", "EGL版本: ${version[0]}.${version[1]}")

            // 3. 配置 EGL（支持 OpenGL ES 3.2）
            val configSpec = intArrayOf(
                EGL14.EGL_RED_SIZE, 8,
                EGL14.EGL_GREEN_SIZE, 8,
                EGL14.EGL_BLUE_SIZE, 8,
                EGL14.EGL_ALPHA_SIZE, 8,
                EGL14.EGL_DEPTH_SIZE, 16,
                EGL14.EGL_RENDERABLE_TYPE, 0x0040, // EGL_OPENGL_ES3_BIT_KHR
                EGL14.EGL_NONE
            )

            // 4. 选择配置
            val configs = arrayOfNulls<EGLConfig>(1)
            val numConfigs = IntArray(1)
            if (!EGL14.eglChooseConfig(
                    eglDisplay,
                    configSpec, 0,      // configSpec 数组及其偏移量
                    configs, 0,         // configs 数组及其偏移量
                    1,                  // 最多返回1个配置
                    numConfigs, 0       // numConfigs 数组及其偏移量
                )
            ) {
                val error = EGL14.eglGetError()
                throw RuntimeException("eglChooseConfig failed, error: 0x${error.toString(16)}")
            }

            if (numConfigs[0] == 0) {
                throw RuntimeException("No matching EGL configs found")
            }
            eglConfig = configs[0]

            // 5. 创建 EGL 上下文（使用版本检测和降级策略）
            val supportedVersion = RenderUtils.getSupportedGLVersion(context)
            val contextAttribs = RenderUtils.createContextAttributesForEGL15(3, 2, supportedVersion)

            eglContext = EGL14.eglCreateContext(
                eglDisplay,
                eglConfig,
                EGL14.EGL_NO_CONTEXT,
                contextAttribs, 0   // contextAttribs 数组及其偏移量
            )

            if (eglContext == EGL14.EGL_NO_CONTEXT) {
                val error = EGL14.eglGetError()
                throw RuntimeException("eglCreateContext failed, error: 0x${error.toString(16)}")
            }

            // 6. 创建窗口表面
            eglSurface = EGL14.eglCreateWindowSurface(
                eglDisplay,
                eglConfig,
                holder,
                null, 0             // surfaceAttribs 数组及其偏移量
            )

            if (eglSurface == EGL14.EGL_NO_SURFACE) {
                val error = EGL14.eglGetError()
                throw RuntimeException("eglCreateWindowSurface failed, error: 0x${error.toString(16)}")
            }

            // 7. 绑定上下文
            if (!EGL14.eglMakeCurrent(eglDisplay, eglSurface, eglSurface, eglContext)) {
                val error = EGL14.eglGetError()
                throw RuntimeException("eglMakeCurrent failed, error: 0x${error.toString(16)}")
            }

            // 8. 验证创建的 OpenGL ES 版本
            val glVersion = GLES32.glGetString(GLES32.GL_VERSION)
            Log.i("GLWallpaperService", "OpenGL ES版本: $glVersion")
        }

        /**
         * 清理 OpenGL ES 资源
         */
        private fun cleanupGL() {
            eglDisplay?.let { display ->
                // 1. 解绑当前上下文
                EGL14.eglMakeCurrent(
                    display,
                    EGL14.EGL_NO_SURFACE,
                    EGL14.EGL_NO_SURFACE,
                    EGL14.EGL_NO_CONTEXT
                )

                // 2. 销毁 Surface
                eglSurface?.let { surface ->
                    if (surface != EGL14.EGL_NO_SURFACE) {
                        EGL14.eglDestroySurface(display, surface)
                    }
                }

                // 3. 销毁 Context
                eglContext?.let { context ->
                    if (context != EGL14.EGL_NO_CONTEXT) {
                        EGL14.eglDestroyContext(display, context)
                    }
                }

                // 4. 终止 Display
                if (display != EGL14.EGL_NO_DISPLAY) {
                    EGL14.eglTerminate(display)
                }
            }

            // 5. 清空引用
            eglSurface = null
            eglContext = null
            eglDisplay = null
        }

        /**
         * 暂停渲染
         */
        fun onPause() {
            paused = true
        }

        /**
         * 恢复渲染
         */
        fun onResume() {
            paused = false
        }

        /**
         * 表面尺寸改变
         */
        fun onSurfaceChanged(width: Int, height: Int) {
            this.width = width
            this.height = height
            this.sizeChanged = true
        }

        /**
         * 请求退出并等待线程结束
         */
        fun requestExitAndWait() {
            running = false
            try {
                join()
            } catch (e: InterruptedException) {
                e.printStackTrace()
            }
        }
    }
}
