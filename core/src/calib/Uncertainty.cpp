/*
 * PR4-05 不确定带：自研 bootstrap + 参数区间传播实现。
 * 教学级 L0 / 非工程级；不依赖任何开源统计库，不复制其他项目代码。
 * 随机数由 options.seed 与 replicate 序号经自写整数混合与 xorshift32 得到，
 * 无 random_device、无时钟、无全局可变状态。
 */

#include "Uncertainty.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <exception>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

/* 参数与预测输出都必须是有限数；出现 NaN/inf 即视为该次调用失败。 */
bool is_finite_vector(const std::vector<double>& values) {
    for (double value : values) {
        if (!std::isfinite(value)) {
            return false;
        }
    }
    return true;
}

EuvUncertaintyResult make_invalid(const std::string& message) {
    EuvUncertaintyResult result;
    result.message = message;
    return result;
}

/*
 * 每个 replicate 独立播种：seed 与 replicate 序号先经 64 位 avalanche 混合，
 * 再用 self-written xorshift32 产生采样序号。换 seed 或换序号都会换流；
 * 同一 seed + 同一输入得到同一序列。
 */
class BootstrapRng {
public:
    BootstrapRng(std::uint32_t seed, std::uint32_t replicate) {
        std::uint64_t mixed =
            (static_cast<std::uint64_t>(seed) << 32) ^
            (static_cast<std::uint64_t>(replicate) + 0x9e3779b97f4a7c15ULL);
        mixed ^= mixed >> 30;
        mixed *= 0xbf58476d1ce4e5b9ULL;
        mixed ^= mixed >> 27;
        mixed *= 0x94d049bb133111ebULL;
        mixed ^= mixed >> 31;
        state_ = static_cast<std::uint32_t>(mixed ^ (mixed >> 32));
        if (state_ == 0u) {
            state_ = 0x6d2b79f5u;
        }
    }

    double next_unit() {
        std::uint32_t x = state_;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state_ = x;
        const double mantissa = static_cast<double>(x >> 11) + 0.5;
        return mantissa * (1.0 / 2097152.0);  // (0,1)，避免恰好取端点
    }

private:
    std::uint32_t state_ = 0u;
};

std::string shorten(const std::string& text) {
    const std::size_t limit = 160u;
    if (text.size() <= limit) {
        return text;
    }
    return text.substr(0u, limit) + "...";
}

void append_note(std::string& notes, int& appended, int limit,
                 const std::string& label, const std::string& detail) {
    if (appended >= limit || detail.empty()) {
        return;
    }
    if (!notes.empty()) {
        notes += "; ";
    }
    notes += label + ": " + shorten(detail);
    ++appended;
}

/* 有序样本上的线性插值分位数；概率先夹到 [0,1]，结果再夹到样本极值。 */
double quantile_sorted(const std::vector<double>& sorted, double probability) {
    if (sorted.empty()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    double p = probability;
    if (p < 0.0) {
        p = 0.0;
    } else if (p > 1.0) {
        p = 1.0;
    }
    const double lowest = sorted.front();
    const double highest = sorted.back();
    if (p <= 0.0) {
        return lowest;
    }
    if (p >= 1.0) {
        return highest;
    }
    const double position =
        p * static_cast<double>(sorted.size() - 1u);
    const std::size_t lower = static_cast<std::size_t>(std::floor(position));
    const std::size_t upper =
        std::min(lower + 1u, sorted.size() - 1u);
    const double fraction = position - static_cast<double>(lower);
    double value = sorted[lower] + (sorted[upper] - sorted[lower]) * fraction;
    if (value < lowest) {
        value = lowest;
    } else if (value > highest) {
        value = highest;
    }
    return value;
}

/* Welford 样本标准差，分母 n-1；退化时返回 0 而不是 NaN。 */
double sample_stddev(const std::vector<double>& values) {
    const std::size_t count = values.size();
    if (count < 2u) {
        return 0.0;
    }
    double mean = 0.0;
    double m2 = 0.0;
    std::size_t seen = 0u;
    for (double value : values) {
        ++seen;
        const double seen_as_double = static_cast<double>(seen);
        const double delta = value - mean;
        mean += delta / seen_as_double;
        m2 += delta * (value - mean);
    }
    double variance = m2 / static_cast<double>(seen - 1u);
    if (variance < 0.0) {
        variance = 0.0;
    }
    if (!std::isfinite(variance)) {
        return 0.0;
    }
    return std::sqrt(variance);
}

/*
 * samples 的每个元素是一次成功 replicate 的完整向量；
 * dimensions 为参数数或预测格点数，必须与调用方约定一致。
 */
std::vector<EuvInterval> make_intervals(
    const std::vector<std::vector<double>>& samples,
    std::size_t dimensions,
    double alpha) {
    std::vector<EuvInterval> intervals;
    intervals.reserve(dimensions);
    const double low_probability = 0.5 * alpha;
    const double high_probability = 1.0 - low_probability;
    for (std::size_t dimension = 0u; dimension < dimensions; ++dimension) {
        std::vector<double> column;
        column.reserve(samples.size());
        for (const std::vector<double>& sample : samples) {
            column.push_back(sample[dimension]);
        }
        std::sort(column.begin(), column.end());
        EuvInterval interval;
        interval.low = quantile_sorted(column, low_probability);
        interval.high = quantile_sorted(column, high_probability);
        if (interval.low > interval.high) {
            std::swap(interval.low, interval.high);
        }
        intervals.push_back(interval);
    }
    return intervals;
}

std::string count_text(std::size_t value) {
    return std::to_string(static_cast<unsigned long long>(value));
}

}  // namespace

EuvUncertaintyResult euv_bootstrap_uncertainty(
    const std::vector<EuvMeasurementPoint>& points,
    const std::vector<double>& point_estimate,
    const EuvFitOnceFn& fit_once,
    const EuvPredictFn& predict,
    const EuvBootstrapOptions& options) {
    if (points.empty()) {
        return make_invalid("invalid input: points is empty");
    }
    if (options.replicates < 2) {
        return make_invalid("invalid input: replicates must be >= 2");
    }
    if (!(options.alpha > 0.0 && options.alpha < 1.0)) {
        return make_invalid("invalid input: alpha must be in (0,1)");
    }
    if (!fit_once) {
        return make_invalid("invalid input: fit_once is empty");
    }
    if (!predict) {
        return make_invalid("invalid input: predict is empty");
    }
    if (point_estimate.empty()) {
        return make_invalid("invalid input: point_estimate is empty");
    }
    if (!is_finite_vector(point_estimate)) {
        return make_invalid("invalid input: point_estimate contains non-finite value");
    }

    /* 点估计只用于预测基线与参数长度基准，不进入 bootstrap 分位数样本。 */
    std::vector<double> point_prediction;
    std::string point_error;
    try {
        point_prediction = predict(point_estimate, &point_error);
    } catch (const std::exception& error) {
        point_error = std::string("exception: ") + error.what();
    } catch (...) {
        point_error = "unknown exception";
    }
    if (!point_error.empty()) {
        return make_invalid("invalid prediction at point_estimate: " +
                            shorten(point_error));
    }
    if (point_prediction.empty()) {
        return make_invalid("invalid prediction at point_estimate: empty output");
    }
    if (!is_finite_vector(point_prediction)) {
        return make_invalid("invalid prediction at point_estimate: non-finite output");
    }

    const std::size_t parameter_count = point_estimate.size();
    const std::size_t prediction_count = point_prediction.size();
    const std::size_t replicate_count =
        static_cast<std::size_t>(options.replicates);

    std::vector<std::vector<double>> joint_samples;
    joint_samples.reserve(replicate_count);
    std::vector<std::vector<double>> prediction_samples;
    prediction_samples.reserve(replicate_count);

    std::string notes;
    int notes_written = 0;
    const int note_limit = 8;
    int fit_skips = 0;
    int predict_skips = 0;

    for (int replicate = 0; replicate < options.replicates; ++replicate) {
        BootstrapRng rng(options.seed, static_cast<std::uint32_t>(replicate));

        /* 有放回等概率重采样，长度与原样本数一致。 */
        std::vector<EuvMeasurementPoint> resampled;
        resampled.reserve(points.size());
        for (std::size_t i = 0u; i < points.size(); ++i) {
            const double draw =
                rng.next_unit() * static_cast<double>(points.size());
            std::size_t index = static_cast<std::size_t>(draw);
            if (index >= points.size()) {
                index = points.size() - 1u;
            }
            resampled.push_back(points[index]);
        }

        std::vector<double> params;
        std::string fit_error;
        try {
            params = fit_once(resampled, &fit_error);
        } catch (const std::exception& error) {
            fit_error = std::string("exception: ") + error.what();
        } catch (...) {
            fit_error = "unknown exception";
        }
        const std::string replicate_label =
            "replicate " + std::to_string(replicate);
        if (!fit_error.empty() || params.size() != parameter_count ||
            !is_finite_vector(params)) {
            ++fit_skips;
            const std::string reason = fit_error.empty()
                ? "invalid parameter vector"
                : fit_error;
            append_note(notes, notes_written, note_limit,
                        "fit skip " + replicate_label, reason);
            continue;
        }

        std::vector<double> prediction;
        std::string predict_error;
        try {
            prediction = predict(params, &predict_error);
        } catch (const std::exception& error) {
            predict_error = std::string("exception: ") + error.what();
        } catch (...) {
            predict_error = "unknown exception";
        }
        if (!predict_error.empty() || prediction.size() != prediction_count ||
            !is_finite_vector(prediction)) {
            ++predict_skips;
            const std::string reason = predict_error.empty()
                ? "invalid prediction vector"
                : predict_error;
            append_note(notes, notes_written, note_limit,
                        "predict skip " + replicate_label, reason);
            continue;
        }
        joint_samples.push_back(params);
        prediction_samples.push_back(prediction);
    }

    EuvUncertaintyResult result;
    result.successful_replicates = static_cast<int>(joint_samples.size());
    result.prediction_point = point_prediction;

    if (joint_samples.size() < 2u) {
        result.valid = false;
        result.parameter_intervals.clear();
        result.prediction_intervals.clear();
        result.parameter_stddev.clear();
        result.prediction_point.clear();
        result.message = "insufficient successful replicates: " +
                         count_text(joint_samples.size()) + " of " +
                         count_text(replicate_count) + "; fit_skips=" +
                         std::to_string(fit_skips) + "; predict_skips=" +
                         std::to_string(predict_skips);
        if (!notes.empty()) {
            result.message += "; " + notes;
        }
        return result;
    }

    result.valid = true;
    // 参数区间、参数标准差与预测区间必须来自同一个成功 replicate 集合，
    // 否则三组统计描述的是不同 bootstrap 分布，无法用于同一份报告。
    result.parameter_intervals =
        make_intervals(joint_samples, parameter_count, options.alpha);
    result.prediction_intervals =
        make_intervals(prediction_samples, prediction_count, options.alpha);
    result.parameter_stddev.reserve(parameter_count);
    for (std::size_t dimension = 0u; dimension < parameter_count; ++dimension) {
        std::vector<double> column;
        column.reserve(joint_samples.size());
        for (const std::vector<double>& sample : joint_samples) {
            column.push_back(sample[dimension]);
        }
        result.parameter_stddev.push_back(sample_stddev(column));
    }

    result.message = "ok; " + count_text(joint_samples.size()) + "/" +
                     count_text(replicate_count) +
                     " replicates completed fit and predict";
    if (fit_skips > 0) {
        result.message += "; fit_skips=" + std::to_string(fit_skips);
    }
    if (predict_skips > 0) {
        result.message += "; predict_skips=" + std::to_string(predict_skips);
    }
    if (!notes.empty()) {
        result.message += "; " + notes;
    }
    return result;
}
