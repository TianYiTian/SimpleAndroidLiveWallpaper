#version 450
// Vulkan 约定：显式 set/binding；参数打包进 UBO，布尔用 0/1 float 表示。

layout(location = 0) in vec2 vTexCoord;
layout(location = 0) out vec4 fragColor;

layout(std140, set = 0, binding = 0) uniform BitmapUbo {
    mat4 uModelMatrix;
    mat4 uProjectionMatrix;
    vec2 uCompensation;
    vec2 _pad0;
    vec4 uFrameColor;
    vec4 uFrameParams; // x=texFrameWidth, y=frameGlowIntensity, z=frameOutside, w=highlightFrame
    vec4 uEdgeParams;
} ubo;

void main() {
    float uTexFrameWidth = ubo.uFrameParams.x;
    float uFrameGlowIntensity = ubo.uFrameParams.y;
    bool uFrameOutside = ubo.uFrameParams.z > 0.5;
    vec3 uFrameColor = ubo.uFrameColor.rgb;

    if (uFrameOutside) {
        bool isFrame = vTexCoord.x < 0.0 || vTexCoord.x > 1.0 ||
                       vTexCoord.y < 0.0 || vTexCoord.y > 1.0;

        if (!isFrame) {
            discard;
        }

        float distX = max(max(-vTexCoord.x, vTexCoord.x - 1.0), 0.0);
        float distY = max(max(-vTexCoord.y, vTexCoord.y - 1.0), 0.0);
        float dist = sqrt(distX * distX + distY * distY);

        float t = dist / uTexFrameWidth;
        t = clamp(t, 0.0, 1.0);

        float glow = exp(-2.5 * t) * (1.0 - t * t);

        vec3 glowColor = uFrameColor * glow * uFrameGlowIntensity;
        fragColor = vec4(glowColor, 1.0);
    } else {
        bool isFrame = vTexCoord.x < uTexFrameWidth ||
                       vTexCoord.x > 1.0 - uTexFrameWidth ||
                       vTexCoord.y < uTexFrameWidth ||
                       vTexCoord.y > 1.0 - uTexFrameWidth;

        if (!isFrame) {
            discard;
        }

        float distToInnerX = min(vTexCoord.x - uTexFrameWidth, (1.0 - uTexFrameWidth) - vTexCoord.x);
        float distToInnerY = min(vTexCoord.y - uTexFrameWidth, (1.0 - uTexFrameWidth) - vTexCoord.y);

        float dxToInner = max(-distToInnerX, 0.0);
        float dyToInner = max(-distToInnerY, 0.0);

        float distToInner = sqrt(dxToInner * dxToInner + dyToInner * dyToInner);

        float t = distToInner / uTexFrameWidth;
        t = clamp(t, 0.0, 1.0);

        float glow = exp(-2.5 * t) * (1.0 - t * t);

        vec3 glowColor = uFrameColor * glow * uFrameGlowIntensity;
        fragColor = vec4(glowColor, 1.0);
    }
}
