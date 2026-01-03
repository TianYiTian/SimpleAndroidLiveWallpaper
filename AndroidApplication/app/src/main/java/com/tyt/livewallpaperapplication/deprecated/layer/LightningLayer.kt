package com.tyt.livewallpaperapplication.deprecated.layer

import android.opengl.GLES32
import android.util.Log
import com.tyt.livewallpaperapplication.deprecated.utils.GlContextUtils
import com.tyt.livewallpaperapplication.deprecated.utils.RenderUtils
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * 全屏闪电特效图层（OpenGL ES 3.2 特性）
 * 使用计算着色器进行 GPU 并行闪电生成和动画
 *
 * 特点：
 * - 程序化生成真实的分叉闪电效果
 * - 使用 Perlin 噪声生成自然路径
 * - 支持烈度和频率控制
 * - 强烈辉光效果
 * - 快速闪烁动画
 *
 * @param baseZ Z轴深度位置
 * @param parallaxFactor 视差移动系数（闪电通常不使用视差）
 * @param rotationFactor 旋转响应系数（闪电通常不旋转）
 * @param intensity 烈度：每次生成的闪电数量（1-5）
 * @param frequency 频率：生成间隔（秒，0.5-5.0）
 * @param trunkWidth 主干宽度（NDC空间，推荐0.008-0.02）
 * @param branchWidthScale 分支宽度系数（相对主干，0.3-0.7）
 * @param trunkLengthScale 主干长度（屏幕高度比例，0.5-1.5）
 * @param branchProbability 分支概率（0.0-1.0）
 * @param lightningColor 闪电颜色主色调 RGB
 * @param glowIntensity 辉光强度倍数（1.0-5.0）
 * @param turbulenceStrength 扭曲动画强度（0.0-1.0）
 * @param branchCountMin 每次分支最少分支数（默认2）
 * @param branchCountMax 每次分支最多分支数（默认3）
 * @param branchLengthMin 分支长度衰减最小值（默认0.5）
 * @param branchLengthMax 分支长度衰减最大值（默认0.7）
 * @param minBranchSegments 最小分支段数，低于此值不生成（默认2）
 * @param maxBranchDepth 最大分支递归深度（默认4，会在3-5之间随机）
 */
class LightningLayer(
    baseZ: Float = -1.0f,
    private val intensity: Int = 2,
    private val frequency: Float = 2.0f,
    private val trunkWidth: Float = 0.012f,
    private val branchWidthScale: Float = 0.5f,
    private val trunkLengthScale: Float = 0.8f,
    private val branchProbability: Float = 0.4f,
    private val lightningColor: FloatArray = floatArrayOf(0.7f, 0.9f, 1.0f),
    private val glowIntensity: Float = 3.0f,
    private val glowColor: FloatArray = floatArrayOf(1.0f, 1.0f, 1.0f),  // 辉光颜色，默认白色
    private val turbulenceStrength: Float = 0.2f,
    private val branchCountMin: Int = 1,
    private val branchCountMax: Int = 2,
    private val branchLengthMin: Float = 0.5f,
    private val branchLengthMax: Float = 0.7f,
    private val minBranchSegments: Int = 3,
    private val maxBranchDepth: Int = 3,
) : BaseLayer(baseZ, 0f, 0f, LayerType.PARTICLE) {

    // ==================== 闪电数据结构 ====================
    // 每个闪电段：startPos(2) + endPos(2) + lifetime(1) + width(1) + intensity(1) + branchLevel(1) + globalProgress(1) + padding(1) = 10 floats = 40 bytes
    private val SEGMENT_STRIDE = 40

    // 每条闪电最多 8000 段（支持多级递归分支）
    private val MAX_SEGMENTS_PER_LIGHTNING = 8000

    // 同时最多 intensity 条闪电（最大5条）
    private val maxConcurrentLightning = intensity.coerceIn(1, 5)
    private val TOTAL_SEGMENTS = MAX_SEGMENTS_PER_LIGHTNING * maxConcurrentLightning

    // 正交投影补偿因子
    private var compensationX: Float = 1.0f
    private var compensationY: Float = 1.0f

    // ==================== OpenGL 资源 ====================
    /**
     * 记录创建这些 OpenGL 资源时的 EGLContext 句柄，用于判断上下文切换。
     *
     * 说明：预览与壁纸模式可能存在两个 Engine，各自拥有独立 EGLContext。
     */
    private var eglContextHandle: Long = 0L

    private var computeProgram: Int = 0           // 计算着色器程序
    private var renderProgram: Int = 0            // 渲染着色器程序（颜色Pass）
    private var brightnessProgram: Int = 0        // 亮度Pass着色器程序
    private var segmentSSBO: Int = 0              // 闪电段数据 SSBO
    private var stateSSBO: Int = 0                // 全局状态 SSBO
    private var vao: Int = 0                      // VAO

    // 计算着色器 uniform 句柄
    private var computeTimeHandle: Int = 0
    private var computeDeltaTimeHandle: Int = 0
    private var computeFrequencyHandle: Int = 0
    private var computeIntensityHandle: Int = 0
    private var computeTrunkWidthHandle: Int = 0
    private var computeBranchWidthHandle: Int = 0
    private var computeTrunkLengthHandle: Int = 0
    private var computeBranchProbHandle: Int = 0
    private var computeTurbulenceHandle: Int = 0
    private var computeCompensationXHandle: Int = 0
    private var computeCompensationYHandle: Int = 0
    private var computeBranchCountMinHandle: Int = 0
    private var computeBranchCountMaxHandle: Int = 0
    private var computeBranchLengthMinHandle: Int = 0
    private var computeBranchLengthMaxHandle: Int = 0
    private var computeMinBranchSegmentsHandle: Int = 0
    private var computeMaxBranchDepthHandle: Int = 0

    // 渲染着色器 uniform 句柄（颜色Pass）
    private var renderProjectionHandle: Int = 0
    private var renderColorHandle: Int = 0  // 保留向后兼容，但不再使用
    private var renderTimeHandle: Int = 0
    private var renderTotalSegmentsHandle: Int = 0  // 用于 vertex shader 安全访问 segmentIdx±1
    // 新增：4层颜色梯度uniform句柄
    private var renderCoreColorHandle: Int = 0
    private var renderInnerColorHandle: Int = 0
    private var renderOuterColorHandle: Int = 0
    private var renderScatterColorHandle: Int = 0

    // 亮度Pass着色器 uniform 句柄
    private var brightProjectionHandle: Int = 0
    private var brightGlowIntensityHandle: Int = 0
    private var brightGlowColorHandle: Int = 0  // 辉光颜色
    private var brightTimeHandle: Int = 0
    private var brightTotalSegmentsHandle: Int = 0  // 用于 vertex shader 安全访问 segmentIdx±1
    // 新增：4层颜色梯度uniform句柄
    private var brightCoreColorHandle: Int = 0
    private var brightInnerColorHandle: Int = 0
    private var brightOuterColorHandle: Int = 0
    private var brightScatterColorHandle: Int = 0

    // 缓存的颜色梯度（避免每帧重复计算）
    private var cachedCoreColor = floatArrayOf(1f, 1f, 1f)
    private var cachedInnerColor = floatArrayOf(0.9f, 0.95f, 1f)
    private var cachedOuterColor = floatArrayOf(0.7f, 0.8f, 1f)
    private var cachedScatterColor = floatArrayOf(0.5f, 0.6f, 0.8f)

    // 时间追踪
    private var lastUpdateTime: Long = System.nanoTime()
    private var accumulatedTime: Float = 0f

    // 辉光支持
    override val needsBrightnessPass: Boolean = true

    companion object {
        private const val TAG = "LightningLayer"
        private const val WORK_GROUP_SIZE = 256

        /**
         * 根据用户颜色自动计算4层颜色梯度
         * @param lightningColor 闪电整体色调（用于内层和外层）
         * @param glowColor 散射辉光颜色（用于散射层）
         * @return [coreColor, innerColor, outerColor, scatterColor]
         */
        fun calculateLightningGradient(
            lightningColor: FloatArray,
            glowColor: FloatArray
        ): Array<FloatArray> {
            // 核心层：纯白色或略带冷色调的白色（模拟6000K+等离子体）
            val coreColor = floatArrayOf(1.0f, 0.99f, 1.0f)

            // 内层：70%白色 + 30%lightningColor（模拟高温电离）
            val innerColor = floatArrayOf(
                1.0f * 0.7f + lightningColor[0] * 0.3f,
                0.99f * 0.7f + lightningColor[1] * 0.3f,
                1.0f * 0.7f + lightningColor[2] * 0.3f
            ).clampToOne()

            // 外层：lightningColor的加强版（模拟中温激发态）
            val outerColor = floatArrayOf(
                lightningColor[0],
                lightningColor[1],
                kotlin.math.min(lightningColor[2] * 1.2f, 1.0f)  // 增强蓝色通道
            )

            // 散射层：使用glowColor作为基础，暗化模拟大气散射
            val scatterColor = floatArrayOf(
                glowColor[0] * 0.6f,
                glowColor[1] * 0.5f,
                glowColor[2] * 0.7f  // 保持蓝色通道较强
            )

            return arrayOf(coreColor, innerColor, outerColor, scatterColor)
        }

        private fun FloatArray.clampToOne() = FloatArray(3) {
            this[it].coerceIn(0f, 1f)
        }

        // ==================== 计算着色器代码 ====================
        private val COMPUTE_SHADER_CODE = """
            #version 320 es

            layout(local_size_x = $WORK_GROUP_SIZE) in;

            // 闪电段数据结构
            struct LightningSegment {
                vec2 startPos;          // 起点位置
                vec2 endPos;            // 终点位置
                float lifetime;         // 生命周期 [0.0-0.5s, -1.0=失效]
                float width;            // 宽度
                float intensity;        // 亮度强度
                float branchLevel;      // 分支层级 [0=主干, 1-3=分支]
                float globalProgress;   // 起点在整条闪电中的位置 [0.0-1.0]
                float globalProgressEnd;// 终点在整条闪电中的位置 [0.0-1.0]（原padding字段）
            };

            // SSBO 绑定
            layout(std430, binding = 0) buffer SegmentBuffer {
                LightningSegment segments[];
            };

            layout(std430, binding = 1) buffer StateBuffer {
                float nextSpawnTimes[5];      // 每条闪电的下次生成时间
                int activeSegmentCounts[5];   // 每条闪电的活跃段数
            };

            // Uniform 输入
            uniform float uTime;
            uniform float uDeltaTime;
            uniform float uFrequency;
            uniform int uIntensity;
            uniform float uTrunkWidth;
            uniform float uBranchWidth;
            uniform float uTrunkLength;
            uniform float uBranchProb;
            uniform float uTurbulence;
            uniform float uCompensationX;
            uniform float uCompensationY;
            uniform int uBranchCountMin;      // 每次分支最少数量
            uniform int uBranchCountMax;      // 每次分支最多数量
            uniform float uBranchLengthMin;   // 分支长度衰减最小值
            uniform float uBranchLengthMax;   // 分支长度衰减最大值
            uniform int uMinBranchSegments;   // 最小分支段数
            uniform int uMaxBranchDepth;      // 最大分支递归深度

            // 常量定义
            const float PI = 3.14159265359;
            const float MAX_ANGLE = 45.0 * PI / 180.0;  // 最大转角45度
            const int MAX_SEGMENTS_PER_LIGHTNING = 8000; // 每条闪电最大段数
            const int BRANCH_QUEUE_SIZE = 2000;          // 分支队列大小
            const float X_MIN = -0.8;                    // X轴最小边界
            const float X_MAX = 0.8;                     // X轴最大边界
            const float SAFETY_MARGIN = 0.15;            // 安全边距（触发自适应约束的距离）

            // ==================== 随机函数 ====================
            float hash(vec2 p) {
                return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
            }

            float hash3(vec3 p) {
                return fract(sin(dot(p, vec3(127.1, 311.7, 74.3))) * 43758.5453);
            }

            // Perlin 噪声
            float noise(vec2 p) {
                vec2 i = floor(p);
                vec2 f = fract(p);

                float a = hash(i);
                float b = hash(i + vec2(1.0, 0.0));
                float c = hash(i + vec2(0.0, 1.0));
                float d = hash(i + vec2(1.0, 1.0));

                vec2 u = f * f * (3.0 - 2.0 * f);
                return mix(a, b, u.x) + (c - a) * u.y * (1.0 - u.x) + (d - b) * u.x * u.y;
            }

            // ==================== 闪电生成函数 ====================
            void generateLightning(uint baseIdx, float seed) {
                // 随机起点（屏幕上方10%区域，X轴限制在中心80%）
                // 应用透视投影补偿因子，确保起点在屏幕内
                float xRange = (hash(vec2(seed, 1.0)) * 1.6 - 0.8) * uCompensationX;
                float yRange = (0.8 + hash(vec2(seed, 1.5)) * 0.2) * uCompensationY;
                vec2 startPos = vec2(xRange, yRange);

                // 主干段数（15-20段,性能优化）
                int trunkSegments = 15 + int(hash(vec2(seed, 2.0)) * 5.0);
                // 应用 Y 轴补偿，确保终点在屏幕内
                float segmentLength = uTrunkLength * 2.0 * uCompensationY / float(trunkSegments);

                // 初始方向: 向下,与Y轴夹角不超过45度
                float initialAngle = (hash(vec2(seed, 2.5)) * 2.0 - 1.0) * MAX_ANGLE;
                vec2 direction = vec2(sin(initialAngle), -cos(abs(initialAngle)));
                vec2 currentPos = startPos;

                // ===== 生成主干 =====
                for (int i = 0; i < trunkSegments && i < 50; i++) {
                    // 添加噪声扰动（由 uTurbulence 控制强度）
                    float noiseVal = noise(currentPos * 8.0 + vec2(seed * 10.0)) - 0.5;
                    float suggestedTurn = noiseVal * (0.1 + uTurbulence * 0.7);

                    // 限制转角不超过45度
                    suggestedTurn = clamp(suggestedTurn, -MAX_ANGLE, MAX_ANGLE);

                    // 应用旋转
                    float currentAngle = atan(direction.x, -direction.y);
                    float newAngle = currentAngle + suggestedTurn;

                    // ===== X轴自适应约束：接近边界时限制转向 =====
                    float xMin = X_MIN * uCompensationX;
                    float xMax = X_MAX * uCompensationX;
                    float distToMinBound = currentPos.x - xMin;
                    float distToMaxBound = xMax - currentPos.x;
                    float safetyDistance = SAFETY_MARGIN * segmentLength;

                    // 接近左边界：强制向右转
                    if (distToMinBound < safetyDistance && sin(newAngle) < 0.0) {
                        newAngle = clamp(newAngle, -MAX_ANGLE * 0.3, MAX_ANGLE);
                    }
                    // 接近右边界：强制向左转
                    else if (distToMaxBound < safetyDistance && sin(newAngle) > 0.0) {
                        newAngle = clamp(newAngle, -MAX_ANGLE, MAX_ANGLE * 0.3);
                    }

                    direction = vec2(sin(newAngle), -cos(newAngle));

                    // 移除时间扰动，只保留静态几何
                    vec2 endPos = currentPos + direction * segmentLength;

                    // ===== X轴边界钳制：保底保护，确保100%不超出范围 =====
                    endPos.x = clamp(endPos.x, xMin, xMax);

                    // 计算起点和终点的全局进度（0.0 = 起点，1.0 = 终点）
                    float startProgress = float(i) / float(max(trunkSegments - 1, 1));
                    float endProgress = float(i + 1) / float(max(trunkSegments - 1, 1));

                    // 写入段数据
                    uint segIdx = baseIdx + uint(i);
                    segments[segIdx].startPos = currentPos;
                    segments[segIdx].endPos = endPos;
                    segments[segIdx].lifetime = 0.0;
                    segments[segIdx].width = uTrunkWidth;
                    segments[segIdx].intensity = 1.0;
                    segments[segIdx].branchLevel = 0.0;
                    segments[segIdx].globalProgress = startProgress;
                    segments[segIdx].globalProgressEnd = min(endProgress, 1.0);  // 确保不超过1.0

                    currentPos = endPos;
                }

                // ===== 生成分支(支持递归) =====
                int totalBranchIdx = 50; // 从第50段开始存储分支
                const int MAX_SEGMENTS = 8000;

                // 分支队列: 用于存储待处理的分支段范围
                // 每个条目: [起始段索引, 结束段索引, 分支层级, 父段索引]
                int branchQueue[BRANCH_QUEUE_SIZE]; // 最多500个分支任务(每个4个int)
                int queueStart = 0;
                int queueEnd = 0;

                // 将主干加入队列(层级0)
                branchQueue[queueEnd++] = int(baseIdx);  // 起始段索引(绝对索引)
                branchQueue[queueEnd++] = int(baseIdx) + trunkSegments; // 结束段索引(绝对索引)
                branchQueue[queueEnd++] = 0;           // 当前层级
                branchQueue[queueEnd++] = -1;          // 父段索引(-1表示主干)

                // 迭代处理队列,模拟递归
                int trunkBranchCount = 0;  // 追踪主干生成的分支点数量
                while (queueStart < queueEnd && totalBranchIdx < MAX_SEGMENTS) {
                    // 出队
                    int startSegIdx = branchQueue[queueStart++];
                    int endSegIdx = branchQueue[queueStart++];
                    int currentLevel = branchQueue[queueStart++];
                    int parentSegIdx = branchQueue[queueStart++];

                    // 检查是否超过最大深度
                    if (currentLevel >= uMaxBranchDepth) {
                        continue;
                    }

                    // 遍历当前层级的所有段,尝试生成分支
                    for (int i = startSegIdx; i < endSegIdx && totalBranchIdx < MAX_SEGMENTS; i++) {
                        // 获取父段索引(现在使用绝对索引,i直接就是绝对索引)
                        uint parentIdx = uint(i);

                        // 计算调整后的分支概率
                        float adjustedBranchProb = uBranchProb; // 主干使用原始概率
                        if (currentLevel > 0) {
                            // 从第1层分支开始,概率 = 父段起点剩余距离 × 基础概率
                            float parentRemainingProgress = 1.0 - segments[parentIdx].globalProgress;
                            adjustedBranchProb = parentRemainingProgress * uBranchProb;
                        }

                        // 根据调整后的概率判断是否生成分支
                        if (hash(vec2(seed, float(i) * 1.37 + float(currentLevel) * 29.13)) >= adjustedBranchProb) {
                            continue;
                        }

                        // 标记主干已生成分支
                        if (currentLevel == 0) {
                            trunkBranchCount++;  // 递增分支点计数
                        }

                        vec2 branchStart = mix(segments[parentIdx].startPos, segments[parentIdx].endPos, 0.5);

                        // 计算父段方向
                        vec2 parentDir = normalize(segments[parentIdx].endPos - segments[parentIdx].startPos);
                        float parentAngle = atan(parentDir.x, -parentDir.y);

                        // 获取父段的全局进度
                        float parentProgress = segments[parentIdx].globalProgress;
                        float remainingProgress = 1.0 - parentProgress;

                        // 随机生成2-3个分支 (修正范围计算,移除+1以避免超出max)
                        float randValue = hash(vec2(seed, float(i) * 2.71 + float(currentLevel) * 31.41));
                        int numBranches = uBranchCountMin + int(randValue * float(uBranchCountMax - uBranchCountMin + 1));
                        numBranches = min(numBranches, uBranchCountMax); // 保留安全检查

                        // 记录这批分支的起始索引,用于递归
                        int thisBranchSetStart = totalBranchIdx;

                        // 生成多个分支
                        for (int b = 0; b < numBranches && totalBranchIdx < MAX_SEGMENTS; b++) {
                            // 交替侧边: 偶数分支向左(负),奇数分支向右(正)
                            float side = (b % 2 == 0) ? -1.0 : 1.0;

                            // 分支角度: 在指定侧边生成角度偏移
                            // 左侧: [-45°, -13.5°], 右侧: [+13.5°, +45°]
                            float angleRange = hash(vec2(seed, float(i * 10 + b) * 3.17 + float(currentLevel) * 41.59));
                            float branchAngleOffset = side * (angleRange * MAX_ANGLE * 0.7 + MAX_ANGLE * 0.3);
                            float branchAngle = parentAngle + branchAngleOffset;
                            vec2 branchDir = vec2(sin(branchAngle), -cos(branchAngle));

                            // 计算分支长度(基于剩余长度)
                            float lengthScale = uBranchLengthMin + hash(vec2(seed, float(i * 10 + b) * 5.23 + float(currentLevel) * 53.97)) * (uBranchLengthMax - uBranchLengthMin);
                            int branchLength = int(float(trunkSegments) * remainingProgress * lengthScale);

                            // 限制最小段数
                            if (branchLength < uMinBranchSegments) {
                                continue;
                            }

                            // 限制分支长度(避免超出容量)
                            branchLength = min(branchLength, (MAX_SEGMENTS - totalBranchIdx) / max(numBranches - b, 1));
                            if (branchLength < uMinBranchSegments) {
                                break; // 容量不足,停止生成
                            }

                            // 分支段长度
                            float branchSegLength = segmentLength * 0.7;
                            vec2 branchPos = branchStart;

                            // 记录这个分支的起始索引
                            int thisBranchStart = totalBranchIdx;

                            // 生成分支的各个段
                            for (int j = 0; j < branchLength && totalBranchIdx < MAX_SEGMENTS; j++) {
                                // 添加噪声扰动
                                float branchNoise = noise(branchPos * 10.0 + vec2(seed * 20.0 + float(totalBranchIdx))) - 0.5;
                                float branchTurn = branchNoise * (0.08 + uTurbulence * 0.52);

                                // 限制转角不超过45度
                                branchTurn = clamp(branchTurn, -MAX_ANGLE, MAX_ANGLE);

                                // 应用旋转
                                float currentBranchAngle = atan(branchDir.x, -branchDir.y);
                                float newBranchAngle = currentBranchAngle + branchTurn;
                                branchDir = vec2(sin(newBranchAngle), -cos(newBranchAngle));

                                vec2 branchEnd = branchPos + branchDir * branchSegLength;

                                // 写入段数据
                                uint segIdx = baseIdx + uint(totalBranchIdx);
                                segments[segIdx].startPos = branchPos;
                                segments[segIdx].endPos = branchEnd;
                                segments[segIdx].lifetime = 0.0;
                                segments[segIdx].width = uBranchWidth * pow(0.8, float(currentLevel + 1)); // 宽度随层级衰减

                                // 计算相对进度
                                float branchRelativeStart = float(j) / float(max(branchLength - 1, 1));
                                float branchRelativeEnd = float(j + 1) / float(max(branchLength - 1, 1));

                                // 亮度随层级和位置衰减
                                float levelDecay = pow(0.85, float(currentLevel + 1));
                                float branchIntensity = levelDecay * (1.0 - branchRelativeStart * 0.3);
                                segments[segIdx].intensity = branchIntensity;

                                segments[segIdx].branchLevel = float(currentLevel + 1);

                                // 全局进度计算
                                float branchProgressStart = parentProgress + branchRelativeStart * remainingProgress * lengthScale;
                                float branchProgressEnd = parentProgress + branchRelativeEnd * remainingProgress * lengthScale;
                                segments[segIdx].globalProgress = clamp(branchProgressStart, 0.0, 1.0);
                                segments[segIdx].globalProgressEnd = clamp(branchProgressEnd, 0.0, 1.0);

                                branchPos = branchEnd;
                                totalBranchIdx++;
                            }

                            // 将这个分支加入队列,用于下一层递归
                            // 检查队列空间(每个条目4个int)
                            if (queueEnd + 4 < BRANCH_QUEUE_SIZE && branchLength >= uMinBranchSegments) {
                                branchQueue[queueEnd++] = int(baseIdx) + thisBranchStart; // 绝对起始索引
                                branchQueue[queueEnd++] = int(baseIdx) + totalBranchIdx;  // 绝对结束索引
                                branchQueue[queueEnd++] = currentLevel + 1;
                                branchQueue[queueEnd++] = 0; // 未使用,保持队列对齐
                            }
                        }
                    }

                    // ===== 保底分支机制：确保主干至少有3个分支点 =====
                    if (currentLevel == 0 && trunkBranchCount < 3 && totalBranchIdx < MAX_SEGMENTS) {
                        // 计算中间区域（1/3到2/3位置）
                        int oneThird = (endSegIdx - startSegIdx) / 3 + startSegIdx;
                        int twoThirds = (endSegIdx - startSegIdx) * 2 / 3 + startSegIdx;
                        int middleRange = twoThirds - oneThird;

                        // 动态计算需要补足的分支点数
                        int neededCount = 3 - trunkBranchCount;
                        int guaranteedCount = min(neededCount, (middleRange >= 4) ? 3 : 2);

                        // 计算保底分支位置（均匀分布）
                        int guaranteedIndices[3];
                        if (guaranteedCount == 3) {
                            guaranteedIndices[0] = oneThird + middleRange / 4;      // 1/4位置
                            guaranteedIndices[1] = oneThird + middleRange / 2;      // 1/2位置
                            guaranteedIndices[2] = oneThird + middleRange * 3 / 4;  // 3/4位置
                        } else if (guaranteedCount == 2) {
                            guaranteedIndices[0] = oneThird + middleRange / 3;      // 1/3位置
                            guaranteedIndices[1] = oneThird + middleRange * 2 / 3;  // 2/3位置
                            guaranteedIndices[2] = -1;  // 未使用
                        } else if (guaranteedCount == 1) {
                            guaranteedIndices[0] = oneThird + middleRange / 2;      // 中点
                            guaranteedIndices[1] = -1;  // 未使用
                            guaranteedIndices[2] = -1;  // 未使用
                        } else {
                            // guaranteedCount == 0，已经有3个分支点，不需要保底
                            guaranteedIndices[0] = -1;
                            guaranteedIndices[1] = -1;
                            guaranteedIndices[2] = -1;
                        }

                        // 为每个保底点生成分支
                        for (int g = 0; g < guaranteedCount && totalBranchIdx < MAX_SEGMENTS; g++) {
                            int guaranteedSegIdx = guaranteedIndices[g];

                            // 确保索引有效
                            if (guaranteedSegIdx < startSegIdx || guaranteedSegIdx >= endSegIdx) {
                                continue;
                            }

                            uint parentIdx = uint(guaranteedSegIdx);

                            // 计算分支起点（父段中点）
                            vec2 branchStart = mix(segments[parentIdx].startPos, segments[parentIdx].endPos, 0.5);

                            // 计算父段方向
                            vec2 parentDir = normalize(segments[parentIdx].endPos - segments[parentIdx].startPos);
                            float parentAngle = atan(parentDir.x, -parentDir.y);

                            // 获取父段的全局进度
                            float parentProgress = segments[parentIdx].globalProgress;
                            float remainingProgress = 1.0 - parentProgress;

                            // 生成1-2个分支（使用配置参数）
                            float randValue = hash(vec2(seed, float(guaranteedSegIdx) * 2.71 + 999.0));
                            int numBranches = uBranchCountMin + int(randValue * float(uBranchCountMax - uBranchCountMin + 1));
                            numBranches = min(numBranches, uBranchCountMax);

                            int thisBranchSetStart = totalBranchIdx;

                            // 生成多个分支
                            for (int b = 0; b < numBranches && totalBranchIdx < MAX_SEGMENTS; b++) {
                                // 交替侧边
                                float side = (b % 2 == 0) ? -1.0 : 1.0;

                                // 分支角度
                                float angleRange = hash(vec2(seed, float(guaranteedSegIdx * 10 + b) * 3.17 + 888.0));
                                float branchAngleOffset = side * (angleRange * MAX_ANGLE * 0.7 + MAX_ANGLE * 0.3);
                                float branchAngle = parentAngle + branchAngleOffset;
                                vec2 branchDir = vec2(sin(branchAngle), -cos(branchAngle));

                                // 计算分支长度
                                float lengthScale = uBranchLengthMin + hash(vec2(seed, float(guaranteedSegIdx * 10 + b) * 5.23 + 777.0)) * (uBranchLengthMax - uBranchLengthMin);
                                int branchLength = int(float(endSegIdx - startSegIdx) * remainingProgress * lengthScale);

                                // 限制最小段数
                                if (branchLength < uMinBranchSegments) {
                                    continue;
                                }

                                // 限制最大段数（确保不超过缓冲区）
                                branchLength = min(branchLength, (MAX_SEGMENTS - totalBranchIdx) / max(numBranches - b, 1));
                                if (branchLength < uMinBranchSegments) {
                                    break;
                                }

                                // 计算段长度
                                float segmentLength = uTrunkLength * 2.0 * uCompensationY / float(endSegIdx - startSegIdx);
                                float branchSegLength = segmentLength * 0.7;
                                vec2 branchPos = branchStart;
                                int thisBranchStart = totalBranchIdx;

                                // 生成分支的各个段
                                for (int j = 0; j < branchLength && totalBranchIdx < MAX_SEGMENTS; j++) {
                                    // 添加噪声扰动
                                    float branchNoise = noise(branchPos * 10.0 + vec2(seed * 20.0 + float(totalBranchIdx))) - 0.5;
                                    float branchTurn = branchNoise * (0.08 + uTurbulence * 0.52);
                                    branchTurn = clamp(branchTurn, -MAX_ANGLE, MAX_ANGLE);

                                    float currentBranchAngle = atan(branchDir.x, -branchDir.y);
                                    float newBranchAngle = currentBranchAngle + branchTurn;
                                    branchDir = vec2(sin(newBranchAngle), -cos(newBranchAngle));

                                    vec2 branchEnd = branchPos + branchDir * branchSegLength;

                                    // 写入段数据
                                    uint segIdx = baseIdx + uint(totalBranchIdx);
                                    segments[segIdx].startPos = branchPos;
                                    segments[segIdx].endPos = branchEnd;
                                    segments[segIdx].lifetime = 0.0;
                                    segments[segIdx].width = uBranchWidth * pow(0.8, float(currentLevel + 1));

                                    // 计算相对和全局进度
                                    float branchRelativeStart = float(j) / float(max(branchLength - 1, 1));
                                    float branchRelativeEnd = float(j + 1) / float(max(branchLength - 1, 1));

                                    float levelDecay = pow(0.85, float(currentLevel + 1));
                                    float branchIntensity = levelDecay * (1.0 - branchRelativeStart * 0.3);
                                    segments[segIdx].intensity = branchIntensity;
                                    segments[segIdx].branchLevel = float(currentLevel + 1);

                                    float branchProgressStart = parentProgress + branchRelativeStart * remainingProgress * lengthScale;
                                    float branchProgressEnd = parentProgress + branchRelativeEnd * remainingProgress * lengthScale;
                                    segments[segIdx].globalProgress = clamp(branchProgressStart, 0.0, 1.0);
                                    segments[segIdx].globalProgressEnd = clamp(branchProgressEnd, 0.0, 1.0);

                                    branchPos = branchEnd;
                                    totalBranchIdx++;
                                }

                                // 将这个分支加入队列,用于下一层递归
                                if (queueEnd + 4 < BRANCH_QUEUE_SIZE && branchLength >= uMinBranchSegments) {
                                    branchQueue[queueEnd++] = int(baseIdx) + thisBranchStart;
                                    branchQueue[queueEnd++] = int(baseIdx) + totalBranchIdx;
                                    branchQueue[queueEnd++] = currentLevel + 1;
                                    branchQueue[queueEnd++] = 0;
                                }
                            }
                        }

                        // 标记主干已补足至3个分支点
                        trunkBranchCount = 3;
                    }
                }

                // 填充剩余段为失效状态
                for (int i = totalBranchIdx; i < MAX_SEGMENTS; i++) {
                    uint segIdx = baseIdx + uint(i);
                    segments[segIdx].lifetime = -1.0;
                    segments[segIdx].intensity = 0.0;
                    segments[segIdx].globalProgress = 0.0;
                    segments[segIdx].globalProgressEnd = 0.0;
                }
            }

            void main() {
                uint globalIdx = gl_GlobalInvocationID.x;
                if (int(globalIdx) >= segments.length()) return;

                LightningSegment seg = segments[globalIdx];

                // ===== 生命周期更新 =====
                if (seg.lifetime >= 0.0 && seg.lifetime < 10.0) {
                    seg.lifetime += uDeltaTime;

                    // 超过 0.5 秒后标记为失效
                    if (seg.lifetime > 0.5) {
                        seg.lifetime = -1.0;
                        seg.intensity = 0.0;
                    }

                    segments[globalIdx] = seg;
                }

                // ===== 新闪电生成检测 =====
                uint lightningIdx = globalIdx / uint(MAX_SEGMENTS_PER_LIGHTNING);
                if (lightningIdx < 5u && globalIdx % uint(MAX_SEGMENTS_PER_LIGHTNING) == 0u && lightningIdx < uint(uIntensity)) {
                    // 检查是否该生成新闪电
                    if (uTime >= nextSpawnTimes[lightningIdx]) {
                        // 生成新闪电
                        float seed = uTime + float(lightningIdx) * 1000.0;
                        generateLightning(lightningIdx * uint(MAX_SEGMENTS_PER_LIGHTNING), seed);

                        // 设置下次生成时间（加入随机抖动）
                        float jitter = hash(vec2(uTime, float(lightningIdx))) * 0.5 - 0.25;
                        nextSpawnTimes[lightningIdx] = uTime + uFrequency + jitter;
                    }
                }
            }
        """.trimIndent()

        // ==================== 亮度Pass专用顶点着色器（扩大几何宽度以容纳散射光晕）====================
        private val BRIGHTNESS_VERTEX_SHADER_CODE = """
            #version 320 es

            struct LightningSegment {
                vec2 startPos;
                vec2 endPos;
                float lifetime;
                float width;
                float intensity;
                float branchLevel;
                float globalProgress;
                float globalProgressEnd;  // 终点进度（原padding字段）
            };

            layout(std430, binding = 0) readonly buffer SegmentBuffer {
                LightningSegment segments[];
            };

            uniform mat4 uProjectionMatrix;
            uniform float uTime;
            uniform int uTotalSegments;  // 总段数（用于安全访问 segmentIdx±1）

            out float vLifetime;
            out float vBranchLevel;
            out float vIntensity;
            out float vTexCoord;
            out float vGlobalProgress;
            out float vWidthCoord;  // 宽度方向坐标 [0.0=边缘, 1.0=中心]

            void main() {
                // 每个段需要6个顶点（2个三角形）
                uint segmentIdx = uint(gl_VertexID) / 6u;
                uint vertexInSegment = uint(gl_VertexID) % 6u;

                LightningSegment seg = segments[segmentIdx];

                // 过滤失效段
                if (seg.lifetime < 0.0 || seg.intensity < 0.01) {
                    gl_Position = vec4(0.0);
                    vLifetime = -1.0;
                    return;
                }

                // 去除turbulence动态效果，使用静态几何
                vec2 startOrigin = seg.startPos;
                vec2 endOrigin = seg.endPos;

                // 基于静态中心点计算方向和offset（避免零长度导致 normalize NaN）
                vec2 delta = endOrigin - startOrigin;
                float segLen = length(delta);
                vec2 dir = (segLen > 1e-5) ? (delta / segLen) : vec2(0.0, 1.0);
                vec2 perp = vec2(-dir.y, dir.x);

                // 很小的 overlap：让段与段在端点处轻微重叠，彻底避免“没画到”的黑缝
                // 注意：overlap 按真实线宽（0.5*width）计算，不跟随亮度Pass的 10x 扩宽，避免过多过绘
                float overlap = seg.width * 0.5 * 0.05;
                vec2 disturbedStart = startOrigin - dir * overlap;
                vec2 disturbedEnd = endOrigin + dir * overlap;

                // ===== 核心改进：扩大辉光几何宽度（环境光大范围扩散）=====
                // 从1.5倍改为10.0倍，实现边缘向外大范围透明度衰减的环境光效果
                // 颜色Pass使用0.5倍保持锐利核心，亮度Pass使用10.0倍绘制大范围环境光扩散
                vec2 offset = perp * seg.width * 10.0;

                // 使用 miter join 修复段与段拐角处的拼接缝（亮度Pass扩宽后更明显）
                vec2 offsetStart = offset;
                vec2 offsetEnd = offset;
                if (segmentIdx > 0u) {
                    LightningSegment prevSeg = segments[segmentIdx - 1u];
                    // 仅在“确实相连”的情况下做 join，避免跨闪电/跨分支误拼接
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
                            // denom 越小 miter 越长；做下限/上限限制避免尖刺
                            if (denom > 0.2) {
                                float miterScale = min(1.0 / denom, 2.5);
                                offsetStart = miter * (seg.width * 10.0) * miterScale;
                            }
                        }
                    }
                }

                // 终点 join：用下一段的法线来做 miter，进一步消除拐点缝隙
                if (segmentIdx + 1u < uint(uTotalSegments)) {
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
                                offsetEnd = miter * (seg.width * 10.0) * miterScale;
                            }
                        }
                    }
                }

                // 生成矩形的4个角点（静态几何）
                vec2 p0 = disturbedStart - offsetStart;  // 左下
                vec2 p1 = disturbedStart + offsetStart;  // 左上
                vec2 p2 = disturbedEnd + offsetEnd;    // 右上
                vec2 p3 = disturbedEnd - offsetEnd;    // 右下

                // 选择顶点和progress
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

                // 直接投影（无动态效果）
                gl_Position = uProjectionMatrix * vec4(pos, -1.0, 1.0);

                vLifetime = seg.lifetime;
                vBranchLevel = seg.branchLevel;
                vIntensity = seg.intensity;
                vGlobalProgress = progress;  // 使用计算出的进度值
                vWidthCoord = widthCoord;  // 传递宽度坐标
            }
        """.trimIndent()

        // ==================== 颜色Pass顶点着色器（保持原宽度）====================
        private val VERTEX_SHADER_CODE = """
            #version 320 es

            struct LightningSegment {
                vec2 startPos;
                vec2 endPos;
                float lifetime;
                float width;
                float intensity;
                float branchLevel;
                float globalProgress;
                float globalProgressEnd;  // 终点进度（原padding字段）
            };

            layout(std430, binding = 0) readonly buffer SegmentBuffer {
                LightningSegment segments[];
            };

            uniform mat4 uProjectionMatrix;
            uniform float uTime;
            // uTurbulence 已移除（不再有动态效果）
            uniform int uTotalSegments;  // 总段数（用于安全访问 segmentIdx±1）

            out float vLifetime;
            out float vBranchLevel;
            out float vIntensity;
            out float vTexCoord;
            out float vGlobalProgress;  // 新增
            out float vWidthCoord;  // 宽度方向坐标 [0.0=边缘, 1.0=中心]

            void main() {
                // 每个段需要6个顶点（2个三角形）
                uint segmentIdx = uint(gl_VertexID) / 6u;
                uint vertexInSegment = uint(gl_VertexID) % 6u;

                LightningSegment seg = segments[segmentIdx];

                // 过滤失效段
                if (seg.lifetime < 0.0 || seg.intensity < 0.01) {
                    gl_Position = vec4(0.0);
                    vLifetime = -1.0;
                    return;
                }

                // 去除turbulence动态效果，使用静态几何
                vec2 startOrigin = seg.startPos;
                vec2 endOrigin = seg.endPos;

                // 基于静态中心点计算方向和offset（避免零长度导致 normalize NaN）
                vec2 delta = endOrigin - startOrigin;
                float segLen = length(delta);
                vec2 dir = (segLen > 1e-5) ? (delta / segLen) : vec2(0.0, 1.0);
                vec2 perp = vec2(-dir.y, dir.x);

                // 很小的 overlap：让段与段在端点处轻微重叠，彻底避免“没画到”的黑缝
                float overlap = seg.width * 0.5 * 0.35;
                vec2 disturbedStart = startOrigin - dir * overlap;
                vec2 disturbedEnd = endOrigin + dir * overlap;

                vec2 offset = perp * seg.width * 0.5;

                // 使用 miter join 修复段与段拐角处的拼接缝（颜色Pass同样适用）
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

                // 终点 join：用下一段的法线来做 miter，进一步消除拐点缝隙
                if (segmentIdx + 1u < uint(uTotalSegments)) {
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

                // 生成矩形的4个角点（静态几何）
                vec2 p0 = disturbedStart - offsetStart;  // 左下
                vec2 p1 = disturbedStart + offsetStart;  // 左上
                vec2 p2 = disturbedEnd + offsetEnd;    // 右上
                vec2 p3 = disturbedEnd - offsetEnd;    // 右下

                // 选择顶点和progress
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

                // 直接投影（无动态效果）
                gl_Position = uProjectionMatrix * vec4(pos, -1.0, 1.0);

                vLifetime = seg.lifetime;
                vBranchLevel = seg.branchLevel;
                vIntensity = seg.intensity;
                vGlobalProgress = progress;  // 使用计算出的进度值
                vWidthCoord = widthCoord;  // 传递宽度坐标
            }
        """.trimIndent()

        // ==================== 片段着色器（颜色Pass）====================
        private val FRAGMENT_SHADER_CODE = """
            #version 320 es
            precision mediump float;

            in float vLifetime;
            in float vBranchLevel;
            in float vIntensity;
            in float vTexCoord;
            in float vGlobalProgress;
            in float vWidthCoord;  // 关键：宽度方向坐标

            // 4层颜色梯度uniform
            uniform vec3 uCoreColor;
            uniform vec3 uInnerColor;
            uniform vec3 uOuterColor;
            uniform vec3 uScatterColor;

            out vec4 fragColor;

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

                // 全局位置衰减：随 globalProgress 逐步变暗，但末端最低保留到 50%
                // 说明：末端衰减到 0 会让边缘先消失，只剩中心亮线，视觉上像“越来越细/三角尖”。
                float lengthFade = 1.0 - smoothstep(0.0, 1.0, vGlobalProgress) * 0.5;
                lengthFade = max(lengthFade, 0.5);

                // ===== 核心改进：基于宽度的4层径向渐变 =====
                // 计算距离中心的归一化距离 [0.0=边缘, 1.0=中心]
                float centerDist = 1.0 - abs(vWidthCoord - 0.5) * 2.0;

                // 3次平滑插值实现4层渐变
                // 层次结构：边缘(scatter) → outer → inner → 中心(core)
                vec3 color1 = mix(uScatterColor, uOuterColor,
                                 smoothstep(0.0, 0.3, centerDist));
                vec3 color2 = mix(color1, uInnerColor,
                                 smoothstep(0.3, 0.7, centerDist));
                vec3 finalColor = mix(color2, uCoreColor,
                                     smoothstep(0.7, 1.0, centerDist));

                // 应用亮度和衰减
                finalColor *= vIntensity * lengthFade;

                // 预乘Alpha输出
                fragColor = vec4(finalColor * alpha, alpha);
            }
        """.trimIndent()

        // ==================== 片段着色器（亮度Pass）====================
        private val BRIGHTNESS_FRAGMENT_SHADER_CODE = """
            #version 320 es
            precision mediump float;

            in float vLifetime;
            in float vBranchLevel;
            in float vIntensity;
            in float vTexCoord;
            in float vGlobalProgress;  // 新增
            in float vWidthCoord;  // 宽度方向坐标

            uniform float uGlowIntensity;
            uniform vec3 uGlowColor;  // 辉光颜色
            // 新增：4层颜色梯度uniform
            uniform vec3 uCoreColor;
            uniform vec3 uInnerColor;
            uniform vec3 uOuterColor;
            uniform vec3 uScatterColor;

            out vec4 fragColor;

            void main() {
                // 过滤失效片段
                if (vLifetime < 0.0) {
                    discard;
                }

                // ===== 改进1：生命周期alpha（无分支优化）=====
                // 原算法使用if-else，可能导致GPU Warp分歧
                // 优化为branchless实现，提升GPU并行效率
                float fadeIn = clamp(vLifetime * 20.0, 0.0, 1.0);           // 50ms淡入
                float fadeOut = clamp((0.5 - vLifetime) * 5.0, 0.0, 1.0);  // 200ms淡出
                float alpha = min(fadeIn, fadeOut);

                // ===== 改进2：分段长度衰减（随 globalProgress 逐步变暗，但末端最低保留到 50%）=====
                // 目标：主干/分支都按 globalProgress 衰减，但避免衰减到 0 造成“尖尾/三角”。
                float lengthFade = 1.0 - smoothstep(0.0, 1.0, vGlobalProgress) * 0.5;
                lengthFade = max(lengthFade, 0.5);

                // ===== 改进3：大范围环境光扩散 =====
                float dist = abs(vWidthCoord - 0.5) * 2.0;  // [0.0=中心, 1.0=边缘]

                // 核心层：闪电本体（保持锐利，范围小）
                float coreMask = 1.0 - smoothstep(0.0, 0.15, dist);  // 中心15%为核心区域
                float coreIntensity = 1.0 - pow(dist, 1.8);  // 锐利衰减

                // 环境光层：大范围柔和扩散
                float ambientIntensity = 1.0 - pow(dist, 0.3);  // 平缓衰减（从0.6改为0.3），扩散更远

                // 混合核心和环境光强度
                float widthFade = mix(ambientIntensity, coreIntensity, coreMask);

                // Alpha通道：大范围透明度衰减（关键改进：实现边缘向外透明）
                float alphaFade = pow(1.0 - dist, 0.4);  // 指数0.4，边缘平滑透明

                // ===== 改进4：分支散射增强（饱和曲线）=====
                // 使用饱和增长防止高层级分支过度增强
                // Level 0→1.0, Level 1→1.22, Level 2→1.38, Level 3→1.50
                // 物理原理：细分支产生更强的衍射和散射效果
                float branchScatterBoost = 1.0 + vBranchLevel * 0.25 / (1.0 + vBranchLevel * 0.15);

                // ===== 改进5：强度相关散射 =====
                // 强光源产生更强散射，但缩小范围避免弱光过暗
                // 模拟光源强度与散射范围的物理关系
                float intensityBoost = mix(0.8, 1.2, vIntensity);

                // ===== 最终合成 =====
                // 根据宽度坐标混合颜色（中心使用outer，边缘使用scatter环境光颜色）
                float centerDist = 1.0 - abs(vWidthCoord - 0.5) * 2.0;
                vec3 baseGlowColor = mix(uScatterColor, uOuterColor,
                                         smoothstep(0.0, 0.5, centerDist));
                vec3 glowColor = baseGlowColor * uGlowIntensity;

                float finalGlow = lengthFade * widthFade * branchScatterBoost * intensityBoost;
                finalGlow = clamp(finalGlow, 0.0, 1.0);  // 防止HDR溢出

                // 输出：使用alphaFade实现大范围透明度衰减（边缘向外透明）
                fragColor = vec4(glowColor * alpha * finalGlow, alpha * alphaFade);
            }
        """.trimIndent()
    }

    /**
     * 初始化 OpenGL 资源
     */
    override fun initialize() {
        Log.d(TAG, "初始化 LightningLayer: intensity=$intensity, frequency=$frequency, totalSegments=$TOTAL_SEGMENTS")

        val currentHandle = GlContextUtils.currentEglContextHandle()
        val alreadyInitialized = computeProgram != 0 ||
            renderProgram != 0 ||
            brightnessProgram != 0 ||
            segmentSSBO != 0 ||
            stateSSBO != 0 ||
            vao != 0

        if (alreadyInitialized && eglContextHandle == currentHandle) {
            return
        }

        if (alreadyInitialized && eglContextHandle != currentHandle) {
            // EGLContext 已切换：不要在新上下文中删除旧上下文的 OpenGL 对象，直接丢弃引用并重建。
            Log.w(TAG, "检测到 EGLContext 切换，重建闪电 OpenGL 资源（丢弃旧句柄）")
            computeProgram = 0
            renderProgram = 0
            brightnessProgram = 0
            segmentSSBO = 0
            stateSSBO = 0
            vao = 0
        }

        eglContextHandle = currentHandle

        try {
            // 1. 创建计算着色器程序
            computeProgram = RenderUtils.createComputeProgram(COMPUTE_SHADER_CODE)
            if (computeProgram == 0) {
                throw RuntimeException("计算着色器程序创建失败")
            }

            // 2. 创建渲染着色器程序（颜色Pass）
            renderProgram = RenderUtils.createProgram(VERTEX_SHADER_CODE, FRAGMENT_SHADER_CODE)
            if (renderProgram == 0) {
                throw RuntimeException("渲染着色器程序创建失败")
            }

            // 3. 创建亮度Pass着色器程序（使用专用顶点着色器，扩大几何宽度以容纳散射光晕）
            brightnessProgram = RenderUtils.createProgram(BRIGHTNESS_VERTEX_SHADER_CODE, BRIGHTNESS_FRAGMENT_SHADER_CODE)
            if (brightnessProgram == 0) {
                throw RuntimeException("亮度Pass着色器程序创建失败")
            }

            // 4. 创建闪电段 SSBO
            val segmentBufferArray = IntArray(1)
            GLES32.glGenBuffers(1, segmentBufferArray, 0)
            segmentSSBO = segmentBufferArray[0]

            GLES32.glBindBuffer(GLES32.GL_SHADER_STORAGE_BUFFER, segmentSSBO)
            GLES32.glBufferData(
                GLES32.GL_SHADER_STORAGE_BUFFER,
                TOTAL_SEGMENTS * SEGMENT_STRIDE,
                null,
                GLES32.GL_DYNAMIC_DRAW
            )

            // 初始化所有段为失效状态
            val initialData = ByteBuffer.allocateDirect(TOTAL_SEGMENTS * SEGMENT_STRIDE)
                .order(ByteOrder.nativeOrder())
                .asFloatBuffer()

            for (i in 0 until TOTAL_SEGMENTS) {
                initialData.position(i * 10) // 10 floats per segment
                initialData.put(0f) // startPos.x
                initialData.put(0f) // startPos.y
                initialData.put(0f) // endPos.x
                initialData.put(0f) // endPos.y
                initialData.put(-1f) // lifetime = -1.0 (失效)
                initialData.put(0f) // width
                initialData.put(0f) // intensity
                initialData.put(0f) // branchLevel
                initialData.put(0f) // globalProgress
                initialData.put(0f) // globalProgressEnd（原padding字段）
            }
            initialData.position(0)

            GLES32.glBufferSubData(GLES32.GL_SHADER_STORAGE_BUFFER, 0, TOTAL_SEGMENTS * SEGMENT_STRIDE, initialData)
            GLES32.glBindBuffer(GLES32.GL_SHADER_STORAGE_BUFFER, 0)

            // 5. 创建状态 SSBO
            val stateBufferArray = IntArray(1)
            GLES32.glGenBuffers(1, stateBufferArray, 0)
            stateSSBO = stateBufferArray[0]

            GLES32.glBindBuffer(GLES32.GL_SHADER_STORAGE_BUFFER, stateSSBO)
            val stateData = ByteBuffer.allocateDirect(10 * 4) // 5 floats + 5 ints = 40 bytes
                .order(ByteOrder.nativeOrder())

            val stateFloatBuffer = stateData.asFloatBuffer()
            // 初始化 nextSpawnTimes 为 0（立即生成第一批闪电）
            for (i in 0 until 5) {
                stateFloatBuffer.put(0f)
            }
            stateData.position(20) // 跳到 int 数组位置

            val stateIntBuffer = stateData.asIntBuffer()
            // 初始化 activeSegmentCounts 为 0
            for (i in 0 until 5) {
                stateIntBuffer.put(0)
            }

            stateData.position(0)
            GLES32.glBufferData(GLES32.GL_SHADER_STORAGE_BUFFER, 40, stateData, GLES32.GL_DYNAMIC_DRAW)
            GLES32.glBindBuffer(GLES32.GL_SHADER_STORAGE_BUFFER, 0)

            // 6. 创建 VAO（虽然使用SSBO，但OpenGL要求绑定VAO）
            val vaoArray = IntArray(1)
            GLES32.glGenVertexArrays(1, vaoArray, 0)
            vao = vaoArray[0]

            // 7. 获取计算着色器 uniform 位置
            computeTimeHandle = GLES32.glGetUniformLocation(computeProgram, "uTime")
            computeDeltaTimeHandle = GLES32.glGetUniformLocation(computeProgram, "uDeltaTime")
            computeFrequencyHandle = GLES32.glGetUniformLocation(computeProgram, "uFrequency")
            computeIntensityHandle = GLES32.glGetUniformLocation(computeProgram, "uIntensity")
            computeTrunkWidthHandle = GLES32.glGetUniformLocation(computeProgram, "uTrunkWidth")
            computeBranchWidthHandle = GLES32.glGetUniformLocation(computeProgram, "uBranchWidth")
            computeTrunkLengthHandle = GLES32.glGetUniformLocation(computeProgram, "uTrunkLength")
            computeBranchProbHandle = GLES32.glGetUniformLocation(computeProgram, "uBranchProb")
            computeTurbulenceHandle = GLES32.glGetUniformLocation(computeProgram, "uTurbulence")
            computeCompensationXHandle = GLES32.glGetUniformLocation(computeProgram, "uCompensationX")
            computeCompensationYHandle = GLES32.glGetUniformLocation(computeProgram, "uCompensationY")
            computeBranchCountMinHandle = GLES32.glGetUniformLocation(computeProgram, "uBranchCountMin")
            computeBranchCountMaxHandle = GLES32.glGetUniformLocation(computeProgram, "uBranchCountMax")
            computeBranchLengthMinHandle = GLES32.glGetUniformLocation(computeProgram, "uBranchLengthMin")
            computeBranchLengthMaxHandle = GLES32.glGetUniformLocation(computeProgram, "uBranchLengthMax")
            computeMinBranchSegmentsHandle = GLES32.glGetUniformLocation(computeProgram, "uMinBranchSegments")
            computeMaxBranchDepthHandle = GLES32.glGetUniformLocation(computeProgram, "uMaxBranchDepth")

            // 8. 获取渲染着色器 uniform 位置
            renderProjectionHandle = GLES32.glGetUniformLocation(renderProgram, "uProjectionMatrix")
            renderColorHandle = GLES32.glGetUniformLocation(renderProgram, "uLightningColor")  // 保留但不使用
            renderTimeHandle = GLES32.glGetUniformLocation(renderProgram, "uTime")
            renderTotalSegmentsHandle = GLES32.glGetUniformLocation(renderProgram, "uTotalSegments")
            // 新增：获取4层颜色梯度uniform位置
            renderCoreColorHandle = GLES32.glGetUniformLocation(renderProgram, "uCoreColor")
            renderInnerColorHandle = GLES32.glGetUniformLocation(renderProgram, "uInnerColor")
            renderOuterColorHandle = GLES32.glGetUniformLocation(renderProgram, "uOuterColor")
            renderScatterColorHandle = GLES32.glGetUniformLocation(renderProgram, "uScatterColor")

            // 9. 获取亮度Pass着色器 uniform 位置
            brightProjectionHandle = GLES32.glGetUniformLocation(brightnessProgram, "uProjectionMatrix")
            brightGlowIntensityHandle = GLES32.glGetUniformLocation(brightnessProgram, "uGlowIntensity")
            brightGlowColorHandle = GLES32.glGetUniformLocation(brightnessProgram, "uGlowColor")
            brightTimeHandle = GLES32.glGetUniformLocation(brightnessProgram, "uTime")
            brightTotalSegmentsHandle = GLES32.glGetUniformLocation(brightnessProgram, "uTotalSegments")
            // 新增：获取4层颜色梯度uniform位置
            brightCoreColorHandle = GLES32.glGetUniformLocation(brightnessProgram, "uCoreColor")
            brightInnerColorHandle = GLES32.glGetUniformLocation(brightnessProgram, "uInnerColor")
            brightOuterColorHandle = GLES32.glGetUniformLocation(brightnessProgram, "uOuterColor")
            brightScatterColorHandle = GLES32.glGetUniformLocation(brightnessProgram, "uScatterColor")

            // 10. 预计算颜色梯度
            val colorGradient = calculateLightningGradient(lightningColor, glowColor)
            cachedCoreColor = colorGradient[0]
            cachedInnerColor = colorGradient[1]
            cachedOuterColor = colorGradient[2]
            cachedScatterColor = colorGradient[3]

            Log.d(TAG, "颜色梯度生成: Core=${cachedCoreColor.contentToString()}, " +
                       "Inner=${cachedInnerColor.contentToString()}, " +
                       "Outer=${cachedOuterColor.contentToString()}, " +
                       "Scatter=${cachedScatterColor.contentToString()}")

            Log.d(TAG, "LightningLayer 初始化成功")

        } catch (e: Exception) {
            Log.e(TAG, "初始化失败: ${e.message}", e)
            throw e
        }
    }

    /**
     * 更新闪电物理（每帧调用）
     */
    fun updateLightning() {
        val currentTime = System.nanoTime()
        val deltaTime = ((currentTime - lastUpdateTime) / 1_000_000_000f).coerceAtMost(0.05f)
        lastUpdateTime = currentTime
        accumulatedTime += deltaTime

        // 使用计算着色器更新闪电
        GLES32.glUseProgram(computeProgram)

        // 绑定 SSBO
        GLES32.glBindBufferBase(GLES32.GL_SHADER_STORAGE_BUFFER, 0, segmentSSBO)
        GLES32.glBindBufferBase(GLES32.GL_SHADER_STORAGE_BUFFER, 1, stateSSBO)

        // 设置 uniform
        GLES32.glUniform1f(computeTimeHandle, accumulatedTime)
        GLES32.glUniform1f(computeDeltaTimeHandle, deltaTime)
        GLES32.glUniform1f(computeFrequencyHandle, frequency)
        GLES32.glUniform1i(computeIntensityHandle, maxConcurrentLightning)
        GLES32.glUniform1f(computeTrunkWidthHandle, trunkWidth)
        GLES32.glUniform1f(computeBranchWidthHandle, trunkWidth * branchWidthScale)
        GLES32.glUniform1f(computeTrunkLengthHandle, trunkLengthScale)
        GLES32.glUniform1f(computeBranchProbHandle, branchProbability)
        GLES32.glUniform1f(computeTurbulenceHandle, turbulenceStrength)
        GLES32.glUniform1f(computeCompensationXHandle, compensationX)
        GLES32.glUniform1f(computeCompensationYHandle, compensationY)

        // 新增的分支控制参数
        GLES32.glUniform1i(computeBranchCountMinHandle, branchCountMin)
        GLES32.glUniform1i(computeBranchCountMaxHandle, branchCountMax)
        GLES32.glUniform1f(computeBranchLengthMinHandle, branchLengthMin)
        GLES32.glUniform1f(computeBranchLengthMaxHandle, branchLengthMax)
        GLES32.glUniform1i(computeMinBranchSegmentsHandle, minBranchSegments)
        // 最大分支深度在3-5之间随机
        GLES32.glUniform1i(computeMaxBranchDepthHandle, maxBranchDepth)

        // Dispatch 计算着色器
        val numGroups = (TOTAL_SEGMENTS + WORK_GROUP_SIZE - 1) / WORK_GROUP_SIZE
        GLES32.glDispatchCompute(numGroups, 1, 1)

        // 等待计算完成
        GLES32.glMemoryBarrier(GLES32.GL_SHADER_STORAGE_BARRIER_BIT)
    }

    /**
     * 绘制颜色 Pass
     */
    override fun drawColorPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray,
    ) {
        GLES32.glUseProgram(renderProgram)
        GLES32.glBindVertexArray(vao)

        // 绑定 SSBO
        GLES32.glBindBufferBase(GLES32.GL_SHADER_STORAGE_BUFFER, 0, segmentSSBO)

        // 设置 uniform
        GLES32.glUniformMatrix4fv(renderProjectionHandle, 1, false, projectionMatrix, 0)
        GLES32.glUniform1i(renderTotalSegmentsHandle, TOTAL_SEGMENTS)
        // 传递4层颜色梯度
        GLES32.glUniform3fv(renderCoreColorHandle, 1, cachedCoreColor, 0)
        GLES32.glUniform3fv(renderInnerColorHandle, 1, cachedInnerColor, 0)
        GLES32.glUniform3fv(renderOuterColorHandle, 1, cachedOuterColor, 0)
        GLES32.glUniform3fv(renderScatterColorHandle, 1, cachedScatterColor, 0)
        GLES32.glUniform1f(renderTimeHandle, accumulatedTime)

        // 绘制所有闪电段（每段6个顶点，2个三角形）
        GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, TOTAL_SEGMENTS * 6)

        GLES32.glBindVertexArray(0)
    }

    /**
     * 绘制亮度 Pass（辉光）
     */
    override fun drawBrightnessPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray,
    ) {
        // ===== 阶段1: 渲染当前帧的闪电辉光 =====
        GLES32.glUseProgram(brightnessProgram)
        GLES32.glBindVertexArray(vao)

        // 绑定 SSBO
        GLES32.glBindBufferBase(GLES32.GL_SHADER_STORAGE_BUFFER, 0, segmentSSBO)

        // 设置 uniform
        GLES32.glUniformMatrix4fv(brightProjectionHandle, 1, false, projectionMatrix, 0)
        GLES32.glUniform1i(brightTotalSegmentsHandle, TOTAL_SEGMENTS)
        GLES32.glUniform1f(brightGlowIntensityHandle, glowIntensity)
        GLES32.glUniform3fv(brightGlowColorHandle, 1, glowColor, 0)
        // 传递4层颜色梯度（用于边缘散射）
        GLES32.glUniform3fv(brightCoreColorHandle, 1, cachedCoreColor, 0)
        GLES32.glUniform3fv(brightInnerColorHandle, 1, cachedInnerColor, 0)
        GLES32.glUniform3fv(brightOuterColorHandle, 1, cachedOuterColor, 0)
        GLES32.glUniform3fv(brightScatterColorHandle, 1, cachedScatterColor, 0)
        GLES32.glUniform1f(brightTimeHandle, accumulatedTime)

        // 绘制辉光（片段着色器会过滤高层级分支）
        GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, TOTAL_SEGMENTS * 6)

        GLES32.glBindVertexArray(0)
    }

    /**
     * 释放 OpenGL 资源
     */
    override fun release() {
        Log.d(TAG, "释放 LightningLayer 资源")

        val currentHandle = GlContextUtils.currentEglContextHandle()
        val canDelete = eglContextHandle != 0L && eglContextHandle == currentHandle
        if (!canDelete) {
            Log.w(TAG, "release 时 EGLContext 不匹配，仅清空引用避免跨上下文 glDelete")
        }

        if (computeProgram != 0) {
            if (canDelete) GLES32.glDeleteProgram(computeProgram)
            computeProgram = 0
        }

        if (renderProgram != 0) {
            if (canDelete) GLES32.glDeleteProgram(renderProgram)
            renderProgram = 0
        }

        if (brightnessProgram != 0) {
            if (canDelete) GLES32.glDeleteProgram(brightnessProgram)
            brightnessProgram = 0
        }

        if (segmentSSBO != 0) {
            if (canDelete) GLES32.glDeleteBuffers(1, intArrayOf(segmentSSBO), 0)
            segmentSSBO = 0
        }

        if (stateSSBO != 0) {
            if (canDelete) GLES32.glDeleteBuffers(1, intArrayOf(stateSSBO), 0)
            stateSSBO = 0
        }

        if (vao != 0) {
            if (canDelete) GLES32.glDeleteVertexArrays(1, intArrayOf(vao), 0)
            vao = 0
        }

        eglContextHandle = 0L

        Log.d(TAG, "LightningLayer 资源释放完成")
    }

    /**
     * 设置屏幕宽高比，并计算正交投影补偿因子
     */
    override fun setAspectRatio(aspectRatio: Float) {
        super.setAspectRatio(aspectRatio)

        // 正交投影补偿因子：只需考虑宽高比
        compensationX = aspectRatio
        compensationY = 1.0f

        Log.d(
            TAG,
            "正交投影补偿：compensationX=$compensationX, compensationY=$compensationY (baseZ=$baseZ, aspect=$aspectRatio)"
        )
    }
}
