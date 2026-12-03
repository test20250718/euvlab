#ifndef EUVLAB_CORE_SRC_PHYSICS_PUPIL_H_
#define EUVLAB_CORE_SRC_PHYSICS_PUPIL_H_

/*
 * PR1-07: 光瞳截止与基础像差（教学级 L0）。
 *
 * 精度话术硬约束（逐字）：
 * 本卡为教学级（L0）几何光瞳与基础像差模型，非工程级；不产出"真值/可流片"结论，
 * 不含 Hopkins/SOCS 成像（PR1-08）。所有结果在 metadata_json() 中带 fidelity_level。
 *
 * 坐标约定：与 EuvIllumination（PR1-05）的归一化光瞳约定一致——光瞳半径为 1、
 * 原点在中心；对外暴露的频率 (fx, fy) 为物理频率 cycles/nm（与 EuvMask
 * 衍射级次 f = m / pitch 同单位）。归一化光瞳半径 rho = r / fc = r * lambda / NA，
 * 其中 r = sqrt(fx^2 + fy^2)，fc = NA / lambda 为相干截止频率。
 */

#include "Vec.h"

#include <string>
#include <vector>

/*
 * 来源等级说明：以下全部字段均为教学量级 assumption（非实测光学参数、非工程级），
 * 逐字段标注用途；metadata_json() 输出钳制后的值并逐项带五字段元数据。
 */
struct EuvPupilParams {
    /* assumption: 数值孔径，literature 量级的占位值（约 0.33），非实测投影光学参数。用途：决定相干截止频率 fc = na / wavelength_nm 与归一化半径 rho = f * lambda / na。 */
    double na = 0.33;

    /* assumption: 物理离焦深度（nm），教学量级占位值，默认 0 = 关闭。用途：defocus_phase_rad() 中的离焦相位 phi = pi * lambda * defocus_nm * f^2。 */
    double defocus_nm = 0.0;

    /* assumption: Zernike 离焦系数（单位：波长 RMS），教学量级占位值，默认 0 = 关闭。用途：aberration_phase_rad() 中乘 Noll(1-based) 项 Z4。 */
    double zernike_defocus = 0.0;

    /* assumption: Zernike 像散系数（单位：波长 RMS），教学量级占位值，默认 0 = 关闭。用途：乘 Noll(1-based) 项 Z5 = sqrt(6) * rho^2 * cos(2*theta)（轴向固定，sin 正交项 Z6 不使用）。 */
    double zernike_astig = 0.0;

    /* assumption: Zernike 球差系数（单位：波长 RMS），教学量级占位值，默认 0 = 关闭。用途：乘 Noll(1-based) 项 Z11 = sqrt(5) * (6*rho^4 - 6*rho^2 + 1)。 */
    double zernike_sphere = 0.0;

    /* assumption: 2 的幂频率网格宽度（冻结契约 section 2），教学量级占位值。用途：pupil_grid() 的 x 方向频率采样数。 */
    int grid_width = 64;

    /* assumption: 2 的幂频率网格高度（冻结契约 section 2），教学量级占位值。用途：pupil_grid() 的 y 方向频率采样数。 */
    int grid_height = 64;
};

/*
 * EuvPupil —— 教学级（L0）几何光瞳与基础像差模型，非工程级。
 *
 * 非法参数钳制策略（页面内钳制，不崩溃、不抛异常；metadata_json() 报告钳制后的值）：
 *   - na <= 0、na >= 1 或非有限 -> 0.33（默认教学值）。0 < na < 1 是几何光瞳
 *     可用的唯一区间；超界时 NA 改回默认值，fc = na / lambda 仍有限且 > 0。
 *   - grid_width / grid_height 非 2 的幂 -> 向下钳到最近的 2 的幂（63 -> 32）；
 *     <= 0 -> 1；> 1024 -> 1024（教学分配上限）。
 *   - defocus_nm、zernike_defocus、zernike_astig、zernike_sphere 非有限 -> 0。
 *   - 非有限查询频率：passes_frequency() 返回 false，两个相位函数返回 0。
 */
class EuvPupil {
public:
    explicit EuvPupil(const EuvPupilParams& params);

    /*
     * 相干照明截止频率 fc = na / wavelength_nm（cycles/nm）。
     * 非相干照明的截止为 2 * na / lambda；本卡返回相干截止，
     * 供成像链按照明形状自行组合（不在此处假设照明条件）。na 翻倍则 fc 翻倍。
     */
    double cutoff_frequency_cycles_per_nm() const;

    /* 频率是否在通带内：fx^2 + fy^2 <= fc^2（含边界）。 */
    bool passes_frequency(double fx, double fy) const;

    /* 离焦引入的相位（rad）；解析式与 rho 归一化写法的系数核对见 .cpp。 */
    double defocus_phase_rad(double fx, double fy) const;

    /* Zernike 离焦/像散/球差之和（rad）；rho > 1 返回 0。 */
    double aberration_phase_rad(double fx, double fy) const;

    /* row-major 复光瞳透过率；频率网格，bin 对应物理频率 cycles/nm。 */
    std::vector<EuvComplex> pupil_grid() const;

    /* 六字段元数据数组（key/value/unit/source/fidelity_level/ref）。 */
    std::string metadata_json() const;

    /* 钳制后的参数（供测试与上层读取）。 */
    const EuvPupilParams& params() const { return params_; }

private:
    EuvPupilParams params_;
    double cutoff_ = 0.0;
};

#endif  // EUVLAB_CORE_SRC_PHYSICS_PUPIL_H_
