# 開發守則（AI 專用）

## 專案架構與路徑
- 遞迴檢查整個倉庫，優先梳理 `app/src/main/java/com/tyt/livewallpaperapplication/` 下的 `activity/`、`service/`、`layer/`、`renderer/`、`utils/`、`GravitySensorManager.kt`，以及 `app/src/main/res/xml/`、`app/src/main/assets/`。
- 調整壁紙服務或 meta-data 時同步檢查 `AndroidManifest.xml` 與 `res/xml/my_wallpaper`。
- 變更包名/namespace 時同步檢查 `app/build.gradle.kts`、`AndroidManifest.xml`、Java/Kotlin 檔案包路徑。

## 代碼規範
- 強制使用 Kotlin 官方風格：4 空格縮進，單行 ≤ 120 字符。
- 所有公共類、公共方法撰寫中文 KDoc；複雜渲染/生命周期邏輯追加中文行內註釋。
- 命名：類 PascalCase，方法/變量 camelCase，常量 UPPER_SNAKE_CASE；可中英文混合但需語義清晰。

## 功能實作規範
- 新增 Layer：必須繼承 `BaseLayer`，正確設置 `needsPostPass`；自行管理 FBO/VAO/紋理生命週期並在 `release()` 釋放。
- RainLayer 約定：輸出 FBO RGBA（`normal.xy` 經 0.5 偏移，`normal.z`，`mask.a`）；任何格式或遮罩變更務必同步 `renderer/PostRenderer.kt` 的雨滴取樣（`uRainNormal`、偏移、mask 混合）。
- 後處理：在 `PostRenderer`/`BloomRenderer` 新增紋理時，增加 sampler uniform、`glActiveTexture` 綁定與對應 `glUniform1i`，保持 `QUAD_VERTICES` 結構一致。
- OpenGL 版本：在 `utils/RenderUtils.kt` 保留 ES2 降級路徑；新增 GLES32 特性先檢查版本/擴展，禁止寫死高版本。
- Vulkan 全屏管線 GLSL 源碼必須保留在 `app/src/main/cpp/render_core/shaders/`，修改後需重新生成 SPIR-V 並同步 `render_core/src/fullscreen_shaders.cpp`。
- 傳感器：使用 `GravitySensorManager`，在 `MyWallpaperService`/`MyGLEngine` 可見時註冊、不可見或銷毀時反註冊，避免洩漏。

## 依賴與構建
- 保持 `build.gradle.kts` 插件版本：AGP 8.8.0，Kotlin 1.9.24；調整前先說明兼容性影響。
- 保持 `minSdk 26`、`target/compileSdk 34`，若修改需同步所有模組設定並評估 API 兼容性。

## 工作流程
- 修改渲染/後處理：先檢視相關 Layer/Renderer，再檢查 Post Pass 合成；人工檢視可見/不可見、屏幕熄滅/喚醒場景的狀態切換。
- 修改服務/Manifest：同步校驗 `<service android:name>`、`android.permission.BIND_WALLPAPER`、meta-data 路徑。
- 新增資源：`assets/` 或 `res/` 新增後，立即在對應代碼引用並確認路徑一致。

## 關鍵檔案交互規範
- 修改 `MyWallpaperService` 或 `GLWallpaperService` 時同步檢查 Manifest 服務與 `my_wallpaper` meta-data。
- 修改 RainLayer/PostRenderer 交互時，同步更新 FRAGMENT_SHADER 內的 uniform/取樣約定與遮罩含義。
- 修改 `RenderUtils` 降級判斷時，同步檢查所有調用處是否仍兼容 ES2/ES3。
- 修改傳感器行為時，同步檢查 `GravitySensorManager` 與服務生命周期事件（onCreate/onDestroy/onVisibilityChanged）。

## AI 決策規範
- 先定位模組：渲染相關查 `layer/`、`renderer/`；服務相關查 `service/` + Manifest；傳感器相關查 `GravitySensorManager` + `MyWallpaperService`。
- 涉及後處理時，必查 `PostRenderer` 以避免 sampler/紋理綁定不一致。
- 模糊需求時，自主掃描相關目錄與近期修改後再動手，禁止空問用戶。

## 禁止事項
- 禁止移除 VAO/FBO/紋理釋放或跳過 depth/blend 狀態恢復。
- 禁止變更雨滴紋理格式/遮罩語義而不調整 `PostRenderer` 取樣與混合。
- 禁止刪除或繞過 ES2 降級邏輯；禁止寫死高於設備支持的 GLES 版本。
- 禁止隨意升降 AGP/Kotlin/SDK 版本；如需調整必附兼容性說明。
- 禁止刪除公共類/方法的中文註釋或新增無註釋的公共 API。
- 禁止在主線程進行重計算/IO，禁止引入全局可變狀態破壞渲染生命周期。

## 示例
- 可以做：新增粒子 Layer → 建立 `ParticleLikeLayer` 繼承 `BaseLayer`、管理自身 FBO/VAO、在 Renderer 列表註冊，若輸出後處理紋理則在 `PostRenderer` 綁定 sampler。
- 不可以做：將 RainLayer 輸出改為 RGB 而不更新 `PostRenderer` 的 `uRainNormal` 解析；刪除 `RenderUtils` 的版本檢測；在 `drawPostPass` 後不恢復 clearColor/depth/blend 導致主場景污染。
