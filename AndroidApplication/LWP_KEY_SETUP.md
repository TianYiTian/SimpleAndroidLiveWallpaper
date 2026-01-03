# LWP 密钥配置说明

## 密钥文件位置

本项目需要 `lwp.key` 文件来解密 LWP 壁纸包。密钥文件**不包含在代码仓库中**，需要自行创建。

## 创建密钥文件

### 方法 1：使用现有密钥

如果您已有 64 位十六进制密钥，直接创建文件：

```bash
# 在项目根目录
echo "your_64_character_hex_key_here" > lwp.key

# 也可以放在 assets 目录（用于测试）
echo "your_64_character_hex_key_here" > app/src/main/assets/lwp.key
```

### 方法 2：生成新密钥

使用 OpenSSL 生成随机密钥：

```bash
# 生成 32 字节（256 位）随机密钥并转为十六进制
openssl rand -hex 32 > lwp.key
```

或使用 Python：

```python
import secrets
key = secrets.token_hex(32)
print(key)
# 将输出的 64 位十六进制字符串保存到 lwp.key
```

## 密钥格式

- **格式**：64 位十六进制字符串（代表 32 字节）
- **示例**：`04b86fd054a3518a1690673e1d5581a0e0440049d34f2705c6f3335ac062f69e`
- **用途**：AES-256-CBC 加密/解密

## 安全建议

⚠️ **重要安全提示**：

1. **切勿提交密钥到代码仓库**
   - `lwp.key` 已被 `.gitignore` 忽略
   - 检查 `git status` 确保密钥文件未被跟踪

2. **生产环境密钥管理**
   - 不要硬编码密钥在代码中
   - 使用 Android Keystore System
   - 或从安全的后端服务器获取

3. **测试和生产环境分离**
   - 测试环境使用不同的密钥
   - 生产密钥定期轮换

4. **备份密钥**
   - 将密钥安全备份到密码管理器
   - 丢失密钥将无法解密现有 LWP 包

## 密钥查找顺序

应用按以下顺序查找密钥文件：

1. LWP 包同目录的 `lwp.key`
2. `app/src/main/assets/lwp.key`（用于测试）

## 示例配置

### 开发环境

```bash
# 项目根目录
echo "04b86fd054a3518a1690673e1d5581a0e0440049d34f2705c6f3335ac062f69e" > lwp.key

# Assets 目录（可选，用于打包到 APK）
echo "04b86fd054a3518a1690673e1d5581a0e0440049d34f2705c6f3335ac062f69e" > app/src/main/assets/lwp.key
```

### 生产环境

建议使用 Android Keystore 或从服务器动态获取密钥，而不是打包到 APK 中。

## 常见问题

### Q: 为什么密钥文件不在仓库中？

A: 密钥是敏感信息，不应提交到公开仓库。这是基本的安全实践。

### Q: 如何与团队共享密钥？

A: 使用安全的渠道（如加密的密码管理器、私有密钥服务器）共享，不要通过 Git 或明文消息传递。

### Q: 密钥丢失了怎么办？

A: 如果丢失密钥，将无法解密已有的 LWP 包。需要使用新密钥重新生成所有 LWP 包。

### Q: 可以使用多个密钥吗？

A: 当前版本每个 LWP 包使用一个密钥。如需支持多密钥，需要修改代码逻辑。

## 相关文档

- [Android端LWP读取说明](develop_documents/Android端LWP读取说明.md)
- [README.md](README.md)
