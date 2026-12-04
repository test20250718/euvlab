#include "DeviceTimeline.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

/*
 * PR6-05：自研教学时序。教学级 L0 / 非工程级。
 *
 * 所有数值都是教学假设；tu 不绑定物理秒，du 不绑定 nm/m。故障只是对
 * PR6-03 布局与 PR6-04 追迹结果的教学联动，不替代 PR5 的统计模型。
 */

namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;
constexpr double kTwoPow53 = 9007199254740992.0;  // 2^53，53 位尾数分母
constexpr std::uint64_t kGolden = 0x9e3779b97f4a7c15ULL;
constexpr std::uint64_t kMaxSampleIndex = 4000000000000000000ULL;

constexpr char kTagDroplet[] = "droplet";
constexpr char kTagLaser[] = "laser";
constexpr char kTagSource[] = "source_power_drop";
constexpr char kTagContamination[] = "contamination_spike";
constexpr char kTagDesyncSign[] = "stage_desync_sign";
constexpr char kTagDesyncMagnitude[] = "stage_desync_magnitude";

bool fail(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

bool fault_valid(const std::string& fault) {
    return fault == "none" || fault == "source_power_drop" ||
           fault == "stage_desync" || fault == "contamination_spike" ||
           fault == "combined";
}

/* 自写 64 位 avalanche 混合（splitmix64 风格常量，代码自研）。 */
std::uint64_t mix64(std::uint64_t value) {
    value += kGolden;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

/* FNV-1a 风格字节折叠，得到通道 tag 的 64 位基值。 */
std::uint64_t tag_basis(const char* tag) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const char* cursor = tag; *cursor != '\0'; ++cursor) {
        hash ^= static_cast<std::uint64_t>(
            static_cast<unsigned char>(*cursor));
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

/* 抖动只由 (seed, sample_index, tag) 决定，与调用顺序/时钟/全局状态无关。 */
std::uint64_t channel(std::uint32_t seed, std::uint64_t sample_index,
                      const char* tag) {
    return mix64(tag_basis(tag) ^
                 (static_cast<std::uint64_t>(seed) * kGolden) ^
                 mix64(sample_index));
}

/* 取高 53 位作尾数，unit ∈ [0,1)，边界不会得到 inf/NaN。 */
double unit(std::uint32_t seed, std::uint64_t sample_index,
            const char* tag) {
    return static_cast<double>(
               channel(seed, sample_index, tag) >> 11) *
           (1.0 / kTwoPow53);
}

/* 相邻两个样本线性插值，避免抖动在样本边界跳变；frac ∈ [0,1]。 */
double smooth_unit(std::uint32_t seed, std::uint64_t sample_index,
                   double frac, const char* tag) {
    const double left = unit(seed, sample_index, tag);
    const double right = unit(seed, sample_index + 1u, tag);
    return (1.0 - frac) * left + frac * right;
}

double clamp01(double value) {
    if (!std::isfinite(value) || value <= 0.0) {
        return 0.0;
    }
    return value >= 1.0 ? 1.0 : value;
}

double clamp_range(double value, double half_span) {
    return std::max(-half_span, std::min(half_span, value));
}

double fract_nonnegative(double value) {
    const double result = value - std::floor(value);
    return (result >= 0.0 && result < 1.0) ? result : 0.0;
}

/* sample_index = floor(time_tu / period) + 1；period=0 时固定为 1。 */
bool sample_of(double time_tu, double period, double* phase_raw,
               std::uint64_t* sample_index) {
    if (period <= 0.0) {
        *phase_raw = 0.0;
        *sample_index = 1u;
        return true;
    }
    const double raw = time_tu / period;
    if (!std::isfinite(raw)) {
        return false;
    }
    const double floored = std::floor(raw);
    if (floored > static_cast<double>(kMaxSampleIndex)) {
        *sample_index = kMaxSampleIndex;
    } else {
        *sample_index = static_cast<std::uint64_t>(floored) + 1u;
    }
    *phase_raw = raw;
    return true;
}

bool validate_config(const EuvDeviceTimelineConfig& config,
                     std::string* error) {
    struct Field {
        const char* name;
        double value;
        double upper;  // < 0 表示只要求非负有限
    };
    const Field fields[] = {
        {"droplet_period_tu", config.droplet_period_tu, -1.0},
        {"droplet_span_du", config.droplet_span_du, -1.0},
        {"droplet_jitter_du", config.droplet_jitter_du, -1.0},
        {"laser_period_tu", config.laser_period_tu, -1.0},
        {"laser_phase_jitter", config.laser_phase_jitter, -1.0},
        {"laser_pulse_window", config.laser_pulse_window, 1.0},
        {"stage_period_tu", config.stage_period_tu, -1.0},
        {"stage_baseline_amplitude_du", config.stage_baseline_amplitude_du,
         -1.0},
        {"stage_desync_amplitude_du", config.stage_desync_amplitude_du, -1.0},
        {"source_drop_strength", config.source_drop_strength, 1.0},
        {"contamination_strength", config.contamination_strength, 1.0},
    };
    for (const Field& field : fields) {
        if (!std::isfinite(field.value) || field.value < 0.0 ||
            (field.upper >= 0.0 && field.value > field.upper)) {
            return fail(error, std::string("配置字段 ") + field.name +
                                   " 必须是有限非负数（有上界的字段不得超过上界）");
        }
    }
    return true;
}

const EuvDeviceComponent* find_stage(const EuvDeviceLayout& layout) {
    for (const EuvDeviceComponent& component : layout.components) {
        if (component.id == "stage") {
            return &component;
        }
    }
    return nullptr;
}

bool validate_outputs(const EuvDeviceLayout& layout,
                      const EuvDeviceTraceResult& trace,
                      std::string* error) {
    const EuvDeviceComponent* stage = find_stage(layout);
    if (stage == nullptr) {
        return fail(error, "layout 缺少 stage 组件");
    }
    if (stage->points.empty()) {
        return fail(error, "stage 组件的折线点数必须 >= 1");
    }
    for (EuvDeviceVec2 point : stage->points) {
        if (!std::isfinite(point.x) || !std::isfinite(point.z)) {
            return fail(error, "stage 组件折线顶点含 NaN 或 inf");
        }
    }
    for (const EuvDeviceRay& ray : trace.rays) {
        if (!std::isfinite(ray.intensity)) {
            return fail(error, "trace.rays[].intensity 含 NaN 或 inf");
        }
    }
    for (const EuvDeviceHit& hit : trace.hits) {
        if (!std::isfinite(hit.intensity)) {
            return fail(error, "trace.hits[].intensity 含 NaN 或 inf");
        }
    }
    return true;
}

}  // namespace

bool euv_device_apply_timeline_ex(double time_tu,
                                  std::uint32_t seed,
                                  const std::string& fault,
                                  const EuvDeviceTimelineConfig* config,
                                  EuvDeviceLayout* layout,
                                  EuvDeviceTraceResult* trace,
                                  EuvDeviceAnimation* animation,
                                  std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    if (layout == nullptr || trace == nullptr || animation == nullptr) {
        return fail(error, "输出指针 layout / trace / animation 不能为空");
    }
    if (!fault_valid(fault)) {
        return fail(error,
                    "fault 必须是 none|source_power_drop|stage_desync|"
                    "contamination_spike|combined 之一");
    }
    if (!std::isfinite(time_tu) || time_tu < 0.0) {
        return fail(error, "time_tu 必须是有限数且 >= 0");
    }
    const EuvDeviceTimelineConfig effective =
        config != nullptr ? *config : EuvDeviceTimelineConfig();
    if (!validate_config(effective, error)) {
        return false;
    }
    if (!validate_outputs(*layout, *trace, error)) {
        return false;
    }

    // 统一的采样索引：所有抖动通道共用同一个 (seed, sample_index)。
    double droplet_raw = 0.0;
    std::uint64_t sample_index = 1u;
    if (!sample_of(time_tu, effective.droplet_period_tu, &droplet_raw,
                   &sample_index)) {
        return fail(error, "time_tu / droplet_period_tu 溢出为 inf");
    }
    const double frac = effective.droplet_period_tu > 0.0
                            ? fract_nonnegative(droplet_raw)
                            : 0.0;

    // 锡滴 Z：锯齿下降 + 相邻样本插值抖动；周期/抖动为 0 时仅保留锯齿。
    double droplet_z = 0.0;
    if (effective.droplet_span_du > 0.0) {
        const double jitter =
            (smooth_unit(seed, sample_index, frac, kTagDroplet) - 0.5) *
            effective.droplet_jitter_du;
        droplet_z = clamp_range(
            effective.droplet_span_du *
                    (1.0 - 2.0 * fract_nonnegative(droplet_raw)) +
                jitter,
            effective.droplet_span_du);
    }

    // 激光相位：周期自身推进，抖动是 (seed, sample_index) 的教学附加量。
    double laser_phase = 0.0;
    if (effective.laser_period_tu > 0.0) {
        const double jitter =
            (smooth_unit(seed, sample_index, frac, kTagLaser) - 0.5) *
            effective.laser_phase_jitter;
        laser_phase = fract_nonnegative(time_tu / effective.laser_period_tu +
                                        jitter);
    }
    const bool laser_pulse_on = laser_phase < effective.laser_pulse_window;

    // 平台时间基线：与故障无关，所有 fault 下取值一致。
    double stage_baseline = 0.0;
    if (effective.stage_period_tu > 0.0 &&
        effective.stage_baseline_amplitude_du > 0.0) {
        const double angle = kTwoPi * time_tu / effective.stage_period_tu;
        if (std::isfinite(angle)) {
            stage_baseline =
                effective.stage_baseline_amplitude_du * std::sin(angle);
        }
    }

    // 故障附加：系数为 0 时关闭对应效应，不伪造故障。
    double intensity_factor = 1.0;
    double stage_extra = 0.0;
    const bool has_source = fault == "source_power_drop" || fault == "combined";
    const bool has_contamination =
        fault == "contamination_spike" || fault == "combined";
    const bool has_desync = fault == "stage_desync" || fault == "combined";

    if (has_source && effective.source_drop_strength > 0.0) {
        const double unit_source =
            smooth_unit(seed, sample_index, frac, kTagSource);
        intensity_factor *= 1.0 -
                            effective.source_drop_strength *
                                (0.5 + 0.5 * unit_source);
    }
    if (has_contamination && effective.contamination_strength > 0.0) {
        const double unit_contamination =
            smooth_unit(seed, sample_index, frac, kTagContamination);
        intensity_factor *= 1.0 -
                            effective.contamination_strength *
                                (0.4 + 0.6 * unit_contamination);
    }
    intensity_factor = clamp01(intensity_factor);

    if (has_desync && effective.stage_desync_amplitude_du > 0.0) {
        const std::uint64_t sign_hash =
            channel(seed, sample_index, kTagDesyncSign);
        const double sign = (sign_hash & 1ULL) != 0ULL ? 1.0 : -1.0;
        const double unit_magnitude =
            unit(seed, sample_index, kTagDesyncMagnitude);
        stage_extra = sign * effective.stage_desync_amplitude_du *
                      (0.5 + 0.5 * unit_magnitude);
    }

    const double stage_offset = stage_baseline + stage_extra;
    if (!std::isfinite(droplet_z) || !std::isfinite(laser_phase) ||
        !std::isfinite(stage_offset) || !std::isfinite(intensity_factor)) {
        return fail(error, "动画状态出现 NaN 或 inf");
    }

    // 所有校验完成后才写输出：失败路径绝不产生部分结果。
    EuvDeviceLayout next_layout = *layout;
    EuvDeviceComponent* stage = nullptr;
    for (EuvDeviceComponent& component : next_layout.components) {
        if (component.id == "stage") {
            stage = &component;
            break;
        }
    }
    for (EuvDeviceVec2& point : stage->points) {
        point.x += stage_offset;
    }

    EuvDeviceTraceResult next_trace = *trace;
    if (intensity_factor != 1.0) {
        for (EuvDeviceRay& ray : next_trace.rays) {
            ray.intensity = clamp01(ray.intensity * intensity_factor);
        }
        for (EuvDeviceHit& hit : next_trace.hits) {
            hit.intensity = clamp01(hit.intensity * intensity_factor);
        }
    }

    EuvDeviceAnimation next_animation;
    next_animation.droplet_z_du = droplet_z;
    next_animation.laser_phase = laser_phase;
    next_animation.laser_pulse_on = laser_pulse_on;
    next_animation.stage_offset_x_du = stage_offset;
    next_animation.intensity_factor = intensity_factor;
    next_animation.fault = fault;

    *layout = std::move(next_layout);
    *trace = std::move(next_trace);
    *animation = std::move(next_animation);
    return true;
}

bool euv_device_apply_timeline(double time_tu,
                               std::uint32_t seed,
                               const std::string& fault,
                               EuvDeviceLayout* layout,
                               EuvDeviceTraceResult* trace,
                               EuvDeviceAnimation* animation,
                               std::string* error) {
    return euv_device_apply_timeline_ex(time_tu, seed, fault, nullptr, layout,
                                        trace, animation, error);
}

std::string euv_device_animation_to_json(const EuvDeviceAnimation& animation) {
    nlohmann::json root;
    root["fidelity_level"] = "teaching_v0.1";
    root["fault"] = animation.fault;
    root["droplet_z_du"] = animation.droplet_z_du;
    root["laser_phase"] = animation.laser_phase;
    root["laser_pulse_on"] = animation.laser_pulse_on;
    root["stage_offset_x_du"] = animation.stage_offset_x_du;
    root["intensity_factor"] = animation.intensity_factor;
    return root.dump();
}
