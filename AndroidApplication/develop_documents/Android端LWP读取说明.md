# Android 端读取 `.lwp` 文档

本文说明 Android 端如何读取桌面端导出的 `.lwp` 文件（包含加密与 ZIP 内容解析）。

## 1. 文件结构（必须按顺序解析）

```
Offset  Size  描述
0       4     Magic = "LWPK"
4       2     Version (uint16, 大端)
6       2     Flags (uint16, 大端)；bit0=1 表示加密
8       16    IV（仅当 bit0=1 时存在）
...     N     Data（ZIP 明文或密文）
```

- `Version`：当前为 1  
- `Flags`：bit0=1 表示 AES-256-CBC 加密；0 表示未加密 ZIP  
- `IV`：16 字节，只有在加密时存在  

## 2. 加密与密钥

桌面端使用 **AES-256-CBC + PKCS7**。  
密钥来自项目根目录的 `lwp.key`，内容为 **32 字节（或 64 位 hex）**。

Android 端需要拿到同一把密钥，建议做法：
- 在打包时放入 `assets/lwp.key`（快速验证阶段）
- 或放入安全存储 / 服务器下发（正式产品阶段）

## 2.1 Android 端默认加载路径（当前实现）

当前代码默认按以下顺序查找 `.lwp`：

1. `getExternalFilesDir(null)/wallpaper.lwp`
2. `getExternalFilesDir(null)/current.lwp`
3. `filesDir/wallpaper.lwp`
4. `filesDir/current.lwp`
5. `assets/wallpaper.lwp`

密钥读取顺序：

1. 与 `.lwp` 同目录的 `lwp.key`
2. `assets/lwp.key`

## 3. ZIP 结构（解密后）

ZIP 内典型结构：

```
manifest.json
config.json
textures/...
shaders/...
```

其中：
- `manifest.json`：版本、生成信息等元数据  
- `config.json`：图层配置（当前格式为 `{ "layers": [...] }`）  
- `textures/`：位图资源  

## 4. BitmapLayer 相关字段

导出的 `.lwp` 中，Bitmap 图层会被转换为 **FILE** 形式：

```json
"bitmap_source": {
  "kind": "FILE",
  "value": "textures/embedded/xxx.png"
}
```

Android 端读取时需要：
1. 从 ZIP 中找到 `value` 对应的文件
2. 解码为 `Bitmap` / 纹理

## 5. Kotlin 读取示例（伪代码）

```kotlin
val bytes = lwpFile.readBytes()
require(bytes.size >= 8)
require(String(bytes.copyOfRange(0, 4)) == "LWPK")

val version = ((bytes[4].toInt() and 0xFF) shl 8) or (bytes[5].toInt() and 0xFF)
val flags = ((bytes[6].toInt() and 0xFF) shl 8) or (bytes[7].toInt() and 0xFF)

var offset = 8
val zipBytes = if ((flags and 0x1) != 0) {
    val iv = bytes.copyOfRange(offset, offset + 16)
    offset += 16
    val encrypted = bytes.copyOfRange(offset, bytes.size)
    val key = loadKey() // 32 字节
    aes256CbcDecrypt(encrypted, key, iv) // PKCS7
} else {
    bytes.copyOfRange(offset, bytes.size)
}

val zip = ZipInputStream(ByteArrayInputStream(zipBytes))
// 读取 manifest.json / config.json / textures/...
```

## 6. 解密实现要点

- AES-256-CBC  
- Key 长度必须是 32 字节  
- PKCS7 填充  

## 7. 常见错误

- `Magic` 不匹配：不是 `.lwp` 文件  
- `Version` 不支持：需要更新解析器  
- `Flags` 加密但未提供密钥：无法解密  
- `config.json` 缺失或格式不正确  

如需我补更详细的 Kotlin 实现（含 AES/ZIP 代码），告诉我 Android 端使用的库（javax.crypto / BouncyCastle / 自研）。 
