#ifndef EUVLAB_CORE_SRC_DYNAMICS_DOSELOOP_H_
#define EUVLAB_CORE_SRC_DYNAMICS_DOSELOOP_H_

/*
 * PR5-03 剂量闭环统计：脉冲能量积分 + 反馈调整（教学级 L0 / 非工程级）。
 *
 * 精度话术：本实现是教学假设（assumption）模型；剂量单位、扰动幅度和反馈
 * 增益都是教学抽象，不是机台真值。不声明物理精度等级，不声明实测地位，
 * 不承诺数值精度等级，不可用于工程判断或流片决策。
 * 剂量单位：教学抽象剂量单位；时间单位 tu（timeline unit）与 PR5-01 时间轴
 * 对齐，为教学抽象时间单位，不绑定真实物理秒。
 *
 * 全部逻辑自研，不引入第三方库，不复制/移植任何外部项目代码；无全局可变
 * 状态、无随机数库、无时钟、无文件与网络 I/O；客户数据不上传。
 * 扰动只由 (seed, pulse_index) 经自写确定性 64 位整数混合产生，与调用顺序
 * 无关；同一配置与同一 seed 逐字段复现。
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

/* 明确错误状态；失败时不部分写入输出对象、不抛异常。 */
enum class EuvDoseLoopStatus {
    Ok,
    InvalidArgument,
    InvalidOutput,
    Diverged
};

/* 全部字段均为教学抽象量，取值约束见 euv_dose_loop_run 的说明。 */
struct EuvDoseLoopConfig {
    double target_dose = 30.0;              /* 教学抽象剂量单位，>0 且有限 */
    std::size_t pulse_count = 30;           /* >= 2 */
    double pulse_period_tu = 1.0;           /* >= 0 且有限，与 tu 时间轴对齐 */
    double disturbance_amplitude = 0.05;    /* 相对扰动半幅，0 <= x < 1 */
    double feedback_gain = 0.8;             /* [0, 1]，0 即开环 */
    double convergence_tolerance = 0.01;    /* > 0 且有限，相对剂量误差阈值 */
    std::uint32_t seed = 1u;                /* 扰动种子 */
};

/* 一个脉冲的指令、实际剂量与累积剂量快照。 */
struct EuvDoseLoopSample {
    std::size_t pulse_index = 0u;           /* 从 0 开始 */
    double time = 0.0;                      /* = pulse_index * pulse_period_tu */
    double commanded_pulse_dose = 0.0;      /* 指令剂量，clamp 到 >= 0 */
    double actual_pulse_dose = 0.0;         /* = commanded * (1 + disturbance) */
    double accumulated_dose = 0.0;          /* 到当前脉冲为止的剂量积分 */
    double dose_error = 0.0;                /* = target_dose - accumulated_dose */
    double feedback_correction = 0.0;       /* = commanded - nominal_pulse_dose */
};

/* 一次运行的最终剂量、误差与收敛判定。 */
struct EuvDoseLoopResult {
    std::vector<EuvDoseLoopSample> samples;
    double final_dose = 0.0;
    double final_abs_error = 0.0;
    double final_rel_error = 0.0;
    bool converged = false;
};

/* 稳定小写字符串名：ok / invalid_argument / invalid_output / diverged。 */
const char* euv_dose_loop_status_name(EuvDoseLoopStatus status);

/*
 * 按配置逐脉冲推进，得到完整采样序列与最终误差。
 *
 * 符号约定（务必注意）：dose_error = target_dose - accumulated_dose；
 * 正值表示欠剂量，反馈应增加下一脉冲命令；负值表示过剂量。
 *
 * 递推（逐字约定，详见 docs/dynamics/dose_loop_v0.1.md）：
 *   nominal        = target_dose / pulse_count
 *   time(i)        = i * pulse_period_tu
 *   disturbance(i) = disturbance_factor(seed, i) * disturbance_amplitude,
 *                    取值于 [-disturbance_amplitude, +disturbance_amplitude)
 *   actual(i)      = commanded(i) * (1 + disturbance(i))
 *   i == 0        : commanded = nominal, feedback_correction = 0
 *   i >  0        : remaining = pulse_count - i
 *                   schedule_error = nominal * i - accumulated(i-1)
 *                   commanded = nominal + feedback_gain * schedule_error / remaining
 *                   commanded 先 clamp 到 >= 0
 *                   feedback_correction = commanded - nominal
 *
 * 注意：反馈源是“相对名义进度表的累计误差” schedule_error，不是 sample 中的
 * dose_error = target - accumulated。后者在未打完时包含剩余脉冲名义剂量，
 * 若直接反馈会让 gain>0 在无扰动时系统性过剂量。
 *   accumulated(i) = accumulated(i-1) + actual(i)
 *   dose_error(i)  = target_dose - accumulated(i)
 *
 * 失败约定：out / error 必须非空；任一配置字段非法 -> InvalidArgument；
 * 运行期出现非有限量（例如 time 溢出或剂量积分溢出）-> Diverged。
 * 任何失败路径都不触碰 *out；成功时覆盖 *out 并清空 *error。
 */
EuvDoseLoopStatus euv_dose_loop_run(
    const EuvDoseLoopConfig& config,
    EuvDoseLoopResult* out,
    std::string* error);

/*
 * 单行 JSON：含 fidelity_level="teaching_v0.1"、source="assumption"、
 * teaching_scale=true、non_engineering_grade=true、pulse_count、
 * final_dose、final_abs_error、final_rel_error 与 converged。
 * JSON 明确标注教学假设来源，不含任何肯定式精度宣称。
 */
std::string euv_dose_loop_result_json(const EuvDoseLoopResult& result);

#endif  // EUVLAB_CORE_SRC_DYNAMICS_DOSELOOP_H_
