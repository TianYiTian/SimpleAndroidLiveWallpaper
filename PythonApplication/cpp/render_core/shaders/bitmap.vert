#version 450
// Vulkan 约定：显式 location + set/binding，矩阵与补偿参数放入 UBO。

layout(location = 0) in vec4 aPosition;
layout(location = 1) in vec2 aTexCoord;

layout(location = 0) out vec2 vTexCoord;

layout(std140, set = 0, binding = 0) uniform BitmapUbo {
    mat4 uModelMatrix;
    mat4 uProjectionMatrix;
    vec2 uCompensation;
    vec2 _pad0;
    vec4 uFrameColor;
    vec4 uFrameParams;
    vec4 uEdgeParams;
} ubo;

void main() {
    // 1. 应用补偿缩放（使图层在投影后充满屏幕）
    vec4 scaledPos = vec4(
        aPosition.x * ubo.uCompensation.x,
        aPosition.y * ubo.uCompensation.y,
        aPosition.z,
        aPosition.w
    );

    // 2. 应用模型变换（旋转 + 平移）
    vec4 worldPos = ubo.uModelMatrix * scaledPos;

    // 3. 应用投影变换
    gl_Position = ubo.uProjectionMatrix * worldPos;
    vTexCoord = aTexCoord;
}
