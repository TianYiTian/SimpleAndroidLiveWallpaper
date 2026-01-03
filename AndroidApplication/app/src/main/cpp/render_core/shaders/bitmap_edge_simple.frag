#version 450
// Vulkan 约定：显式 set/binding；参数打包进 UBO，布尔用 0/1 float 表示。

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
    vec4 uEdgeParams;  // x=edgeThreshold, y=edgeGlowIntensity
} ubo;

void main() {
    float uFrameWidth = ubo.uFrameParams.x;
    float uEdgeThreshold = ubo.uEdgeParams.x;
    float uEdgeGlowIntensity = ubo.uEdgeParams.y;
    bool uHighlightFrame = ubo.uFrameParams.w > 0.5;
    bool uFrameOutside = ubo.uFrameParams.z > 0.5;

    vec2 samplingCoord = vTexCoord;
    if (uHighlightFrame && !uFrameOutside) {
        bool isFrame = vTexCoord.x < uFrameWidth ||
                       vTexCoord.x > 1.0 - uFrameWidth ||
                       vTexCoord.y < uFrameWidth ||
                       vTexCoord.y > 1.0 - uFrameWidth;
        if (isFrame) {
            discard;
        }
        samplingCoord = (vTexCoord - uFrameWidth) / (1.0 - 2.0 * uFrameWidth);
    }

    vec2 texelSize = 1.0 / vec2(textureSize(uTexture, 0));

    if (uHighlightFrame && !uFrameOutside) {
        float scaleFactor = 1.0 - 2.0 * uFrameWidth;
        texelSize = texelSize / scaleFactor;
    }

    float center = texture(uTexture, samplingCoord).a;
    float left   = texture(uTexture, samplingCoord + vec2(-texelSize.x, 0.0)).a;
    float right  = texture(uTexture, samplingCoord + vec2( texelSize.x, 0.0)).a;
    float top    = texture(uTexture, samplingCoord + vec2(0.0,  texelSize.y)).a;
    float bottom = texture(uTexture, samplingCoord + vec2(0.0, -texelSize.y)).a;

    float gradientX = abs(right - left);
    float gradientY = abs(top - bottom);
    float edgeStrength = sqrt(gradientX * gradientX + gradientY * gradientY);

    if (edgeStrength < uEdgeThreshold) {
        discard;
    }

    float glowValue = edgeStrength * uEdgeGlowIntensity;
    fragColor = vec4(glowValue, glowValue, glowValue, 1.0);
}
