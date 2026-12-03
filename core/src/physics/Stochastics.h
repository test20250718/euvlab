#ifndef EUVLAB_CORE_SRC_PHYSICS_STOCHASTICS_H_
#define EUVLAB_CORE_SRC_PHYSICS_STOCHASTICS_H_

/*
 * PR2-02: shot noise and secondary-electron blur (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 散粒噪声与电子模糊代理模型，非工程级。
 * 本模块只做泊松光子计数代理与可分离高斯电子扩散代理；
 * 不含 PEB / 显影 / LER（PR2-03+），临界剂量、真实二次电子产额不在范围，
 * 不产出"真值/可流片"结论。
 *
 * 随机性全部复用 EuvPhotonStats::sample_poisson（PR1-04 自研固定种子 PRNG），
 * 本模块不另写 PRNG、不使用 random_device / 时钟 / 全局状态。
 */

#include <cstdint>
#include <string>
#include <vector>

/*
 * 来源等级：三个字段全部为 assumption（教学量级占位值，非实测机台/胶参数）。
 * 复用 EuvConstants::fidelity_level 作为 metadata 的 fidelity_level。
 */
struct EuvStochasticParams {
    /*
     * assumption: 固定默认种子，教学可复现性占位值。
     * 用途：与像素 index 一起传给 EuvPhotonStats::sample_poisson，
     * 同参数逐点可复现；无墙钟熵。
     */
    std::uint32_t seed = 12345u;

    /*
     * assumption: 二次电子扩散长度代理量，单位 nm，教学量级占位值。
     * 用途：sigma_px = electron_blur_nm / dx_nm 后作为高斯核标准差；
     * 不是真实二次电子输运长度，也不含二次电子产额标定。
     */
    double electron_blur_nm = 2.0;

    /*
     * assumption: 归一化剂量 -> 期望光子数的缩放，单位 1/(mJ/cm^2)，
     * 教学量级占位值。它不是真实光子通量：真实通量应与光源光谱、
     * 波长、NA、收集效率与像素面积一起推导（本模型刻意不做）。
     * 用途：lambda_i = photons_per_unit * dose_mJ_cm2 * I_i。
     */
    double photons_per_unit = 1000.0;

    /* 三参数元数据数组（key/value/unit/source/fidelity_level/ref 六字段）。 */
    std::string metadata_json() const;
};

/*
 * EuvStochasticModel —— 教学级 L0 散粒噪声与电子模糊代理模型，非工程级。
 *
 * 非法参数钳制策略（页面内钳制，不崩溃、不抛异常）：
 *   - seed 为 uint32_t，任意位模式均合法，不钳制；
 *   - electron_blur_nm 非有限或 < 0 -> 0（关闭模糊，输出恒等）；
 *   - photons_per_unit 非有限或 <= 0 -> 默认值 1000.0（泊松期望必须为正）；
 *   - dose_mJ_cm2 非有限或 < 0 -> 0；强度非有限或 < 0 -> 0，> 1 -> 1；
 *   - dx_nm 非有限或 <= 0 -> 关闭模糊（退化为恒等拷贝），见 apply_electron_blur 注释。
 */
class EuvStochasticModel {
public:
    explicit EuvStochasticModel(const EuvStochasticParams& params);

    /*
     * 泊松相对噪声 = 1 / sqrt(N)。
     * N <= 0、NaN 或 ±inf 返回 0.0：本模型以 0 表示"无可解释的泊松相对噪声"
     * （lambda=0 像素的输出固定为 0，见 apply_shot_noise）；调用方若需要
     * 数学上的 +inf 语义，应自行在入参校验阶段处理。
     */
    static double relative_shot_noise(double expected_photons);

    /*
     * row-major 强度网格逐点散粒噪声。输出长度恒为 width * height；
     * width <= 0 或 height <= 0 返回空向量；输入缺项按 0 强度处理，
     * 多余项忽略。
     *
     * 每像素：lambda = photons_per_unit * dose * clamp(I_i, 0, 1)，
     * n_i = EuvPhotonStats::sample_poisson(lambda, seed, index)，
     * 输出 = n_i / lambda（lambda > 0），lambda = 0 时输出 0。
     * index 为 row-major 像素序号，固定种子 + index 保证逐点可复现。
     * 输出钳到 [0, 3.0]：lambda 极小时 n/lambda 会爆炸，上限是教学用
     * 数值保护，不是物理阈值。
     */
    std::vector<double> apply_shot_noise(const std::vector<double>& intensity_grid,
                                         double dose_mJ_cm2,
                                         int width, int height) const;

    /*
     * row-major 网格的二次电子扩散可分离高斯代理。
     * 约定：dx_nm 是调用方传入的像素物理间距（nm），sigma_px =
     * electron_blur_nm / dx_nm；不传 dx_nm 则无法把 nm 转为像素，
     * 故本接口显式要求 dx_nm，不从网格推断（网格只携带索引，不含物理尺度）。
     *
     * 核半径 = min(ceil(3 * sigma_px), 16)：16 是教学用上限，避免大核；
     * 权重截断后归一到和为 1。边界采用钳制（clamp-to-edge），并采用
     * "每个源像素向钳制后的邻域分配权重"的散射写法，因此整幅图的总和
     * 严格守恒（归一化浮点误差内）；钳制边界处边缘像素会得到额外权重，
     * 分布形状在边界不再等同于无限域高斯。
     * sigma_px <= 0（含 electron_blur_nm = 0 或非法 dx_nm）时输出为输入的钳制拷贝。
     */
    std::vector<double> apply_electron_blur(const std::vector<double>& grid,
                                            int width, int height,
                                            double dx_nm) const;

    std::string metadata_json() const;

private:
    EuvStochasticParams params_;
};

#endif  // EUVLAB_CORE_SRC_PHYSICS_STOCHASTICS_H_
