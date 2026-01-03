#version 450

layout(location = 0) in float vLifetime;
layout(location = 1) in float vBranchLevel;
layout(location = 2) in float vIntensity;
layout(location = 3) in float vTexCoord;
layout(location = 4) in float vGlobalProgress;
layout(location = 5) in float vWidthCoord;

// Uniform Buffer (set 1, binding 3)
layout(std140, set = 1, binding = 3) uniform LightningColors {
    vec4 uCoreColor;
    vec4 uInnerColor;
    vec4 uOuterColor;
    vec4 uScatterColor;
};

// Uniform Buffer (set 1, binding = 4)
layout(std140, set = 1, binding = 4) uniform BrightnessConfig {
    float uGlowIntensity;
    float _pad0;
    float _pad1;
    float _pad2;
    vec4 uGlowColor;
};

layout(location = 0) out vec4 fragColor;

void main() {
    if (vLifetime < 0.0) {
        discard;
    }

    // 生命周期alpha（无分支优化）
    float fadeIn = clamp(vLifetime * 20.0, 0.0, 1.0);
    float fadeOut = clamp((0.5 - vLifetime) * 5.0, 0.0, 1.0);
    float alpha = min(fadeIn, fadeOut);

    // 分段长度衰减
    float lengthFade = 1.0 - smoothstep(0.0, 1.0, vGlobalProgress) * 0.5;
    lengthFade = max(lengthFade, 0.5);

    // 大范围环境光扩散
    float dist = abs(vWidthCoord - 0.5) * 2.0;

    // 核心层：闪电本体
    float coreMask = 1.0 - smoothstep(0.0, 0.15, dist);
    float coreIntensity = 1.0 - pow(dist, 1.8);

    // 环境光层：大范围柔和扩散
    float ambientIntensity = 1.0 - pow(dist, 0.3);

    // 混合核心和环境光强度
    float widthFade = mix(ambientIntensity, coreIntensity, coreMask);

    // Alpha通道：大范围透明度衰减
    float alphaFade = pow(1.0 - dist, 0.4);

    // 分支散射增强（饱和曲线）
    float branchScatterBoost = 1.0 + vBranchLevel * 0.25 / (1.0 + vBranchLevel * 0.15);

    // 强度相关散射
    float intensityBoost = mix(0.8, 1.2, vIntensity);

    // 最终合成
    float centerDist = 1.0 - abs(vWidthCoord - 0.5) * 2.0;
    vec3 baseGlowColor = mix(uScatterColor.xyz, uOuterColor.xyz,
                             smoothstep(0.0, 0.5, centerDist));
    vec3 glowColor = baseGlowColor * uGlowIntensity;

    float finalGlow = lengthFade * widthFade * branchScatterBoost * intensityBoost;
    finalGlow = clamp(finalGlow, 0.0, 1.0);

    fragColor = vec4(glowColor * alpha * finalGlow, alpha * alphaFade);
}
