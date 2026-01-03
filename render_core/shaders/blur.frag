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

const float weights[5] = float[](
    0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216
);

void main() {
    vec2 direction = ubo.params1.xy;
    vec2 texelSize = 1.0 / vec2(textureSize(uTexture0, 0));
    vec3 result = texture(uTexture0, vTexCoord).rgb * weights[0];
    for (int i = 1; i < 5; i++) {
        vec2 offset = direction * float(i) * texelSize;
        result += texture(uTexture0, vTexCoord + offset).rgb * weights[i];
        result += texture(uTexture0, vTexCoord - offset).rgb * weights[i];
    }
    outColor = vec4(result, 1.0);
}
