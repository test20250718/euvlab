/*
 * PR5-03 单元测试：剂量闭环统计、确定性扰动、反馈调整与错误契约。
 * 独立 main + CHECK 风格；不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只验证教学假设模型的剂量积分、反馈符号、
 * 确定性与错误状态；不声明物理精度等级，不声明实测地位，客户数据不上传。
 */

#include "DoseLoop.h"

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

bool same_sample(const EuvDoseLoopSample& left,
                 const EuvDoseLoopSample& right) {
    return left.pulse_index == right.pulse_index && left.time == right.time &&
           left.commanded_pulse_dose == right.commanded_pulse_dose &&
           left.actual_pulse_dose == right.actual_pulse_dose &&
           left.accumulated_dose == right.accumulated_dose &&
           left.dose_error == right.dose_error &&
           left.feedback_correction == right.feedback_correction;
}

bool same_result(const EuvDoseLoopResult& left,
                 const EuvDoseLoopResult& right) {
    if (left.samples.size() != right.samples.size() ||
        left.final_dose != right.final_dose ||
        left.final_abs_error != right.final_abs_error ||
        left.final_rel_error != right.final_rel_error ||
        left.converged != right.converged) {
        return false;
    }
    for (std::size_t i = 0u; i < left.samples.size(); ++i) {
        if (!same_sample(left.samples[i], right.samples[i])) {
            return false;
        }
    }
    return true;
}

EuvDoseLoopConfig base_config() {
    EuvDoseLoopConfig config;
    return config;
}

/* 固定哨兵值，用于确认失败路径没有部分写入输出。 */
void mark_result(EuvDoseLoopResult* out) {
    out->samples.assign(2u, EuvDoseLoopSample());
    for (std::size_t i = 0u; i < out->samples.size(); ++i) {
        out->samples[i].pulse_index = 99u;
        out->samples[i].time = -7.0;
        out->samples[i].commanded_pulse_dose = -7.0;
        out->samples[i].actual_pulse_dose = -7.0;
        out->samples[i].accumulated_dose = -7.0;
        out->samples[i].dose_error = -7.0;
        out->samples[i].feedback_correction = -7.0;
    }
    out->final_dose = -7.0;
    out->final_abs_error = -7.0;
    out->final_rel_error = -7.0;
    out->converged = true;
}

bool result_unchanged(const EuvDoseLoopResult& out) {
    if (out.samples.size() != 2u || out.final_dose != -7.0 ||
        out.final_abs_error != -7.0 || out.final_rel_error != -7.0 ||
        !out.converged) {
        return false;
    }
    for (const EuvDoseLoopSample& sample : out.samples) {
        if (sample.pulse_index != 99u || sample.time != -7.0 ||
            sample.commanded_pulse_dose != -7.0 ||
            sample.actual_pulse_dose != -7.0 ||
            sample.accumulated_dose != -7.0 || sample.dose_error != -7.0 ||
            sample.feedback_correction != -7.0) {
            return false;
        }
    }
    return true;
}

void test_no_disturbance() {
    /*
     * 架构师修正：反馈源改为相对名义进度表的累计误差，因此 gain>0 且无扰动时
     * 不应系统性过剂量；每个脉冲仍必须是名义剂量，最终精确达到目标。
     */
    EuvDoseLoopConfig config = base_config();
    config.disturbance_amplitude = 0.0;
    config.feedback_gain = 0.8;
    EuvDoseLoopResult out;
    std::string error = "stale";
    CHECK(euv_dose_loop_run(config, &out, &error) == EuvDoseLoopStatus::Ok);
    CHECK(error.empty());
    CHECK(out.samples.size() == config.pulse_count);
    CHECK(near(out.final_dose, config.target_dose));
    CHECK(near(out.final_abs_error, 0.0));
    CHECK(near(out.final_rel_error, 0.0));
    CHECK(out.converged);
    for (const EuvDoseLoopSample& sample : out.samples) {
        CHECK(near(sample.commanded_pulse_dose,
                   config.target_dose /
                       static_cast<double>(config.pulse_count)));
        CHECK(sample.actual_pulse_dose == sample.commanded_pulse_dose);
        CHECK(sample.feedback_correction == 0.0);
    }
}

void test_feedback_reduces_error() {
    /*
     * 同一 seed、同一扰动序列下比较闭环(g=0.8)与开环(g=0)的最终误差。
     * 这里只证明选定教学场景下反馈改善了剂量误差，不承诺工程精度；
     * 取较大相对扰动半幅是为了让确定性扰动在该教学公式下清晰可辨。
     */
    EuvDoseLoopConfig config = base_config();
    config.disturbance_amplitude = 0.05;
    config.seed = 1u;
    config.feedback_gain = 0.0;
    EuvDoseLoopResult open_loop;
    std::string error;
    CHECK(euv_dose_loop_run(config, &open_loop, &error) ==
          EuvDoseLoopStatus::Ok);

    config.feedback_gain = 0.8;
    EuvDoseLoopResult closed_loop;
    CHECK(euv_dose_loop_run(config, &closed_loop, &error) ==
          EuvDoseLoopStatus::Ok);

    CHECK(closed_loop.final_abs_error < open_loop.final_abs_error);
    CHECK(closed_loop.final_rel_error < open_loop.final_rel_error);
    CHECK(std::isfinite(closed_loop.final_abs_error));
    CHECK(closed_loop.final_abs_error > 0.0); /* 有扰动，不宣称达到机台真值 */

    /* 同一 seed 的两次闭环结果必须逐字段一致。 */
    EuvDoseLoopResult repeat;
    CHECK(euv_dose_loop_run(config, &repeat, &error) ==
          EuvDoseLoopStatus::Ok);
    CHECK(same_result(closed_loop, repeat));
}

void test_seed_determinism_and_change() {
    EuvDoseLoopConfig config = base_config();
    config.seed = 123u;
    EuvDoseLoopResult first;
    EuvDoseLoopResult second;
    std::string error;
    CHECK(euv_dose_loop_run(config, &first, &error) == EuvDoseLoopStatus::Ok);

    /* 中间插入一次不同 seed 的调用，验证无跨调用状态。 */
    EuvDoseLoopConfig changed = config;
    changed.seed = 456u;
    EuvDoseLoopResult other;
    CHECK(euv_dose_loop_run(changed, &other, &error) ==
          EuvDoseLoopStatus::Ok);
    CHECK(euv_dose_loop_run(config, &second, &error) ==
          EuvDoseLoopStatus::Ok);
    CHECK(same_result(first, second));

    std::size_t different = 0u;
    CHECK(first.samples.size() == other.samples.size());
    for (std::size_t i = 0u; i < first.samples.size(); ++i) {
        if (first.samples[i].actual_pulse_dose !=
            other.samples[i].actual_pulse_dose) {
            ++different;
        }
    }
    CHECK(different > 0u);
}

void test_sample_invariants() {
    EuvDoseLoopConfig config = base_config();
    config.disturbance_amplitude = 0.5;
    config.seed = 9u;
    EuvDoseLoopResult out;
    std::string error;
    CHECK(euv_dose_loop_run(config, &out, &error) == EuvDoseLoopStatus::Ok);
    CHECK(out.samples.size() == config.pulse_count);

    double previous_accumulated = 0.0;
    for (std::size_t i = 0u; i < out.samples.size(); ++i) {
        const EuvDoseLoopSample& sample = out.samples[i];
        CHECK(sample.pulse_index == i);
        CHECK(near(sample.time, static_cast<double>(i) *
                                    config.pulse_period_tu));
        CHECK(std::isfinite(sample.time));
        CHECK(std::isfinite(sample.commanded_pulse_dose));
        CHECK(std::isfinite(sample.actual_pulse_dose));
        CHECK(std::isfinite(sample.accumulated_dose));
        CHECK(std::isfinite(sample.dose_error));
        CHECK(std::isfinite(sample.feedback_correction));
        CHECK(sample.commanded_pulse_dose >= 0.0);
        CHECK(sample.accumulated_dose >= previous_accumulated);
        CHECK(near(sample.dose_error,
                   config.target_dose - sample.accumulated_dose));
        CHECK(near(sample.feedback_correction,
                   sample.commanded_pulse_dose -
                       config.target_dose /
                           static_cast<double>(config.pulse_count)));
        previous_accumulated = sample.accumulated_dose;
    }
    CHECK(std::isfinite(out.final_dose));
    CHECK(std::isfinite(out.final_abs_error));
    CHECK(std::isfinite(out.final_rel_error));
    CHECK(out.final_rel_error >= 0.0);
}

void test_json() {
    EuvDoseLoopConfig config = base_config();
    EuvDoseLoopResult out;
    std::string error;
    CHECK(euv_dose_loop_run(config, &out, &error) == EuvDoseLoopStatus::Ok);

    const std::string json = euv_dose_loop_result_json(out);
    CHECK(json.find('\n') == std::string::npos);
    const char* required[] = {
        "\"fidelity_level\":\"teaching_v0.1\"",
        "\"source\":\"assumption\"",
        "\"teaching_scale\":true",
        "\"non_engineering_grade\":true",
        "\"pulse_count\":",
        "\"final_dose\":",
        "\"final_abs_error\":",
        "\"final_rel_error\":",
        "\"converged\":"};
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

void test_invalid_inputs() {
    const EuvDoseLoopConfig config = base_config();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    EuvDoseLoopResult out;
    std::string error;
    const std::vector<EuvDoseLoopConfig> bad_configs = {
        [nan]() { EuvDoseLoopConfig c = base_config(); c.target_dose = nan; return c; }(),
        [inf]() { EuvDoseLoopConfig c = base_config(); c.target_dose = inf; return c; }(),
        []() { EuvDoseLoopConfig c = base_config(); c.target_dose = 0.0; return c; }(),
        []() { EuvDoseLoopConfig c = base_config(); c.target_dose = -1.0; return c; }(),
        []() { EuvDoseLoopConfig c = base_config(); c.pulse_count = 0u; return c; }(),
        []() { EuvDoseLoopConfig c = base_config(); c.pulse_count = 1u; return c; }(),
        [nan]() { EuvDoseLoopConfig c = base_config(); c.pulse_period_tu = nan; return c; }(),
        [inf]() { EuvDoseLoopConfig c = base_config(); c.pulse_period_tu = inf; return c; }(),
        []() { EuvDoseLoopConfig c = base_config(); c.pulse_period_tu = -1.0; return c; }(),
        []() { EuvDoseLoopConfig c = base_config(); c.disturbance_amplitude = -0.1; return c; }(),
        []() { EuvDoseLoopConfig c = base_config(); c.disturbance_amplitude = 1.0; return c; }(),
        [inf]() { EuvDoseLoopConfig c = base_config(); c.disturbance_amplitude = inf; return c; }(),
        [nan]() { EuvDoseLoopConfig c = base_config(); c.feedback_gain = nan; return c; }(),
        []() { EuvDoseLoopConfig c = base_config(); c.feedback_gain = -0.1; return c; }(),
        []() { EuvDoseLoopConfig c = base_config(); c.feedback_gain = 1.1; return c; }(),
        [inf]() { EuvDoseLoopConfig c = base_config(); c.convergence_tolerance = inf; return c; }(),
        [nan]() { EuvDoseLoopConfig c = base_config(); c.convergence_tolerance = nan; return c; }(),
        []() { EuvDoseLoopConfig c = base_config(); c.convergence_tolerance = 0.0; return c; }()};
    for (const EuvDoseLoopConfig& bad : bad_configs) {
        mark_result(&out);
        error = "sentinel";
        CHECK(euv_dose_loop_run(bad, &out, &error) ==
              EuvDoseLoopStatus::InvalidArgument);
        CHECK(!error.empty());
        CHECK(result_unchanged(out));
    }

    mark_result(&out);
    error = "sentinel";
    CHECK(euv_dose_loop_run(config, nullptr, &error) ==
          EuvDoseLoopStatus::InvalidOutput);
    CHECK(!error.empty());
    CHECK(result_unchanged(out));

    mark_result(&out);
    CHECK(euv_dose_loop_run(config, &out, nullptr) ==
          EuvDoseLoopStatus::InvalidOutput);
    CHECK(result_unchanged(out));
}

void test_diverged_keeps_output() {
    /*
     * pulse_period_tu = DBL_MAX 通过入口校验（有限且 >= 0），但 i=2 时
     * time = 2 * DBL_MAX 溢出为非有限，必须返回 Diverged 且不碰 *out。
     */
    EuvDoseLoopConfig config = base_config();
    config.pulse_period_tu = std::numeric_limits<double>::max();
    config.pulse_count = 3u;
    EuvDoseLoopResult out;
    std::string error = "sentinel";
    mark_result(&out);
    CHECK(euv_dose_loop_run(config, &out, &error) ==
          EuvDoseLoopStatus::Diverged);
    CHECK(!error.empty());
    CHECK(result_unchanged(out));
}

void test_status_names() {
    CHECK(std::string(euv_dose_loop_status_name(EuvDoseLoopStatus::Ok)) ==
          "ok");
    CHECK(std::string(euv_dose_loop_status_name(
              EuvDoseLoopStatus::InvalidArgument)) == "invalid_argument");
    CHECK(std::string(euv_dose_loop_status_name(
              EuvDoseLoopStatus::InvalidOutput)) == "invalid_output");
    CHECK(std::string(euv_dose_loop_status_name(
              EuvDoseLoopStatus::Diverged)) == "diverged");
}

}  // namespace

int main() {
    test_no_disturbance();
    test_feedback_reduces_error();
    test_seed_determinism_and_change();
    test_sample_invariants();
    test_json();
    test_invalid_inputs();
    test_diverged_keeps_output();
    test_status_names();

    if (g_failures != 0) {
        std::printf("test_dose_loop: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_dose_loop: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
