#ifndef EUVLAB_CORE_SRC_API_COMMANDS_SWEEP_H_
#define EUVLAB_CORE_SRC_API_COMMANDS_SWEEP_H_

/*
 * PR2-07: Bossung process window - dose/defocus sweep (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 全链扫描，非工程级；不产出"真值/可流片"结论。
 * 本模块只提供可被 Session 调用的 C++ 类，不注册任何 euv_exec 命令
 * （命令接入由架构师在另一个动作里完成）。
 *
 * 每个格点独立、可复现：固定输入参数时 CD 逐点相同；网格内各格点互不依赖，
 * 不使用随机数、不保留跨调用状态。每个格点都重新构造 EuvAerialImage
 * （以当前 defocus 构造 Pupil），再依次走曝光/PEB/显影/CD 提取。
 */

#include "Develop.h"
#include "Imaging.h"
#include "Metrics.h"
#include "Peb.h"
#include "Resist.h"

#include <vector>

/*
 * 扫描网格。以下全部是教学量级 assumption（非实测工艺配方、非工程级）：
 *   - doses_mJ_cm2 默认 {24,27,30,33,36} mJ/cm^2；
 *   - defocus_nm 默认 {-100,-50,0,50,100} nm；
 *   - target_cd_nm 默认 50 nm（与 PR1/PR2 的 1:1 光栅目标一致）；
 *   - row 默认 32（1D 图案 y 方向恒定，取中间行；越界时钳到 [0,height-1]）。
 */
struct EuvSweepGrid {
    std::vector<double> doses_mJ_cm2{24.0, 27.0, 30.0, 33.0, 36.0};
    std::vector<double> defocus_nm{-100.0, -50.0, 0.0, 50.0, 100.0};
    double target_cd_nm = 50.0;
    int row = 32;
};

/*
 * 扫描结果。cd_nm 采用 row-major 排列，索引严格为
 *   index = defocus_index * dose_count + dose_index
 * 即外层是离焦、内层是剂量；cell (dose_index, defocus_index) 的 CD 单位 nm。
 * 空 dose/defocus 网格或含非有限网格值时 valid=false 且 cd_nm 为空。
 */
struct EuvSweepResult {
    std::vector<double> cd_nm;
    int dose_count = 0;
    int defocus_count = 0;
    bool valid = false;
};

/*
 * 扫描用的下游胶/量测参数，全部为教学量级 assumption，非实测胶材料参数、
 * 非工程级工艺配方。与 physics 模块默认值不同的两项及其原因：
 *   - dill.C = 0.5 cm^2/mJ：PR2-01 默认 0.02 在本 24~36 mJ/cm^2 网格上产生的
 *     酸代理量不足以让 Mack 剩余胶厚穿越显影阈值（会得到全 0 CD）；
 *   - peb.reaction_rate = 0.02：PR2-03 默认 1.0 的一阶饱和反应把酸峰压到约 0.5，
 *     低于显影阈值所需酸度，故取教学可见的小反应系数；
 *   - develop.threshold = 0.7（归一化）：h = exp(-m^n/(1+m^n)) >= exp(-1)
 *     = 0.368，物理上默认 0.3 的阈值永远无法穿越，故取教学可见的 0.7。
 * 这些数值是本教学链的数值设定，不声明任何真实工艺对应关系。
 */
struct EuvSweepPhysicsParams {
    EuvDillParams dill;
    EuvPebParams peb;
    EuvDevelopParams develop;
    EuvMetricsParams metrics;

    /* assumption: 显影阈值（归一化剩余胶厚），显式传给 EuvMetrics::cd_from_thickness。 */
    double resist_threshold = 0.7;

    /* assumption: 曝光深度（nm），0 表示取胶层顶面 I(z=0)=I0。 */
    double exposure_depth_nm = 0.0;

    EuvSweepPhysicsParams() {
        dill.C = 0.5;               /* 见上方 C 取值说明（教学量级 assumption） */
        peb.reaction_rate = 0.02;   /* 见上方反应系数取值说明 */
        develop.threshold = 0.7;    /* 见上方 threshold 取值说明 */
    }
};

/*
 * EuvProcessSweep —— 教学级 L0 全链扫描，非工程级。
 *
 * 构造器接收成像链必要参数（掩模/照明/光瞳/统一成像网格），
 * 下游胶与量测参数用 EuvSweepPhysicsParams 承载，第二个构造器可覆盖。
 * 默认组合（C=0.5 cm^2/mJ、PEB reaction_rate=0.02、threshold=0.7）经全链
 * 实测得到 3x3 网格 CD 约 50~74 nm：固定 dose 时最佳离焦附近 CD 最接近
 * 50 nm，离焦两端单调增大且左右对称（红线第 6 条，无数值伪影）。
 * 构造器不读取任何全局状态、不做文件 IO。
 */
class EuvProcessSweep {
public:
    EuvProcessSweep(const EuvMaskParams& mask,
                    const EuvIlluminationParams& illumination,
                    const EuvPupilParams& pupil,
                    const EuvImagingParams& imaging);

    EuvProcessSweep(const EuvMaskParams& mask,
                    const EuvIlluminationParams& illumination,
                    const EuvPupilParams& pupil,
                    const EuvImagingParams& imaging,
                    const EuvSweepPhysicsParams& physics);

    /*
     * 对网格中每个 (dose, defocus) 走完整链：
     *   a) EuvAerialImage（Pupil.defocus_nm = 当前离焦）-> intensity_nm()；
     *   b) 取中间行（1D 图案）并按掩模几何做固定半周期循环平移，
     *      使透光区中心对齐网格中心，便于 cd_from_profile 的中心锚定稳定选中同一条线；
     *      平移量只由掩模参数与网格间距决定，与 dose/defocus 无关（不引入伪影）；
     *   c) EuvDillExposure::expose_grid（当前 dose）-> 酸网格；
     *   d) EuvPebDiffusion::diffuse -> 扩散后酸；
     *   e) EuvDevelopment::develop_grid -> 剩余胶厚；
     *   f) EuvMetrics::cd_from_thickness -> CD(nm)。
     * 单行以 width x 1 网格贯穿 c)~e)，物理上等价于 1D 图案的横向 PEB。
     */
    EuvSweepResult run(const EuvSweepGrid& grid) const;

private:
    EuvMaskParams mask_;
    EuvIlluminationParams illumination_;
    EuvPupilParams pupil_;
    EuvImagingParams imaging_;
    EuvSweepPhysicsParams physics_;
};

#endif  // EUVLAB_CORE_SRC_API_COMMANDS_SWEEP_H_
