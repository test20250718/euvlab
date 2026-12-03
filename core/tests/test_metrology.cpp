/*
 * PR2-05 unit tests: teaching-scale L0 LER/LWR statistics.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed.
 */

#include "Metrology.h"

#include "Constants.h"
#include "Json.h"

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

bool near(double actual, double expected, double tolerance) {
    return std::fabs(actual - expected) <= tolerance;
}

double mean_of(const std::vector<double>& values) {
    if (values.empty()) {
        return 0.0;
    }
    double sum = 0.0;
    for (std::size_t i = 0u; i < values.size(); ++i) {
        sum += values[i];
    }
    return sum / static_cast<double>(values.size());
}

/* 对已减均值序列求归一化自相关；分母能量用全序列平方和。 */
double autocorrelation(const std::vector<double>& residual, std::size_t lag) {
    if (lag == 0u || lag >= residual.size()) {
        return 0.0;
    }
    double energy = 0.0;
    double product = 0.0;
    for (std::size_t i = 0u; i < residual.size(); ++i) {
        energy += residual[i] * residual[i];
    }
    if (!(energy > 0.0)) {
        return 0.0;
    }
    for (std::size_t i = lag; i < residual.size(); ++i) {
        product += residual[i] * residual[i - lag];
    }
    return product / energy;
}

std::vector<double> demeaned(const std::vector<double>& values) {
    std::vector<double> result = values;
    const double mean = mean_of(result);
    for (std::size_t i = 0u; i < result.size(); ++i) {
        result[i] -= mean;
    }
    return result;
}

void test_known_statistics() {
    const EuvMetrologyParams params;
    const EuvLineEdgeRoughness model(params);

    /* 均值严格为 0 的 [1,-1,1,-1,...]：总体 stddev=1。 */
    const std::size_t n = 1024u;
    std::vector<double> edge(n, 0.0);
    for (std::size_t i = 0u; i < n; ++i) {
        edge[i] = (i % 2u == 0u) ? 1.0 : -1.0;
    }
    const EuvLineEdgeRoughness::LerStats stats = model.measure(edge, 2.0);

    CHECK(near(stats.ler_3sigma_nm, 3.0, 1e-6));
    CHECK(near(stats.lwr_3sigma_nm, 3.0 * std::sqrt(2.0), 1e-6));
    CHECK(stats.sample_count == static_cast<int>(n));
    CHECK(std::isfinite(stats.ler_3sigma_nm));
    CHECK(std::isfinite(stats.lwr_3sigma_nm));
    CHECK(std::isfinite(stats.correlation_length_nm));
    std::printf("known stats: stddev=1 -> LER_3sigma=%.6f, "
                "LWR_3sigma=%.6f (3*sqrt(2)=%.6f), n=%d\n",
                stats.ler_3sigma_nm, stats.lwr_3sigma_nm,
                3.0 * std::sqrt(2.0), stats.sample_count);
}

void test_fixed_seed_reproducibility() {
    const EuvMetrologyParams params;
    const EuvLineEdgeRoughness model(params);
    const int n = 512;

    const std::vector<double> first = model.synthetic_edge(n, 30.0);
    const std::vector<double> second = model.synthetic_edge(n, 30.0);
    const std::vector<double> other = model.synthetic_edge(n, 90.0);

    CHECK(first.size() == static_cast<std::size_t>(n));
    CHECK(second.size() == first.size());
    CHECK(other.size() == first.size());
    int identical = 0;
    int different = 0;
    for (std::size_t i = 0u; i < first.size(); ++i) {
        CHECK(std::isfinite(first[i]));
        CHECK(std::isfinite(other[i]));
        if (first[i] == second[i]) {
            ++identical;
        }
        if (first[i] != other[i]) {
            ++different;
        }
    }
    CHECK(identical == n);
    CHECK(different > n / 4);
    std::printf("fixed seed: identical %d/%d points; dose 30->90 differs at "
                "%d/%d\n",
                identical, n, different, n);
}

void test_redline4_dose_scan() {
    const EuvMetrologyParams params;
    const EuvLineEdgeRoughness model(params);

    /*
     * 红线第 4 条：用 4096 点降低估计方差；本实现按 1/sqrt(dose) 精确缩放，
     * 因此 LER(10) > LER(30) > LER(90) 为严格单调，不放宽阈值。
     */
    const int n = 4096;
    const double doses[3] = {10.0, 30.0, 90.0};
    double ler[3] = {0.0, 0.0, 0.0};
    double lwr[3] = {0.0, 0.0, 0.0};
    for (int i = 0; i < 3; ++i) {
        const std::vector<double> edge = model.synthetic_edge(n, doses[i]);
        const EuvLineEdgeRoughness::LerStats stats =
            model.measure(edge, params.edge_sample_nm);
        ler[i] = stats.ler_3sigma_nm;
        lwr[i] = stats.lwr_3sigma_nm;
        CHECK(stats.sample_count == n);
        CHECK(std::isfinite(ler[i]));
        CHECK(std::isfinite(lwr[i]));
    }

    CHECK(ler[0] > ler[1]);
    CHECK(ler[1] > ler[2]);
    CHECK(lwr[0] > lwr[1]);
    CHECK(lwr[1] > lwr[2]);
    std::printf("redline-4 LER_3sigma dose scan (n=%d, mJ/cm^2 10/30/90): "
                "%.9f / %.9f / %.9f (strictly decreasing)\n",
                n, ler[0], ler[1], ler[2]);
    std::printf("redline-4 LWR_3sigma dose scan (n=%d, mJ/cm^2 10/30/90): "
                "%.9f / %.9f / %.9f\n",
                n, lwr[0], lwr[1], lwr[2]);
}

void test_correlation() {
    const EuvMetrologyParams params;
    const EuvLineEdgeRoughness model(params);
    const int n = 4096;

    const std::vector<double> edge = model.synthetic_edge(n, 30.0);
    const std::vector<double> residual = demeaned(edge);
    const std::size_t short_lag = 1u;
    const std::size_t long_lag = 40u; /* 40*2nm=80nm，约 4 个相关长度。 */
    const double short_acf = autocorrelation(residual, short_lag);
    const double long_acf = autocorrelation(residual, long_lag);

    CHECK(short_acf > long_acf);
    CHECK(short_acf > 0.5);
    CHECK(long_acf < 0.2);

    const EuvLineEdgeRoughness::LerStats stats =
        model.measure(edge, params.edge_sample_nm);
    CHECK(stats.correlation_length_nm > 0.0);
    CHECK(std::isfinite(stats.correlation_length_nm));
    std::printf("correlation: ACF(lag1)=%.6f > ACF(lag40)=%.6f; "
                "estimated Lc=%.3f nm (param %.1f nm, n=%d)\n",
                short_acf, long_acf, stats.correlation_length_nm,
                params.correlation_length_nm, n);
}

void test_bandpass() {
    const EuvMetrologyParams params;
    const EuvLineEdgeRoughness model(params);
    const std::size_t n = 512u;
    const double dx = params.edge_sample_nm;

    std::vector<double> edge(n, 0.0);
    for (std::size_t i = 0u; i < n; ++i) {
        const double x = static_cast<double>(i) * dx;
        edge[i] = 5.0 + std::sin(6.283185307179586 * x / 20.0) +
                  0.5 * std::sin(6.283185307179586 * x / 100.0);
    }

    const std::vector<double> filtered =
        model.bandpass(edge, dx, 10.0, 60.0);
    CHECK(filtered.size() == edge.size());
    double filtered_mean = 0.0;
    for (std::size_t i = 0u; i < filtered.size(); ++i) {
        CHECK(std::isfinite(filtered[i]));
        filtered_mean += filtered[i];
    }
    filtered_mean /= static_cast<double>(filtered.size());
    CHECK(near(filtered_mean, 0.0, 1e-9));

    /* lambda_min == lambda_max 与各类非法参数均逐点返回原序列。 */
    const std::vector<double> same_lambda =
        model.bandpass(edge, dx, 20.0, 20.0);
    const std::vector<double> bad_dx =
        model.bandpass(edge, 0.0, 10.0, 60.0);
    const std::vector<double> bad_lambda =
        model.bandpass(edge, dx, -10.0, 60.0);
    const std::vector<double> reversed =
        model.bandpass(edge, dx, 60.0, 10.0);
    CHECK(same_lambda == edge);
    CHECK(bad_dx == edge);
    CHECK(bad_lambda == edge);
    CHECK(reversed == edge);
    std::printf("bandpass: length %zu, mean %.3e, invalid params returned "
                "original sequence\n",
                filtered.size(), filtered_mean);
}

void test_boundaries() {
    EuvMetrologyParams invalid;
    invalid.edge_sample_nm = std::numeric_limits<double>::quiet_NaN();
    invalid.correlation_length_nm = -1.0;
    invalid.ler_amplitude_nm = std::numeric_limits<double>::quiet_NaN();
    const EuvLineEdgeRoughness model(invalid);

    const std::vector<double> empty = model.synthetic_edge(0, 30.0);
    const EuvLineEdgeRoughness::LerStats empty_stats =
        model.measure(empty, 2.0);
    CHECK(empty.empty());
    CHECK(empty_stats.ler_3sigma_nm == 0.0);
    CHECK(empty_stats.lwr_3sigma_nm == 0.0);
    CHECK(empty_stats.correlation_length_nm == 0.0);
    CHECK(empty_stats.sample_count == 0);

    const std::vector<double> invalid_dose =
        model.synthetic_edge(16, std::numeric_limits<double>::quiet_NaN());
    CHECK(invalid_dose.size() == 16u);
    for (std::size_t i = 0u; i < invalid_dose.size(); ++i) {
        CHECK(std::isfinite(invalid_dose[i]));
        CHECK(invalid_dose[i] == 0.0);
    }

    const std::vector<double> mixed = {
        1.0, std::numeric_limits<double>::quiet_NaN(),
        -std::numeric_limits<double>::infinity(), 2.0};
    const EuvLineEdgeRoughness::LerStats mixed_stats =
        model.measure(mixed, std::numeric_limits<double>::quiet_NaN());
    CHECK(mixed_stats.sample_count == 4);
    CHECK(std::isfinite(mixed_stats.ler_3sigma_nm));
    CHECK(std::isfinite(mixed_stats.lwr_3sigma_nm));
    CHECK(mixed_stats.correlation_length_nm == 0.0);

    const std::vector<double> tiny = model.bandpass(
        mixed, 2.0, 10.0, 60.0); /* n<3：非法路径返回原序列，输入本身有限。 */
    CHECK(tiny.size() == mixed.size());
    const std::vector<double> short_edge = {1.0, 2.0};
    CHECK(model.bandpass(short_edge, 2.0, 10.0, 60.0) == short_edge);

    const EuvLineEdgeRoughness::LerStats clamped_stats =
        model.measure(model.synthetic_edge(128, 30.0), 2.0);
    CHECK(std::isfinite(clamped_stats.ler_3sigma_nm));
    CHECK(std::isfinite(clamped_stats.lwr_3sigma_nm));
    std::printf("boundaries: empty stats zero; invalid dose flat and finite; "
                "mixed-input stats finite\n");
}

void test_metadata() {
    const EuvMetrologyParams params;
    const EuvLineEdgeRoughness model(params);
    const std::string text = model.metadata_json();
    EuvJson parsed;
    bool parsed_ok = false;
    try {
        parsed = EuvJson::parse(text);
        parsed_ok = true;
    } catch (const EuvJsonError&) {
        parsed_ok = false;
    }
    CHECK(parsed_ok);
    CHECK(parsed.raw().is_array());
    CHECK(parsed.raw().size() == 4u);

    const char* const expected_keys[4] = {
        "metrology.seed", "metrology.edge_sample_nm",
        "metrology.correlation_length_nm", "metrology.ler_amplitude_nm"};
    for (std::size_t i = 0u; i < parsed.raw().size() && i < 4u; ++i) {
        const EuvJson item(parsed.raw().at(i));
        CHECK(item.get_string("key") == expected_keys[i]);
        CHECK(!item.get_string("value").empty());
        CHECK(!item.get_string("unit").empty());
        CHECK(item.get_string("source") == "assumption");
        CHECK(item.get_string("fidelity_level") ==
              EuvConstants::fidelity_level);
        CHECK(!item.get_string("ref").empty());
    }
    std::printf("metadata_json: parsed %zu entries, six fields each\n",
                parsed.raw().size());
}

}  // namespace

int main() {
    test_known_statistics();
    test_fixed_seed_reproducibility();
    test_redline4_dose_scan();
    test_correlation();
    test_bandpass();
    test_boundaries();
    test_metadata();

    if (g_failures != 0) {
        std::printf("test_metrology: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_metrology: all checks passed (teaching-scale L0 / "
                "non-engineering-grade)\n");
    return 0;
}
