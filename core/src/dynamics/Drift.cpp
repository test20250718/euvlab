/*
 * PR5-04: 源功率波动 / 污染衰减 / 热漂移（教学级 L0 / 非工程级）。
 *
 * 精度话术：全部公式都是教学假设（assumption），不是机台真值；
 * 不声明物理精度等级，不声明实测地位，不承诺数值精度等级。
 * 热漂移是渐近饱和的教学统计形式，不承诺真实机台热模型。
 * 自研实现，不引入第三方库，不使用 <random>/时钟/全局可变状态；
 * 客户数据不上传。
 */

#include "Drift.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>

namespace {

constexpr double kTwoPow53 = 9007199254740992.0; /* 2^53，53 位尾数分母 */

EuvDriftStatus fail(std::string* error, EuvDriftStatus status,
                    const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
    return status;
}

bool scenario_valid(EuvDriftScenario scenario) {
    switch (scenario) {
        case EuvDriftScenario::None:
        case EuvDriftScenario::SourcePowerFluctuation:
        case EuvDriftScenario::ContaminationDecay:
        case EuvDriftScenario::ThermalDrift:
        case EuvDriftScenario::All:
            return true;
    }
    return false;
}

bool validate_config(const EuvDriftConfig& config, std::string* error) {
    if (config.sample_count < 2u) {
        fail(error, EuvDriftStatus::InvalidArgument,
             "invalid argument: sample_count must be >= 2");
        return false;
    }
    if (!std::isfinite(config.sample_period_tu) ||
        config.sample_period_tu < 0.0) {
        fail(error, EuvDriftStatus::InvalidArgument,
             "invalid argument: sample_period_tu must be finite and >= 0");
        return false;
    }
    if (!std::isfinite(config.source_power_amplitude) ||
        config.source_power_amplitude < 0.0 ||
        config.source_power_amplitude >= 1.0) {
        fail(error, EuvDriftStatus::InvalidArgument,
             "invalid argument: source_power_amplitude must be finite and "
             "in [0, 1)");
        return false;
    }
    if (!std::isfinite(config.contamination_rate) ||
        config.contamination_rate < 0.0) {
        fail(error, EuvDriftStatus::InvalidArgument,
             "invalid argument: contamination_rate must be finite and >= 0");
        return false;
    }
    if (!std::isfinite(config.thermal_drift_rate) ||
        config.thermal_drift_rate < 0.0) {
        fail(error, EuvDriftStatus::InvalidArgument,
             "invalid argument: thermal_drift_rate must be finite and >= 0");
        return false;
    }
    if (!std::isfinite(config.thermal_time_constant) ||
        config.thermal_time_constant <= 0.0) {
        fail(error, EuvDriftStatus::InvalidArgument,
             "invalid argument: thermal_time_constant must be finite and > 0");
        return false;
    }
    return true;
}

/*
 * 自写 64 位 avalanche 混合（splitmix 风格常量，代码自研）：
 * 先混合采样序号，再与 seed 混合；与调用顺序、时钟、其他调用无关。
 */
std::uint64_t mix64(std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

/* 返回 [-1, 1) 内的确定性因子，仅由 (seed, i) 决定。 */
double source_fluctuation_factor(std::uint32_t seed, std::size_t index) {
    const std::uint64_t mixed_index =
        mix64(static_cast<std::uint64_t>(index) + 0x9e3779b97f4a7c15ULL);
    const std::uint64_t hash =
        mix64(mixed_index ^ static_cast<std::uint64_t>(seed));
    const double unit = static_cast<double>(hash >> 11) * (1.0 / kTwoPow53);
    return 2.0 * unit - 1.0;
}

/* 保证严格落在 [1-A, 1+A)：浮点舍入可能把最靠近上界的值抬到 1+A。 */
double source_power_factor(std::uint32_t seed, std::size_t index,
                           double amplitude) {
    const double upper = 1.0 + amplitude;
    double value = 1.0 + amplitude * source_fluctuation_factor(seed, index);
    if (value >= upper) {
        value = std::nextafter(upper, 0.0);
    }
    if (value < 1.0 - amplitude) {
        value = 1.0 - amplitude;
    }
    return value;
}

std::string json_number(double value) {
    if (!std::isfinite(value)) {
        return "null";
    }
    std::ostringstream stream;
    stream << std::setprecision(17) << value;
    return stream.str();
}

void append_parameter(std::string& json, const char* name,
                      const std::string& value) {
    json += "{\"name\":\"";
    json += name;
    json += "\",\"value\":";
    json += value;
    json += ",\"source\":\"assumption\"}";
}

}  // namespace

const char* euv_drift_status_name(EuvDriftStatus status) {
    switch (status) {
        case EuvDriftStatus::Ok:
            return "ok";
        case EuvDriftStatus::InvalidArgument:
            return "invalid_argument";
        case EuvDriftStatus::InvalidOutput:
            return "invalid_output";
    }
    return "unknown";
}

const char* euv_drift_scenario_name(EuvDriftScenario scenario) {
    switch (scenario) {
        case EuvDriftScenario::None:
            return "none";
        case EuvDriftScenario::SourcePowerFluctuation:
            return "source_power_fluctuation";
        case EuvDriftScenario::ContaminationDecay:
            return "contamination_decay";
        case EuvDriftScenario::ThermalDrift:
            return "thermal_drift";
        case EuvDriftScenario::All:
            return "all";
    }
    return "unknown";
}

EuvDriftStatus euv_drift_run(
    const EuvDriftConfig& config,
    EuvDriftScenario scenario,
    EuvDriftResult* out,
    std::string* error) {
    if (out == nullptr || error == nullptr) {
        return fail(error, EuvDriftStatus::InvalidOutput,
                    "invalid output: out and error pointers must be non-null");
    }
    if (!scenario_valid(scenario)) {
        return fail(error, EuvDriftStatus::InvalidArgument,
                    "invalid argument: unknown drift scenario");
    }
    if (!validate_config(config, error)) {
        return EuvDriftStatus::InvalidArgument;
    }

    const bool power_enabled =
        scenario == EuvDriftScenario::SourcePowerFluctuation ||
        scenario == EuvDriftScenario::All;
    const bool contamination_enabled =
        scenario == EuvDriftScenario::ContaminationDecay ||
        scenario == EuvDriftScenario::All;
    const bool thermal_enabled =
        scenario == EuvDriftScenario::ThermalDrift ||
        scenario == EuvDriftScenario::All;

    /* 所有校验通过后才构造局部结果，失败路径绝不触碰 *out。 */
    EuvDriftResult result;
    result.samples.reserve(config.sample_count);

    for (std::size_t i = 0u; i < config.sample_count; ++i) {
        EuvDriftSample sample;
        sample.time = static_cast<double>(i) * config.sample_period_tu;

        /* 入口校验保证 period 有限且 >= 0；此处只防 i*period 上溢。 */
        if (!std::isfinite(sample.time)) {
            return fail(error, EuvDriftStatus::InvalidArgument,
                        "invalid argument: sample time is not finite");
        }

        if (power_enabled) {
            sample.source_power_factor = source_power_factor(
                config.seed, i, config.source_power_amplitude);
        }
        if (contamination_enabled) {
            sample.transmission_factor =
                std::exp(-config.contamination_rate * sample.time);
        }
        if (thermal_enabled) {
            sample.focus_drift =
                config.thermal_drift_rate *
                (1.0 - std::exp(-sample.time / config.thermal_time_constant));
        }
        sample.effective_dose_factor =
            sample.source_power_factor * sample.transmission_factor;
        result.samples.push_back(sample);
    }

    *out = result;
    error->clear();
    return EuvDriftStatus::Ok;
}

std::string euv_drift_metadata_json(
    const EuvDriftConfig& config,
    EuvDriftScenario scenario) {
    std::string json;
    json.reserve(1024u);
    json += "{\"fidelity_level\":\"teaching_v0.1\",";
    json += "\"source\":\"assumption\",";
    json += "\"scenario\":\"";
    json += euv_drift_scenario_name(scenario);
    json += "\",\"";
    json += "teaching_scale\":true,\"non_engineering_grade\":true,";
    json += "\"parameters\":[";

    /* 逐项标注 assumption，项间以逗号分隔。 */
    const char* names[] = {"sample_count",
                           "sample_period_tu",
                           "source_power_amplitude",
                           "contamination_rate",
                           "thermal_drift_rate",
                           "thermal_time_constant",
                           "seed"};
    const std::string values[] = {
        std::to_string(config.sample_count),
        json_number(config.sample_period_tu),
        json_number(config.source_power_amplitude),
        json_number(config.contamination_rate),
        json_number(config.thermal_drift_rate),
        json_number(config.thermal_time_constant),
        std::to_string(config.seed)};
    for (std::size_t i = 0u; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (i > 0u) {
            json += ",";
        }
        append_parameter(json, names[i], values[i]);
    }

    json += "]}";
    return json;
}
