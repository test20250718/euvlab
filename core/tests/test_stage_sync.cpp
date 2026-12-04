/*
 * PR5-02 单元测试：双台同步 4:1、确定性抖动、反馈延迟与误差预算。
 * 独立 main + CHECK 风格；不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只验证教学假设模型的运动学、有界性、确定性
 * 与错误状态；不声明物理精度等级，不声明实测地位，客户数据不上传。
 */

#include "StageSync.h"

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

bool same_sample(const EuvStageSyncSample& left,
                 const EuvStageSyncSample& right) {
    return left.time == right.time &&
           left.master_position == right.master_position &&
           left.ideal_slave_position == right.ideal_slave_position &&
           left.actual_slave_position == right.actual_slave_position &&
           left.sync_error == right.sync_error;
}

EuvStageSyncConfig base_config() {
    EuvStageSyncConfig config;
    config.master_speed = 4.0;
    config.master_start = 0.0;
    config.position_jitter = 0.0;
    config.latency_tu = 0.0;
    config.seed = 1u;
    return config;
}

std::vector<double> grid(std::size_t count, double step) {
    std::vector<double> times;
    times.reserve(count);
    for (std::size_t i = 0u; i < count; ++i) {
        times.push_back(static_cast<double>(i) * step);
    }
    return times;
}

/* 固定的哨兵值，用于确认失败路径没有部分写入输出。 */
void mark_output(std::vector<EuvStageSyncSample>* out) {
    out->assign(2u, EuvStageSyncSample());
    for (std::size_t i = 0u; i < out->size(); ++i) {
        (*out)[i].time = -7.0;
        (*out)[i].master_position = -7.0;
        (*out)[i].ideal_slave_position = -7.0;
        (*out)[i].actual_slave_position = -7.0;
        (*out)[i].sync_error = -7.0;
    }
}

bool output_unchanged(const std::vector<EuvStageSyncSample>& out) {
    if (out.size() != 2u) {
        return false;
    }
    for (const EuvStageSyncSample& sample : out) {
        if (sample.time != -7.0 || sample.master_position != -7.0 ||
            sample.ideal_slave_position != -7.0 ||
            sample.actual_slave_position != -7.0 ||
            sample.sync_error != -7.0) {
            return false;
        }
    }
    return true;
}

void mark_budget(EuvStageSyncBudget* budget) {
    budget->jitter_bound = -7.0;
    budget->latency_bound = -7.0;
    budget->total_bound = -7.0;
    budget->observed_max_abs_error = -7.0;
    budget->within_budget = true;
}

bool budget_unchanged(const EuvStageSyncBudget& budget) {
    return budget.jitter_bound == -7.0 && budget.latency_bound == -7.0 &&
           budget.total_bound == -7.0 &&
           budget.observed_max_abs_error == -7.0 && budget.within_budget;
}

void test_kinematics_four_to_one() {
    EuvStageSyncConfig config = base_config();
    config.master_start = 8.0;
    const std::vector<double> times = {0.0, 0.5, 1.0, 2.0, 3.25};
    std::vector<EuvStageSyncSample> samples;
    std::string error = "stale";
    CHECK(euv_stage_sync_run(config, times, &samples, &error) ==
          EuvStageSyncStatus::Ok);
    CHECK(error.empty());
    CHECK(samples.size() == times.size());
    if (samples.size() != times.size()) {
        return;
    }
    for (std::size_t i = 0u; i < times.size(); ++i) {
        CHECK(samples[i].time == times[i]);
        CHECK(near(samples[i].master_position, 8.0 + 4.0 * times[i]));
        CHECK(near(samples[i].ideal_slave_position, 2.0 + times[i]));
        CHECK(samples[i].master_position ==
              4.0 * samples[i].ideal_slave_position);
        CHECK(samples[i].sync_error == 0.0);
    }

    EuvStageSyncBudget budget;
    CHECK(euv_stage_sync_budget(config, samples, &budget, &error) ==
          EuvStageSyncStatus::Ok);
    CHECK(budget.jitter_bound == 0.0);
    CHECK(budget.latency_bound == 0.0);
    CHECK(budget.total_bound == 0.0);
    CHECK(budget.observed_max_abs_error == 0.0);
    CHECK(budget.within_budget);
}

void test_jitter_bounded() {
    EuvStageSyncConfig config = base_config();
    config.position_jitter = 0.25;
    config.seed = 7u;
    const std::vector<double> times = grid(64u, 0.25);
    std::vector<EuvStageSyncSample> samples;
    std::string error;
    CHECK(euv_stage_sync_run(config, times, &samples, &error) ==
          EuvStageSyncStatus::Ok);
    CHECK(samples.size() == times.size());

    std::size_t nonzero = 0u;
    for (const EuvStageSyncSample& sample : samples) {
        CHECK(std::fabs(sample.sync_error) <= config.position_jitter + 1e-15);
        if (sample.sync_error != 0.0) {
            ++nonzero;
        }
    }
    CHECK(nonzero > 0u);

    EuvStageSyncBudget budget;
    CHECK(euv_stage_sync_budget(config, samples, &budget, &error) ==
          EuvStageSyncStatus::Ok);
    CHECK(budget.jitter_bound == 0.25);
    CHECK(budget.latency_bound == 0.0);
    CHECK(budget.total_bound == 0.25);
    CHECK(budget.observed_max_abs_error <= 0.25 + 1e-15);
    CHECK(budget.within_budget);
}

void test_latency_bias() {
    EuvStageSyncConfig config = base_config();
    config.latency_tu = 0.5;
    const std::vector<double> times = {0.5, 1.0, 2.0, 3.0};
    std::vector<EuvStageSyncSample> samples;
    std::string error;
    CHECK(euv_stage_sync_run(config, times, &samples, &error) ==
          EuvStageSyncStatus::Ok);
    for (const EuvStageSyncSample& sample : samples) {
        /* speed > 0 时延迟产生确定性负偏置：error = -speed * latency / 4。 */
        CHECK(near(sample.sync_error, -0.5));
        CHECK(sample.sync_error < 0.0);
        CHECK(near(sample.actual_slave_position, sample.time - 0.5));
    }

    EuvStageSyncBudget budget;
    CHECK(euv_stage_sync_budget(config, samples, &budget, &error) ==
          EuvStageSyncStatus::Ok);
    CHECK(budget.jitter_bound == 0.0);
    CHECK(budget.latency_bound == 0.5);
    CHECK(budget.total_bound == 0.5);
    CHECK(budget.observed_max_abs_error <= 0.5 + 1e-15);
    CHECK(budget.within_budget);

    /* 抖动与延迟叠加：总界是两项绝对界之和，样本仍落在预算内。 */
    config.position_jitter = 0.2;
    config.seed = 11u;
    const std::vector<double> long_times = grid(32u, 0.125);
    CHECK(euv_stage_sync_run(config, long_times, &samples, &error) ==
          EuvStageSyncStatus::Ok);
    CHECK(euv_stage_sync_budget(config, samples, &budget, &error) ==
          EuvStageSyncStatus::Ok);
    CHECK(near(budget.jitter_bound, 0.2));
    CHECK(near(budget.latency_bound, 0.5));
    CHECK(near(budget.total_bound, 0.7));
    CHECK(budget.observed_max_abs_error <= budget.total_bound + 1e-12);
    CHECK(budget.within_budget);
}

void test_seed_determinism_and_change() {
    EuvStageSyncConfig config = base_config();
    config.position_jitter = 0.3;
    config.latency_tu = 0.25;
    config.seed = 123u;
    const std::vector<double> times = grid(64u, 0.125);

    std::vector<EuvStageSyncSample> first;
    std::vector<EuvStageSyncSample> second;
    std::vector<EuvStageSyncSample> other;
    std::string error;
    CHECK(euv_stage_sync_run(config, times, &first, &error) ==
          EuvStageSyncStatus::Ok);
    /* 中间插入一次不同 seed 的调用，验证无跨调用状态。 */
    EuvStageSyncConfig changed = config;
    changed.seed = 456u;
    CHECK(euv_stage_sync_run(changed, times, &other, &error) ==
          EuvStageSyncStatus::Ok);
    CHECK(euv_stage_sync_run(config, times, &second, &error) ==
          EuvStageSyncStatus::Ok);
    CHECK(first.size() == second.size());
    std::size_t different = 0u;
    for (std::size_t i = 0u; i < first.size(); ++i) {
        CHECK(same_sample(first[i], second[i]));
        if (!same_sample(first[i], other[i])) {
            ++different;
        }
    }
    /* 换 seed 时大部分样本应改变（这里要求至少 3/4）。 */
    CHECK(different >= 48u);

    for (const EuvStageSyncSample& sample : other) {
        CHECK(std::fabs(sample.sync_error) <= 0.3 + 0.25 + 1e-12);
    }
}

void test_budget_json() {
    EuvStageSyncConfig config = base_config();
    config.position_jitter = 0.2;
    config.latency_tu = 0.5;
    const std::vector<double> times = grid(16u, 0.5);
    std::vector<EuvStageSyncSample> samples;
    std::string error;
    CHECK(euv_stage_sync_run(config, times, &samples, &error) ==
          EuvStageSyncStatus::Ok);
    EuvStageSyncBudget budget;
    CHECK(euv_stage_sync_budget(config, samples, &budget, &error) ==
          EuvStageSyncStatus::Ok);

    const std::string json = euv_stage_sync_budget_json(budget);
    const char* required[] = {
        "\"fidelity_level\":\"teaching_v0.1\"",
        "\"source\":\"assumption\"",
        "\"teaching_scale\":true",
        "\"non_engineering_grade\":true",
        "\"jitter_bound\":",
        "\"latency_bound\":",
        "\"total_bound\":",
        "\"observed_max_abs_error\":",
        "\"within_budget\":"};
    for (const char* field : required) {
        CHECK(json.find(field) != std::string::npos);
    }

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

void test_invalid_run_inputs() {
    const EuvStageSyncConfig config = base_config();
    const std::vector<double> times = {0.0, 1.0};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    std::vector<EuvStageSyncSample> out;
    std::string error;
    const std::vector<EuvStageSyncConfig> bad_configs = {
        [nan]() { EuvStageSyncConfig c = base_config(); c.master_speed = nan; return c; }(),
        [inf]() { EuvStageSyncConfig c = base_config(); c.master_speed = inf; return c; }(),
        [nan]() { EuvStageSyncConfig c = base_config(); c.master_start = nan; return c; }(),
        []() { EuvStageSyncConfig c = base_config(); c.position_jitter = -0.1; return c; }(),
        [inf]() { EuvStageSyncConfig c = base_config(); c.position_jitter = inf; return c; }(),
        []() { EuvStageSyncConfig c = base_config(); c.latency_tu = -0.1; return c; }(),
        [nan]() { EuvStageSyncConfig c = base_config(); c.latency_tu = nan; return c; }()};
    for (const EuvStageSyncConfig& bad : bad_configs) {
        mark_output(&out);
        error = "sentinel";
        CHECK(euv_stage_sync_run(bad, times, &out, &error) ==
              EuvStageSyncStatus::InvalidArgument);
        CHECK(!error.empty());
        CHECK(output_unchanged(out));
    }

    mark_output(&out);
    error = "sentinel";
    CHECK(euv_stage_sync_run(config, std::vector<double>(), &out, &error) ==
          EuvStageSyncStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(output_unchanged(out));

    const std::vector<double> with_nan = {0.0, nan};
    const std::vector<double> with_inf = {0.0, inf};
    for (const std::vector<double>& bad_times : {with_nan, with_inf}) {
        mark_output(&out);
        error = "sentinel";
        CHECK(euv_stage_sync_run(config, bad_times, &out, &error) ==
              EuvStageSyncStatus::InvalidTime);
        CHECK(!error.empty());
        CHECK(output_unchanged(out));
    }

    mark_output(&out);
    error = "sentinel";
    CHECK(euv_stage_sync_run(config, times, nullptr, &error) ==
          EuvStageSyncStatus::InvalidOutput);
    CHECK(!error.empty());
    CHECK(output_unchanged(out));

    mark_output(&out);
    CHECK(euv_stage_sync_run(config, times, &out, nullptr) ==
          EuvStageSyncStatus::InvalidOutput);
    CHECK(output_unchanged(out));
}

void test_invalid_budget_inputs() {
    const EuvStageSyncConfig config = base_config();
    const std::vector<double> times = {0.0, 1.0};
    std::vector<EuvStageSyncSample> samples;
    std::string error;
    CHECK(euv_stage_sync_run(config, times, &samples, &error) ==
          EuvStageSyncStatus::Ok);

    EuvStageSyncBudget budget;
    mark_budget(&budget);
    error = "sentinel";
    CHECK(euv_stage_sync_budget(config, std::vector<EuvStageSyncSample>(),
                                &budget, &error) ==
          EuvStageSyncStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(budget_unchanged(budget));

    EuvStageSyncConfig bad_config = config;
    bad_config.position_jitter = -1.0;
    mark_budget(&budget);
    error = "sentinel";
    CHECK(euv_stage_sync_budget(bad_config, samples, &budget, &error) ==
          EuvStageSyncStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(budget_unchanged(budget));

    std::vector<EuvStageSyncSample> bad_samples = samples;
    bad_samples[1].sync_error = std::numeric_limits<double>::quiet_NaN();
    mark_budget(&budget);
    error = "sentinel";
    CHECK(euv_stage_sync_budget(config, bad_samples, &budget, &error) ==
          EuvStageSyncStatus::InvalidTime);
    CHECK(!error.empty());
    CHECK(budget_unchanged(budget));

    mark_budget(&budget);
    error = "sentinel";
    CHECK(euv_stage_sync_budget(config, samples, nullptr, &error) ==
          EuvStageSyncStatus::InvalidOutput);
    CHECK(!error.empty());
    CHECK(budget_unchanged(budget));

    mark_budget(&budget);
    CHECK(euv_stage_sync_budget(config, samples, &budget, nullptr) ==
          EuvStageSyncStatus::InvalidOutput);
    CHECK(budget_unchanged(budget));
}

void test_negative_speed_latency_bias() {
    EuvStageSyncConfig config = base_config();
    config.master_speed = -2.0;
    config.latency_tu = 0.5;
    const std::vector<double> times = {0.5, 1.0, 2.0};
    std::vector<EuvStageSyncSample> samples;
    std::string error;
    CHECK(euv_stage_sync_run(config, times, &samples, &error) ==
          EuvStageSyncStatus::Ok);
    for (const EuvStageSyncSample& sample : samples) {
        /* 反向运动时延迟偏置为正：error = -speed * latency / 4。 */
        CHECK(near(sample.sync_error, 0.25));
        CHECK(sample.sync_error > 0.0);
    }

    EuvStageSyncBudget budget;
    CHECK(euv_stage_sync_budget(config, samples, &budget, &error) ==
          EuvStageSyncStatus::Ok);
    CHECK(near(budget.latency_bound, 0.25));
    CHECK(near(budget.total_bound, 0.25));
    CHECK(budget.within_budget);
}

void test_runtime_overflow_keeps_output() {
    EuvStageSyncConfig config = base_config();
    config.master_speed = std::numeric_limits<double>::max();
    const std::vector<double> times = {2.0};
    std::vector<EuvStageSyncSample> out;
    std::string error = "sentinel";
    mark_output(&out);
    CHECK(euv_stage_sync_run(config, times, &out, &error) ==
          EuvStageSyncStatus::InvalidTime);
    CHECK(!error.empty());
    CHECK(output_unchanged(out));
}

void test_status_names() {
    CHECK(std::string(euv_stage_sync_status_name(EuvStageSyncStatus::Ok)) ==
          "ok");
    CHECK(std::string(euv_stage_sync_status_name(
              EuvStageSyncStatus::InvalidArgument)) == "invalid_argument");
    CHECK(std::string(euv_stage_sync_status_name(
              EuvStageSyncStatus::InvalidTime)) == "invalid_time");
    CHECK(std::string(euv_stage_sync_status_name(
              EuvStageSyncStatus::InvalidOutput)) == "invalid_output");
    CHECK(kEuvStageSyncMasterToSlaveRatio == 4.0);
}

}  // namespace

int main() {
    test_kinematics_four_to_one();
    test_jitter_bounded();
    test_latency_bias();
    test_seed_determinism_and_change();
    test_budget_json();
    test_invalid_run_inputs();
    test_invalid_budget_inputs();
    test_negative_speed_latency_bias();
    test_runtime_overflow_keeps_output();
    test_status_names();

    if (g_failures != 0) {
        std::printf("test_stage_sync: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_stage_sync: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
