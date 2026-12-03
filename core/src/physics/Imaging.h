#ifndef EUVLAB_CORE_SRC_PHYSICS_IMAGING_H_
#define EUVLAB_CORE_SRC_PHYSICS_IMAGING_H_

/*
 * PR1-08: scalar Hopkins imaging by direct incoherent summation over source
 * points (teaching-grade L0). 教学级（L0）薄掩模 + 标量 Hopkins 成像模型，
 * 非工程级；不产出"真值/可流片"结论，不含光刻胶/显影/CD extraction（PR2）。
 *
 * 实现路线（光源点积分式 Hopkins，不做特征值分解）：
 *   I(x,y) = sum_s w_s * | FFT^{-1}[ M(f) * P(f - s) ] (x,y) |^2
 *   M(f) 为掩模场 FFT 正变换频谱；s 为光源采样点映射后的物理照明频率偏移；
 *   w_s 为 EuvIllumination::sampled_grid() 的归一化强度权重（sum=1）；
 *   P(f-s) 为光瞳在偏移频率处的复透过率（通带判定 + 离焦/像差相位）。
 * 这就是把扩展光源分解为非相干点光源叠加，每个点光源走相干成像：
 *   TCC(f1,f2) = sum_s w_s P(f1-s) P*(f2-s)，
 *   SOCS 是对 TCC 做特征值分解后的核；本实现直接对光源求和，
 *   与 TCC/SOCS 数学等价，但不做特征分解，也不调用任何外部成像/光学库。
 *
 * 频率网格对齐（关键契约，与 PR1-02 / PR1-06 / PR1-05 / PR1-07 对齐）：
 *   - 掩模场 field_grid() 为 grid_width x grid_height 复振幅，采样间距
 *     dx_nm = mask.dx_nm() = pitch / grid_width，空间跨度恰为一个 pitch。
 *   - 正变换采用 EuvFft 冻结约定：exp(-2*pi*i*k*n/N)，逆变换 exp(+...) / N。
 *   - FFT bin -> 物理频率（cycles/nm）映射：
 *       kx_signed = kx < width/2 ? kx : kx - width，
 *       fx = kx_signed / (width * dx_nm)；
 *       ky_signed 同理，fy = ky_signed / (height * dx_nm)。
 *     1D 掩模在 y 方向恒定，取 dy_nm = dx_nm（y 仅用于 2D 输出兼容）。
 *   - 光源 sampled_grid() 是归一化光瞳坐标 (sx,sy) in [-1,1)^2，
 *     采样中心约定 sx = (x+0.5)/width*2-1；映射到物理照明频率偏移：
 *       s_phys_x = sx * fc, s_phys_y = sy * fc,
 *       fc = pupil.cutoff_frequency_cycles_per_nm() = NA / lambda。
 *     归一化光瞳半径 1 对应相干截止频率 fc（注释冻结此约定）。
 *   - 对每个掩模频率 bin：fl = (fx - s_phys_x, fy - s_phys_y)；
 *     passes_frequency(fl) 判定通带，通带内 P = exp(i*(defocus+aberration))，
 *     通带外 P = 0。
 *   - 采样数一致性：mask / illumination / pupil 的 grid_width/grid_height
 *     可能与本卡统一网格不同；构造时以 EuvImagingParams 的统一网格为准，
 *     覆盖三个参数结构的网格后再构造三个模块，保证尺寸严格一致。
 *
 * 强度归一化约定：
 *   clear-mask reference：用同一光源/光瞳对全透光掩模计算参考强度
 *     I_clear = sum_s w_s * |P(-s)|^2（通带内 |P|=1），
 *   成像结果除以 I_clear 后乘 dose_scale 并钳到 [0,1]。
 *   这样 sigma/聚焦切换只改变成像形状，不改变剂量基准；
 *   空光源或全频率被挡时 I_clear=0，输出全 0（不产生 NaN）。
 */

#include "Illumination.h"
#include "Mask.h"
#include "Pupil.h"

#include <string>
#include <vector>

/*
 * 来源等级说明（任务卡 section 2 五字段元数据在 metadata_json 输出）：
 * 下列字段都是教学量级 assumption，不是实测光学/掩模/光源参数，
 * 也不是工程级仿真配置。fidelity_level 取 EuvConstants::fidelity_level。
 */
struct EuvImagingParams {
    /* assumption: 统一成像网格宽度（2 的幂，默认 64）；用途：mask/illum/pupil 的共同采样数与 FFT 长度。 */
    int grid_width = 64;

    /* assumption: 统一成像网格高度（2 的幂，默认 64）；用途：2D 网格与 FFT 长度。 */
    int grid_height = 64;

    /* assumption: 剂量缩放（无量纲，默认 1）；用途：仅缩放归一化 aerial image 强度，不进入 NILS 归一化以外的任何 PR2 量测链。 */
    double dose_scale = 1.0;
};

/*
 * EuvAerialImage —— 教学级（L0）标量 Hopkins 空间域 aerial image。
 *
 * 构造方式（本类采用唯一入口，不另设 compute 静态方法）：
 *   explicit EuvAerialImage(mask, illum, pupil, imaging)
 * 构造即完成频谱、光源求和与归一化；之后所有查询均为只读。
 *
 * 非法参数钳制策略（页面内钳制，不崩溃、不抛异常）：
 *   - imaging 网格 <=0 -> 1，>1024 -> 1024，非 2 的幂向下钳（63->32）；
 *   - dose_scale 非有限 -> 1，负数 -> 0；最终强度钳到 [0,1]。
 *   底层 Mask/Illumination/Pupil 沿用各自页面的钳制策略。
 */
class EuvAerialImage {
public:
    EuvAerialImage(const EuvMaskParams& mask_params,
                   const EuvIlluminationParams& illumination_params,
                   const EuvPupilParams& pupil_params,
                   const EuvImagingParams& imaging_params);

    /* row-major 空间域强度，I(x,y) >= 0，归一化到 [0,1]。 */
    std::vector<double> intensity_nm() const { return intensity_; }

    /* 镜像统一成像网格（与掩模参数被覆盖后的网格一致）。 */
    int width() const { return width_; }
    int height() const { return height_; }
    double dx_nm() const { return dx_nm_; }

    /*
     * NILS = (CD / threshold) * |dI/dx| at I=threshold。
     * 沿指定行（1D 图案取中间行）寻找强度穿越 threshold 的边缘，
     * 中心差分（周期边界）算局部斜率；取所有穿越点中斜率最大者。
     * CD 采用掩模 target cd（mask.params().cd_nm），而非穿越点间距：
     * 1D 图案的目标 CD 是冻结输入，穿越点间距易受离散采样/半像素偏移影响。
     * 找不到穿越点、threshold 非法或权限不足的参数返回 0。
     */
    double nils(double threshold, int row) const;

    /* 六字段元数据数组（key/value/unit/source/fidelity_level/ref）。 */
    std::string metadata_json() const;

private:
    EuvImagingParams params_;
    int width_ = 0;
    int height_ = 0;
    double dx_nm_ = 0.0;
    double target_cd_nm_ = 0.0;
    std::vector<double> intensity_;
};

#endif  // EUVLAB_CORE_SRC_PHYSICS_IMAGING_H_
