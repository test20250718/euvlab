/*
 * PR5-04 单元测试：源功率波动 / 污染衰减 / 热漂移的场景开关、确定性、
 * 不变量、元数据契约与错误语义。独立 main + CHECK 风格，不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只验证教学假设模型的公式、开关与接口契约；
 * 不声明物理精度等级，不声明实测地位，客户数据不上传。
 */

#include "Drift.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
            ++g_failures;                                                       \
        }                                                                       \
    } while (false)

bool near(double left, double right, double tolerance = 1e-12) {
    return std::fabs(left - right) <= tolerance;
}

bool same_sample(const EuvDriftSample& left, const EuvDriftSample& right) {
    return left.time == right.time &&
           left.source_power_factor == right.source_power_factor &&
           left.transmission_factor == right.transmission_factor &&
           left.focus_drift == right.focus_drift &&
           left.effective_dose_factor == right.effective_dose_factor;
}

bool same_result(const EuvDriftResult& left, const EuvDriftResult& right) {
    if (left.samples.size() != right.samples.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < left.samples.size(); ++i) {
        if (!same_sample(left.samples[i], right.samples[i])) {
            return false;
        }
    }
    return true;
}

EuvDriftConfig base_config() {
    EuvDriftConfig config;
    return config;
}

EuvDriftResult run_ok(const EuvDriftConfig& config, EuvDriftScenario scenario) {
    EuvDriftResult out;
    std::string error = "stale";
    CHECK(euv_drift_run(config, scenario, &out, &error) == EuvDriftStatus::Ok);
    CHECK(error.empty());
    return out;
}

void mark_result(EuvDriftResult* out) {
    out->samples.assign(2u, EuvDriftSample());
    for (std::size_t i = 0u; i < out->samples.size(); ++i) {
        out->samples[i].time = -7.0;
        out->samples[i].source_power_factor = -7.0;
        out->samples[i].transmission_factor = -7.0;
        out->samples[i].focus_drift = -7.0;
        out->samples[i].effective_dose_factor = -7.0;
    }
}

bool result_unchanged(const EuvDriftResult& out) {
    if (out.samples.size() != 2u) {
        return false;
    }
    for (const EuvDriftSample& sample : out.samples) {
        if (sample.time != -7.0 || sample.source_power_factor != -7.0 ||
            sample.transmission_factor != -7.0 || sample.focus_drift != -7.0 ||
            sample.effective_dose_factor != -7.0) {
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

void test_none_scenario() {
    EuvDriftConfig config = base_config();
    config.sample_count = 16u;
    config.sample_period_tu = 0.5;
    const EuvDriftResult out = run_ok(config, EuvDriftScenario::None);
    CHECK(out.samples.size() == config.sample_count);
    for (std::size_t i = 0u; i < out.samples.size(); ++i) {
        const EuvDriftSample& sample = out.samples[i];
        CHECK(sample.time == static_cast<double>(i) * config.sample_period_tu);
        CHECK(sample.source_power_factor == 1.0);
        CHECK(sample.transmission_factor == 1.0);
        CHECK(sample.focus_drift == 0.0);
        CHECK(sample.effective_dose_factor == 1.0);
    }
}

void test_scenario_switches() {
    EuvDriftConfig config = base_config();
    config.sample_count = 32u;
    config.sample_period_tu = 1.0;
    config.source_power_amplitude = 0.10;
    config.contamination_rate = 0.02;
    config.thermal_drift_rate = 0.05;
    config.thermal_time_constant = 10.0;
    config.seed = 7u;

    const EuvDriftResult none = run_ok(config, EuvDriftScenario::None);

    const EuvDriftResult power =
        run_ok(config, EuvDriftScenario::SourcePowerFluctuation);
    std::size_t power_different = 0u;
    for (std::size_t i = 0u; i < power.samples.size(); ++i) {
        if (power.samples[i].source_power_factor != 1.0) {
            ++power_different;
        }
        CHECK(power.samples[i].transmission_factor == 1.0);
        CHECK(power.samples[i].focus_drift == 0.0);
        CHECK(power.samples[i].effective_dose_factor ==
              power.samples[i].source_power_factor);
    }
    CHECK(power_different > 0u);

    const EuvDriftResult contamination =
        run_ok(config, EuvDriftScenario::ContaminationDecay);
    CHECK(contamination.samples.back().transmission_factor < 1.0);
    for (const EuvDriftSample& sample : contamination.samples) {
        CHECK(sample.source_power_factor == 1.0);
        CHECK(sample.focus_drift == 0.0);
        CHECK(sample.effective_dose_factor == sample.transmission_factor);
    }

    const EuvDriftResult thermal =
        run_ok(config, EuvDriftScenario::ThermalDrift);
    CHECK(thermal.samples.back().focus_drift > 0.0);
    for (const EuvDriftSample& sample : thermal.samples) {
        CHECK(sample.source_power_factor == 1.0);
        CHECK(sample.transmission_factor == 1.0);
        CHECK(sample.effective_dose_factor == 1.0);
    }

    const EuvDriftResult all = run_ok(config, EuvDriftScenario::All);
    std::size_t all_power_different = 0u;
    for (std::size_t i = 0u; i < all.samples.size(); ++i) {
        const EuvDriftSample& sample = all.samples[i];
        if (sample.source_power_factor != 1.0) {
            ++all_power_different;
        }
        if (sample.transmission_factor != 1.0 || sample.focus_drift != 0.0) {
            CHECK(i > 0u); /* i=0 时污染与热项按公式为默认值 */
        }
        CHECK(sample.time == none.samples[i].time);
        CHECK(near(sample.effective_dose_factor,
                   sample.source_power_factor *
                       sample.transmission_factor));
    }
    CHECK(all_power_different > 0u);
    CHECK(all.samples.back().transmission_factor < 1.0);
    CHECK(all.samples.back().focus_drift > 0.0);

    /* 各开关在输出上必须两两可区分。 */
    CHECK(!same_result(power, none));
    CHECK(!same_result(contamination, none));
    CHECK(!same_result(thermal, none));
    CHECK(!same_result(all, none));
    CHECK(!same_result(all, power));
    CHECK(!same_result(all, contamination));
    CHECK(!same_result(all, thermal));
}

void test_seed_determinism_and_change() {
    EuvDriftConfig config = base_config();
    config.seed = 123u;
    config.sample_count = 24u;

    const EuvDriftResult first = run_ok(config, EuvDriftScenario::All);
    EuvDriftConfig changed = config;
    changed.seed = 456u;
    const EuvDriftResult other = run_ok(changed, EuvDriftScenario::All);
    const EuvDriftResult second = run_ok(config, EuvDriftScenario::All);

    CHECK(same_result(first, second)); /* 中途换 seed 不污染同种子结果 */

    std::size_t different = 0u;
    CHECK(first.samples.size() == other.samples.size());
    for (std::size_t i = 0u; i < first.samples.size(); ++i) {
        if (first.samples[i].source_power_factor !=
            other.samples[i].source_power_factor) {
            ++different;
        }
    }
    CHECK(different > 0u);
}

void test_sample_invariants() {
    EuvDriftConfig config = base_config();
    config.sample_count = 64u;
    config.sample_period_tu = 1.0;
    config.source_power_amplitude = 0.20;
    config.contamination_rate = 0.05;
    config.thermal_drift_rate = 0.05;
    config.thermal_time_constant = 10.0;
    config.seed = 9u;

    const EuvDriftResult out = run_ok(config, EuvDriftScenario::All);
    CHECK(out.samples.size() == config.sample_count);

    double previous_transmission = std::numeric_limits<double>::infinity();
    double previous_focus = -1.0;
    for (std::size_t i = 0u; i < out.samples.size(); ++i) {
        const EuvDriftSample& sample = out.samples[i];
        CHECK(sample.time == static_cast<double>(i) * config.sample_period_tu);
        CHECK(std::isfinite(sample.time));
        CHECK(std::isfinite(sample.source_power_factor));
        CHECK(std::isfinite(sample.transmission_factor));
        CHECK(std::isfinite(sample.focus_drift));
        CHECK(std::isfinite(sample.effective_dose_factor));

        CHECK(sample.source_power_factor >= 1.0 - config.source_power_amplitude);
        CHECK(sample.source_power_factor < 1.0 + config.source_power_amplitude);
        CHECK(sample.transmission_factor <= previous_transmission);
        CHECK(sample.focus_drift >= previous_focus);
        CHECK(sample.focus_drift < config.thermal_drift_rate);
        CHECK(near(sample.transmission_factor,
                   std::exp(-config.contamination_rate * sample.time)));
        CHECK(near(sample.focus_drift,
                   config.thermal_drift_rate *
                       (1.0 - std::exp(-sample.time /
                                       config.thermal_time_constant))));
        CHECK(near(sample.effective_dose_factor,
                   sample.source_power_factor *
                       sample.transmission_factor));
        previous_transmission = sample.transmission_factor;
        previous_focus = sample.focus_drift;
    }

    /* 渐近饱和：末点漂移接近但严格小于渐近上界。 */
    CHECK(out.samples.back().focus_drift > 0.9 * config.thermal_drift_rate);
    CHECK(out.samples.back().focus_drift < config.thermal_drift_rate);
}

void test_zero_rate_and_zero_period_boundaries() {
    EuvDriftConfig config = base_config();
    config.sample_count = 8u;
    config.sample_period_tu = 0.0;
    config.source_power_amplitude = 0.10;
    config.contamination_rate = 0.0;
    config.thermal_drift_rate = 0.0;
    config.seed = 31u;

    const EuvDriftResult none = run_ok(config, EuvDriftScenario::None);
    const EuvDriftResult power =
        run_ok(config, EuvDriftScenario::SourcePowerFluctuation);
    const EuvDriftResult contamination =
        run_ok(config, EuvDriftScenario::ContaminationDecay);
    const EuvDriftResult thermal =
        run_ok(config, EuvDriftScenario::ThermalDrift);
    const EuvDriftResult all = run_ok(config, EuvDriftScenario::All);

    /* 零系数时污染/热开关虽启用，数值上仍无漂移，不能伪造效应。 */
    CHECK(same_result(contamination, none));
    CHECK(same_result(thermal, none));
    /* 零周期下源功率按样本序号仍有确定性波动。 */
    CHECK(!same_result(power, none));
    CHECK(!same_result(all, none));

    for (const EuvDriftSample& sample : all.samples) {
        CHECK(sample.time == 0.0);
        CHECK(sample.transmission_factor == 1.0);
        CHECK(sample.focus_drift == 0.0);
        CHECK(sample.source_power_factor >=
              1.0 - config.source_power_amplitude);
        CHECK(sample.source_power_factor < 1.0 + config.source_power_amplitude);
        CHECK(sample.effective_dose_factor == sample.source_power_factor);
    }
}

void test_metadata_json() {
    const EuvDriftConfig config = base_config();
    const std::string json =
        euv_drift_metadata_json(config, EuvDriftScenario::All);

    CHECK(json.find('\n') == std::string::npos);
    CHECK(json.find('\r') == std::string::npos);

    const char* required[] = {
        "\"fidelity_level\":\"teaching_v0.1\"",
        "\"source\":\"assumption\"",
        "\"scenario\":\"all\"",
        "\"parameters\":[",
        "\"teaching_scale\":true",
        "\"non_engineering_grade\":true"};
    for (const char* field : required) {
        CHECK(json.find(field) != std::string::npos);
    }
    CHECK(json.find(std::string("\"scenario\":\"") +
                    euv_drift_scenario_name(EuvDriftScenario::All) + "\"") !=
          std::string::npos);

    const char* parameters[] = {
        "sample_count",       "sample_period_tu",
        "source_power_amplitude", "contamination_rate",
        "thermal_drift_rate", "thermal_time_constant",
        "seed"};
    for (const char* name : parameters) {
        CHECK(json.find(std::string("\"name\":\"") + name + "\"") !=
              std::string::npos);
    }
    /* 顶层 1 处 + 每个参数 1 处，逐项都必须标注 assumption。 */
    CHECK(count_occurrences(json, "\"source\":\"assumption\"") ==
          1u + 7u);
    CHECK(count_occurrences(json, "\"value\":") == 7u);

    /* 禁用话术按 UTF-8 字节比对，避免源文件编码差异影响判定。 */
    const std::string forbidden[] = {
        std::string("\xE7\x9C\x9F\xE5\x80\xBC", 6),             /* 真值 */
        std::string("\xE5\x8F\xAF\xE6\xB5\x81\xE7\x89\x87", 9), /* 可流片 */
        std::string("\xE7\xBB\x9D\xE5\xAF\xB9\xE7\xB2\xBE\xE5\xBA\xA6", 12) /* 绝对精度 */
    };
    for (const std::string& phrase : forbidden) {
        CHECK(json.find(phrase) == std::string::npos);
    }
}

void test_invalid_inputs() {
    const EuvDriftConfig config = base_config();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    const std::vector<EuvDriftConfig> bad_configs = {
        []() { EuvDriftConfig c = base_config(); c.sample_count = 0u; return c; }(),
        []() { EuvDriftConfig c = base_config(); c.sample_count = 1u; return c; }(),
        [nan]() { EuvDriftConfig c = base_config(); c.sample_period_tu = nan; return c; }(),
        [inf]() { EuvDriftConfig c = base_config(); c.sample_period_tu = inf; return c; }(),
        []() { EuvDriftConfig c = base_config(); c.sample_period_tu = -1.0; return c; }(),
        [nan]() { EuvDriftConfig c = base_config(); c.source_power_amplitude = nan; return c; }(),
        [inf]() { EuvDriftConfig c = base_config(); c.source_power_amplitude = inf; return c; }(),
        []() { EuvDriftConfig c = base_config(); c.source_power_amplitude = -0.1; return c; }(),
        []() { EuvDriftConfig c = base_config(); c.source_power_amplitude = 1.0; return c; }(),
        [nan]() { EuvDriftConfig c = base_config(); c.contamination_rate = nan; return c; }(),
        [inf]() { EuvDriftConfig c = base_config(); c.contamination_rate = inf; return c; }(),
        []() { EuvDriftConfig c = base_config(); c.contamination_rate = -1.0; return c; }(),
        [nan]() { EuvDriftConfig c = base_config(); c.thermal_drift_rate = nan; return c; }(),
        [inf]() { EuvDriftConfig c = base_config(); c.thermal_drift_rate = inf; return c; }(),
        []() { EuvDriftConfig c = base_config(); c.thermal_drift_rate = -1.0; return c; }(),
        [nan]() { EuvDriftConfig c = base_config(); c.thermal_time_constant = nan; return c; }(),
        [inf]() { EuvDriftConfig c = base_config(); c.thermal_time_constant = inf; return c; }(),
        []() { EuvDriftConfig c = base_config(); c.thermal_time_constant = 0.0; return c; }(),
        []() { EuvDriftConfig c = base_config(); c.thermal_time_constant = -1.0; return c; }()};

    EuvDriftResult out;
    std::string error;
    for (const EuvDriftConfig& bad : bad_configs) {
        mark_result(&out);
        error = "sentinel";
        CHECK(euv_drift_run(bad, EuvDriftScenario::All, &out, &error) ==
              EuvDriftStatus::InvalidArgument);
        CHECK(!error.empty());
        CHECK(result_unchanged(out));
    }

    /* i*period 上溢也必须失败，不能把非有限时间写进输出。 */
    EuvDriftConfig overflow = config;
    overflow.sample_period_tu = std::numeric_limits<double>::max();
    overflow.sample_count = 3u;
    mark_result(&out);
    error = "sentinel";
    CHECK(euv_drift_run(overflow, EuvDriftScenario::All, &out, &error) ==
          EuvDriftStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(result_unchanged(out));

    /* 非法场景枚举。 */
    mark_result(&out);
    error = "sentinel";
    CHECK(euv_drift_run(config, static_cast<EuvDriftScenario>(99), &out,
                        &error) == EuvDriftStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(result_unchanged(out));

    mark_result(&out);
    error = "sentinel";
    CHECK(euv_drift_run(config, EuvDriftScenario::None, nullptr, &error) ==
          EuvDriftStatus::InvalidOutput);
    CHECK(!error.empty());
    CHECK(result_unchanged(out));

    mark_result(&out);
    CHECK(euv_drift_run(config, EuvDriftScenario::None, &out, nullptr) ==
          EuvDriftStatus::InvalidOutput);
    CHECK(result_unchanged(out));
}

void test_names() {
    CHECK(std::string(euv_drift_status_name(EuvDriftStatus::Ok)) == "ok");
    CHECK(std::string(euv_drift_status_name(EuvDriftStatus::InvalidArgument)) ==
          "invalid_argument");
    CHECK(std::string(euv_drift_status_name(EuvDriftStatus::InvalidOutput)) ==
          "invalid_output");

    CHECK(std::string(euv_drift_scenario_name(EuvDriftScenario::None)) ==
          "none");
    CHECK(std::string(euv_drift_scenario_name(
              EuvDriftScenario::SourcePowerFluctuation)) ==
          "source_power_fluctuation");
    CHECK(std::string(euv_drift_scenario_name(
              EuvDriftScenario::ContaminationDecay)) == "contamination_decay");
    CHECK(std::string(euv_drift_scenario_name(EuvDriftScenario::ThermalDrift)) ==
          "thermal_drift");
    CHECK(std::string(euv_drift_scenario_name(EuvDriftScenario::All)) == "all");
}

}  // namespace

int main() {
    test_none_scenario();
    test_scenario_switches();
    test_seed_determinism_and_change();
    test_sample_invariants();
    test_zero_rate_and_zero_period_boundaries();
    test_metadata_json();
    test_invalid_inputs();
    test_names();

    if (g_failures != 0) {
        std::printf("test_drift: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_drift: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
