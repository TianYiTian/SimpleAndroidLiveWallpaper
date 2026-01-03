#version 450

// 闪电段数据结构
struct LightningSegment {
    vec2 startPos;
    vec2 endPos;
    float lifetime;
    float width;
    float intensity;
    float branchLevel;
    float globalProgress;
    float globalProgressEnd;
};

// SSBO 绑定 (descriptor set 1)
layout(std430, set = 1, binding = 0) readonly buffer SegmentBuffer {
    LightningSegment segments[];
};

// Push Constants
layout(push_constant) uniform PushConstants {
    mat4 uProjectionMatrix;
    float uTime;
    int uTotalSegments;
} pc;

// 输出到片段着色器
layout(location = 0) out float vLifetime;
layout(location = 1) out float vBranchLevel;
layout(location = 2) out float vIntensity;
layout(location = 3) out float vTexCoord;
layout(location = 4) out float vGlobalProgress;
layout(location = 5) out float vWidthCoord;

void main() {
    // 每个段需要6个顶点（2个三角形）
    uint segmentIdx = uint(gl_VertexIndex) / 6u;
    uint vertexInSegment = uint(gl_VertexIndex) % 6u;

    // 边界检查
    if (pc.uTotalSegments <= 0) {
        gl_Position = vec4(0.0);
        vLifetime = -1.0;
        return;
    }
    uint totalSegments = uint(pc.uTotalSegments);
    if (segmentIdx >= totalSegments) {
        gl_Position = vec4(0.0);
        vLifetime = -1.0;
        return;
    }

    LightningSegment seg = segments[segmentIdx];

    // 过滤失效段
    if (seg.lifetime < 0.0 || seg.intensity < 0.01) {
        gl_Position = vec4(0.0);
        vLifetime = -1.0;
        return;
    }

    // 静态几何
    vec2 startOrigin = seg.startPos;
    vec2 endOrigin = seg.endPos;

    // 计算方向和偏移
    vec2 delta = endOrigin - startOrigin;
    float segLen = length(delta);
    vec2 dir = (segLen > 1e-5) ? (delta / segLen) : vec2(0.0, 1.0);
    vec2 perp = vec2(-dir.y, dir.x);

    // 端点重叠以避免缝隙
    float overlap = seg.width * 0.5 * 0.35;
    vec2 disturbedStart = startOrigin - dir * overlap;
    vec2 disturbedEnd = endOrigin + dir * overlap;

    vec2 offset = perp * seg.width * 0.5;

    // Miter join 修复拐角缝隙
    vec2 offsetStart = offset;
    vec2 offsetEnd = offset;

    if (segmentIdx > 0u) {
        LightningSegment prevSeg = segments[segmentIdx - 1u];
        float joinEps = max(seg.width * 0.5, 0.0005);
        if (prevSeg.lifetime >= 0.0 &&
            prevSeg.intensity >= 0.01 &&
            distance(prevSeg.endPos, startOrigin) <= joinEps) {
            vec2 prevDelta = prevSeg.endPos - prevSeg.startPos;
            float prevLen = length(prevDelta);
            vec2 dirPrev = (prevLen > 1e-5) ? (prevDelta / prevLen) : dir;
            vec2 nPrev = vec2(-dirPrev.y, dirPrev.x);

            vec2 miter = nPrev + perp;
            float miterLen = length(miter);
            if (miterLen > 1e-5) {
                miter = miter / miterLen;
                float denom = dot(miter, perp);
                if (denom > 0.2) {
                    float miterScale = min(1.0 / denom, 2.5);
                    offsetStart = miter * (seg.width * 0.5) * miterScale;
                }
            }
        }
    }

    if (segmentIdx + 1u < totalSegments) {
        LightningSegment nextSeg = segments[segmentIdx + 1u];
        float joinEps = max(seg.width * 0.5, 0.0005);
        if (nextSeg.lifetime >= 0.0 &&
            nextSeg.intensity >= 0.01 &&
            distance(nextSeg.startPos, endOrigin) <= joinEps) {
            vec2 nextDelta = nextSeg.endPos - nextSeg.startPos;
            float nextLen = length(nextDelta);
            vec2 dirNext = (nextLen > 1e-5) ? (nextDelta / nextLen) : dir;
            vec2 nNext = vec2(-dirNext.y, dirNext.x);

            vec2 miter = perp + nNext;
            float miterLen = length(miter);
            if (miterLen > 1e-5) {
                miter = miter / miterLen;
                float denom = dot(miter, perp);
                if (denom > 0.2) {
                    float miterScale = min(1.0 / denom, 2.5);
                    offsetEnd = miter * (seg.width * 0.5) * miterScale;
                }
            }
        }
    }

    // 生成矩形的4个角点
    vec2 p0 = disturbedStart - offsetStart;
    vec2 p1 = disturbedStart + offsetStart;
    vec2 p2 = disturbedEnd + offsetEnd;
    vec2 p3 = disturbedEnd - offsetEnd;

    // 选择顶点
    vec2 pos;
    float widthCoord;
    float progress;

    if (vertexInSegment == 0u) {
        pos = p0; vTexCoord = 0.0; widthCoord = 0.0;
        progress = seg.globalProgress;
    } else if (vertexInSegment == 1u) {
        pos = p1; vTexCoord = 0.0; widthCoord = 1.0;
        progress = seg.globalProgress;
    } else if (vertexInSegment == 2u) {
        pos = p2; vTexCoord = 1.0; widthCoord = 1.0;
        progress = seg.globalProgressEnd;
    } else if (vertexInSegment == 3u) {
        pos = p0; vTexCoord = 0.0; widthCoord = 0.0;
        progress = seg.globalProgress;
    } else if (vertexInSegment == 4u) {
        pos = p2; vTexCoord = 1.0; widthCoord = 1.0;
        progress = seg.globalProgressEnd;
    } else {
        pos = p3; vTexCoord = 1.0; widthCoord = 0.0;
        progress = seg.globalProgressEnd;
    }

    gl_Position = pc.uProjectionMatrix * vec4(pos, -1.0, 1.0);

    vLifetime = seg.lifetime;
    vBranchLevel = seg.branchLevel;
    vIntensity = seg.intensity;
    vGlobalProgress = progress;
    vWidthCoord = widthCoord;
}
