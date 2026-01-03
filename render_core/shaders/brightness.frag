#version 450
layout(location = 0) in vec2 vTexCoord;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D uTexture0;
layout(set = 0, binding = 1) uniform sampler2D uTexture1;
layout(set = 0, binding = 2) uniform sampler2D uTexture2;
layout(std140, set = 0, binding = 3) uniform PassParams {
    vec4 params0;
    vec4 params1;
    vec4 params2;
} ubo;

void main() {
    vec3 color = texture(uTexture0, vTexCoord).rgb;
    float threshold = ubo.params0.x;
    float bright = max(max(color.r, color.g), color.b);
    float mask = step(threshold, bright);
    outColor = vec4(color * mask, 1.0);
}
