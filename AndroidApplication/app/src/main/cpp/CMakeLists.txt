cmake_minimum_required(VERSION 3.22.1)

project(vulkan_shell)

add_library(
        render_core
        STATIC
        render_core/src/log_sink.cpp
        render_core/src/capabilities_probe.cpp
        render_core/src/capability_contract.cpp
        render_core/src/clamp_engine.cpp
        render_core/src/fullscreen_shaders.cpp
        render_core/src/layer_shaders.cpp
        render_core/src/vk_utils.cpp
        render_core/src/vulkan_resources.cpp
        render_core/src/pass_recorder.cpp
        render_core/src/storage_buffer.cpp
        render_core/src/compute_pipeline_manager.cpp
        render_core/src/layers/base_layer.cpp
        render_core/src/layers/bitmap_layer.cpp
        render_core/src/layers/lightning_layer.cpp
        render_core/src/lightning_shaders.cpp
        render_core/src/layers/rain_layer.cpp
        render_core/src/rain_shaders.cpp
)

target_compile_features(render_core PRIVATE cxx_std_17)

target_include_directories(render_core
        PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/render_core/include
)

add_library(
        vulkan_shell
        SHARED
        platform/android/vulkan_shell.cpp
        platform/android/vulkan_renderer.cpp
        platform/android/android_log_sink.cpp
)

target_compile_features(vulkan_shell PRIVATE cxx_std_17)
target_compile_definitions(vulkan_shell PRIVATE VK_USE_PLATFORM_ANDROID_KHR=1)

target_include_directories(vulkan_shell
        PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

# 兼容 16KB 页大小设备：确保 ELF 的 PT_LOAD 段对齐到 16KB 边界，避免安装/运行时不兼容报错
if(ANDROID)
    target_link_options(vulkan_shell PRIVATE
            "-Wl,-z,max-page-size=16384"
            "-Wl,-z,common-page-size=16384"
    )
endif()

find_library(log-lib log)
find_library(android-lib android)
find_library(vulkan-lib vulkan)

target_link_libraries(
        vulkan_shell
        render_core
        ${vulkan-lib}
        ${android-lib}
        ${log-lib}
)
