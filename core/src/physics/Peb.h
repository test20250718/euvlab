#ifndef EUVLAB_CORE_SRC_PHYSICS_PEB_H_
#define EUVLAB_CORE_SRC_PHYSICS_PEB_H_

/*
 * PR2-03: post-exposure bake (PEB) diffusion (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 高斯 PEB 代理，非工程级；
 * 不含真实反应扩散 PDE 求解。
 * 本模块只做可分离高斯扩散代理与一阶饱和反应项；
 * 不含显影 / Mack / LER（PR2-04+），不产出"真值/可流片"结论。
 *
 * 输入：PR2-01 的酸浓度代理量（1 - M(D_eff)）网格，row-major。
 * 复用 EuvDillExposure::expose_grid 的输出约定；本卡不修改 Resist.*。
 * 复用 EuvConstants::fidelity_level 作为 metadata 的 fidelity_level。
 */

#include <string>
#include <vector>

/*
 * 来源等级说明：以下字段全部为 assumption（教学量级占位值，非实测胶材料参数、
 * 非工程级工艺配方）。逐字段标注物理意义与来源。
 */
struct EuvPebParams {
    /*
     * assumption: PEB 扩散长度，单位 nm，教学量级。
     * 来源量级：data/examples/params_v0.1.json 的
     *   resist.peb.diffusion_nm = 5.0（该条目无 ref 字段，按 assumption 处理）。
     * 模型约定：本代理取一维热方程格林函数的标准差，
     *   L_d = sqrt(2 * D * t) 且 sigma_nm = L_d（见 diffuse() 注释推导），
     *   因此 sigma_px = diffusion_nm / dx_nm。
     */
    double diffusion_nm = 5.0;

    /*
     * assumption: 简化反应项系数，无量纲（与 dt 相乘后无量纲），教学量级。
     * 物理含义：催化反应对酸的消耗速率代理；本模型用一阶饱和衰减
     *   m' = m / (1 + reaction_rate * dt * m)，
     *   reaction_rate 越大酸峰衰减越强；reaction_rate = 0 时关闭反应，纯扩散。
     * 不是真实酸催化/淬灭反应动力学参数。
     */
    double reaction_rate = 1.0;

    /*
     * assumption: 时间步长，教学归一化时间单位（使 reaction_rate * dt 无量纲），
     * 教学量级。物理含义：上述反应项一次显式更新所经过的归一化时间；
     * dt = 0 同样关闭反应项。不是真实 PEB 秒数。
     */
    double dt = 1.0;
};

/*
 * EuvPebDiffusion —— 教学级 L0 高斯 PEB 代理，非工程级；
 * 不含真实反应扩散 PDE 求解。
 *
 * 非法参数钳制策略（页面内钳制，不崩溃、不抛异常）：
 *   - diffusion_nm 非有限或 < 0 -> 0（关闭扩散，输出恒等拷贝）；
 *   - reaction_rate 非有限或 < 0 -> 0（关闭反应项）；
 *   - dt 非有限或 < 0 -> 0（关闭反应项）；
 *   - dx_nm 非有限或 <= 0 -> 无法把 nm 换算为像素，关闭扩散（恒等拷贝）；
 *   - 网格中非有限值 -> 0；输出非负、有限。
 */
class EuvPebDiffusion {
public:
    explicit EuvPebDiffusion(const EuvPebParams& params);

    /*
     * row-major 酸浓度网格的可分离高斯 PEB 扩散 + 一阶饱和反应。
     * 输出长度恒为 width * height；width <= 0 或 height <= 0 返回空向量；
     * 输入不足时缺项按 0 处理，多余项忽略。
     *
     * 扩散长度与高斯 sigma 的约定（自洽推导）：
     *   一维热方程 d m / d t = D d^2 m / d x^2 的格林函数为
     *     G(x) = exp(-x^2 / (4 D t)) / sqrt(4 pi D t)。
     *   与解析高斯 G(x) = exp(-x^2 / (2 sigma^2)) / (sqrt(2 pi) sigma)
     *   对比得 sigma^2 = 2 D t，即 sigma_nm = sqrt(2 D t) = L_d。
     *   本模型把 diffusion_nm 直接定义为 L_d，故 sigma_nm = diffusion_nm，
     *   sigma_px = diffusion_nm / dx_nm（不额外除以 sqrt(2)）。
     *
     * 核半径 = min(ceil(3 * sigma_px), 16)：3 sigma 截断，16 像素为教学上限，
     * 避免大核；截断后的离散权重归一到和为 1。
     * 边界用钳制（clamp-to-edge）的散射写法：每个源像素把权重分配到钳制后的
     * 邻域，因此总和严格守恒（浮点误差内），与 PR2-02 思路一致但本卡自行实现。
     * diffusion_nm = 0 或非法 dx_nm 时返回恒等拷贝（此路径不施加反应项，
 * 与"恒等拷贝"契约一致）；要在无扩散时仅施加反应，可传极小正 diffusion_nm。
     *
     * 反应项（reaction_rate > 0 且 dt > 0 时，在扩散后逐点施加一次）：
     *   m' = m / (1 + reaction_rate * dt * m)。
     * 含义：酸催化的消耗/饱和（不是放大）；m >= 0 时输出有限、非负，
     * 且不放大输入；对 m 单调增，dn'/dm = 1 / (1 + k m)^2 > 0。
     * reaction_rate = 0 或 dt = 0 时为纯扩散，总和守恒。
     */
    std::vector<double> diffuse(const std::vector<double>& acid_grid,
                                int width, int height,
                                double dx_nm) const;

    /*
     * 解析一维高斯核 G(x) = exp(-x^2 / (2 sigma^2)) / (sqrt(2 pi) sigma)，
     * 用于解析对照（不参与 diffuse 的离散核构造之外的其他用途）。
     * sigma <= 0 或非有限时返回 0：本代理以 0 表示"无展宽"；
     * 离散恒等映射由 diffuse() 在 sigma = 0 时直接返回拷贝实现。
     */
    double gaussian_1d(double x_nm, double sigma_nm) const;

    /* 三参数元数据数组（key/value/unit/source/fidelity_level/ref 六字段）。 */
    std::string metadata_json() const;

private:
    EuvPebParams params_;
};

#endif  // EUVLAB_CORE_SRC_PHYSICS_PEB_H_
