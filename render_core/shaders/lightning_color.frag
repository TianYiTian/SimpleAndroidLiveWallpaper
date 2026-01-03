#version 450

// 输入
layout(location = 0) in float vLifetime;
layout(location = 1) in float vBranchLevel;
layout(location = 2) in float vIntensity;
layout(location = 3) in float vTexCoord;
layout(location = 4) in float vGlobalProgress;
layout(location = 5) in float vWidthCoord;

// 4层颜色梯度 Uniform Buffer (set 1, binding 3)
layout(std140, set = 1, binding = 3) uniform LightningColors {
    vec4 uCoreColor;    // xyz = color, w = unused
    vec4 uInnerColor;
    vec4 uOuterColor;
    vec4 uScatterColor;
};

// 输出
layout(location = 0) out vec4 fragColor;

void main() {
    // 过滤失效片段
    if (vLifetime < 0.0) {
        discard;
    }

    // 生命周期alpha动画
    float alpha = 1.0;
    if (vLifetime < 0.05) {
        alpha = vLifetime / 0.05;
    } else if (vLifetime > 0.3) {
        alpha = 1.0 - (vLifetime - 0.3) / 0.2;
    }

    // 全局位置衰减
    float lengthFade = 1.0 - smoothstep(0.0, 1.0, vGlobalProgress) * 0.5;
    lengthFade = max(lengthFade, 0.5);

    // 基于宽度的4层径向渐变
    float centerDist = 1.0 - abs(vWidthCoord - 0.5) * 2.0;

    // 3次平滑插值实现4层渐变
    vec3 color1 = mix(uScatterColor.xyz, uOuterColor.xyz,
                     smoothstep(0.0, 0.3, centerDist));
    vec3 color2 = mix(color1, uInnerColor.xyz,
                     smoothstep(0.3, 0.7, centerDist));
    vec3 finalColor = mix(color2, uCoreColor.xyz,
                         smoothstep(0.7, 1.0, centerDist));

    // 应用亮度和衰减
    finalColor *= vIntensity * lengthFade;

    // 预乘Alpha输出
    fragColor = vec4(finalColor * alpha, alpha);
}
