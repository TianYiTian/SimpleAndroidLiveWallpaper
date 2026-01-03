package com.tyt.livewallpaperapplication.vulkan

import android.content.Context
import android.util.Log
import java.io.ByteArrayInputStream
import java.io.File
import java.util.zip.ZipInputStream
import javax.crypto.Cipher
import javax.crypto.spec.IvParameterSpec
import javax.crypto.spec.SecretKeySpec

/**
 * LWP 包读取器：负责解析文件头、可选 AES 解密，并解包 ZIP 内容。
 */
object LwpPackageReader {

    private const val TAG = "LwpPackageReader"
    private const val MAGIC = "LWPK"
    private const val FLAG_ENCRYPTED = 0x1
    private const val HEADER_MIN_SIZE = 8
    private const val IV_SIZE = 16
    private const val KEY_ASSET_NAME = "lwp.key"

    /**
     * 解析并读取 .lwp 文件。
     */
    fun readFromFile(context: Context, file: File): LwpPackage? {
        if (!file.exists()) {
            Log.w(TAG, "未找到 .lwp 文件：${file.absolutePath}")
            return null
        }
        return try {
            val bytes = file.readBytes()
            parseLwp(context, bytes, file.parentFile)
        } catch (t: Throwable) {
            Log.e(TAG, "读取 .lwp 文件失败：${file.absolutePath}", t)
            null
        }
    }

    /**
     * 从 Assets 读取 .lwp 文件。
     */
    fun readFromAsset(context: Context, assetPath: String): LwpPackage? {
        return try {
            val bytes = context.assets.open(assetPath).use { it.readBytes() }
            parseLwp(context, bytes, null)
        } catch (t: Throwable) {
            Log.w(TAG, "读取 Assets .lwp 失败：$assetPath", t)
            null
        }
    }

    private fun parseLwp(context: Context, bytes: ByteArray, keyDir: File?): LwpPackage? {
        if (bytes.size < HEADER_MIN_SIZE) {
            Log.w(TAG, "文件过小，无法解析 .lwp")
            return null
        }

        val magic = String(bytes, 0, 4, Charsets.US_ASCII)
        if (magic != MAGIC) {
            Log.w(TAG, "Magic 不匹配：$magic")
            return null
        }

        val version = readU16Be(bytes, 4)
        val flags = readU16Be(bytes, 6)
        if (version != 1) {
            Log.w(TAG, "不支持的 LWP 版本：$version")
            return null
        }

        var offset = HEADER_MIN_SIZE
        val encrypted = (flags and FLAG_ENCRYPTED) != 0
        val zipBytes = if (encrypted) {
            if (bytes.size < offset + IV_SIZE) {
                Log.w(TAG, "加密标记存在但 IV 不完整")
                return null
            }
            val iv = bytes.copyOfRange(offset, offset + IV_SIZE)
            offset += IV_SIZE
            val encryptedBytes = bytes.copyOfRange(offset, bytes.size)
            val key = resolveKey(context, keyDir) ?: return null
            decryptAesCbc(encryptedBytes, key, iv) ?: return null
        } else {
            bytes.copyOfRange(offset, bytes.size)
        }

        val entries = readZipEntries(zipBytes)
        if (entries.isEmpty()) {
            Log.w(TAG, "ZIP 内容为空")
        }

        return LwpPackage(version, flags, entries)
    }

    private fun readZipEntries(zipBytes: ByteArray): Map<String, ByteArray> {
        val result = LinkedHashMap<String, ByteArray>()
        ZipInputStream(ByteArrayInputStream(zipBytes)).use { zis ->
            var entry = zis.nextEntry
            while (entry != null) {
                if (!entry.isDirectory) {
                    result[entry.name] = zis.readBytes()
                }
                zis.closeEntry()
                entry = zis.nextEntry
            }
        }
        return result
    }

    private fun resolveKey(context: Context, keyDir: File?): ByteArray? {
        val keyFile = keyDir?.let { File(it, KEY_ASSET_NAME) }
        if (keyFile != null && keyFile.exists()) {
            parseKeyBytes(keyFile.readBytes())?.let { return it }
            Log.w(TAG, "文件密钥格式无效：${keyFile.absolutePath}")
        }

        return try {
            val raw = context.assets.open(KEY_ASSET_NAME).use { it.readBytes() }
            parseKeyBytes(raw)?.also {
                Log.i(TAG, "使用 Assets 中的密钥：$KEY_ASSET_NAME")
            }
        } catch (t: Throwable) {
            Log.w(TAG, "未找到可用密钥（需要 lwp.key）", t)
            null
        }
    }

    private fun parseKeyBytes(raw: ByteArray): ByteArray? {
        if (raw.size == 32) {
            return raw
        }
        val text = String(raw, Charsets.UTF_8).trim()
        val hex = text.removePrefix("0x").removePrefix("0X")
        if (hex.length == 64 && hex.all { isHexChar(it) }) {
            return hexToBytes(hex)
        }
        return null
    }

    private fun decryptAesCbc(encrypted: ByteArray, key: ByteArray, iv: ByteArray): ByteArray? {
        if (key.size != 32) {
            Log.w(TAG, "密钥长度不是 32 字节，无法解密")
            return null
        }
        return try {
            // Android 使用 PKCS5Padding 等价于 PKCS7Padding（块大小 16）
            val cipher = Cipher.getInstance("AES/CBC/PKCS5Padding")
            val secretKey = SecretKeySpec(key, "AES")
            val ivSpec = IvParameterSpec(iv)
            cipher.init(Cipher.DECRYPT_MODE, secretKey, ivSpec)
            cipher.doFinal(encrypted)
        } catch (t: Throwable) {
            Log.e(TAG, "AES 解密失败", t)
            null
        }
    }

    private fun readU16Be(bytes: ByteArray, offset: Int): Int {
        val high = bytes[offset].toInt() and 0xFF
        val low = bytes[offset + 1].toInt() and 0xFF
        return (high shl 8) or low
    }

    private fun isHexChar(ch: Char): Boolean {
        return ch in '0'..'9' || ch in 'a'..'f' || ch in 'A'..'F'
    }

    private fun hexToBytes(hex: String): ByteArray {
        val output = ByteArray(hex.length / 2)
        var i = 0
        while (i < hex.length) {
            val hi = hex[i].digitToInt(16)
            val lo = hex[i + 1].digitToInt(16)
            output[i / 2] = ((hi shl 4) or lo).toByte()
            i += 2
        }
        return output
    }
}

/**
 * 解析后的 LWP 包内容。
 */
data class LwpPackage(
    val version: Int,
    val flags: Int,
    val entries: Map<String, ByteArray>
) {
    val manifestJson: String?
        get() = entries["manifest.json"]?.let { String(it, Charsets.UTF_8) }
    val configJson: String?
        get() = entries["config.json"]?.let { String(it, Charsets.UTF_8) }
}
