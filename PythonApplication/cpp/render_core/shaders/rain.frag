#version 450

// 输入
layout(location = 0) in vec2 vLocal;
layout(location = 1) flat in float vEdgeSoftness;
layout(location = 2) flat in float vTailAlpha;

// 输出: RGBA = normal.xy (偏移0.5), fresnel.z, mask.a
layout(location = 0) out vec4 fragColor;

void main() {
    // 过滤无效实例
    if (vEdgeSoftness < 0.0) {
        discard;
    }

    // y01: 0=底部, 1=顶部
    float y01 = clamp((vLocal.y + 1.0) * 0.5, 0.0, 1.0);

    // 水滴宽度函数 W(y01)
    // sqrt(1-y01): 底部圆润（半圆边缘）
    // (1-y01^3): 顶部急剧收窄（针尖）
    float W = sqrt(1.0 - y01) * (1.0 - pow(y01, 3.0));

    // 形变坐标（y 方向不在片元阶段拉伸，保持与 W 匹配）
    vec2 shaped = vec2(vLocal.x / max(W, 0.001), vLocal.y);
    float r = length(shaped);

    // 边缘羽化
    float feather = mix(0.02, 0.18, clamp(vEdgeSoftness, 0.0, 1.0));
    float maskBody = 1.0 - smoothstep(1.0 - feather, 1.0, r);

    // 拖尾效果
    float maskTail = 0.0;
    if (vTailAlpha > 0.001) {
        float tailRegion = smoothstep(0.55, 1.0, y01);
        float tailWidth = mix(0.42, 0.10, tailRegion);
        float tailFeather = feather * 1.25;
        float tailX = 1.0 - smoothstep(tailWidth, tailWidth + tailFeather, abs(vLocal.x));
        float tailFade = 1.0 - smoothstep(0.92, 1.0, y01);
        maskTail = tailRegion * tailX * tailFade * vTailAlpha;
    }

    float mask = max(maskBody, maskTail);
    if (mask <= 0.0001) {
        discard;
    }

    // 法线与菲涅尔计算
    vec2 outXY = vec2(0.5, 0.5);
    float fresnelCaustic = 0.0;

    if (maskBody > 0.0001) {
        float z = sqrt(max(0.0, 1.0 - dot(shaped, shaped)));
        // 压扁 z 分量，使法线更倾斜，增强折射效果
        float flattenZ = z * 0.2;

        // 非线性法线：边缘更陡峭，增强凸透镜感
        vec2 nonlinearXY = sign(shaped.xy) * pow(abs(shaped.xy), vec2(0.7));
        vec3 normal = normalize(vec3(nonlinearXY, max(flattenZ, 0.01)));

        // 法线 xy 偏移 0.5 存储
        outXY = normal.xy * 0.5 + 0.5;

        // 简化菲涅尔（平方近似五次方）
        float fresnel = (1.0 - normal.z) * (1.0 - normal.z);
        fresnelCaustic = fresnel;

        // 透明度调制：中心更透明，边缘更不透明
        mask = maskBody * (0.4 + 0.6 * normal.z);
    }

    fragColor = vec4(outXY, fresnelCaustic, mask);
}
