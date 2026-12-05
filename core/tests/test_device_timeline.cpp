/*
 * PR6-05 时序与故障联动测试：独立 main + CHECK 风格，不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只验证 du/tu 教学单位下的确定性、故障枚举语义、
 * 组件拓扑不变与强度缩放；不接真实机台参数，不声明物理精度。
 */

#include "DeviceTimeline.h"

#include "DeviceLayout.h"
#include "DeviceRayTrace.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);   \
            ++g_failures;                                                      \
        }                                                                      \
    } while (false)

constexpr double kTolerance = 1.0e-9;
constexpr std::uint32_t kSeed = 12345u;
constexpr double kTime = 1.25;

bool near(double actual, double expected, double tolerance = kTolerance) {
    return std::isfinite(actual) && std::isfinite(expected) &&
           std::fabs(actual - expected) <= tolerance;
}

bool is_fault(const std::string& value) {
    return value == "none" || value == "source_power_drop" ||
           value == "stage_desync" || value == "contamination_spike" ||
           value == "combined";
}

bool build_base(EuvDeviceLayout* layout, EuvDeviceTraceResult* trace) {
    std::string error;
    if (!euv_device_build_layout(nullptr, layout, &error)) {
        std::printf("FAIL build layout: %s\n", error.c_str());
        ++g_failures;
        return false;
    }
    // PR7-03：v2 拱形布局下的默认追迹必须真的产生命中，故障强度差才有意义。
    if (!euv_device_trace_rays(*layout, 21.0, nullptr, trace, &error)) {
        std::printf("FAIL build trace: %s\n", error.c_str());
        ++g_failures;
        return false;
    }
    if (trace->hits.empty()) {
        std::printf("FAIL build trace: v2 默认追迹没有 wafer 命中\n");
        ++g_failures;
        return false;
    }
    return true;
}

const EuvDeviceComponent* find_component(const EuvDeviceLayout& layout,
                                         const char* id) {
    for (const EuvDeviceComponent& component : layout.components) {
        if (component.id == id) {
            return &component;
        }
    }
    return nullptr;
}

bool same_layout(const EuvDeviceLayout& a, const EuvDeviceLayout& b) {
    if (a.components.size() != b.components.size() || a.source.x != b.source.x ||
        a.source.z != b.source.z ||
        a.emission_half_angle_deg != b.emission_half_angle_deg ||
        a.dose_brightness_factor != b.dose_brightness_factor ||
        a.projection_spread_du != b.projection_spread_du ||
        a.params.sigma != b.params.sigma || a.params.dose != b.params.dose ||
        a.params.na != b.params.na ||
        a.params.defocus_nm != b.params.defocus_nm ||
        a.params.peb_diffusion_nm != b.params.peb_diffusion_nm) {
        return false;
    }
    for (std::size_t i = 0; i < a.components.size(); ++i) {
        const EuvDeviceComponent& left = a.components[i];
        const EuvDeviceComponent& right = b.components[i];
        if (left.id != right.id || left.kind != right.kind ||
            left.label != right.label ||
            left.fidelity_level != right.fidelity_level ||
            left.points.size() != right.points.size()) {
            return false;
        }
        for (std::size_t j = 0; j < left.points.size(); ++j) {
            if (left.points[j].x != right.points[j].x ||
                left.points[j].z != right.points[j].z) {
                return false;
            }
        }
    }
    return true;
}

bool same_topology(const EuvDeviceLayout& a, const EuvDeviceLayout& b) {
    if (a.components.size() != b.components.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.components.size(); ++i) {
        if (a.components[i].id != b.components[i].id ||
            a.components[i].kind != b.components[i].kind ||
            a.components[i].points.size() != b.components[i].points.size()) {
            return false;
        }
    }
    return true;
}

bool same_trace(const EuvDeviceTraceResult& a, const EuvDeviceTraceResult& b) {
    if (a.rays.size() != b.rays.size() || a.hits.size() != b.hits.size() ||
        a.throughput != b.throughput || a.uniformity != b.uniformity) {
        return false;
    }
    for (std::size_t i = 0; i < a.rays.size(); ++i) {
        if (a.rays[i].id != b.rays[i].id ||
            a.rays[i].intensity != b.rays[i].intensity ||
            a.rays[i].bounces != b.rays[i].bounces ||
            a.rays[i].terminated_reason != b.rays[i].terminated_reason ||
            a.rays[i].points.size() != b.rays[i].points.size()) {
            return false;
        }
        for (std::size_t j = 0; j < a.rays[i].points.size(); ++j) {
            if (a.rays[i].points[j].x != b.rays[i].points[j].x ||
                a.rays[i].points[j].z != b.rays[i].points[j].z) {
                return false;
            }
        }
    }
    for (std::size_t i = 0; i < a.hits.size(); ++i) {
        if (a.hits[i].ray_id != b.hits[i].ray_id ||
            a.hits[i].point.x != b.hits[i].point.x ||
            a.hits[i].point.z != b.hits[i].point.z ||
            a.hits[i].intensity != b.hits[i].intensity) {
            return false;
        }
    }
    return true;
}

bool same_animation(const EuvDeviceAnimation& a, const EuvDeviceAnimation& b) {
    return a.droplet_z_du == b.droplet_z_du &&
           a.laser_phase == b.laser_phase &&
           a.laser_pulse_on == b.laser_pulse_on &&
           a.stage_offset_x_du == b.stage_offset_x_du &&
           a.intensity_factor == b.intensity_factor && a.fault == b.fault;
}

bool animation_finite(const EuvDeviceAnimation& animation) {
    return std::isfinite(animation.droplet_z_du) &&
           std::isfinite(animation.laser_phase) &&
           std::isfinite(animation.stage_offset_x_du) &&
           std::isfinite(animation.intensity_factor) &&
           animation.laser_phase >= 0.0 && animation.laser_phase < 1.0 &&
           animation.intensity_factor >= 0.0 &&
           animation.intensity_factor <= 1.0;
}

bool trace_intensities_finite(const EuvDeviceTraceResult& trace) {
    for (const EuvDeviceRay& ray : trace.rays) {
        if (!std::isfinite(ray.intensity) || ray.intensity < 0.0 ||
            ray.intensity > 1.0) {
            return false;
        }
    }
    for (const EuvDeviceHit& hit : trace.hits) {
        if (!std::isfinite(hit.intensity) || hit.intensity < 0.0 ||
            hit.intensity > 1.0) {
            return false;
        }
    }
    return true;
}

bool run(double time_tu, std::uint32_t seed, const std::string& fault,
         EuvDeviceLayout* layout, EuvDeviceTraceResult* trace,
         EuvDeviceAnimation* animation, std::string* error) {
    const bool ok = euv_device_apply_timeline(time_tu, seed, fault, layout,
                                              trace, animation, error);
    if (!ok) {
        std::printf("FAIL apply(%s): %s\n", fault.c_str(),
                    error != nullptr ? error->c_str() : "");
        ++g_failures;
    }
    return ok;
}

double stage_x(const EuvDeviceLayout& layout) {
    const EuvDeviceComponent* stage = find_component(layout, "stage");
    return stage == nullptr || stage->points.empty()
               ? std::numeric_limits<double>::quiet_NaN()
               : stage->points.front().x;
}

// PR7-03：故障联动断言必须建立在 v2 追迹的真实输出上。默认配置的
// wafer_hit / mask_absorbed / missed 三类分布见 docs/device/ray_trace_v2.md。
void test_v2_base_trace() {
    EuvDeviceLayout base_layout;
    EuvDeviceTraceResult base_trace;
    CHECK(build_base(&base_layout, &base_trace));
    int wafer = 0;
    int absorbed = 0;
    int missed = 0;
    for (const EuvDeviceRay& ray : base_trace.rays) {
        if (ray.terminated_reason == "wafer_hit") {
            ++wafer;
        } else if (ray.terminated_reason == "mask_absorbed") {
            ++absorbed;
        } else if (ray.terminated_reason == "missed") {
            ++missed;
        }
        if (ray.points.size() >= 3u) {
            CHECK(near(ray.points[2u].x, -70.0, 1.0e-12));
            CHECK(near(ray.points[2u].z, 0.0, 1.0e-12));
        }
    }
    CHECK(wafer > 0);
    CHECK(absorbed > 0);
    CHECK(missed > 0);
    CHECK(static_cast<int>(base_trace.hits.size()) == wafer);
    for (const EuvDeviceHit& hit : base_trace.hits) {
        CHECK(near(hit.point.z, -63.0, 1.0e-6));  // v2 水平晶圆
    }
}

void test_validation() {
    EuvDeviceLayout base_layout;
    EuvDeviceTraceResult base_trace;
    CHECK(build_base(&base_layout, &base_trace));
    CHECK(!base_trace.hits.empty());

    const char* bad_faults[] = {"", "bogus", "NONE", "none ",
                                "source_power_drop "};
    const double bad_times[] = {-0.001,
                                std::numeric_limits<double>::quiet_NaN(),
                                std::numeric_limits<double>::infinity(),
                                -std::numeric_limits<double>::infinity()};

    for (const char* bad : bad_faults) {
        EuvDeviceLayout layout = base_layout;
        EuvDeviceTraceResult trace = base_trace;
        EuvDeviceAnimation animation;
        std::string error = "sentinel";
        CHECK(!euv_device_apply_timeline(kTime, kSeed, bad, &layout, &trace,
                                         &animation, &error));
        CHECK(!error.empty());
        CHECK(error.find("fault") != std::string::npos);
        CHECK(same_layout(layout, base_layout));
        CHECK(same_trace(trace, base_trace));
        CHECK(animation.fault == "none");
        CHECK(animation.intensity_factor == 1.0);
    }
    for (double bad : bad_times) {
        EuvDeviceLayout layout = base_layout;
        EuvDeviceTraceResult trace = base_trace;
        EuvDeviceAnimation animation;
        std::string error = "sentinel";
        CHECK(!euv_device_apply_timeline(bad, kSeed, "none", &layout, &trace,
                                         &animation, &error));
        CHECK(!error.empty());
        CHECK(error.find("time_tu") != std::string::npos);
        CHECK(same_layout(layout, base_layout));
        CHECK(same_trace(trace, base_trace));
        CHECK(animation.fault == "none");
    }

    EuvDeviceLayout layout = base_layout;
    EuvDeviceTraceResult trace = base_trace;
    EuvDeviceAnimation animation;
    std::string error;
    CHECK(!euv_device_apply_timeline(kTime, kSeed, "none", nullptr, &trace,
                                     &animation, &error));
    CHECK(!euv_device_apply_timeline(kTime, kSeed, "none", &layout, nullptr,
                                     &animation, &error));
    CHECK(!euv_device_apply_timeline(kTime, kSeed, "none", &layout, &trace,
                                     nullptr, &error));
    CHECK(same_layout(layout, base_layout));
    CHECK(same_trace(trace, base_trace));

    EuvDeviceTimelineConfig bad_config;
    bad_config.droplet_period_tu =
        std::numeric_limits<double>::quiet_NaN();
    CHECK(!euv_device_apply_timeline_ex(kTime, kSeed, "none", &bad_config,
                                        &layout, &trace, &animation, &error));
    CHECK(!error.empty());
    bad_config = EuvDeviceTimelineConfig();
    bad_config.source_drop_strength = -0.1;
    CHECK(!euv_device_apply_timeline_ex(kTime, kSeed, "none", &bad_config,
                                        &layout, &trace, &animation, &error));
    CHECK(same_layout(layout, base_layout));
}

void test_fault_enumeration() {
    EuvDeviceLayout base_layout;
    EuvDeviceTraceResult base_trace;
    CHECK(build_base(&base_layout, &base_trace));
    const char* faults[] = {"none", "source_power_drop", "stage_desync",
                            "contamination_spike", "combined"};
    for (const char* fault : faults) {
        EuvDeviceLayout layout = base_layout;
        EuvDeviceTraceResult trace = base_trace;
        EuvDeviceAnimation animation;
        std::string error = "sentinel";
        CHECK(run(kTime, kSeed, fault, &layout, &trace, &animation, &error));
        CHECK(error.empty());
        CHECK(is_fault(animation.fault));
        CHECK(animation.fault == fault);
        CHECK(animation_finite(animation));
        CHECK(trace_intensities_finite(trace));
        CHECK(trace.rays.size() == base_trace.rays.size());
        CHECK(trace.hits.size() == base_trace.hits.size());
        CHECK(near(trace.throughput, base_trace.throughput));
        CHECK(near(trace.uniformity, base_trace.uniformity));
        CHECK(same_topology(base_layout, layout));
        CHECK(layout.components.size() == 10u);
        const EuvDeviceComponent* stage = find_component(layout, "stage");
        CHECK(stage != nullptr);
        if (stage != nullptr) {
            for (EuvDeviceVec2 point : stage->points) {
                CHECK(std::isfinite(point.x) && std::isfinite(point.z));
            }
        }
    }
}

void test_none_passthrough() {
    EuvDeviceLayout base_layout;
    EuvDeviceTraceResult base_trace;
    CHECK(build_base(&base_layout, &base_trace));
    EuvDeviceLayout layout = base_layout;
    EuvDeviceTraceResult trace = base_trace;
    EuvDeviceAnimation animation;
    std::string error;
    CHECK(run(1.75, kSeed, "none", &layout, &trace, &animation, &error));
    CHECK(animation.intensity_factor == 1.0);
    CHECK(!same_layout(layout, base_layout));  // 时间基线运动仍允许
    CHECK(same_topology(layout, base_layout));
    CHECK(trace.rays.size() == base_trace.rays.size());
    for (std::size_t i = 0; i < trace.rays.size(); ++i) {
        CHECK(trace.rays[i].intensity == base_trace.rays[i].intensity);
    }
    for (std::size_t i = 0; i < trace.hits.size(); ++i) {
        CHECK(trace.hits[i].intensity == base_trace.hits[i].intensity);
    }
    CHECK(trace.hits.size() == base_trace.hits.size());
    CHECK(!trace.hits.empty());
}

void test_determinism_and_json() {
    EuvDeviceLayout base_layout;
    EuvDeviceTraceResult base_trace;
    CHECK(build_base(&base_layout, &base_trace));

    EuvDeviceLayout first_layout = base_layout;
    EuvDeviceTraceResult first_trace = base_trace;
    EuvDeviceAnimation first_animation;
    std::string first_error;
    CHECK(run(0.9375, 777u, "combined", &first_layout, &first_trace,
              &first_animation, &first_error));

    EuvDeviceLayout second_layout = base_layout;
    EuvDeviceTraceResult second_trace = base_trace;
    EuvDeviceAnimation second_animation;
    std::string second_error;
    CHECK(run(0.9375, 777u, "combined", &second_layout, &second_trace,
              &second_animation, &second_error));
    CHECK(same_layout(first_layout, second_layout));
    CHECK(same_trace(first_trace, second_trace));
    CHECK(same_animation(first_animation, second_animation));
    const std::string first_json = euv_device_animation_to_json(first_animation);
    const std::string second_json =
        euv_device_animation_to_json(second_animation);
    CHECK(first_json == second_json);

    EuvDeviceLayout other_layout = base_layout;
    EuvDeviceTraceResult other_trace = base_trace;
    EuvDeviceAnimation other_animation;
    std::string other_error;
    CHECK(run(0.9375, 778u, "combined", &other_layout, &other_trace,
              &other_animation, &other_error));
    const bool seed_changes_something =
        !same_animation(first_animation, other_animation) ||
        !same_layout(first_layout, other_layout);
    CHECK(seed_changes_something);
    CHECK(euv_device_animation_to_json(other_animation) != first_json);

    const nlohmann::json parsed = nlohmann::json::parse(first_json);
    CHECK(parsed.is_object());
    CHECK(parsed["fidelity_level"].is_string());
    CHECK(parsed["fault"].is_string());
    CHECK(parsed["droplet_z_du"].is_number());
    CHECK(parsed["laser_phase"].is_number());
    CHECK(parsed["laser_pulse_on"].is_boolean());
    CHECK(parsed["stage_offset_x_du"].is_number());
    CHECK(parsed["intensity_factor"].is_number());
    CHECK(parsed["fault"].get<std::string>() == "combined");
    CHECK(parsed["laser_phase"].get<double>() >= 0.0);
    CHECK(parsed["laser_phase"].get<double>() < 1.0);
    CHECK(parsed["intensity_factor"].get<double>() >= 0.0);
    CHECK(parsed["intensity_factor"].get<double>() <= 1.0);
}

void test_fault_effects() {
    EuvDeviceLayout base_layout;
    EuvDeviceTraceResult base_trace;
    CHECK(build_base(&base_layout, &base_trace));
    CHECK(!base_trace.hits.empty());

    EuvDeviceAnimation none_animation;
    EuvDeviceLayout none_layout = base_layout;
    EuvDeviceTraceResult none_trace = base_trace;
    std::string error;
    CHECK(run(kTime, kSeed, "none", &none_layout, &none_trace, &none_animation,
              &error));

    EuvDeviceAnimation source_animation;
    EuvDeviceLayout source_layout = base_layout;
    EuvDeviceTraceResult source_trace = base_trace;
    CHECK(run(kTime, kSeed, "source_power_drop", &source_layout, &source_trace,
              &source_animation, &error));
    CHECK(source_animation.intensity_factor < none_animation.intensity_factor);
    CHECK(source_animation.intensity_factor < 1.0);
    CHECK(near(stage_x(source_layout), stage_x(none_layout)));
    bool source_hit_lower = false;
    for (std::size_t i = 0; i < source_trace.hits.size(); ++i) {
        CHECK(source_trace.hits[i].intensity <= none_trace.hits[i].intensity);
        if (none_trace.hits[i].intensity > 0.0 &&
            source_trace.hits[i].intensity < none_trace.hits[i].intensity) {
            source_hit_lower = true;
        }
    }
    CHECK(source_hit_lower);

    EuvDeviceAnimation contamination_animation;
    EuvDeviceLayout contamination_layout = base_layout;
    EuvDeviceTraceResult contamination_trace = base_trace;
    CHECK(run(kTime, kSeed, "contamination_spike", &contamination_layout,
              &contamination_trace, &contamination_animation, &error));
    CHECK(contamination_animation.intensity_factor <
          none_animation.intensity_factor);
    bool contamination_hit_lower = false;
    for (std::size_t i = 0; i < contamination_trace.hits.size(); ++i) {
        CHECK(contamination_trace.hits[i].intensity <=
              none_trace.hits[i].intensity);
        if (none_trace.hits[i].intensity > 0.0 &&
            contamination_trace.hits[i].intensity <
                none_trace.hits[i].intensity) {
            contamination_hit_lower = true;
        }
    }
    CHECK(contamination_hit_lower);

    EuvDeviceAnimation desync_animation;
    EuvDeviceLayout desync_layout = base_layout;
    EuvDeviceTraceResult desync_trace = base_trace;
    CHECK(run(kTime, kSeed, "stage_desync", &desync_layout, &desync_trace,
              &desync_animation, &error));
    CHECK(std::fabs(stage_x(desync_layout) - stage_x(none_layout)) > 0.5);
    CHECK(std::fabs(desync_animation.stage_offset_x_du -
                    none_animation.stage_offset_x_du) > 0.5);
    CHECK(desync_animation.intensity_factor == 1.0);
    CHECK(same_topology(base_layout, desync_layout));

    EuvDeviceAnimation combined_animation;
    EuvDeviceLayout combined_layout = base_layout;
    EuvDeviceTraceResult combined_trace = base_trace;
    CHECK(run(kTime, kSeed, "combined", &combined_layout, &combined_trace,
              &combined_animation, &error));
    CHECK(combined_animation.intensity_factor <
          source_animation.intensity_factor);
    CHECK(combined_animation.intensity_factor <
          contamination_animation.intensity_factor);
    CHECK(std::fabs(stage_x(combined_layout) - stage_x(none_layout)) > 0.5);
    CHECK(same_topology(base_layout, combined_layout));
    bool combined_hit_lower = false;
    for (std::size_t i = 0; i < combined_trace.hits.size(); ++i) {
        if (none_trace.hits[i].intensity > 0.0 &&
            combined_trace.hits[i].intensity < none_trace.hits[i].intensity) {
            combined_hit_lower = true;
        }
    }
    CHECK(combined_hit_lower);
    CHECK(near(combined_animation.stage_offset_x_du -
                   none_animation.stage_offset_x_du,
               stage_x(combined_layout) - stage_x(none_layout)));
}

void test_finite_across_times() {
    EuvDeviceLayout base_layout;
    EuvDeviceTraceResult base_trace;
    CHECK(build_base(&base_layout, &base_trace));
    const double times[] = {0.0, 0.01, 0.25, 1.0, 7.375, 1000.123, 1.0e9};
    const char* faults[] = {"none", "source_power_drop", "stage_desync",
                            "contamination_spike", "combined"};
    for (double time : times) {
        for (const char* fault : faults) {
            EuvDeviceLayout layout = base_layout;
            EuvDeviceTraceResult trace = base_trace;
            EuvDeviceAnimation animation;
            std::string error;
            CHECK(run(time, kSeed, fault, &layout, &trace, &animation, &error));
            CHECK(animation_finite(animation));
            CHECK(trace_intensities_finite(trace));
            CHECK(std::isfinite(stage_x(layout)));
            CHECK(same_topology(base_layout, layout));
        }
    }
}

void test_zero_coefficients() {
    EuvDeviceLayout base_layout;
    EuvDeviceTraceResult base_trace;
    CHECK(build_base(&base_layout, &base_trace));

    EuvDeviceTimelineConfig zero;
    zero.droplet_period_tu = 0.0;
    zero.droplet_jitter_du = 0.0;
    zero.laser_period_tu = 0.0;
    zero.laser_phase_jitter = 0.0;
    zero.laser_pulse_window = 0.5;
    zero.stage_period_tu = 0.0;
    zero.stage_baseline_amplitude_du = 0.0;
    zero.stage_desync_amplitude_du = 0.0;
    zero.source_drop_strength = 0.0;
    zero.contamination_strength = 0.0;

    const char* faults[] = {"none", "source_power_drop", "stage_desync",
                            "contamination_spike", "combined"};
    for (const char* fault : faults) {
        EuvDeviceLayout layout = base_layout;
        EuvDeviceTraceResult trace = base_trace;
        EuvDeviceAnimation animation;
        std::string error;
        CHECK(euv_device_apply_timeline_ex(kTime, kSeed, fault, &zero, &layout,
                                           &trace, &animation, &error));
        CHECK(error.empty());
        CHECK(animation.intensity_factor == 1.0);
        CHECK(animation.stage_offset_x_du == 0.0);
        CHECK(animation.laser_phase == 0.0);
        CHECK(near(stage_x(layout), stage_x(base_layout)));
        CHECK(same_layout(layout, base_layout));
        CHECK(same_trace(trace, base_trace));
    }

    EuvDeviceTimelineConfig only_source_disabled;
    only_source_disabled.source_drop_strength = 0.0;
    EuvDeviceLayout layout = base_layout;
    EuvDeviceTraceResult trace = base_trace;
    EuvDeviceAnimation animation;
    std::string error;
    CHECK(euv_device_apply_timeline_ex(kTime, kSeed, "source_power_drop",
                                       &only_source_disabled, &layout, &trace,
                                       &animation, &error));
    CHECK(animation.intensity_factor == 1.0);
    CHECK(same_trace(trace, base_trace));

    EuvDeviceTimelineConfig only_desync_disabled;
    only_desync_disabled.stage_desync_amplitude_du = 0.0;
    EuvDeviceLayout baseline_layout = base_layout;
    EuvDeviceTraceResult baseline_trace = base_trace;
    EuvDeviceAnimation baseline_animation;
    CHECK(euv_device_apply_timeline_ex(kTime, kSeed, "none", nullptr,
                                       &baseline_layout, &baseline_trace,
                                       &baseline_animation, &error));
    layout = base_layout;
    trace = base_trace;
    CHECK(euv_device_apply_timeline_ex(kTime, kSeed, "stage_desync",
                                       &only_desync_disabled, &layout, &trace,
                                       &animation, &error));
    CHECK(near(animation.stage_offset_x_du,
               baseline_animation.stage_offset_x_du));
    CHECK(near(stage_x(layout), stage_x(baseline_layout)));
}

void test_time_motion() {
    EuvDeviceLayout base_layout;
    EuvDeviceTraceResult base_trace;
    CHECK(build_base(&base_layout, &base_trace));

    EuvDeviceAnimation at_zero;
    EuvDeviceLayout layout = base_layout;
    EuvDeviceTraceResult trace = base_trace;
    std::string error;
    CHECK(run(0.0, kSeed, "none", &layout, &trace, &at_zero, &error));
    EuvDeviceAnimation at_half;
    layout = base_layout;
    trace = base_trace;
    CHECK(run(0.5, kSeed, "none", &layout, &trace, &at_half, &error));
    CHECK(!near(at_zero.droplet_z_du, at_half.droplet_z_du));
    CHECK(!near(at_zero.laser_phase, at_half.laser_phase));
    CHECK(!near(at_zero.stage_offset_x_du, at_half.stage_offset_x_du));

    bool saw_pulse_on = false;
    bool saw_pulse_off = false;
    for (int step = 0; step < 200; ++step) {
        const double time = 0.01 * double(step);
        EuvDeviceAnimation animation;
        layout = base_layout;
        trace = base_trace;
        CHECK(run(time, kSeed, "none", &layout, &trace, &animation, &error));
        if (animation.laser_pulse_on) {
            saw_pulse_on = true;
        } else {
            saw_pulse_off = true;
        }
    }
    CHECK(saw_pulse_on);
    CHECK(saw_pulse_off);
}

void test_extreme_boundaries() {
    EuvDeviceLayout base_layout;
    EuvDeviceTraceResult base_trace;
    CHECK(build_base(&base_layout, &base_trace));
    const char* faults[] = {"none", "source_power_drop", "stage_desync",
                            "contamination_spike", "combined"};
    const std::uint32_t seeds[] = {0u, 0xffffffffu, kSeed};
    const double times[] = {0.0, 1.0e-9, kTime, 1.0e6, 1.0e30};

    // 极端 seed / time 下所有字段仍有限、落在约定区间，且拓扑不变。
    for (std::uint32_t seed : seeds) {
        for (double time : times) {
            for (const char* fault : faults) {
                EuvDeviceLayout layout = base_layout;
                EuvDeviceTraceResult trace = base_trace;
                EuvDeviceAnimation animation;
                std::string error;
                CHECK(run(time, seed, fault, &layout, &trace, &animation, &error));
                CHECK(animation_finite(animation));
                CHECK(trace_intensities_finite(trace));
                CHECK(same_topology(base_layout, layout));
                const nlohmann::json parsed =
                    nlohmann::json::parse(euv_device_animation_to_json(animation));
                CHECK(parsed["laser_phase"].get<double>() >= 0.0);
                CHECK(parsed["laser_phase"].get<double>() < 1.0);
            }
        }
    }

    // 最大强度系数下 combined 可能把因子压到 0；不得产生 NaN/inf。
    EuvDeviceTimelineConfig max_strength;
    max_strength.source_drop_strength = 1.0;
    max_strength.contamination_strength = 1.0;
    EuvDeviceLayout layout = base_layout;
    EuvDeviceTraceResult trace = base_trace;
    EuvDeviceAnimation animation;
    std::string error;
    CHECK(euv_device_apply_timeline_ex(kTime, kSeed, "combined", &max_strength,
                                       &layout, &trace, &animation, &error));
    CHECK(animation_finite(animation));
    CHECK(trace_intensities_finite(trace));

    // 调用顺序独立性：中间插入其他 fault 不应污染后续同输入的结果。
    EuvDeviceLayout probe = base_layout;
    EuvDeviceTraceResult probe_trace = base_trace;
    EuvDeviceAnimation first;
    CHECK(run(kTime, kSeed, "combined", &probe, &probe_trace, &first, &error));
    EuvDeviceLayout noise = base_layout;
    EuvDeviceTraceResult noise_trace = base_trace;
    EuvDeviceAnimation ignored;
    CHECK(run(9.5, 99u, "stage_desync", &noise, &noise_trace, &ignored, &error));
    CHECK(run(0.25, 7u, "source_power_drop", &noise, &noise_trace, &ignored,
              &error));
    EuvDeviceLayout again = base_layout;
    EuvDeviceTraceResult again_trace = base_trace;
    EuvDeviceAnimation second;
    CHECK(run(kTime, kSeed, "combined", &again, &again_trace, &second, &error));
    CHECK(same_animation(first, second));
    CHECK(same_layout(again, probe));
    CHECK(same_trace(again_trace, probe_trace));
    CHECK(euv_device_animation_to_json(first) ==
          euv_device_animation_to_json(second));

    // 文档承诺：同一 (time, seed) 下五个 fault 的锡滴/激光时间基线一致。
    EuvDeviceAnimation none_animation;
    layout = base_layout;
    trace = base_trace;
    CHECK(run(kTime, kSeed, "none", &layout, &trace, &none_animation, &error));
    for (const char* fault : faults) {
        layout = base_layout;
        trace = base_trace;
        EuvDeviceAnimation animation_fault;
        CHECK(run(kTime, kSeed, fault, &layout, &trace, &animation_fault, &error));
        CHECK(near(animation_fault.droplet_z_du, none_animation.droplet_z_du));
        CHECK(near(animation_fault.laser_phase, none_animation.laser_phase));
        CHECK(animation_fault.laser_pulse_on == none_animation.laser_pulse_on);
    }
}

}  // namespace

int main() {
    test_v2_base_trace();
    test_validation();
    test_fault_enumeration();
    test_none_passthrough();
    test_determinism_and_json();
    test_fault_effects();
    test_finite_across_times();
    test_zero_coefficients();
    test_time_motion();
    test_extreme_boundaries();

    if (g_failures != 0) {
        std::printf("test_device_timeline: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_device_timeline: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
