#version 450

// 雨滴实例数据
struct RainDrop {
    vec2 center;   // NDC 中心坐标
    vec2 radius;   // NDC 半径（x=横向, y=纵向，未拉伸）
};

// SSBO (set=1, binding=0)
layout(std430, set = 1, binding = 0) readonly buffer RainDropBuffer {
    RainDrop drops[];
};

// Push Constants
layout(push_constant) uniform PushConstants {
    float uEdgeSoftness;  // 边缘软化系数 (0~1)
    float uStretch;       // 纵向拉伸倍数 (>1)
    float uTailAlpha;     // 拖尾透明度 (0~1)
    int uTotalDrops;      // 雨滴总数
} pc;

// 输出到片段着色器
layout(location = 0) out vec2 vLocal;
layout(location = 1) flat out float vEdgeSoftness;
layout(location = 2) flat out float vTailAlpha;

// 6 顶点组成 2 个三角形，局部坐标 [-1, 1]
const vec2 kQuad[6] = vec2[](
    vec2(-1.0,  1.0),
    vec2(-1.0, -1.0),
    vec2( 1.0, -1.0),
    vec2(-1.0,  1.0),
    vec2( 1.0, -1.0),
    vec2( 1.0,  1.0)
);

void main() {
    uint instanceIdx = uint(gl_InstanceIndex);

    // 边界检查
    if (pc.uTotalDrops <= 0 || instanceIdx >= uint(pc.uTotalDrops)) {
        gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
        vLocal = vec2(0.0);
        vEdgeSoftness = -1.0;
        vTailAlpha = 0.0;
        return;
    }

    RainDrop drop = drops[instanceIdx];

    // 局部顶点坐标（取模防止越界）
    vec2 local = kQuad[int(gl_VertexIndex) % 6];
    vLocal = local;

    // 传递参数
    vEdgeSoftness = clamp(pc.uEdgeSoftness, 0.0, 1.0);
    vTailAlpha = clamp(pc.uTailAlpha, 0.0, 1.0);

    // 应用拉伸到 y 半径
    vec2 radius = vec2(drop.radius.x, drop.radius.y * pc.uStretch);

    // 计算最终位置（直接输出 NDC）
    vec2 pos = local * radius + drop.center;
    gl_Position = vec4(pos, 0.0, 1.0);
}
