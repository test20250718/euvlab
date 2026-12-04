#ifndef EUVLAB_CORE_SRC_DYNAMICS_DRIFT_H_
#define EUVLAB_CORE_SRC_DYNAMICS_DRIFT_H_

/*
 * PR5-04: 源功率波动 / 污染衰减 / 热漂移（教学级 L0 / 非工程级）。
 *
 * 精度话术：本实现是教学级 L0 / 非工程级的教学假设（assumption）模型；
 * 不声明物理精度等级，不声明实测地位，不承诺数值精度等级，不作为机台真值。
 * 时间单位 tu（timeline unit）：教学抽象时间单位，不绑定真实物理秒；
 * 由调用方自行解释 tu 与业务时间的映射。
 *
 * 本卡只提供三类简化统计场景及其开关，不修改 PR5-01 时间轴、
 * PR5-02 双台同步、PR5-03 剂量闭环；不含故障注入与 UI。
 * 自研实现，不引入第三方依赖；不使用 <random>、random_device、时钟或
 * 全局可变状态；无文件与网络 I/O，客户数据不上传。
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

/* 明确错误状态；失败时输出对象完全不变。 */
enum class EuvDriftStatus {
    Ok,
    InvalidArgument,
    InvalidOutput
};

/* 场景开关：None 三项全关，All 三项全开，其余各只启用对应一项。 */
enum class EuvDriftScenario {
    None,
    SourcePowerFluctuation,
    ContaminationDecay,
    ThermalDrift,
    All
};

/*
 * 全部参数均为教学假设（source="assumption"），默认值不来自任何机台测量。
 * seed 只参与确定性 64 位整数混合，不调用随机数库。
 */
struct EuvDriftConfig {
    std::size_t sample_count = 32;              /* >= 2 */
    double sample_period_tu = 1.0;              /* >= 0 且有限 */
    double source_power_amplitude = 0.04;       /* [0, 1) */
    double contamination_rate = 0.002;          /* >= 0 且有限 */
    double thermal_drift_rate = 0.05;           /* >= 0 且有限 */
    double thermal_time_constant = 10.0;        /* > 0 且有限 */
    std::uint32_t seed = 1u;
};

/* 单个采样点；未启用的项严格保持默认值 1 / 1 / 0。 */
struct EuvDriftSample {
    double time = 0.0;
    double source_power_factor = 1.0;
    double transmission_factor = 1.0;
    double focus_drift = 0.0;
    double effective_dose_factor = 1.0;
};

struct EuvDriftResult {
    std::vector<EuvDriftSample> samples;
};

/* 稳定字符串名：ok / invalid_argument / invalid_output。 */
const char* euv_drift_status_name(EuvDriftStatus status);

/*
 * 稳定字符串名：none / source_power_fluctuation / contamination_decay /
 * thermal_drift / all（scenario 非法时为 unknown）。
 */
const char* euv_drift_scenario_name(EuvDriftScenario scenario);

/*
 * 生成场景采样序列。i 从 0 开始，time(i) = i * sample_period_tu。
 * 非法配置、非法场景或空指针返回对应错误状态且 *out 完全不变；
 * 失败时若 error 非空则写入人类可读信息，成功时清空 *error。
 */
EuvDriftStatus euv_drift_run(
    const EuvDriftConfig& config,
    EuvDriftScenario scenario,
    EuvDriftResult* out,
    std::string* error);

/*
 * 返回单行 JSON 元数据；所有参数逐项标注 source="assumption"，
 * 固定包含 fidelity_level="teaching_v0.1"、teaching_scale=true、
 * non_engineering_grade=true。不校验配置合法性，只做描述性导出。
 */
std::string euv_drift_metadata_json(
    const EuvDriftConfig& config,
    EuvDriftScenario scenario);

#endif  // EUVLAB_CORE_SRC_DYNAMICS_DRIFT_H_
