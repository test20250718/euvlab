#ifndef EUVLAB_CORE_SRC_PHYSICS_METRICS_H_
#define EUVLAB_CORE_SRC_PHYSICS_METRICS_H_

/*
 * PR2-06: NILS / EPE / CD metric extraction (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 指标提取，非工程级；不确定带为占位值，非真实量测统计。
 *
 * 本卡只从既有成像层（PR1-08）的一行 aerial image 与显影层（PR2-04）的一行
 * 剩余胶厚剖面提取三个教学指标：NILS（归一化图像对数斜率）、CD（阈值穿越
 * 线宽）、EPE（CD 误差 = 实测 CD - 目标 CD）。不做 Bossung/工艺窗口（PR2-07），
 * 不做 CLI 全链（PR2-10），不触碰任何既有模块。
 *
 * 关键契约：所有 EuvMetricValue::fidelity_level 一律取
 * EuvConstants::fidelity_level；指标只作教学结论，不作任何实测等级声明。
 *
 * 公式自行推导，不复制任何外部项目代码。
 */

#include <string>
#include <vector>

/*
 * 单条指标值。来源等级：全部为 assumption（教学量级占位），
 * fidelity_level 是全局冻结标签，不是实测等级。
 */
struct EuvMetricValue {
    /* 指标名，如 "NILS" / "CD" / "EPE"。 */
    std::string name;

    /* 指标数值；非法/无定义时恒为 0（且有限）。 */
    double value = 0.0;

    /* 单位："dimensionless" / "nm"。 */
    std::string unit;

    /* 固定取 EuvConstants::fidelity_level。 */
    std::string fidelity_level;

    /*
     * 教学级不确定带，assumption 占位，非真实量测统计。
     * 默认 0 表示未估计（例如 NILS 没有定义教学不确定带）。
     */
    double uncertainty = 0.0;
};

/*
 * 来源等级：三个字段全部为 assumption（教学量级占位值，非实测规格）。
 */
struct EuvMetricsParams {
    /*
     * assumption: 目标 CD，单位 nm，教学量级（50 nm 1:1 线/间距）。
     * 作用：NILS 的归一化 CD（与成像层 EuvAerialImage::nils 的
     *   mask.params().cd_nm 对齐）、EPE 的默认目标 CD。
     * 非法值钳制：非有限或 <= 0 -> 50.0。
     */
    double target_cd_nm = 50.0;

    /*
     * assumption: EPE 判定阈值占位（归一化规格比例，教学量级）。
     * 作用：本卡仅随参数保留并输出元数据，不用于 PASS/FAIL 判定
     *   （工艺窗口判 PASS/FAIL 属于 PR2-07，不在本卡范围）。
     * 非法值钳制：非有限或不在 (0,1) -> 0.3。
     */
    double epe_threshold = 0.3;

    /*
     * assumption: CD 教学不确定带，单位 nm，占位值，非真实量测统计。
     * 作用：填入 CD 与 EPE 指标的 uncertainty 字段
     *   （EPE = 实测 CD - 目标 CD，目标为精确输入，不确定度由 CD 传递）。
     * 非法值钳制：非有限或 < 0 -> 2.0。
     */
    double cd_uncertainty_nm = 2.0;
};

/*
 * EuvMetrics —— 教学级 L0 指标提取，非工程级；不确定带为占位值，
 * 非真实量测统计。
 *
 * 非法参数钳制策略（页面内钳制，不崩溃、不抛异常）：
 *   - target_cd_nm 非有限或 <= 0 -> 50.0；
 *   - epe_threshold 非有限或不在 (0,1) -> 0.3；
 *   - cd_uncertainty_nm 非有限或 < 0 -> 2.0；
 *   - nils_from_aerial 的 width <= 1 / 剖面长度不足 / dx_nm 非正 /
 *     threshold 不在 (0,1) -> value=0；
 *   - cd_from_thickness 的非法入参由 EuvDevelopment::cd_from_profile
 *     统一钳制为 0；
 *   - epe 的 target_cd_nm 覆盖值非法（非有限或 <= 0）-> 回退到
 *     params.target_cd_nm；实测 CD 为 0（无有效穿越点）时 EPE 明确定义为 0；
 *   - 所有输出 value / uncertainty 有限，fidelity_level 恒为冻结标签。
 */
class EuvMetrics {
public:
    explicit EuvMetrics(const EuvMetricsParams& params);

    /*
     * 从一行 aerial image 计算 NILS：
     *   NILS = (CD / threshold) * max_slope,
     *   max_slope = max_i |I[i+1] - I[i-1]| / (2*dx_nm)，
     *   仅在 I 穿越 threshold 的相邻采样段 (i, i+1) 上取值。
     *
     * 与成像层 EuvAerialImage::nils 的一致性（逐字约定）：
     *   - 两者使用同一定义：CD/threshold·|dI/dx| 在阈值穿越处；
     *   - 两者使用同一中心差分：(I[i+1] - I[i-1]) / (2*dx)，周期边界；
     *   - 两者都取所有穿越点中斜率最大者；
     *   - 两者的 CD 都取冻结的目标 CD（成像层取 mask.params().cd_nm，
     *     本类取 params.target_cd_nm，默认同为 50 nm）。
     *   成像层输入是整幅图 + 行号，本卡输入是单行；计算逻辑一致，
     *   对同一行数据逐点应相同（测试用 1e-6 容差）。
     * 无穿越点或非法输入返回 value=0。
     */
    EuvMetricValue nils_from_aerial(const std::vector<double>& intensity_row,
                                    int width, double dx_nm,
                                    double threshold) const;

    /*
     * 封装 EuvDevelopment::cd_from_profile 并填入 name="CD"/unit="nm"/
     * fidelity_level/uncertainty=cd_uncertainty_nm。亚像素边缘定位逻辑
     * 完全复用 PR2-04，不在本卡重复实现。
     */
    EuvMetricValue cd_from_thickness(const std::vector<double>& thickness_row,
                                    int width, double dx_nm,
                                    double threshold_resist) const;

    /*
     * EPE = 实测 CD - 目标 CD（nm）。实测 CD 由 cd_from_thickness 得到；
     * 目标 CD 默认取 params.target_cd_nm，可被 target_cd_nm 入参覆盖。
     *
     * 符号约定：正 = 实测线宽偏大（CD 大于目标），负 = 实测线宽偏小。
     * 无有效穿越点（CD=0）时 EPE 明确定义为 0，不用 0-target 伪造误差。
     */
    EuvMetricValue epe(const std::vector<double>& thickness_row, int width,
                       double dx_nm, double threshold_resist,
                       double target_cd_nm) const;

    /* 一次算出 NILS/CD/EPE 三项，顺序固定，便于 CLI 汇总（PR2-10 接入）。 */
    std::vector<EuvMetricValue> all_from_profiles(
        const std::vector<double>& aerial_row,
        const std::vector<double>& thickness_row, int width, double dx_nm,
        double aerial_threshold, double resist_threshold) const;

    /*
     * 输出 JSON 数组，每项含 name/value/unit/fidelity_level/uncertainty
     * 与 source="assumption" 共六字段，可被 EuvJson::parse 再解析。
     */
    std::string to_json(const std::vector<EuvMetricValue>& metrics) const;

private:
    EuvMetricsParams params_;
};

#endif  // EUVLAB_CORE_SRC_PHYSICS_METRICS_H_
