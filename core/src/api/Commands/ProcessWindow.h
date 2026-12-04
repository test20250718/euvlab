#ifndef EUVLAB_CORE_SRC_API_COMMANDS_PROCESS_WINDOW_H_
#define EUVLAB_CORE_SRC_API_COMMANDS_PROCESS_WINDOW_H_

/*
 * PR2-07: Bossung process window extraction (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 工艺窗口提取，非工程级；
 * DoF/EL 定义与提取算法是教学简化，不是工业标准（无曝光纬度联合判据、
 * 无 EPE/套刻约束、无工艺角统计），不产出"真值/可流片"结论。
 */

#include "Sweep.h"

#include <string>

/*
 * 工艺窗口结果。单位：dof_nm 为 nm，el_percent 为百分比，
 * best_dose 为 mJ/cm^2，best_focus 为 nm。无合格格点时 valid=false，
 * 其余字段全部为 0（有限）。
 *
 * DoF（焦深）教学定义：固定 dose，CD 落在 target±tolerance 的连续离焦区间
 * 宽度；所有 dose 中取最大。EL（曝光宽容度）教学定义：固定 defocus，
 * CD 落在容差带内的连续 dose 区间宽度 / 该区间中心 dose × 100%；
 * 所有 defocus 中取最大。
 */
struct EuvProcessWindowResult {
    double dof_nm = 0.0;
    double el_percent = 0.0;
    double best_dose = 0.0;
    double best_focus = 0.0;
    bool valid = false;
};

/*
 * EuvProcessWindowExtractor —— 教学级 L0 Bossung/工艺窗口提取，非工程级。
 *
 * 构造器接收扫描网格 EuvSweepGrid（取 dose/defocus 轴坐标与 target_cd），
 * tolerance_nm 单独作为构造参数（教学量级，默认 target_cd 的 ±10%）；
 * 非法/非正容差回退到该默认值。构造器保存网格副本，不持有引用。
 */
class EuvProcessWindowExtractor {
public:
    explicit EuvProcessWindowExtractor(const EuvSweepGrid& grid,
                                       double tolerance_nm = -1.0);

    /*
     * 从 CD 网格提取 DoF/EL/best_dose/best_focus。
     * 提取算法（教学简化）：
     *   - 容差内格点用 dev = |CD - target| <= tolerance 判定；
     *   - 每个连续区间用区间外相邻点的 dev 做线性插值细化边界（亚像素/亚格点），
     *     插值因子钳到 [0,1]，避免外推导致伪大窗口；
     *   - 取所有行/列中最大宽度作为 DoF/EL；
     *   - best_dose/best_focus 先取 dev 最小的格点，再用相邻三点抛物线
     *     插值细化（分母非正或非法时退化为格点值），并钳回输入网格范围。
     * 无合格格点、尺寸不匹配或含非有限值时返回 valid=false、其余为 0。
     */
    EuvProcessWindowResult extract(const EuvSweepResult& sweep) const;

    /*
     * 导出 Bossung CSV：前 2 行以 '#' 注释写目标 CD、容差与 fidelity_level，
     * 第 3 行表头为 defocus_nm,dose_1,dose_2,...；随后每离焦一行，
     * 单元格是 CD(nm)。行列数严格等于 defocus_count 与 dose_count+1，
     * 注释行之外每行都可用逗号 split 后逐格 std::stod 解析。
     */
    std::string to_csv(const EuvSweepResult& sweep) const;

private:
    EuvSweepGrid grid_;
    double tolerance_nm_ = 0.0;
    double target_cd_nm_ = 50.0;
};

#endif  // EUVLAB_CORE_SRC_API_COMMANDS_PROCESS_WINDOW_H_
