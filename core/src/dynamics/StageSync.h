#ifndef EUVLAB_CORE_SRC_DYNAMICS_STAGESYNC_H_
#define EUVLAB_CORE_SRC_DYNAMICS_STAGESYNC_H_

/*
 * PR5-02 双台同步 4:1（教学级 L0 / 非工程级）。
 *
 * 精度话术：本实现是教学假设（assumption）模型；4:1 运动学、位置抖动与
 * 反馈延迟都是教学抽象，不是机台真值，不声明物理精度等级，不声明实测
 * 地位，不承诺数值精度等级，不可用于工程判断或流片决策。
 * 时间单位 tu（timeline unit）：教学抽象时间单位，不绑定真实物理秒；
 * 位移单位同为教学抽象位移单位。
 *
 * 全部逻辑自研，不引入第三方库，不复制/移植任何外部项目代码；无全局
 * 可变状态、无随机数库、无时钟、无网络与文件 I/O；客户数据不上传。
 * 抖动只由 (seed, sample_index) 经自写确定性整数混合产生，与调用顺序
 * 无关；同一 times 向量与同一 seed 逐位复现。
 */

#include <cstdint>
#include <string>
#include <vector>

/* 明确的错误状态；非法输入不部分写入输出对象、不抛异常。 */
enum class EuvStageSyncStatus {
    Ok,
    InvalidArgument,
    InvalidTime,
    InvalidOutput
};

/* master_speed / master_start / position_jitter / latency_tu 均为教学抽象量。 */
struct EuvStageSyncConfig {
    double master_speed = 4.0;       // 教学抽象位移单位 / tu
    double master_start = 0.0;       // t=0 主台位置
    double position_jitter = 0.0;    // 从台位置抖动半幅，>=0
    double latency_tu = 0.0;         // 从台反馈延迟，>=0
    std::uint32_t seed = 1u;         // 抖动种子
};

/* 一个采样时刻上的主/从台位置与同步误差。 */
struct EuvStageSyncSample {
    double time = 0.0;
    double master_position = 0.0;
    double ideal_slave_position = 0.0;
    double actual_slave_position = 0.0;
    double sync_error = 0.0;         // actual_slave - ideal_slave
};

/* 可解释的同步误差预算；所有界均为教学假设下的绝对界。 */
struct EuvStageSyncBudget {
    double jitter_bound = 0.0;
    double latency_bound = 0.0;
    double total_bound = 0.0;
    double observed_max_abs_error = 0.0;
    bool within_budget = false;
};

/* 固定 4:1 是教学假设（assumption），不是机台真值。 */
constexpr double kEuvStageSyncMasterToSlaveRatio = 4.0;

/* 稳定小写字符串名：ok / invalid_argument / invalid_time / invalid_output。 */
const char* euv_stage_sync_status_name(EuvStageSyncStatus status);

/*
 * 按 times 的原顺序逐点计算，sample_index 即 times 的下标（从 0 开始）。
 * 约定：
 *   master(t)        = master_start + master_speed * t
 *   ideal_slave(t)   = master_start / 4 + master_speed * t / 4
 *   actual_slave(t)  = ideal_slave(t - latency_tu) + jitter(seed, index)
 *   sync_error       = actual_slave - ideal_slave
 * jitter(seed, index) 属于 [-position_jitter, +position_jitter]。
 *
 * 失败时 *out 完全不变；成功时覆盖 *out 并清空 *error。
 * error 为非空指针是契约的一部分（便于逐路径报错）。
 */
EuvStageSyncStatus euv_stage_sync_run(
    const EuvStageSyncConfig& config,
    const std::vector<double>& times,
    std::vector<EuvStageSyncSample>* out,
    std::string* error);

/*
 * 由 config 与 samples 计算预算：
 *   jitter_bound = position_jitter
 *   latency_bound = |master_speed| * latency_tu / 4
 *   total_bound = jitter_bound + latency_bound
 *   observed_max_abs_error = max |sync_error|
 *   within_budget = observed_max_abs_error <= total_bound + 1e-12
 * 失败时 *out 完全不变；成功时覆盖 *out 并清空 *error。
 */
EuvStageSyncStatus euv_stage_sync_budget(
    const EuvStageSyncConfig& config,
    const std::vector<EuvStageSyncSample>& samples,
    EuvStageSyncBudget* out,
    std::string* error);

/*
 * 单行 JSON：含 fidelity_level="teaching_v0.1"、source="assumption"、
 * teaching_scale=true、non_engineering_grade=true 与五个预算字段。
 * JSON 明确标注教学假设来源，不含任何肯定式精度宣称。
 */
std::string euv_stage_sync_budget_json(const EuvStageSyncBudget& budget);

#endif  // EUVLAB_CORE_SRC_DYNAMICS_STAGESYNC_H_
