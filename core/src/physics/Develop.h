#ifndef EUVLAB_CORE_SRC_PHYSICS_DEVELOP_H_
#define EUVLAB_CORE_SRC_PHYSICS_DEVELOP_H_

/*
 * PR2-04: Mack development rate and sub-pixel CD extraction (teaching-scale L0).
 *
 * 精度话术硬约束（逐字）：教学级 L0 Mack 显影速率与亚像素 CD 代理，非工程级。
 * 本模块只做归一化 Mack 型显影速率、剩余胶厚代理与阈值穿越的亚像素定位；
 * 不含 LER/LWR/NILS/EPE 指标链（PR2-05/06），不产出"真值/可流片"结论。
 *
 * 输入：PR2-03 的酸浓度代理网格（EuvPebDiffusion::diffuse 输出，row-major）。
 * 本卡不修改 Peb.* / Resist.* / 任何既有模块。
 * 复用 EuvConstants::fidelity_level 作为 metadata 的 fidelity_level。
 */

#include <string>
#include <vector>

/*
 * 来源等级说明：以下字段全部为 assumption（教学量级占位值，非实测胶材料参数、
 * 非工程级工艺配方）。逐字段标注物理意义、来源量级与进入公式的方式。
 */
struct EuvDevelopParams {
    /*
     * assumption: 显影阈值，归一化剩余胶厚，教学量级。
     * 来源量级：data/examples/params_v0.1.json 的
     *   resist.develop.threshold = 0.3（unit: normalized, source: assumption）。
     * 作用：作为教学默认值与 metadata 字段；cd_from_profile 的
     *   threshold_resist 显式入参可在扫描时覆盖它（红线第 5 条需要扫描）。
     * 非法值钳制：非有限或不在 [0,1] -> 0.3。
     */
    double threshold = 0.3;

    /*
     * assumption: Mack 显影对比度指数 n，无量纲，教学量级（常用 2~10 量级）。
     * 作用：进入速率式 r = r_max * m_eff^n / (1 + m_eff^n)，控制 S 形曲线陡度；
     *   n 越大，速率随有效酸浓度的跃迁越陡。不是实测胶对比度参数。
     * 非法值钳制：非有限或 <= 0 -> 4.0。
     */
    double mack_n = 4.0;

    /*
     * assumption: Mack 显影选择比参数 m，无量纲，教学量级。
     * 进入速率公式的方式（明确选定一种简化）：作为有效酸浓度的加性偏移，
     *   m_eff = max(0, acid + mack_m - inhibitor)；
     *   再代入 r = r_max * m_eff^n / (1 + m_eff^n)。
     *   mack_m > 0 提高有效酸度（等效降低显影选择门槛）；默认 0 时
     *   上式退化为纯酸驱动。它不等于真实 Mack 模型中的选择比 a，
     *   本代理不拟合任何实测显影数据。
     * 非法值钳制：非有限或 < 0 -> 0.0。
     */
    double mack_m = 0.0;

    /*
     * assumption: 显影时间，归一化单位（非真实秒数），教学量级。
     * 作用：速率归一化 r_max = 1 / develop_time，即默认时间窗口内
     *   满显影速率的量级为 1/30；同时作为 develop_grid 的时间入参。
     * 非法值钳制：非有限或 <= 0 -> 30.0。
     */
    double develop_time = 30.0;
};

/*
 * EuvDevelopment —— 教学级 L0 Mack 显影速率与亚像素 CD 代理，非工程级。
 *
 * 非法参数钳制策略（页面内钳制，不崩溃、不抛异常；详见各字段注释）：
 *   - threshold 非有限或不在 [0,1] -> 0.3；
 *   - mack_n 非有限或 <= 0 -> 4.0；
 *   - mack_m 非有限或 < 0 -> 0.0；
 *   - develop_time 非有限或 <= 0 -> 30.0；
 *   - 查询入参 acid / inhibitor / time 非有限 -> 按 0 处理；
 *   - 负 acid / 负 inhibitor / 负 time 按 0 处理（m_eff 再整体钳到 >= 0）；
 *   - 网格输入不足按 0 酸处理，多余忽略；非有限酸按 0 处理；
 *   - 所有输出有限，剩余胶厚在 [0,1]。
 */
class EuvDevelopment {
public:
    explicit EuvDevelopment(const EuvDevelopParams& params);

    /*
     * 教学级 Mack 型显影速率（归一化）。
     *
     * 物理意义与式子选择：acid 是 PR2-01/02/03 传递的光酸代理量
     *   （曝光越强酸越多），按正性胶约定"酸多 -> 显影快"；
     *   因此选 m^n/(1+m^n) 形式而非 (1-m)^n 形式（后者对应
     *   m 为抑制剂浓度、酸多显影慢的负性/抑制主导解释）。
     * m_eff = max(0, acid + mack_m - inhibitor)：inhibitor 是抑制剂浓度代理，
     *   非负且从有效酸中扣除；mack_m 的简化注入方式见字段注释。
     *
     * 自洽推导：经典 Mack 速率的归一化 S 形竞争形式取
     *   r(m) = r_max * m^n / (1 + m^n)，m >= 0，n > 0。
     *   m = 0 -> r = 0（无酸不显影）；m -> inf 时 r -> r_max（上界）；
     *   m = 1 -> r = r_max / 2（曲线中点）；
     *   一阶导数 dr/dm = r_max * n * m^(n-1) / (1 + m^n)^2 > 0，
     *   故对有效酸浓度严格单调增（m=0 处导数为 0，但函数仍单调不减）。
     * r_max = 1 / develop_time（develop_time 已钳为正），使速率和时间
     *   在指数衰减式中无量纲。
     *
     * 数值实现用 r_max / (1 + (1/m_eff)^n)（m_eff > 0 时），
     *   与上式代数等价且避免 m_eff^n 溢出；m_eff = 0 直接返回 0。
     * 边界：acid=0, inhibitor=0, mack_m=0 -> 0；
     *   acid=1, inhibitor=0, mack_m=0 -> 1/(2*develop_time)。
     */
    double development_rate(double acid, double inhibitor) const;

    /*
     * 剩余胶厚代理，范围 [0,1]：
     *   h(acid, time) = exp(-r(acid, 0) * time)。
     * 选指数形式而非 1-r*time 线性截断：指数式对任意 time >= 0
     *   天然落在 (0,1]，无需硬截断；物理上对应"一阶显影"的连续衰减，
     *   而不是把 r*time 当作一次性移除比例。
     * 单调方向：acid 越大 -> r 越大 -> h 越小；time 越大 -> h 越小。
     * acid 非有限/<0 或 time 非有限/<0 按 0 处理，返回 1.0（未显影）。
     * inhibitor 在本代理中固定为 0（接口未暴露逐点抑制剂场）。
     */
    double residual_thickness(double acid, double time) const;

    /*
     * 从一行剩余胶厚剖面提取阈值穿越的线宽 CD（单位 nm）。
     *
     * 定义：以像素索引 i = 0..width-1 为采样点，找厚度穿越
     *   threshold_resist 的相邻采样对 (i, i+1)，用线性插值定位
     *   亚像素穿越点 x = i + (threshold - h_i) / (h_{i+1} - h_i)。
     * 边缘选取策略：以网格中心 center = (width-1)/2 为锚，
     *   取所有穿越点中 <= center 的最靠中心者作左边缘、
     *   >= center 的最靠中心者作右边缘，返回 (x_right - x_left) * dx_nm。
     *   这样周期图样/多边缘时自动选中中心附近的一对；
     *   缺少任一侧穿越点、或两侧重合时返回 0。
     *   极性说明：中心厚（剩余胶线）时阈值越高 CD 越小；
     *   中心薄（显影开口）时阈值越高 CD 越大；本函数不假定极性，
     *   红线第 5 条测试用"中心厚"的剩余胶线并明确断言方向。
     *
     * 非法输入：width <= 0、剖面长度 < width、dx_nm 非有限或 <= 0、
     *   threshold_resist 非有限或不在 [0,1] 时返回 0；
     *   剖面中的非有限值按 0（低于阈值）处理，输出始终有限且 >= 0。
     */
    double cd_from_profile(const std::vector<double>& thickness, int width,
                           double dx_nm, double threshold_resist) const;

    /*
     * 对酸浓度网格逐点求剩余胶厚，row-major 输出，长度恒为 width*height。
     * 时间取 params_.develop_time；width <= 0 / height <= 0 返回空向量；
     * 输入不足按 0 酸（剩余胶厚 1）处理，多余忽略。
     */
    std::vector<double> develop_grid(const std::vector<double>& acid_grid,
                                     int width, int height) const;

    /* 四参数元数据数组（key/value/unit/source/fidelity_level/ref 六字段）。 */
    std::string metadata_json() const;

private:
    EuvDevelopParams params_;
};

#endif  // EUVLAB_CORE_SRC_PHYSICS_DEVELOP_H_
