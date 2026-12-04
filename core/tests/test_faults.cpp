/*
 * PR5-05 单元测试：故障注入、种子确定性、窗口语义、事件排序、脚本导出
 * 与错误契约。独立 main + CHECK 风格，不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只验证教学假设模型的公式、开关、确定性与接口契约；
 * 不声明物理精度等级，不声明实测地位，客户数据不上传。
 */

#include "Faults.h"

#include <cmath>
#include <cstddef>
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

bool near(double left, double right, double tolerance = 1e-12) {
    return std::fabs(left - right) <= tolerance;
}

bool same_event(const EuvFaultEvent& left, const EuvFaultEvent& right) {
    return left.id == right.id && left.time == right.time &&
           left.magnitude == right.magnitude &&
           left.duration == right.duration;
}

bool same_events(const std::vector<EuvFaultEvent>& left,
                 const std::vector<EuvFaultEvent>& right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < left.size(); ++i) {
        if (!same_event(left[i], right[i])) {
            return false;
        }
    }
    return true;
}

bool same_sample(const EuvFaultSample& left, const EuvFaultSample& right) {
    return left.time == right.time &&
           left.source_power_factor == right.source_power_factor &&
           left.sync_error == right.sync_error &&
           left.transmission_factor == right.transmission_factor &&
           left.source_drop_active == right.source_drop_active &&
           left.desync_active == right.desync_active &&
           left.contamination_spike_active ==
               right.contamination_spike_active;
}

bool same_result(const EuvFaultResult& left, const EuvFaultResult& right) {
    if (!same_events(left.events, right.events) ||
        left.samples.size() != right.samples.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < left.samples.size(); ++i) {
        if (!same_sample(left.samples[i], right.samples[i])) {
            return false;
        }
    }
    return true;
}

EuvFaultConfig base_config() {
    return EuvFaultConfig();
}

EuvFaultResult run_ok(const EuvFaultConfig& config, EuvFaultKind kind) {
    EuvFaultResult out;
    std::string error = "stale";
    CHECK(euv_fault_run(config, kind, &out, &error) == EuvFaultStatus::Ok);
    CHECK(error.empty());
    return out;
}

void mark_result(EuvFaultResult* out) {
    out->samples.assign(2u, EuvFaultSample());
    for (std::size_t i = 0u; i < out->samples.size(); ++i) {
        out->samples[i].time = -7.0;
        out->samples[i].source_power_factor = -7.0;
        out->samples[i].sync_error = -7.0;
        out->samples[i].transmission_factor = -7.0;
        out->samples[i].source_drop_active = true;
        out->samples[i].desync_active = true;
        out->samples[i].contamination_spike_active = true;
    }
    out->events.assign(2u, EuvFaultEvent());
    for (std::size_t i = 0u; i < out->events.size(); ++i) {
        out->events[i].id = "sentinel";
        out->events[i].time = -7.0;
        out->events[i].magnitude = -7.0;
        out->events[i].duration = -7.0;
    }
}

bool result_unchanged(const EuvFaultResult& out) {
    if (out.samples.size() != 2u || out.events.size() != 2u) {
        return false;
    }
    for (const EuvFaultSample& sample : out.samples) {
        if (sample.time != -7.0 || sample.source_power_factor != -7.0 ||
            sample.sync_error != -7.0 || sample.transmission_factor != -7.0 ||
            !sample.source_drop_active || !sample.desync_active ||
            !sample.contamination_spike_active) {
            return false;
        }
    }
    for (const EuvFaultEvent& event : out.events) {
        if (event.id != "sentinel" || event.time != -7.0 ||
            event.magnitude != -7.0 || event.duration != -7.0) {
            return false;
        }
    }
    return true;
}

std::size_t count_occurrences(const std::string& text,
                              const std::string& needle) {
    std::size_t count = 0u;
    std::string::size_type position = 0u;
    while ((position = text.find(needle, position)) != std::string::npos) {
        ++count;
        position += needle.size();
    }
    return count;
}

bool ordered_after(const EuvFaultEvent& earlier,
                   const EuvFaultEvent& later) {
    if (earlier.time != later.time) {
        return earlier.time < later.time;
    }
    return earlier.id < later.id;
}

void test_none() {
    EuvFaultConfig config = base_config();
    config.sample_count = 16u;
    config.sample_period_tu = 0.5;
    config.seed = 7u;
    const EuvFaultResult out = run_ok(config, EuvFaultKind::None);

    CHECK(out.events.empty());
    CHECK(out.samples.size() == config.sample_count);
    for (std::size_t i = 0u; i < out.samples.size(); ++i) {
        const EuvFaultSample& sample = out.samples[i];
        CHECK(sample.time == static_cast<double>(i) * config.sample_period_tu);
        CHECK(sample.source_power_factor == 1.0);
        CHECK(sample.sync_error == 0.0);
        CHECK(sample.transmission_factor == 1.0);
        CHECK(!sample.source_drop_active);
        CHECK(!sample.desync_active);
        CHECK(!sample.contamination_spike_active);
    }
}

void test_source_drop() {
    EuvFaultConfig config = base_config();
    config.sample_count = 32u;
    config.sample_period_tu = 1.0;
    config.seed = 7u;
    config.source_drop_start = 10.0;
    config.source_drop_duration = 5.0;
    config.source_drop_factor = 0.25;

    const EuvFaultResult out =
        run_ok(config, EuvFaultKind::SourcePowerDrop);
    CHECK(out.events.size() == 1u);
    const EuvFaultEvent& event = out.events[0];
    CHECK(event.id == "source_drop");
    CHECK(event.magnitude == config.source_drop_factor);
    CHECK(event.duration == config.source_drop_duration);
    CHECK(near(event.time, config.source_drop_start,
               0.25 * config.sample_period_tu + 1e-12));

    std::size_t active_count = 0u;
    for (const EuvFaultSample& sample : out.samples) {
        const bool expected =
            sample.time >= event.time &&
            sample.time <= event.time + event.duration;
        CHECK(sample.source_drop_active == expected);
        if (expected) {
            CHECK(sample.source_power_factor == config.source_drop_factor);
            ++active_count;
        } else {
            CHECK(sample.source_power_factor == 1.0);
        }
        CHECK(sample.sync_error == 0.0);
        CHECK(sample.transmission_factor == 1.0);
        CHECK(!sample.desync_active);
        CHECK(!sample.contamination_spike_active);
    }
    CHECK(active_count > 0u);
}

void test_stage_desync() {
    EuvFaultConfig config = base_config();
    config.sample_count = 32u;
    config.sample_period_tu = 1.0;
    config.seed = 7u;
    config.desync_start = 15.0;
    config.desync_duration = 5.0;
    config.desync_offset = 0.50;

    const EuvFaultResult out = run_ok(config, EuvFaultKind::StageDesync);
    CHECK(out.events.size() == 1u);
    const EuvFaultEvent& event = out.events[0];
    CHECK(event.id == "stage_desync");
    CHECK(event.magnitude == config.desync_offset);
    CHECK(event.duration == config.desync_duration);
    CHECK(near(event.time, config.desync_start,
               0.25 * config.sample_period_tu + 1e-12));

    bool sign_seen = false;
    bool positive = false;
    std::size_t active_count = 0u;
    for (const EuvFaultSample& sample : out.samples) {
        const bool expected =
            sample.time >= event.time &&
            sample.time <= event.time + event.duration;
        CHECK(sample.desync_active == expected);
        if (expected) {
            ++active_count;
            CHECK(std::fabs(sample.sync_error) == config.desync_offset);
            if (!sign_seen) {
                sign_seen = true;
                positive = sample.sync_error > 0.0;
            }
            CHECK((sample.sync_error > 0.0) == positive);
        } else {
            CHECK(sample.sync_error == 0.0);
        }
        CHECK(sample.source_power_factor == 1.0);
        CHECK(sample.transmission_factor == 1.0);
        CHECK(!sample.source_drop_active);
        CHECK(!sample.contamination_spike_active);
    }
    CHECK(active_count > 0u);
}

void test_contamination_spike() {
    EuvFaultConfig config = base_config();
    config.sample_count = 32u;
    config.sample_period_tu = 1.0;
    config.seed = 7u;
    config.contamination_spike_start = 20.0;
    config.contamination_spike_duration = 4.0;
    config.contamination_spike_factor = 0.35;

    const EuvFaultResult out =
        run_ok(config, EuvFaultKind::ContaminationSpike);
    CHECK(out.events.size() == 1u);
    const EuvFaultEvent& event = out.events[0];
    CHECK(event.id == "contamination_spike");
    CHECK(event.magnitude == config.contamination_spike_factor);
    CHECK(event.duration == config.contamination_spike_duration);
    CHECK(near(event.time, config.contamination_spike_start,
               0.25 * config.sample_period_tu + 1e-12));

    std::size_t active_count = 0u;
    for (const EuvFaultSample& sample : out.samples) {
        const bool expected =
            sample.time >= event.time &&
            sample.time <= event.time + event.duration;
        CHECK(sample.contamination_spike_active == expected);
        if (expected) {
            CHECK(sample.transmission_factor ==
                  config.contamination_spike_factor);
            ++active_count;
        } else {
            CHECK(sample.transmission_factor == 1.0);
        }
        CHECK(sample.source_power_factor == 1.0);
        CHECK(sample.sync_error == 0.0);
        CHECK(!sample.source_drop_active);
        CHECK(!sample.desync_active);
    }
    CHECK(active_count > 0u);
}

void test_combined_order_and_overlap() {
    EuvFaultConfig config = base_config();
    config.sample_count = 40u;
    config.sample_period_tu = 1.0;
    config.seed = 11u;
    /* 三类窗口大幅重叠，验证可同时激活，而非只验证事件数量。 */
    config.source_drop_start = 5.0;
    config.source_drop_duration = 10.0;
    config.desync_start = 5.0;
    config.desync_duration = 10.0;
    config.contamination_spike_start = 5.0;
    config.contamination_spike_duration = 10.0;

    const EuvFaultResult out = run_ok(config, EuvFaultKind::Combined);
    CHECK(out.events.size() == 3u);
    bool has_source = false;
    bool has_desync = false;
    bool has_contamination = false;
    for (const EuvFaultEvent& event : out.events) {
        has_source = has_source || event.id == "source_drop";
        has_desync = has_desync || event.id == "stage_desync";
        has_contamination =
            has_contamination || event.id == "contamination_spike";
    }
    CHECK(has_source);
    CHECK(has_desync);
    CHECK(has_contamination);
    for (std::size_t i = 1u; i < out.events.size(); ++i) {
        CHECK(ordered_after(out.events[i - 1], out.events[i]));
    }

    std::size_t overlap_count = 0u;
    for (const EuvFaultSample& sample : out.samples) {
        CHECK(sample.source_drop_active == (sample.source_power_factor != 1.0));
        CHECK(sample.desync_active == (sample.sync_error != 0.0));
        CHECK(sample.contamination_spike_active ==
              (sample.transmission_factor != 1.0));
        if (sample.source_drop_active && sample.desync_active &&
            sample.contamination_spike_active) {
            ++overlap_count;
        }
    }
    CHECK(overlap_count > 0u);
}

void test_same_time_tie_break() {
    EuvFaultConfig config = base_config();
    config.sample_count = 8u;
    config.sample_period_tu = 0.0; /* 抖动恒为 0：三个事件 time 完全相同 */
    config.seed = 11u;
    config.source_drop_start = 3.0;
    config.desync_start = 3.0;
    config.contamination_spike_start = 3.0;

    const EuvFaultResult out = run_ok(config, EuvFaultKind::Combined);
    CHECK(out.events.size() == 3u);
    CHECK(out.events[0].id == "contamination_spike");
    CHECK(out.events[1].id == "source_drop");
    CHECK(out.events[2].id == "stage_desync");
    for (const EuvFaultEvent& event : out.events) {
        CHECK(event.time == 3.0);
    }
}

void test_seed_reproducibility() {
    EuvFaultConfig config = base_config();
    config.sample_count = 24u;
    config.seed = 123u;

    const EuvFaultResult first = run_ok(config, EuvFaultKind::Combined);
    const EuvFaultResult second = run_ok(config, EuvFaultKind::Combined);
    CHECK(same_result(first, second));

    EuvFaultConfig changed = config;
    changed.seed = 456u;
    const EuvFaultResult other = run_ok(changed, EuvFaultKind::Combined);
    const EuvFaultResult third = run_ok(config, EuvFaultKind::Combined);
    CHECK(same_result(first, third)); /* 中途换 seed 不污染同种子结果 */

    const EuvFaultResult first_sign =
        run_ok(config, EuvFaultKind::StageDesync);
    const EuvFaultResult other_sign =
        run_ok(changed, EuvFaultKind::StageDesync);
    bool first_sign_value = false;
    bool other_sign_value = false;
    for (const EuvFaultSample& sample : first_sign.samples) {
        if (sample.desync_active) {
            first_sign_value = sample.sync_error > 0.0;
            break;
        }
    }
    for (const EuvFaultSample& sample : other_sign.samples) {
        if (sample.desync_active) {
            other_sign_value = sample.sync_error > 0.0;
            break;
        }
    }
    CHECK(!same_events(first.events, other.events) ||
          first_sign_value != other_sign_value);
}

void test_sample_invariants_and_bounds() {
    EuvFaultConfig config = base_config();
    config.sample_count = 64u;
    config.sample_period_tu = 0.5;
    config.seed = 9u;
    const EuvFaultResult out = run_ok(config, EuvFaultKind::Combined);
    CHECK(out.samples.size() == config.sample_count);
    CHECK(out.events.size() == 3u);
    for (std::size_t i = 0u; i < out.samples.size(); ++i) {
        const EuvFaultSample& sample = out.samples[i];
        CHECK(sample.time == static_cast<double>(i) * config.sample_period_tu);
        CHECK(std::isfinite(sample.time));
        CHECK(std::isfinite(sample.source_power_factor));
        CHECK(std::isfinite(sample.sync_error));
        CHECK(std::isfinite(sample.transmission_factor));
        CHECK(sample.source_power_factor >= 0.0);
        CHECK(sample.source_power_factor <= 1.0);
        CHECK(sample.transmission_factor > 0.0);
        CHECK(sample.transmission_factor <= 1.0);
        CHECK(std::fabs(sample.sync_error) <= config.desync_offset);
    }

    /* 左端点包含：周期 0 时抖动为 0，事件 time=0，所有样本 time=0 均激活。 */
    EuvFaultConfig lower = base_config();
    lower.sample_count = 4u;
    lower.sample_period_tu = 0.0;
    lower.source_drop_start = 0.0;
    lower.source_drop_duration = 1.0;
    lower.seed = 3u;
    const EuvFaultResult lower_out =
        run_ok(lower, EuvFaultKind::SourcePowerDrop);
    CHECK(lower_out.events.size() == 1u);
    CHECK(lower_out.events[0].time == 0.0);
    for (const EuvFaultSample& sample : lower_out.samples) {
        CHECK(sample.time == 0.0);
        CHECK(sample.source_drop_active);
        CHECK(sample.source_power_factor == lower.source_drop_factor);
    }

    /* 右端点：先读抖动，再令窗口末端落在样本点上。 */
    EuvFaultConfig upper = base_config();
    upper.sample_count = 16u;
    upper.sample_period_tu = 1.0;
    upper.source_drop_start = 0.0;
    upper.source_drop_duration = 1.0;
    upper.seed = 5u;
    const EuvFaultResult probe = run_ok(upper, EuvFaultKind::SourcePowerDrop);
    const double probe_time = probe.events[0].time;
    upper.source_drop_duration = 5.0 - probe_time;
    CHECK(upper.source_drop_duration > 0.0);
    const EuvFaultResult upper_out =
        run_ok(upper, EuvFaultKind::SourcePowerDrop);
    const double end =
        upper_out.events[0].time + upper_out.events[0].duration;
    CHECK(near(end, 5.0, 1e-9));
    CHECK(!upper_out.samples[6u].source_drop_active);
    if (end == 5.0) {
        CHECK(upper_out.samples[5u].source_drop_active);
    }
    for (const EuvFaultSample& sample : upper_out.samples) {
        const bool expected = sample.time >= upper_out.events[0].time &&
                              sample.time <= end;
        CHECK(sample.source_drop_active == expected);
    }
}

void test_valid_boundary_values() {
    EuvFaultConfig config = base_config();
    config.sample_count = 2u;
    config.sample_period_tu = 0.0;
    config.source_drop_factor = 0.0;
    config.desync_offset = 0.0;
    config.contamination_spike_factor = 1.0;
    const EuvFaultResult out = run_ok(config, EuvFaultKind::Combined);
    CHECK(out.samples.size() == 2u);
    CHECK(out.events.size() == 3u);

    config.source_drop_factor = 1.0;
    const EuvFaultResult upper = run_ok(config, EuvFaultKind::Combined);
    CHECK(upper.events.size() == 3u);
}

void test_script_json() {
    EuvFaultConfig config = base_config();
    config.sample_count = 20u;
    config.seed = 17u;
    const EuvFaultResult result = run_ok(config, EuvFaultKind::Combined);
    const std::string json =
        euv_fault_script_json(config, EuvFaultKind::Combined, result);

    CHECK(json.find('\n') == std::string::npos);
    CHECK(json.find('\r') == std::string::npos);

    const char* required[] = {
        "\"fidelity_level\":\"teaching_v0.1\"",
        "\"source\":\"assumption\"",
        "\"teaching_scale\":true",
        "\"non_engineering_grade\":true",
        "\"scenario\":\"combined\"",
        "\"seed\":17",
        "\"sample_count\":20",
        "\"config\":{",
        "\"events\":["};
    for (const char* field : required) {
        CHECK(json.find(field) != std::string::npos);
    }
    CHECK(count_occurrences(json, "\"source\":\"assumption\"") == 1u);

    const char* config_fields[] = {
        "sample_count",                 "sample_period_tu",
        "source_drop_start",            "source_drop_duration",
        "source_drop_factor",           "desync_start",
        "desync_duration",              "desync_offset",
        "contamination_spike_start",    "contamination_spike_duration",
        "contamination_spike_factor",   "seed"};
    for (const char* name : config_fields) {
        CHECK(json.find(std::string("\"") + name + "\"") !=
              std::string::npos);
    }

    CHECK(count_occurrences(json, "\"id\":") == 3u);
    CHECK(json.find("\"id\":\"source_drop\"") != std::string::npos);
    CHECK(json.find("\"id\":\"stage_desync\"") != std::string::npos);
    CHECK(json.find("\"id\":\"contamination_spike\"") != std::string::npos);

    /* 禁用话术按 UTF-8 字节比对，避免源文件编码差异影响判定。 */
    const std::string forbidden[] = {
        std::string("\xE7\x9C\x9F\xE5\x80\xBC", 6),             /* 真值 */
        std::string("\xE5\x8F\xAF\xE6\xB5\x81\xE7\x89\x87", 9), /* 可流片 */
        std::string("\xE7\xBB\x9D\xE5\xAF\xB9\xE7\xB2\xBE\xE5\xBA\xA6", 12) /* 绝对精度 */
    };
    for (const std::string& phrase : forbidden) {
        CHECK(json.find(phrase) == std::string::npos);
    }

    /* None 场景脚本仍合法，且不含任何事件。 */
    const EuvFaultResult none = run_ok(config, EuvFaultKind::None);
    const std::string none_json =
        euv_fault_script_json(config, EuvFaultKind::None, none);
    CHECK(none_json.find("\"scenario\":\"none\"") != std::string::npos);
    CHECK(count_occurrences(none_json, "\"id\":") == 0u);
}

void test_script_reproducible() {
    EuvFaultConfig config = base_config();
    config.sample_count = 24u;
    config.seed = 89u;
    const EuvFaultResult first =
        run_ok(config, EuvFaultKind::Combined);
    const EuvFaultResult second =
        run_ok(config, EuvFaultKind::Combined);
    const std::string first_json =
        euv_fault_script_json(config, EuvFaultKind::Combined, first);
    const std::string second_json =
        euv_fault_script_json(config, EuvFaultKind::Combined, second);
    CHECK(first_json == second_json);

    EuvFaultConfig changed = config;
    changed.seed = 90u;
    const EuvFaultResult other =
        run_ok(changed, EuvFaultKind::Combined);
    const std::string other_json =
        euv_fault_script_json(changed, EuvFaultKind::Combined, other);
    CHECK(other_json != first_json);
}

void test_invalid_inputs() {
    const EuvFaultConfig config = base_config();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    const std::vector<EuvFaultConfig> bad_configs = {
        []() { EuvFaultConfig c = base_config(); c.sample_count = 0u; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.sample_count = 1u; return c; }(),
        [nan]() { EuvFaultConfig c = base_config(); c.sample_period_tu = nan; return c; }(),
        [inf]() { EuvFaultConfig c = base_config(); c.sample_period_tu = inf; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.sample_period_tu = -1.0; return c; }(),
        [nan]() { EuvFaultConfig c = base_config(); c.source_drop_start = nan; return c; }(),
        [inf]() { EuvFaultConfig c = base_config(); c.source_drop_start = inf; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.source_drop_start = -1.0; return c; }(),
        [nan]() { EuvFaultConfig c = base_config(); c.source_drop_duration = nan; return c; }(),
        [inf]() { EuvFaultConfig c = base_config(); c.source_drop_duration = inf; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.source_drop_duration = 0.0; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.source_drop_duration = -1.0; return c; }(),
        [nan]() { EuvFaultConfig c = base_config(); c.source_drop_factor = nan; return c; }(),
        [inf]() { EuvFaultConfig c = base_config(); c.source_drop_factor = inf; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.source_drop_factor = -0.1; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.source_drop_factor = 1.1; return c; }(),
        [nan]() { EuvFaultConfig c = base_config(); c.desync_start = nan; return c; }(),
        [inf]() { EuvFaultConfig c = base_config(); c.desync_start = inf; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.desync_start = -1.0; return c; }(),
        [nan]() { EuvFaultConfig c = base_config(); c.desync_duration = nan; return c; }(),
        [inf]() { EuvFaultConfig c = base_config(); c.desync_duration = inf; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.desync_duration = 0.0; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.desync_duration = -1.0; return c; }(),
        [nan]() { EuvFaultConfig c = base_config(); c.desync_offset = nan; return c; }(),
        [inf]() { EuvFaultConfig c = base_config(); c.desync_offset = inf; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.desync_offset = -1.0; return c; }(),
        [nan]() { EuvFaultConfig c = base_config(); c.contamination_spike_start = nan; return c; }(),
        [inf]() { EuvFaultConfig c = base_config(); c.contamination_spike_start = inf; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.contamination_spike_start = -1.0; return c; }(),
        [nan]() { EuvFaultConfig c = base_config(); c.contamination_spike_duration = nan; return c; }(),
        [inf]() { EuvFaultConfig c = base_config(); c.contamination_spike_duration = inf; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.contamination_spike_duration = 0.0; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.contamination_spike_duration = -1.0; return c; }(),
        [nan]() { EuvFaultConfig c = base_config(); c.contamination_spike_factor = nan; return c; }(),
        [inf]() { EuvFaultConfig c = base_config(); c.contamination_spike_factor = inf; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.contamination_spike_factor = 0.0; return c; }(),
        []() { EuvFaultConfig c = base_config(); c.contamination_spike_factor = 1.1; return c; }()};

    EuvFaultResult out;
    std::string error;
    for (const EuvFaultConfig& bad : bad_configs) {
        mark_result(&out);
        error = "sentinel";
        CHECK(euv_fault_run(bad, EuvFaultKind::Combined, &out, &error) ==
              EuvFaultStatus::InvalidArgument);
        CHECK(!error.empty());
        CHECK(result_unchanged(out));
    }

    /* 运行期样本时间溢出。 */
    EuvFaultConfig overflow = config;
    overflow.sample_period_tu = std::numeric_limits<double>::max();
    overflow.sample_count = 3u;
    mark_result(&out);
    error = "sentinel";
    CHECK(euv_fault_run(overflow, EuvFaultKind::None, &out, &error) ==
          EuvFaultStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(result_unchanged(out));

    /* 运行期事件窗口末端溢出。 */
    EuvFaultConfig event_overflow = config;
    event_overflow.source_drop_start = std::numeric_limits<double>::max();
    event_overflow.source_drop_duration =
        std::numeric_limits<double>::max();
    mark_result(&out);
    error = "sentinel";
    CHECK(euv_fault_run(event_overflow, EuvFaultKind::SourcePowerDrop, &out,
                        &error) == EuvFaultStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(result_unchanged(out));

    /* 未知 kind。 */
    mark_result(&out);
    error = "sentinel";
    CHECK(euv_fault_run(config, static_cast<EuvFaultKind>(99), &out, &error) ==
          EuvFaultStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(result_unchanged(out));

    /* 空指针输出。 */
    mark_result(&out);
    error = "sentinel";
    CHECK(euv_fault_run(config, EuvFaultKind::None, nullptr, &error) ==
          EuvFaultStatus::InvalidOutput);
    CHECK(!error.empty());
    CHECK(result_unchanged(out));

    mark_result(&out);
    CHECK(euv_fault_run(config, EuvFaultKind::None, &out, nullptr) ==
          EuvFaultStatus::InvalidOutput);
    CHECK(result_unchanged(out));

    CHECK(euv_fault_run(config, EuvFaultKind::None, nullptr, nullptr) ==
          EuvFaultStatus::InvalidOutput);
}

void test_names() {
    CHECK(std::string(euv_fault_status_name(EuvFaultStatus::Ok)) == "ok");
    CHECK(std::string(euv_fault_status_name(EuvFaultStatus::InvalidArgument)) ==
          "invalid_argument");
    CHECK(std::string(euv_fault_status_name(EuvFaultStatus::InvalidOutput)) ==
          "invalid_output");
    CHECK(std::string(euv_fault_status_name(
              static_cast<EuvFaultStatus>(99))) == "unknown");

    CHECK(std::string(euv_fault_kind_name(EuvFaultKind::None)) == "none");
    CHECK(std::string(euv_fault_kind_name(EuvFaultKind::SourcePowerDrop)) ==
          "source_power_drop");
    CHECK(std::string(euv_fault_kind_name(EuvFaultKind::StageDesync)) ==
          "stage_desync");
    CHECK(std::string(euv_fault_kind_name(EuvFaultKind::ContaminationSpike)) ==
          "contamination_spike");
    CHECK(std::string(euv_fault_kind_name(EuvFaultKind::Combined)) ==
          "combined");
    CHECK(std::string(euv_fault_kind_name(
              static_cast<EuvFaultKind>(99))) == "unknown");
}

}  // namespace

int main() {
    test_none();
    test_source_drop();
    test_stage_desync();
    test_contamination_spike();
    test_combined_order_and_overlap();
    test_same_time_tie_break();
    test_seed_reproducibility();
    test_sample_invariants_and_bounds();
    test_valid_boundary_values();
    test_script_json();
    test_script_reproducible();
    test_invalid_inputs();
    test_names();

    if (g_failures != 0) {
        std::printf("test_faults: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_faults: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
