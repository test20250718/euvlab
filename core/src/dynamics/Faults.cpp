/*
 * PR5-05: 故障注入与种子复现（教学级 L0 / 非工程级）。
 *
 * 精度话术：全部公式与参数都是教学假设（source="assumption"），不是机台真值；
 * 不声明物理精度等级，不声明实测地位，不承诺数值精度等级。
 * 起始抖动只用于演示"按种子可复现"，不代表真实机台事件的时间分布。
 * 自研实现，不引入第三方库，不使用 <random>/时钟/全局可变状态；
 * 客户数据不上传。
 */

#include "Faults.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr double kTwoPow53 = 9007199254740992.0; /* 2^53，53 位尾数分母 */
constexpr std::uint64_t kGolden = 0x9e3779b97f4a7c15ULL;

const char* const kSourceDropTag = "source_drop";
const char* const kDesyncTag = "stage_desync";
const char* const kContaminationTag = "contamination_spike";

EuvFaultStatus fail(std::string* error, EuvFaultStatus status,
                    const char* message) {
    if (error != nullptr) {
        *error = message;
    }
    return status;
}

bool kind_valid(EuvFaultKind kind) {
    switch (kind) {
        case EuvFaultKind::None:
        case EuvFaultKind::SourcePowerDrop:
        case EuvFaultKind::StageDesync:
        case EuvFaultKind::ContaminationSpike:
        case EuvFaultKind::Combined:
            return true;
    }
    return false;
}

bool validate_config(const EuvFaultConfig& config, std::string* error) {
    if (config.sample_count < 2u) {
        fail(error, EuvFaultStatus::InvalidArgument,
             "invalid argument: sample_count must be >= 2");
        return false;
    }
    if (!std::isfinite(config.sample_period_tu) ||
        config.sample_period_tu < 0.0) {
        fail(error, EuvFaultStatus::InvalidArgument,
             "invalid argument: sample_period_tu must be finite and >= 0");
        return false;
    }
    if (!std::isfinite(config.source_drop_start) ||
        config.source_drop_start < 0.0) {
        fail(error, EuvFaultStatus::InvalidArgument,
             "invalid argument: source_drop_start must be finite and >= 0");
        return false;
    }
    if (!std::isfinite(config.source_drop_duration) ||
        config.source_drop_duration <= 0.0) {
        fail(error, EuvFaultStatus::InvalidArgument,
             "invalid argument: source_drop_duration must be finite and > 0");
        return false;
    }
    if (!std::isfinite(config.source_drop_factor) ||
        config.source_drop_factor < 0.0 || config.source_drop_factor > 1.0) {
        fail(error, EuvFaultStatus::InvalidArgument,
             "invalid argument: source_drop_factor must be finite and in [0, 1]");
        return false;
    }
    if (!std::isfinite(config.desync_start) || config.desync_start < 0.0) {
        fail(error, EuvFaultStatus::InvalidArgument,
             "invalid argument: desync_start must be finite and >= 0");
        return false;
    }
    if (!std::isfinite(config.desync_duration) ||
        config.desync_duration <= 0.0) {
        fail(error, EuvFaultStatus::InvalidArgument,
             "invalid argument: desync_duration must be finite and > 0");
        return false;
    }
    if (!std::isfinite(config.desync_offset) || config.desync_offset < 0.0) {
        fail(error, EuvFaultStatus::InvalidArgument,
             "invalid argument: desync_offset must be finite and >= 0");
        return false;
    }
    if (!std::isfinite(config.contamination_spike_start) ||
        config.contamination_spike_start < 0.0) {
        fail(error, EuvFaultStatus::InvalidArgument,
             "invalid argument: contamination_spike_start must be finite and >= 0");
        return false;
    }
    if (!std::isfinite(config.contamination_spike_duration) ||
        config.contamination_spike_duration <= 0.0) {
        fail(error, EuvFaultStatus::InvalidArgument,
             "invalid argument: contamination_spike_duration must be finite and > 0");
        return false;
    }
    if (!std::isfinite(config.contamination_spike_factor) ||
        config.contamination_spike_factor <= 0.0 ||
        config.contamination_spike_factor > 1.0) {
        fail(error, EuvFaultStatus::InvalidArgument,
             "invalid argument: contamination_spike_factor must be finite and "
             "in (0, 1]");
        return false;
    }
    return true;
}

/* 自写 64 位 avalanche 混合（splitmix 风格常量，代码自研）。 */
std::uint64_t mix64(std::uint64_t value) {
    value += kGolden;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

/* 事件 tag 的字节折叠（FNV 风格 64 位基常量与素数，代码自研）。 */
std::uint64_t tag_basis(const char* tag) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const char* cursor = tag; *cursor != '\0'; ++cursor) {
        hash ^= static_cast<std::uint64_t>(
            static_cast<unsigned char>(*cursor));
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

/* 只由 (seed, tag) 决定，与调用顺序、时钟和其他事件无关。 */
std::uint64_t event_hash(std::uint32_t seed, const char* tag) {
    return mix64(tag_basis(tag) ^
                 (static_cast<std::uint64_t>(seed) * kGolden));
}

/* 取高 53 位作尾数，unit ∈ [0, 1)。 */
double event_unit(std::uint32_t seed, const char* tag) {
    return static_cast<double>(event_hash(seed, tag) >> 11) *
           (1.0 / kTwoPow53);
}

/*
 * 起始抖动 ∈ [-0.25*period, +0.25*period)：
 * 2*unit-1 ∈ [-1, 1)，乘 0.25*period 得半开区间；period=0 时恒为 0。
 */
double event_jitter(std::uint32_t seed, const char* tag, double period) {
    return (2.0 * event_unit(seed, tag) - 1.0) * 0.25 * period;
}

/* 失步符号：独立混合通道取最低位，只由 (seed, "stage_desync") 决定。 */
bool desync_positive(std::uint32_t seed) {
    const std::uint64_t hash =
        mix64(event_hash(seed, kDesyncTag) ^ 0xa0761d6478bd642fULL);
    return (hash & 1ULL) != 0;
}

bool make_event(EuvFaultEvent* event, const char* tag, double start,
                double duration, double magnitude, double jitter,
                std::string* error) {
    event->id = tag;
    event->time = start + jitter;
    event->magnitude = magnitude;
    event->duration = duration;
    if (!std::isfinite(event->time) ||
        !std::isfinite(event->time + event->duration)) {
        fail(error, EuvFaultStatus::InvalidArgument,
             "invalid argument: event time or window end is not finite");
        return false;
    }
    return true;
}

/* 激活窗口含两端：time >= event.time && time <= event.time + duration。 */
bool active_at(double time, const EuvFaultEvent& event) {
    return time >= event.time && time <= event.time + event.duration;
}

bool event_less(const EuvFaultEvent& left, const EuvFaultEvent& right) {
    if (left.time != right.time) {
        return left.time < right.time;
    }
    return left.id < right.id;
}

std::string json_number(double value) {
    if (!std::isfinite(value)) {
        return "null";
    }
    std::ostringstream stream;
    stream << std::setprecision(17) << value;
    return stream.str();
}

void append_field(std::string& json, const char* name,
                  const std::string& value, bool comma) {
    if (comma) {
        json += ',';
    }
    json += '"';
    json += name;
    json += "\":";
    json += value;
}

}  // namespace

const char* euv_fault_status_name(EuvFaultStatus status) {
    switch (status) {
        case EuvFaultStatus::Ok:
            return "ok";
        case EuvFaultStatus::InvalidArgument:
            return "invalid_argument";
        case EuvFaultStatus::InvalidOutput:
            return "invalid_output";
    }
    return "unknown";
}

const char* euv_fault_kind_name(EuvFaultKind kind) {
    switch (kind) {
        case EuvFaultKind::None:
            return "none";
        case EuvFaultKind::SourcePowerDrop:
            return "source_power_drop";
        case EuvFaultKind::StageDesync:
            return "stage_desync";
        case EuvFaultKind::ContaminationSpike:
            return "contamination_spike";
        case EuvFaultKind::Combined:
            return "combined";
    }
    return "unknown";
}

EuvFaultStatus euv_fault_run(
    const EuvFaultConfig& config,
    EuvFaultKind kind,
    EuvFaultResult* out,
    std::string* error) {
    if (out == nullptr || error == nullptr) {
        return fail(error, EuvFaultStatus::InvalidOutput,
                    "invalid output: out and error pointers must be non-null");
    }
    if (!kind_valid(kind)) {
        return fail(error, EuvFaultStatus::InvalidArgument,
                    "invalid argument: unknown fault kind");
    }
    if (!validate_config(config, error)) {
        return EuvFaultStatus::InvalidArgument;
    }

    const bool source_enabled =
        kind == EuvFaultKind::SourcePowerDrop || kind == EuvFaultKind::Combined;
    const bool desync_enabled =
        kind == EuvFaultKind::StageDesync || kind == EuvFaultKind::Combined;
    const bool contamination_enabled =
        kind == EuvFaultKind::ContaminationSpike ||
        kind == EuvFaultKind::Combined;

    /* 所有校验在写入前完成；先构造局部结果，失败路径绝不触碰 *out。 */
    EuvFaultResult result;
    EuvFaultEvent source_event;
    EuvFaultEvent desync_event;
    EuvFaultEvent contamination_event;

    if (source_enabled &&
        !make_event(&source_event, kSourceDropTag, config.source_drop_start,
                    config.source_drop_duration, config.source_drop_factor,
                    event_jitter(config.seed, kSourceDropTag,
                                 config.sample_period_tu),
                    error)) {
        return EuvFaultStatus::InvalidArgument;
    }
    if (desync_enabled &&
        !make_event(&desync_event, kDesyncTag, config.desync_start,
                    config.desync_duration, config.desync_offset,
                    event_jitter(config.seed, kDesyncTag,
                                 config.sample_period_tu),
                    error)) {
        return EuvFaultStatus::InvalidArgument;
    }
    if (contamination_enabled &&
        !make_event(&contamination_event, kContaminationTag,
                    config.contamination_spike_start,
                    config.contamination_spike_duration,
                    config.contamination_spike_factor,
                    event_jitter(config.seed, kContaminationTag,
                                 config.sample_period_tu),
                    error)) {
        return EuvFaultStatus::InvalidArgument;
    }

    if (source_enabled) {
        result.events.push_back(source_event);
    }
    if (desync_enabled) {
        result.events.push_back(desync_event);
    }
    if (contamination_enabled) {
        result.events.push_back(contamination_event);
    }
    std::sort(result.events.begin(), result.events.end(), event_less);

    const bool sign_positive = desync_positive(config.seed);
    result.samples.reserve(config.sample_count);
    for (std::size_t i = 0u; i < config.sample_count; ++i) {
        EuvFaultSample sample;
        sample.time = static_cast<double>(i) * config.sample_period_tu;
        if (!std::isfinite(sample.time)) {
            return fail(error, EuvFaultStatus::InvalidArgument,
                        "invalid argument: sample time is not finite");
        }

        if (source_enabled && active_at(sample.time, source_event)) {
            sample.source_drop_active = true;
            sample.source_power_factor = config.source_drop_factor;
        }
        if (desync_enabled && active_at(sample.time, desync_event)) {
            sample.desync_active = true;
            sample.sync_error = sign_positive ? config.desync_offset
                                              : -config.desync_offset;
        }
        if (contamination_enabled &&
            active_at(sample.time, contamination_event)) {
            sample.contamination_spike_active = true;
            sample.transmission_factor = config.contamination_spike_factor;
        }
        result.samples.push_back(sample);
    }

    *out = result;
    error->clear();
    return EuvFaultStatus::Ok;
}

std::string euv_fault_script_json(
    const EuvFaultConfig& config,
    EuvFaultKind kind,
    const EuvFaultResult& result) {
    std::string json;
    json.reserve(2048u);
    json += "{\"fidelity_level\":\"teaching_v0.1\",";
    json += "\"source\":\"assumption\",";
    json += "\"teaching_scale\":true,";
    json += "\"non_engineering_grade\":true,";
    json += "\"scenario\":\"";
    json += euv_fault_kind_name(kind);
    json += "\",";

    append_field(json, "seed", std::to_string(config.seed), false);
    append_field(json, "sample_count", std::to_string(config.sample_count),
                 true);
    json += ",\"config\":{";
    append_field(json, "sample_count", std::to_string(config.sample_count),
                 false);
    append_field(json, "sample_period_tu",
                 json_number(config.sample_period_tu), true);
    append_field(json, "source_drop_start",
                 json_number(config.source_drop_start), true);
    append_field(json, "source_drop_duration",
                 json_number(config.source_drop_duration), true);
    append_field(json, "source_drop_factor",
                 json_number(config.source_drop_factor), true);
    append_field(json, "desync_start", json_number(config.desync_start), true);
    append_field(json, "desync_duration", json_number(config.desync_duration),
                 true);
    append_field(json, "desync_offset", json_number(config.desync_offset),
                 true);
    append_field(json, "contamination_spike_start",
                 json_number(config.contamination_spike_start), true);
    append_field(json, "contamination_spike_duration",
                 json_number(config.contamination_spike_duration), true);
    append_field(json, "contamination_spike_factor",
                 json_number(config.contamination_spike_factor), true);
    append_field(json, "seed", std::to_string(config.seed), true);
    json += "},\"events\":[";
    for (std::size_t i = 0u; i < result.events.size(); ++i) {
        const EuvFaultEvent& event = result.events[i];
        if (i > 0u) {
            json += ',';
        }
        json += "{\"id\":\"";
        json += event.id;
        json += "\",";
        append_field(json, "time", json_number(event.time), false);
        append_field(json, "magnitude", json_number(event.magnitude), true);
        append_field(json, "duration", json_number(event.duration), true);
        json += '}';
    }
    json += "]}";
    return json;
}
