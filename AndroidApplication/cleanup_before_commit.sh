#!/bin/bash

echo "🧹 清理不必要的文件..."

# 删除备份文件
echo "删除备份文件..."
find . -name "*.backup" -type f -delete
find . -name "*.backup2" -type f -delete
find . -name "*.backup3" -type f -delete
find . -name "*.realbackup" -type f -delete
find . -name "*.bak" -type f -delete
find . -name "*.old" -type f -delete
find . -name "*~" -type f -delete

# 删除 .DS_Store
echo "删除 macOS 系统文件..."
find . -name ".DS_Store" -type f -delete

# 删除 APK 文件
echo "删除 APK 文件..."
find . -name "*.apk" -type f -delete

# 删除密钥文件（重要！）
echo "删除密钥文件..."
find . -name "*.key" -type f -delete

# 删除构建缓存
echo "删除构建缓存..."
rm -rf .gradle
rm -rf app/.cxx
rm -rf app/build
rm -rf build

# 删除 VSCode 设置
echo "删除 IDE 临时文件..."
rm -f .vscode/settings.json

# 显示剩余的未跟踪文件
echo ""
echo "✅ 清理完成！"
echo ""
echo "📋 以下文件将被 git 忽略（仅显示前 20 个）："
git status --porcelain | grep "^??" | head -20

echo ""
echo "⚠️  提交前请检查："
echo "1. 确认 .gitignore 已正确配置"
echo "2. 确认没有敏感信息（密钥、密码等）"
echo "3. 确认没有大文件（APK、构建产物等）"
