#ifndef EUVLAB_CORE_SRC_PHYSICS_METROLOGY_H_
#define EUVLAB_CORE_SRC_PHYSICS_METROLOGY_H_

/*
 * PR2-05: LER/LWR statistics (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 LER/LWR 统计（合成边缘 + 简单统计量），非工程级；
 * 真实 CD-SEM 量测与频谱分析不在范围。
 *
 * 本模块只做合成边缘扰动、残差 3sigma、简化自相关长度与移动平均差带通；
 * 不含 NILS/EPE/CD 指标链（PR2-06）与 Bossung（PR2-07），
 * 不产出"真值/可流片"结论。
 *
 * 随机性全部复用 EuvPhotonStats::sample_poisson（PR1-04 自研固定种子 PRNG），
 * 本模块不另写 PRNG、不使用 random_device / 时钟 / 全局状态。
 * 复用 EuvConstants::fidelity_level 作为 metadata 的 fidelity_level。
 */

#include <cstdint>
#include <string>
#include <vector>

/*
 * 来源等级：四个字段全部为 assumption（教学量级占位值，非实测 CD-SEM/工艺参数）。
 * 逐字段标注物理意义、来源量级与进入公式的方式。
 */
struct EuvMetrologyParams {
    /*
     * assumption: 固定默认种子，教学可复现性占位值。
     * 作用：与采样索引一起传给 EuvPhotonStats::sample_poisson，
     *   同参数逐点可复现；无墙钟熵。
     * seed 为 uint32_t，任意位模式均合法，不钳制。
     */
    std::uint32_t seed = 12345u;

    /*
     * assumption: 沿边缘的采样间距，单位 nm，教学量级（相对 20 nm 相关长度）。
     * 作用：dx_nm 默认值、AR(1) 相关系数 rho = exp(-edge_sample_nm /
     *   correlation_length_nm) 的离散步长、带通窗口的 nm->样本换算。
     * 非法值钳制：非有限或 <= 0 -> 2.0。
     */
    double edge_sample_nm = 2.0;

    /*
     * assumption: 边缘粗糙度相关长度，单位 nm，教学量级占位值。
     * 作用：一阶自回归 AR(1) 的相关长度，rho = exp(-Delta_x / L_c)；
     *   不是实测 CD-SEM 相关长度，也不拟合任何真实工艺数据。
     * 非法值钳制：非有限或 <= 0 -> 20.0。
     */
    double correlation_length_nm = 20.0;

    /*
     * assumption: 归一化 LER 幅度，单位 nm，教学量级占位值。
     * 作用：参考剂量 30 mJ/cm^2 下的边缘残差标准差；
     *   其余剂量按 sqrt(30 / dose) 缩放，体现泊松相对噪声 1/sqrt(N)。
     * 非法值钳制：非有限或 < 0 -> 1.0（0 合法，表示无扰动）。
     */
    double ler_amplitude_nm = 1.0;

    /* 四参数元数据数组（key/value/unit/source/fidelity_level/ref 六字段）。 */
    std::string metadata_json() const;
};

/*
 * EuvLineEdgeRoughness —— 教学级 L0 LER/LWR 统计（合成边缘 + 简单统计量），
 * 非工程级；真实 CD-SEM 量测与频谱分析不在范围。
 *
 * 非法参数钳制策略（页面内钳制，不崩溃、不抛异常；详见各字段注释）：
 *   - seed 任意 uint32_t 位模式均合法，不钳制；
 *   - edge_sample_nm 非有限或 <= 0 -> 2.0；
 *   - correlation_length_nm 非有限或 <= 0 -> 20.0；
 *   - ler_amplitude_nm 非有限或 < 0 -> 1.0；
 *   - synthetic_edge 的 n_points <= 0 -> 空向量；dose 非有限或 <= 0 -> 全零有限序列；
 *   - measure 的 dx_nm 非有限或 <= 0 -> 相关长度返回 0，LER/LWR 仍按位置残差计算；
 *   - measure 的非有限边缘位置按 0 处理；bandpass 非法参数返回原序列。
 * 所有输出有限。
 */
class EuvLineEdgeRoughness {
public:
    struct LerStats {
        double ler_3sigma_nm = 0.0;
        double lwr_3sigma_nm = 0.0;
        double correlation_length_nm = 0.0;
        int sample_count = 0;
    };

    explicit EuvLineEdgeRoughness(const EuvMetrologyParams& params);

    /*
     * 合成边缘位置序列（单位 nm，围绕名义直线 x=0 的横向扰动，教学用）。
     *
     * 算法（固定种子 + 索引派生，无 random_device/时钟）：
     *   1) 参考光子数 lambda_ref = photons_per_unit(1000) * reference_dose(30)
     *      = 30000； photons_per_unit 与 reference_dose 均为 assumption，
     *      与 PR2-02 EuvStochasticParams::photons_per_unit 及 PR1-04 默认剂量同量级。
     *   2) i 点计数 n_i = EuvPhotonStats::sample_poisson(lambda_ref, seed, i)；
     *      计数序列减均值、除总体标准差，得到零均值单位方差白序列。
     *   3) 有色化：一阶自回归 AR(1)，rho = exp(-edge_sample_nm /
     *      correlation_length_nm)，w_0 = z_0，
     *      w_i = rho*w_{i-1} + sqrt(1-rho^2)*z_i；
     *      再归一化到零均值单位方差，使幅度参数可解释。
     *   4) 剂量缩放：scale = ler_amplitude_nm * sqrt(reference_dose / dose)。
     *      因为相对泊松噪声 ∝ 1/sqrt(N) 且 N ∝ dose，剂量增大 -> 边缘扰动下降；
     *      这是红线第 4 条的物理基础，不是实测 LER(dose) 曲线。
     *
     * n_points <= 0 返回空向量；dose 非有限或 <= 0 返回全零有限序列。
     */
    std::vector<double> synthetic_edge(int n_points, double dose_mJ_cm2) const;

    /*
     * 边缘残差统计：先减样本均值，再取总体标准差 sigma（除以 n）。
     *   LER 3sigma = 3 * sigma。
     *   LWR 3sigma = 3 * sqrt(2) * sigma：假设左右两侧边缘独立同分布，
     *   两侧差值方差 = sigma^2 + sigma^2 = 2*sigma^2；本接口输入单侧边缘，
     *   用该换算给出成对线宽粗糙度的教学估计。
     *
     * 相关长度：用残差自相关函数 ACF(k) 找首次降到 1/e 的滞后 k，
     *   在 k-1 与 k 之间线性插值，乘以 dx_nm 得到 nm 值。
     * 样本不足（少于 8 点）、dx_nm 非法、能量为 0 或直到最大滞后
     *   （n/2）都未降到 1/e 时，相关长度返回 0；不再外推。
     *
     * sample_count = edge_positions_nm.size()（超过 int 上限时钳到 INT_MAX）。
     */
    LerStats measure(const std::vector<double>& edge_positions_nm,
                     double dx_nm) const;

    /*
     * 简化带通：移动平均差（粗尺度均值 - 细尺度均值）并显式去均值。
     *   细窗口半宽 ~ lambda_min/(2*dx)，粗窗口半宽 ~ lambda_max/(2*dx)，
     *   边界采用钳制；慢于粗窗口的长波被两项同时保留而相消，
     *   快于细窗口的短波被两项同时平均掉，中间波段留下。
     *   这只是近似带通，不是真实 FFT 滤波，也不是 CD-SEM 频谱分析。
     *   lambda_min == lambda_max、非有限/非正值、dx_nm 非法或 n < 3
     *   均返回原序列（逐点一致）。
     */
    std::vector<double> bandpass(const std::vector<double>& edge,
                                 double dx_nm, double lambda_min_nm,
                                 double lambda_max_nm) const;

    std::string metadata_json() const;

private:
    EuvMetrologyParams params_;
};

#endif  // EUVLAB_CORE_SRC_PHYSICS_METROLOGY_H_
