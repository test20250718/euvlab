/*
 * PR5-02: 双台同步 4:1、确定性位置抖动、反馈延迟与误差预算。
 *
 * 教学级 L0 / 非工程级：4:1 是教学假设（assumption），不是机台真值。
 * 不声明物理精度等级，不声明实测地位，不承诺数值精度等级。
 * 全部逻辑自研，不引入第三方库，不使用随机数库/时钟/全局可变状态/
 * 文件与网络 I/O；客户数据不上传。
 */

#include "StageSync.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr double kBudgetEpsilon = 1e-12;
constexpr double kTwoPow53 = 9007199254740992.0; /* 2^53，53 位尾数分母 */

EuvStageSyncStatus fail(std::string* error, EuvStageSyncStatus status,
                        const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
    return status;
}

bool validate_config(const EuvStageSyncConfig& config, std::string* error) {
    if (!std::isfinite(config.master_speed)) {
        fail(error, EuvStageSyncStatus::InvalidArgument,
             "invalid argument: master_speed must be finite");
        return false;
    }
    if (!std::isfinite(config.master_start)) {
        fail(error, EuvStageSyncStatus::InvalidArgument,
             "invalid argument: master_start must be finite");
        return false;
    }
    if (!std::isfinite(config.position_jitter) || config.position_jitter < 0.0) {
        fail(error, EuvStageSyncStatus::InvalidArgument,
             "invalid argument: position_jitter must be finite and >= 0");
        return false;
    }
    if (!std::isfinite(config.latency_tu) || config.latency_tu < 0.0) {
        fail(error, EuvStageSyncStatus::InvalidArgument,
             "invalid argument: latency_tu must be finite and >= 0");
        return false;
    }
    return true;
}

/*
 * 自写 64 位 avalanche 混合（splitmix 风格常数，代码自研）：
 * 先混合 index，再与 seed 混合，得到与调用顺序无关的 64 位散列。
 * 没有状态、没有随机数库；换 seed 会使几乎全部输出位改变。
 */
std::uint64_t mix64(std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

/* 返回 [-1, 1) 内的确定性归一化抖动因子。 */
double jitter_factor(std::uint32_t seed, std::size_t index) {
    const std::uint64_t mixed_index =
        mix64(static_cast<std::uint64_t>(index) + 0x9e3779b97f4a7c15ULL);
    const std::uint64_t hash = mix64(mixed_index ^ static_cast<std::uint64_t>(seed));
    const double unit = static_cast<double>(hash >> 11) * (1.0 / kTwoPow53);
    return 2.0 * unit - 1.0;
}

double master_position_at(const EuvStageSyncConfig& config, double time) {
    return config.master_start + config.master_speed * time;
}

double ideal_slave_at(const EuvStageSyncConfig& config, double time) {
    return config.master_start / kEuvStageSyncMasterToSlaveRatio +
           config.master_speed * time / kEuvStageSyncMasterToSlaveRatio;
}

std::string json_number(double value) {
    if (!std::isfinite(value)) {
        return "null";
    }
    std::ostringstream stream;
    stream << std::setprecision(17) << value;
    return stream.str();
}

}  // namespace

const char* euv_stage_sync_status_name(EuvStageSyncStatus status) {
    switch (status) {
        case EuvStageSyncStatus::Ok:
            return "ok";
        case EuvStageSyncStatus::InvalidArgument:
            return "invalid_argument";
        case EuvStageSyncStatus::InvalidTime:
            return "invalid_time";
        case EuvStageSyncStatus::InvalidOutput:
            return "invalid_output";
    }
    return "unknown";
}

EuvStageSyncStatus euv_stage_sync_run(
    const EuvStageSyncConfig& config,
    const std::vector<double>& times,
    std::vector<EuvStageSyncSample>* out,
    std::string* error) {
    if (out == nullptr || error == nullptr) {
        return fail(error, EuvStageSyncStatus::InvalidOutput,
                    "invalid output: out and error pointers must be non-null");
    }
    if (!validate_config(config, error)) {
        return EuvStageSyncStatus::InvalidArgument;
    }
    if (times.empty()) {
        return fail(error, EuvStageSyncStatus::InvalidArgument,
                    "invalid argument: times must not be empty");
    }
    for (std::size_t i = 0u; i < times.size(); ++i) {
        if (!std::isfinite(times[i])) {
            return fail(error, EuvStageSyncStatus::InvalidTime,
                        "invalid time: times contains a non-finite value at index " +
                            std::to_string(i));
        }
    }

    /* 全部校验通过后才构造局部结果；任何运行期异常都不触碰 *out。 */
    std::vector<EuvStageSyncSample> result;
    result.reserve(times.size());
    for (std::size_t i = 0u; i < times.size(); ++i) {
        const double time = times[i];
        const double delayed_time = time - config.latency_tu;
        if (!std::isfinite(delayed_time)) {
            return fail(error, EuvStageSyncStatus::InvalidTime,
                        "invalid time: delayed time is non-finite at index " +
                            std::to_string(i));
        }
        const double jitter =
            jitter_factor(config.seed, i) * config.position_jitter;
        const double master = master_position_at(config, time);
        const double ideal = ideal_slave_at(config, time);
        const double actual = ideal_slave_at(config, delayed_time) + jitter;
        const double sync_error = actual - ideal;
        if (!std::isfinite(master) || !std::isfinite(ideal) ||
            !std::isfinite(actual) || !std::isfinite(sync_error)) {
            return fail(error, EuvStageSyncStatus::InvalidTime,
                        "invalid time: non-finite position at index " +
                            std::to_string(i));
        }

        EuvStageSyncSample sample;
        sample.time = time;
        sample.master_position = master;
        sample.ideal_slave_position = ideal;
        sample.actual_slave_position = actual;
        sample.sync_error = sync_error;
        result.push_back(sample);
    }

    *out = std::move(result);
    error->clear();
    return EuvStageSyncStatus::Ok;
}

EuvStageSyncStatus euv_stage_sync_budget(
    const EuvStageSyncConfig& config,
    const std::vector<EuvStageSyncSample>& samples,
    EuvStageSyncBudget* out,
    std::string* error) {
    if (out == nullptr || error == nullptr) {
        return fail(error, EuvStageSyncStatus::InvalidOutput,
                    "invalid output: out and error pointers must be non-null");
    }
    if (!validate_config(config, error)) {
        return EuvStageSyncStatus::InvalidArgument;
    }
    if (samples.empty()) {
        return fail(error, EuvStageSyncStatus::InvalidArgument,
                    "invalid argument: samples must not be empty");
    }
    for (std::size_t i = 0u; i < samples.size(); ++i) {
        const EuvStageSyncSample& sample = samples[i];
        if (!std::isfinite(sample.time) ||
            !std::isfinite(sample.master_position) ||
            !std::isfinite(sample.ideal_slave_position) ||
            !std::isfinite(sample.actual_slave_position) ||
            !std::isfinite(sample.sync_error)) {
            return fail(error, EuvStageSyncStatus::InvalidTime,
                        "invalid time: sample has a non-finite field at index " +
                            std::to_string(i));
        }
    }

    const double jitter_bound = config.position_jitter;
    const double latency_bound = std::fabs(config.master_speed) *
                                 config.latency_tu /
                                 kEuvStageSyncMasterToSlaveRatio;
    const double total_bound = jitter_bound + latency_bound;
    if (!std::isfinite(latency_bound) || !std::isfinite(total_bound)) {
        return fail(error, EuvStageSyncStatus::InvalidArgument,
                    "invalid argument: budget bounds overflow to non-finite");
    }

    double observed_max_abs_error = 0.0;
    for (const EuvStageSyncSample& sample : samples) {
        const double magnitude = std::fabs(sample.sync_error);
        if (magnitude > observed_max_abs_error) {
            observed_max_abs_error = magnitude;
        }
    }

    EuvStageSyncBudget result;
    result.jitter_bound = jitter_bound;
    result.latency_bound = latency_bound;
    result.total_bound = total_bound;
    result.observed_max_abs_error = observed_max_abs_error;
    result.within_budget =
        observed_max_abs_error <= total_bound + kBudgetEpsilon;

    *out = result;
    error->clear();
    return EuvStageSyncStatus::Ok;
}

std::string euv_stage_sync_budget_json(const EuvStageSyncBudget& budget) {
    std::ostringstream stream;
    stream << "{\"fidelity_level\":\"teaching_v0.1\","
              "\"source\":\"assumption\","
              "\"teaching_scale\":true,"
              "\"non_engineering_grade\":true,"
              "\"model\":\"fixed_4_to_1_teaching_assumption\","
              "\"master_to_slave_ratio\":"
           << json_number(kEuvStageSyncMasterToSlaveRatio)
           << ",\"jitter_bound\":" << json_number(budget.jitter_bound)
           << ",\"latency_bound\":" << json_number(budget.latency_bound)
           << ",\"total_bound\":" << json_number(budget.total_bound)
           << ",\"observed_max_abs_error\":"
           << json_number(budget.observed_max_abs_error)
           << ",\"within_budget\":"
           << (budget.within_budget ? "true" : "false") << "}";
    return stream.str();
}
