package com.tyt.livewallpaperapplication.activity

import android.app.WallpaperManager
import android.content.ComponentName
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.net.Uri
import android.os.Bundle
import android.widget.Button
import android.widget.FrameLayout
import android.widget.ProgressBar
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import com.tyt.livewallpaperapplication.R
import com.tyt.livewallpaperapplication.vulkan.LwpPathStore
import com.tyt.livewallpaperapplication.vulkan.TestVulkanWallpaperService
import java.io.File
import java.io.IOException
import kotlin.random.Random
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * 测试Activity
 * 提供设置静态壁纸和动态壁纸的功能
 */
class TestActivity : AppCompatActivity() {

    private val ioScope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private var loadingDialog: AlertDialog? = null

    private val openLwpLauncher = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { uri ->
        if (uri == null) {
            return@registerForActivityResult
        }
        importLwpFromUriAndPreview(uri)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_test)

        // 设置静态壁纸按钮
        findViewById<Button>(R.id.btnSetStaticWallpaper).setOnClickListener {
            setStaticWallpaper()
        }

        // 设置动态壁纸按钮
        findViewById<Button>(R.id.btnSetLiveWallpaper).setOnClickListener {
            setLiveWallpaper()
        }

        // 选择 LWP 并预览
        findViewById<Button>(R.id.btnPickLwpPreview).setOnClickListener {
            pickLwpForPreview()
        }
    }

    override fun onDestroy() {
        super.onDestroy()
        hideLoadingDialog()
        ioScope.cancel()
    }

    /**
     * 设置静态壁纸
     * 生成一个随机颜色的 Bitmap 并设置为系统壁纸
     */
    private fun setStaticWallpaper() {
        try {
            // 生成随机颜色的 Bitmap
            val bitmap = createRandomBitmap()

            // 获取 WallpaperManager 并设置壁纸
            val wallpaperManager = WallpaperManager.getInstance(this)
            wallpaperManager.setBitmap(bitmap)

            Toast.makeText(this, "静态壁纸设置成功", Toast.LENGTH_SHORT).show()
        } catch (e: IOException) {
            e.printStackTrace()
            Toast.makeText(this, "静态壁纸设置失败: ${e.message}", Toast.LENGTH_SHORT).show()
        }
    }

    /**
     * 创建一个随机颜色的 Bitmap
     * 包含随机背景色和一些随机圆形装饰
     */
    private fun createRandomBitmap(): Bitmap {
        // 创建一个 1080x1920 的 Bitmap
        val width = 1080
        val height = 1920
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)

        // 随机背景色
        val bgColor = Color.rgb(
            Random.nextInt(256),
            Random.nextInt(256),
            Random.nextInt(256)
        )
        canvas.drawColor(bgColor)

        // 绘制一些随机圆形装饰
        val paint = Paint().apply {
            isAntiAlias = true
            style = Paint.Style.FILL
        }

        // 绘制 5 个随机圆形
        for (i in 0 until 5) {
            paint.color = Color.rgb(
                Random.nextInt(256),
                Random.nextInt(256),
                Random.nextInt(256)
            )
            val cx = Random.nextFloat() * width
            val cy = Random.nextFloat() * height
            val radius = Random.nextFloat() * 200 + 50
            canvas.drawCircle(cx, cy, radius, paint)
        }

        return bitmap
    }

    /**
     * 设置动态壁纸
     * 打开系统的动态壁纸选择器
     */
    private fun setLiveWallpaper() {
        ioScope.launch {
            showLoadingDialog("正在读取 3.lwp ...")
            try {
                val ok = withContext(Dispatchers.IO) {
                    prepareLwpFromAssets("3.lwp")
                }
                hideLoadingDialog()
                if (!ok) {
                    Toast.makeText(this@TestActivity, "读取 3.lwp 失败", Toast.LENGTH_SHORT).show()
                    return@launch
                }
                openLiveWallpaperPreview()
            } catch (e: Exception) {
                e.printStackTrace()
                hideLoadingDialog()
                Toast.makeText(this@TestActivity, "无法打开动态壁纸设置: ${e.message}", Toast.LENGTH_SHORT).show()
            }
        }
    }

    private fun pickLwpForPreview() {
        openLwpLauncher.launch(arrayOf("*/*"))
    }

    private fun importLwpFromUriAndPreview(uri: Uri) {
        ioScope.launch {
            showLoadingDialog("正在导入 LWP ...")
            try {
                val ok = withContext(Dispatchers.IO) {
                    prepareLwpFromUri(uri)
                }
                hideLoadingDialog()
                if (!ok) {
                    Toast.makeText(this@TestActivity, "读取 LWP 失败", Toast.LENGTH_SHORT).show()
                    return@launch
                }
                openLiveWallpaperPreview()
            } catch (e: Exception) {
                e.printStackTrace()
                hideLoadingDialog()
                Toast.makeText(this@TestActivity, "无法打开动态壁纸设置: ${e.message}", Toast.LENGTH_SHORT).show()
            }
        }
    }

    private fun openLiveWallpaperPreview() {
        val intent = Intent(WallpaperManager.ACTION_CHANGE_LIVE_WALLPAPER).apply {
            putExtra(
                WallpaperManager.EXTRA_LIVE_WALLPAPER_COMPONENT,
                ComponentName(this@TestActivity, TestVulkanWallpaperService::class.java)
            )
        }
        startActivity(intent)
    }

    private fun showLoadingDialog(message: String) {
        if (loadingDialog?.isShowing == true) {
            return
        }
        val progressBar = ProgressBar(this).apply {
            isIndeterminate = true
        }
        val container = FrameLayout(this).apply {
            val padding = (resources.displayMetrics.density * 24).toInt()
            setPadding(padding, padding, padding, padding)
            addView(progressBar)
        }
        loadingDialog = AlertDialog.Builder(this)
            .setTitle("请稍候")
            .setMessage(message)
            .setView(container)
            .setCancelable(false)
            .create()
            .also { it.show() }
    }

    private fun hideLoadingDialog() {
        loadingDialog?.dismiss()
        loadingDialog = null
    }

    /**
     * 从 Assets 复制 LWP 到内部目录，供壁纸服务读取。
     */
    private fun prepareLwpFromAssets(assetName: String): Boolean {
        return try {
            val target = File(filesDir, "current.lwp")
            assets.open(assetName).use { input ->
                target.outputStream().use { output ->
                    input.copyTo(output)
                }
            }
            LwpPathStore.saveSelectedPath(applicationContext, target.absolutePath)
            true
        } catch (e: Exception) {
            e.printStackTrace()
            false
        }
    }

    private fun prepareLwpFromUri(uri: Uri): Boolean {
        return try {
            val target = File(filesDir, "current.lwp")
            val input = contentResolver.openInputStream(uri) ?: return false
            input.use { stream ->
                target.outputStream().use { output ->
                    stream.copyTo(output)
                }
            }
            LwpPathStore.saveSelectedPath(applicationContext, target.absolutePath)
            true
        } catch (e: Exception) {
            e.printStackTrace()
            false
        }
    }
}
