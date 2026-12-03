#ifndef EUVLAB_CORE_SRC_PHYSICS_MASK_H_
#define EUVLAB_CORE_SRC_PHYSICS_MASK_H_

/*
 * PR1-06: 1D line/space binary thin mask, analytic Fourier-series diffraction
 * orders, and a sampled 2D complex field for the downstream imaging chain.
 *
 * 精度话术硬约束（逐字）：
 * 薄掩模近似在 13.5 nm EUV 下忽略吸收层相位与 3D 效应，是教学级（L0）模型，非工程级；M3D 效应不在本模型范围内（PR 后期另行评估）。
 *
 * 坐标约定（与 EuvGrid 冻结契约一致，PR1-01 任务卡 section 2）：
 *   - x_nm(i) = (i - (width - 1) / 2) * dx_nm, dx_nm = pitch_nm / width。
 *   - 网格恰好覆盖一个 pitch 周期，因此 FFT 频域 bin 直接对应衍射级次：
 *     bin k <-> order +k, bin (width-k) <-> order -k。
 *   - y 方向恒定（1D 图案），grid_height 仅为 2D 输出兼容。
 *
 * 掩模图样约定：每个周期内 x in [0, pitch-cd) 为透光区（振幅 1），
 * x in [pitch-cd, pitch) 为吸收区（振幅 t_abs）。该平移使 transmission_at_nm(0)=1
 * 且 x=0.75*pitch（50% 占空比）落在吸收区。
 */

#include "Vec.h"

#include <string>
#include <vector>

/*
 * assumption 来源等级说明（任务卡 section 2 五字段元数据在 metadata_json 输出）：
 * 下列字段均为教学量级 assumption，不是实测掩模，也不是工程级参数。
 */
struct EuvMaskParams {
    /* assumption: 1D 线/间距周期（教学量级）。用途：定义掩模周期与频率网格。 */
    double pitch_nm = 100.0;

    /* assumption: 吸收线宽（教学量级）。用途：决定占空比 f = cd/pitch。 */
    double cd_nm = 50.0;

    /* assumption: 2 的幂采样宽度。用途：x 方向采样数与 FFT 长度。 */
    int grid_width = 128;

    /* assumption: 2 的幂采样高度。用途：2D 输出兼容，y 方向恒定。 */
    int grid_height = 128;

    /* assumption: 吸收层引入的相位（默认 0=关闭）。用途：相位掩模扩展。 */
    double absorber_phase_rad = 0.0;

    /* assumption: 吸收区振幅透过率（二元理想为 0）。用途：吸收区复振幅。 */
    double absorber_transmission = 0.0;
};

/*
 * EuvThinMask —— 教学级 1D 二元薄掩模。
 *
 * 非法参数处理策略（本页面内钳制，不崩溃、不抛异常）：
 *   - pitch_nm <= 0 或非有限 -> 100.0（默认教学值）。
 *   - cd_nm <= 0、cd_nm >= pitch 或非有限 -> pitch/2（50% 占空比）。
 *   - grid_width / grid_height 非 2 的幂 -> 向下钳到最近的 2 的幂；
 *     <=0 -> 1；>1024 -> 1024（教学分配上限）。
 *   - absorber_transmission 非有限 -> 0，并钳到 [0,1]。
 *   - absorber_phase_rad 非有限 -> 0。
 * metadata_json() 报告的是钳制后的值，所有字段 source=assumption。
 */
class EuvThinMask {
public:
    struct DiffractionOrder {
        int order = 0;
        EuvComplex amplitude;
        double frequency_cycles_per_nm = 0.0;
    };

    explicit EuvThinMask(const EuvMaskParams& params);

    /* 1D 周期掩模在物理坐标 x_nm 处复振幅透过率的实部。 */
    double transmission_at_nm(double x_nm) const;

    /* 同一点复振幅透过率的相位：透光区 0，吸收区 absorber_phase_rad。 */
    double phase_at_nm(double x_nm) const;

    /* row-major 复振幅场，大小 grid_width * grid_height。 */
    std::vector<EuvComplex> field_grid() const;

    /* 解析傅里叶级数系数，返回 order = -max_order .. +max_order。 */
    std::vector<DiffractionOrder> diffraction_orders(int max_order) const;

    /* 采样间距 dx_nm = pitch_nm / grid_width，供成像链对齐频率网格。 */
    double dx_nm() const;

    /* 五字段元数据数组（key/value/unit/source/fidelity_level/ref）。 */
    std::string metadata_json() const;

    /* 钳制后的参数（供测试与上层读取）。 */
    const EuvMaskParams& params() const { return params_; }

private:
    EuvComplex transmission_complex_at_nm(double x_nm) const;
    bool is_absorber_at_nm(double x_nm) const;

    EuvMaskParams params_;
    EuvComplex absorber_amplitude_;
    double fill_factor_ = 0.5;
};

#endif  // EUVLAB_CORE_SRC_PHYSICS_MASK_H_
