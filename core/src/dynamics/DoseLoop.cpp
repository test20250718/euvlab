/*
 * PR5-03: 剂量闭环统计——脉冲能量积分、确定性扰动与反馈调整。
 *
 * 教学级 L0 / 非工程级：剂量单位、扰动与反馈都是教学假设（assumption），
 * 不是机台真值。不声明物理精度等级，不声明实测地位，不承诺数值精度等级。
 * 全部逻辑自研，不引入第三方库，不使用随机数库/时钟/全局可变状态/
 * 文件与网络 I/O；客户数据不上传。
 */

#include "DoseLoop.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>

namespace {

constexpr double kTwoPow53 = 9007199254740992.0; /* 2^53，53 位尾数分母 */

EuvDoseLoopStatus fail(std::string* error, EuvDoseLoopStatus status,
                       const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
    return status;
}

bool validate_config(const EuvDoseLoopConfig& config, std::string* error) {
    if (!std::isfinite(config.target_dose) || config.target_dose <= 0.0) {
        fail(error, EuvDoseLoopStatus::InvalidArgument,
             "invalid argument: target_dose must be finite and > 0");
        return false;
    }
    if (config.pulse_count < 2u) {
        fail(error, EuvDoseLoopStatus::InvalidArgument,
             "invalid argument: pulse_count must be >= 2");
        return false;
    }
    if (!std::isfinite(config.pulse_period_tu) ||
        config.pulse_period_tu < 0.0) {
        fail(error, EuvDoseLoopStatus::InvalidArgument,
             "invalid argument: pulse_period_tu must be finite and >= 0");
        return false;
    }
    if (!std::isfinite(config.disturbance_amplitude) ||
        config.disturbance_amplitude < 0.0 ||
        config.disturbance_amplitude >= 1.0) {
        fail(error, EuvDoseLoopStatus::InvalidArgument,
             "invalid argument: disturbance_amplitude must be finite and "
             "in [0, 1)");
        return false;
    }
    if (!std::isfinite(config.feedback_gain) || config.feedback_gain < 0.0 ||
        config.feedback_gain > 1.0) {
        fail(error, EuvDoseLoopStatus::InvalidArgument,
             "invalid argument: feedback_gain must be finite and in [0, 1]");
        return false;
    }
    if (!std::isfinite(config.convergence_tolerance) ||
        config.convergence_tolerance <= 0.0) {
        fail(error, EuvDoseLoopStatus::InvalidArgument,
             "invalid argument: convergence_tolerance must be finite and > 0");
        return false;
    }
    return true;
}

/*
 * 自写 64 位 avalanche 混合（splitmix 风格常数，代码自研）：
 * 先混合 pulse_index，再与 seed 混合，得到与调用顺序无关的 64 位散列。
 * 没有状态、没有随机数库；换 seed 会使几乎全部输出位改变。
 */
std::uint64_t mix64(std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

/* 返回 [-1, 1) 内的确定性归一化扰动因子。 */
double disturbance_factor(std::uint32_t seed, std::size_t index) {
    const std::uint64_t mixed_index =
        mix64(static_cast<std::uint64_t>(index) + 0x9e3779b97f4a7c15ULL);
    const std::uint64_t hash = mix64(mixed_index ^ static_cast<std::uint64_t>(seed));
    const double unit = static_cast<double>(hash >> 11) * (1.0 / kTwoPow53);
    return 2.0 * unit - 1.0;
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

const char* euv_dose_loop_status_name(EuvDoseLoopStatus status) {
    switch (status) {
        case EuvDoseLoopStatus::Ok:
            return "ok";
        case EuvDoseLoopStatus::InvalidArgument:
            return "invalid_argument";
        case EuvDoseLoopStatus::InvalidOutput:
            return "invalid_output";
        case EuvDoseLoopStatus::Diverged:
            return "diverged";
    }
    return "unknown";
}

EuvDoseLoopStatus euv_dose_loop_run(
    const EuvDoseLoopConfig& config,
    EuvDoseLoopResult* out,
    std::string* error) {
    if (out == nullptr || error == nullptr) {
        return fail(error, EuvDoseLoopStatus::InvalidOutput,
                    "invalid output: out and error pointers must be non-null");
    }
    if (!validate_config(config, error)) {
        return EuvDoseLoopStatus::InvalidArgument;
    }

    /*
     * 全部校验通过后才构造局部结果；任何运行期非有限量都不触碰 *out。
     * nominal 由有限正数除以 >= 2 的计数而来，必然有限。
     */
    const double nominal =
        config.target_dose / static_cast<double>(config.pulse_count);

    EuvDoseLoopResult result;
    result.samples.reserve(config.pulse_count);

    double accumulated = 0.0;

    for (std::size_t i = 0u; i < config.pulse_count; ++i) {
        const double time =
            static_cast<double>(i) * config.pulse_period_tu;
        if (!std::isfinite(time)) {
            return fail(error, EuvDoseLoopStatus::Diverged,
                        "diverged: pulse time is non-finite");
        }

        double commanded = nominal;
        double feedback_correction = 0.0;
        if (i > 0u) {
            const double remaining =
                static_cast<double>(config.pulse_count - i);
            /*
             * 反馈源必须是“相对名义进度表的累计误差”，不是 target - accumulated。
             * 后者在未打完时天然包含剩余脉冲的名义剂量，会让 gain>0 无扰动时
             * 系统性过剂量。schedule_error>0 表示落后进度，应加大下一脉冲。
             */
            const double ideal_before =
                nominal * static_cast<double>(i);
            const double schedule_error = ideal_before - accumulated;
            if (!std::isfinite(schedule_error)) {
                return fail(error, EuvDoseLoopStatus::Diverged,
                            "diverged: schedule error is non-finite");
            }
            commanded = nominal +
                        config.feedback_gain * schedule_error / remaining;
            if (commanded < 0.0) {
                commanded = 0.0; /* clamp 到 >= 0；+inf 与 NaN 不被 clamp */
            }
            feedback_correction = commanded - nominal;
        }
        if (!std::isfinite(commanded) || !std::isfinite(feedback_correction)) {
            return fail(error, EuvDoseLoopStatus::Diverged,
                        "diverged: commanded dose is non-finite");
        }

        const double disturbance =
            disturbance_factor(config.seed, i) * config.disturbance_amplitude;
        const double actual = commanded * (1.0 + disturbance);
        if (!std::isfinite(actual)) {
            return fail(error, EuvDoseLoopStatus::Diverged,
                        "diverged: actual pulse dose is non-finite");
        }

        accumulated += actual;
        if (!std::isfinite(accumulated)) {
            return fail(error, EuvDoseLoopStatus::Diverged,
                        "diverged: accumulated dose is non-finite");
        }
        const double dose_error = config.target_dose - accumulated;
        if (!std::isfinite(dose_error)) {
            return fail(error, EuvDoseLoopStatus::Diverged,
                        "diverged: dose error is non-finite");
        }

        EuvDoseLoopSample sample;
        sample.pulse_index = i;
        sample.time = time;
        sample.commanded_pulse_dose = commanded;
        sample.actual_pulse_dose = actual;
        sample.accumulated_dose = accumulated;
        sample.dose_error = dose_error;
        sample.feedback_correction = feedback_correction;
        result.samples.push_back(sample);
    }

    result.final_dose = accumulated;
    result.final_abs_error = std::fabs(config.target_dose - accumulated);
    result.final_rel_error = result.final_abs_error / config.target_dose;
    result.converged =
        result.final_rel_error <= config.convergence_tolerance;

    *out = std::move(result);
    error->clear();
    return EuvDoseLoopStatus::Ok;
}

std::string euv_dose_loop_result_json(const EuvDoseLoopResult& result) {
    std::ostringstream stream;
    stream << "{\"fidelity_level\":\"teaching_v0.1\","
              "\"source\":\"assumption\","
              "\"teaching_scale\":true,"
              "\"non_engineering_grade\":true,"
              "\"pulse_count\":"
           << result.samples.size()
           << ",\"final_dose\":" << json_number(result.final_dose)
           << ",\"final_abs_error\":" << json_number(result.final_abs_error)
           << ",\"final_rel_error\":" << json_number(result.final_rel_error)
           << ",\"converged\":"
           << (result.converged ? "true" : "false") << "}";
    return stream.str();
}
