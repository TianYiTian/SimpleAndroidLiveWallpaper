#version 450
// Vulkan 约定：显式 set/binding，布尔参数以 0/1 float 存入 UBO。

layout(location = 0) in vec2 vTexCoord;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 1) uniform sampler2D uTexture;

layout(std140, set = 0, binding = 0) uniform BitmapUbo {
    mat4 uModelMatrix;
    mat4 uProjectionMatrix;
    vec2 uCompensation;
    vec2 _pad0;
    vec4 uFrameColor;
    vec4 uFrameParams; // x=frameWidth, y=frameGlowIntensity, z=frameOutside, w=highlightFrame
    vec4 uEdgeParams;
} ubo;

void main() {
    float uFrameWidth = ubo.uFrameParams.x;
    bool uHighlightFrame = ubo.uFrameParams.w > 0.5;
    bool uFrameOutside = ubo.uFrameParams.z > 0.5;

    // 内部边框模式：需要重新映射纹理坐标（将bitmap缩小到中间区域）
    // 边框区域由 BrightnessPass 渲染，这里只渲染内容
    if (uHighlightFrame && !uFrameOutside) {
        bool isFrame = vTexCoord.x < uFrameWidth ||
                       vTexCoord.x > 1.0 - uFrameWidth ||
                       vTexCoord.y < uFrameWidth ||
                       vTexCoord.y > 1.0 - uFrameWidth;

        if (isFrame) {
            fragColor = vec4(0.0, 0.0, 0.0, 0.0);
            return;
        }

        vec2 innerCoord = (vTexCoord - uFrameWidth) / (1.0 - 2.0 * uFrameWidth);
        vec4 texColor = texture(uTexture, innerCoord);

        if (texColor.a < 0.01) {
            discard;
        }

        vec3 premultipliedColor = texColor.rgb * texColor.a;
        fragColor = vec4(premultipliedColor, texColor.a);
    } else {
        vec4 texColor = texture(uTexture, vTexCoord);

        if (texColor.a < 0.01) {
            discard;
        }

        vec3 premultipliedColor = texColor.rgb * texColor.a;
        fragColor = vec4(premultipliedColor, texColor.a);
    }
}
