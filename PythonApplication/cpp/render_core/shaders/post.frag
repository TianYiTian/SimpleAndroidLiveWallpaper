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
    float bloomIntensity = ubo.params0.y;
    float refractionStrength = ubo.params0.z;
    vec2 screenSize = ubo.params1.zw;
    float hasRain = ubo.params2.x;

    vec2 texel = 1.0 / max(screenSize, vec2(1.0));

    vec4 rain = texture(uTexture2, vTexCoord);
    if (hasRain < 0.5) {
        rain = vec4(0.5, 0.5, 0.0, 0.0);
    }

    vec2 normal = rain.xy * 2.0 - 1.0;
    float fresnelCaustic = rain.b;
    float mask = rain.a;

    float centerFactor = 1.0 - length(normal);
    vec2 offset = normal * refractionStrength * texel * (1.0 + centerFactor * 0.5);
    vec2 uv = clamp(vTexCoord + offset, vec2(0.0), vec2(1.0));

    vec3 scene = texture(uTexture0, uv).rgb;
    vec3 sceneBase = texture(uTexture0, vTexCoord).rgb;
    vec3 refracted = mix(sceneBase, scene, mask);

    vec3 edgeColor = vec3(0.15, 0.35, 0.55);
    float edgeFactor = smoothstep(0.2, 0.7, fresnelCaustic) * mask * 0.5;
    vec3 withEdge = mix(refracted, edgeColor, edgeFactor);

    float highlight = max(0.0, fresnelCaustic - 0.5) * mask * 0.4;
    withEdge += vec3(highlight);

    vec3 bloom = texture(uTexture1, vTexCoord).rgb;
    vec3 result = withEdge + bloom * bloomIntensity;
    outColor = vec4(result, 1.0);
}
