#ifndef EUVLAB_CORE_SRC_PHYSICS_RESIST_H_
#define EUVLAB_CORE_SRC_PHYSICS_RESIST_H_

/*
 * PR2-01: Dill ABC exposure (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 Dill 单层近似非工程级。
 * 本模块只做曝光阶段的光酸生成代理量与 Dill 吸收深度衰减；
 * 不含 PEB / 显影 / LER（PR2-03+），不产出"真值/可流片"结论。
 *
 * 输入强度约定：来自 EuvImaging 的归一化 aerial image，I in [0,1]。
 * 复用 EuvConstants::fidelity_level 作为 metadata 的 fidelity_level；
 * 剂量换算复用 EuvConstants::dose_mJ_cm2_to_J_m2，不在本模块重复定义换算因子。
 */

#include "Constants.h"

#include <string>
#include <vector>

/*
 * 来源等级说明：以下字段全部为 assumption（教学量级占位值，非实测胶材料参数、
 * 非工程级工艺配方）。逐字段标注物理意义与单位。
 */
struct EuvDillParams {
    /*
     * assumption: Dill A，光敏剂（photoactive compound）漂白系数，教学量级 1/nm。
     * 来源量级：data/examples/params_v0.1.json 的 resist.dill_a = 0.001 1/nm。
     * 物理意义：已漂白光敏剂对吸收的贡献系数；本模块只在深度衰减 I(z) 中以
     *   (A * M + B) 的形式使用，单层近似固定 M = 1（初值）。
     */
    double A = 0.001;

    /*
     * assumption: Dill B，胶基底/聚合物等非光敏吸收系数，教学量级 1/nm。
     * 物理意义：与光敏剂状态无关的基底吸收项；与 A 共同决定 I(z) 的指数衰减。
     */
    double B = 0.05;

    /*
     * assumption: Dill C，曝光速率系数，单位 cm^2/mJ。
     * 物理意义：dM/dt = -C * I * M 中的比例系数；C 与剂量 D[mJ/cm^2] 相乘
     *   得到无量纲曝光量 C * D，再乘归一化强度 I 得到酸生成的指数。
     * 单位核对（复用 EuvConstants，不新增换算因子）：
     *   [C] [cm^2/mJ] * [D] [mJ/cm^2] = 1；
     *   SI 侧为 C * EuvConstants::cm2_to_m2 / EuvConstants::mJ_to_J
     *   乘 EuvConstants::dose_mJ_cm2_to_J_m2(D)，两者数值相同。
     */
    double C = 0.02;

    /*
     * assumption: 光刻胶厚度，单位 nm，教学量级占位值。
     * 物理意义：胶层总厚度；本卡的查询函数按调用者传入的 depth_nm 计算，
     *   不自动截断到该厚度，也不包含显影后的轮廓信息。
     */
    double thickness_nm = 30.0;

    /*
     * assumption: 曝光剂量，单位 mJ/cm^2，教学量级占位值。
     * 物理意义：D = I * t 的剂量端输入；与 C 的单位匹配见上方 C 字段注释。
     * 复用 EuvConstants::dose_mJ_cm2_to_J_m2 可做 SI 单位核对。
     */
    double dose_mJ_cm2 = 30.0;
};

/*
 * EuvDillExposure —— 教学级（L0）Dill 单层曝光模型，非工程级。
 *
 * 非法参数钳制策略（页面内钳制，不崩溃、不抛异常）：
 *   - A / B 非有限或 < 0 -> 0（等效关闭该项吸收）；
 *   - C 非有限或 <= 0 -> 默认值 0.02（指数模型要求 C > 0）；
 *   - thickness_nm 非有限或 <= 0 -> 默认值 30 nm；
 *   - dose_mJ_cm2 非有限或 < 0 -> 0（无曝光）；
 *   - 查询入参 intensity 非有限或 < 0 -> 0；depth_nm 非有限或 < 0 -> 0。
 *   - 输入强度按 [0,1] 约定使用；为保持 I(z=0)=I0 的恒等边界，
 *     不额外上钳强度，超出 [0,1] 的有限输入按原值参与计算。
 */
class EuvDillExposure {
public:
    explicit EuvDillExposure(const EuvDillParams& params);

    /*
     * 教学级光酸生成代理量 = 1 - M(D_eff)，不是真实化学浓度。
     *
     * 采用公式：明确的单层近似（不采用含 A 反馈的完整联立解析解）。
     *   曝光速率：dM/dt = -C * I * M，M(0) = 1；
     *   剂量定义：D = I * t；
     *   代入得  ：dM/D = -C * M  =>  M(D) = exp(-C * I * D)；
     *   酸代理量：1 - M(D) = 1 - exp(-C * I * D)。
     * 深度项不是联立求解 dI/dz = -(A*M + B) * I，而是先取 M = 1（曝光前初值）
     * 计算 I(z)，再用 I(z) 作为有效强度代入单层公式，即 D_eff = I(z) * D。
     * 因此本函数返回 1 - exp(-C * I(z) * D)，描述教学量级的曝光趋势，
     * 不描述光敏剂消耗对吸收的动态反馈。
     */
    double acid_concentration(double intensity, double depth_nm) const;

    /*
     * Dill 吸收的深度衰减：I(z) = I0 * exp(-(A * M + B) * z)。
     * M 取曝光前初值 1（不是曝光后平均值），故指数系数为 A + B；
     * 这是与 acid_concentration 一致的同一单层近似。
     * z = 0 精确返回 I0；z >= 0 时单调不增；A = B = 0 时全程返回 I0。
     */
    double intensity_at_depth(double intensity0, double depth_nm) const;

    /*
     * 对 aerial image 强度网格逐点求酸浓度，row-major 返回。
     * 输出长度恒为 width * height；输入不足时缺项按 0 强度处理（酸浓度为 0），
     * 输入超出时忽略多余项；width <= 0 或 height <= 0 返回空向量。
     */
    std::vector<double> expose_grid(const std::vector<double>& intensity_grid,
                                    int width, int height,
                                    double depth_nm) const;

    /* 五参数元数据数组（key/value/unit/source/fidelity_level/ref 六字段）。 */
    std::string metadata_json() const;

private:
    EuvDillParams params_;
};

#endif  // EUVLAB_CORE_SRC_PHYSICS_RESIST_H_
