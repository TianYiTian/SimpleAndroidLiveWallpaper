package com.tyt.livewallpaperapplication

import android.content.Context
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import java.util.concurrent.atomic.AtomicReference

/**
 * 重力传感器管理器
 * 负责监听设备重力传感器数据，并提供线程安全的数据访问接口
 * 用于实现圆形根据重力感应晃动的效果
 */
class GravitySensorManager(context: Context) : SensorEventListener {

    // 系统传感器管理器
    private val sensorManager: SensorManager =
        context.getSystemService(Context.SENSOR_SERVICE) as SensorManager

    // 重力传感器
    private val gravitySensor: Sensor? =
        sensorManager.getDefaultSensor(Sensor.TYPE_GRAVITY)

    // 线程安全的重力数据存储
    // 使用 AtomicReference 确保主线程（传感器回调）和 GL线程（渲染）之间的数据安全
    private val gravityDataRef = AtomicReference(floatArrayOf(0f, 0f, 0f))

    // 传感器是否已注册（公开以便外部检查状态）
    var isRegistered = false
        private set

    /**
     * 注册重力传感器监听器
     * 在壁纸可见时调用
     */
    fun register() {
        if (isRegistered) {
            return
        }

        gravitySensor?.let { sensor ->
            // 使用 SENSOR_DELAY_GAME (~20ms, 50Hz) 提供流畅的实时响应
            // 匹配或超过渲染帧率，确保传感器数据更新足够频繁
            sensorManager.registerListener(
                this,
                sensor,
                SensorManager.SENSOR_DELAY_GAME
            )
            isRegistered = true
        }
    }

    /**
     * 注销重力传感器监听器
     * 在壁纸不可见或服务销毁时调用，节省电量
     */
    fun unregister() {
        if (!isRegistered) {
            return
        }

        sensorManager.unregisterListener(this)
        isRegistered = false
    }

    /**
     * 获取当前重力数据（线程安全）
     * @return FloatArray[3] - [x, y, z] 重力向量，单位 m/s²
     */
    fun getGravity(): FloatArray {
        return gravityDataRef.get()
    }

    /**
     * 传感器数据变化回调（在主线程执行）
     * 更新重力数据到原子引用中
     */
    override fun onSensorChanged(event: SensorEvent?) {
        event?.let {
            if (it.sensor.type == Sensor.TYPE_GRAVITY) {
                // 原子性地更新重力数据
                // values[0]: x轴重力分量（从左到右为正）
                // values[1]: y轴重力分量（从下到上为正）
                // values[2]: z轴重力分量（垂直屏幕向外为正）
                gravityDataRef.set(
                    floatArrayOf(
                        it.values[0],
                        it.values[1],
                        it.values[2]
                    )
                )
            }
        }
    }

    /**
     * 传感器精度变化回调
     * 暂不处理精度变化
     */
    override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) {
        // 不需要处理精度变化
    }

    /**
     * 检查设备是否支持重力传感器
     * @return true 如果支持重力传感器
     */
    fun isGravitySensorAvailable(): Boolean {
        return gravitySensor != null
    }
}
