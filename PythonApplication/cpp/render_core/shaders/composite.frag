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
    vec3 bloom = texture(uTexture1, vTexCoord).rgb;
    float intensity = ubo.params0.y;
    vec3 result = color + bloom * intensity;
    outColor = vec4(result, 1.0);
}
