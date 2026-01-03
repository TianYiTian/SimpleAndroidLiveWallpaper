cmake_minimum_required(VERSION 3.16)

project(preview_vulkan LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(preview_vulkan SHARED
    src/preview_vulkan_api.cpp
)

find_package(Vulkan REQUIRED)
find_package(SDL3 QUIET CONFIG)
if (NOT SDL3_FOUND)
    find_package(SDL3 REQUIRED)
endif()

add_library(render_core STATIC
    ../render_core/src/capabilities_probe.cpp
    ../render_core/src/capability_contract.cpp
    ../render_core/src/clamp_engine.cpp
    ../render_core/src/compute_pipeline_manager.cpp
    ../render_core/src/fullscreen_shaders.cpp
    ../render_core/src/layer_shaders.cpp
    ../render_core/src/lightning_shaders.cpp
    ../render_core/src/log_sink.cpp
    ../render_core/src/pass_recorder.cpp
    ../render_core/src/rain_shaders.cpp
    ../render_core/src/storage_buffer.cpp
    ../render_core/src/vk_utils.cpp
    ../render_core/src/vulkan_resources.cpp
    ../render_core/src/layers/base_layer.cpp
    ../render_core/src/layers/bitmap_layer.cpp
    ../render_core/src/layers/lightning_layer.cpp
    ../render_core/src/layers/rain_layer.cpp
)

target_include_directories(render_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/../render_core/include
)

target_link_libraries(render_core
    PRIVATE
        Vulkan::Vulkan
)

target_include_directories(preview_vulkan
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(preview_vulkan
    PRIVATE
        SDL3::SDL3
        Vulkan::Vulkan
        render_core
)

target_compile_definitions(preview_vulkan PRIVATE PREVIEW_VULKAN_EXPORTS)

# render_core 后续由平台层接入，不在此处修改其源码。
