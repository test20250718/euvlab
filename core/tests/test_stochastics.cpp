/*
 * PR2-02 unit tests: teaching-scale L0 shot noise and electron blur.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed.
 */

#include "Stochastics.h"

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

double sum_values(const std::vector<double>& values) {
    double total = 0.0;
    for (std::size_t i = 0u; i < values.size(); ++i) {
        total += values[i];
    }
    return total;
}

/* Population coefficient of variation: std / mean. */
double coefficient_of_variation(const std::vector<double>& values) {
    if (values.empty()) {
        return 0.0;
    }
    const double mean = sum_values(values) / static_cast<double>(values.size());
    if (!(mean > 0.0)) {
        return 0.0;
    }
    double squared = 0.0;
    for (std::size_t i = 0u; i < values.size(); ++i) {
        const double deviation = values[i] - mean;
        squared += deviation * deviation;
    }
    return std::sqrt(squared / static_cast<double>(values.size())) / mean;
}

void test_relative_shot_noise() {
    CHECK(near(EuvStochasticModel::relative_shot_noise(100.0), 0.1, 1e-9));
    CHECK(near(EuvStochasticModel::relative_shot_noise(400.0), 0.05, 1e-9));
    CHECK(EuvStochasticModel::relative_shot_noise(0.0) == 0.0);
    CHECK(EuvStochasticModel::relative_shot_noise(-1.0) == 0.0);
    CHECK(EuvStochasticModel::relative_shot_noise(
              std::numeric_limits<double>::quiet_NaN()) == 0.0);

    /* 红线第 4 条的核心量：剂量 10/30/90 -> 期望光子数 1000/3000/9000。 */
    const double n10 = EuvStochasticModel::relative_shot_noise(1000.0);
    const double n30 = EuvStochasticModel::relative_shot_noise(3000.0);
    const double n90 = EuvStochasticModel::relative_shot_noise(9000.0);
    CHECK(n10 > n30);
    CHECK(n30 > n90);
    std::printf("relative_shot_noise: N=100 -> %.9f, N=400 -> %.9f; "
                "dose scan N=1000/3000/9000 -> %.9f/%.9f/%.9f\n",
                EuvStochasticModel::relative_shot_noise(100.0),
                EuvStochasticModel::relative_shot_noise(400.0),
                n10, n30, n90);
}

void test_fixed_seed_reproducibility() {
    EuvStochasticParams params;
    const EuvStochasticModel model(params);
    std::vector<double> grid(256u);
    for (std::size_t i = 0u; i < grid.size(); ++i) {
        grid[i] = 0.25 + 0.7 * static_cast<double>(i % 37u) / 37.0;
    }
    const std::vector<double> first = model.apply_shot_noise(grid, 30.0, 16, 16);
    const std::vector<double> second = model.apply_shot_noise(grid, 30.0, 16, 16);
    CHECK(first.size() == grid.size());
    CHECK(second.size() == grid.size());
    int identical = 0;
    for (std::size_t i = 0u; i < first.size() && i < second.size(); ++i) {
        CHECK(first[i] == second[i]);
        if (first[i] == second[i]) {
            ++identical;
        }
    }
    CHECK(identical == static_cast<int>(first.size()));

    EuvStochasticParams other = params;
    other.seed = params.seed + 1u;
    const EuvStochasticModel other_model(other);
    const std::vector<double> changed =
        other_model.apply_shot_noise(grid, 30.0, 16, 16);
    /* 单点可能碰撞，比较整序列的差异计数。 */
    int different = 0;
    for (std::size_t i = 0u; i < first.size() && i < changed.size(); ++i) {
        if (first[i] != changed[i]) {
            ++different;
        }
    }
    CHECK(different > static_cast<int>(first.size()) / 4);
    std::printf("fixed seed: identical %d/%d points; seed+1 differs at %d/%d\n",
                identical, static_cast<int>(first.size()), different,
                static_cast<int>(first.size()));
}

void test_poisson_statistics() {
    const int width = 64;
    const int height = 64;
    const std::vector<double> uniform(
        static_cast<std::size_t>(width * height), 1.0);
    const EuvStochasticParams params;
    const EuvStochasticModel model(params);

    /* photons_per_unit=1000: dose 0.4 -> lambda=400; dose 0.004 -> lambda=4。 */
    const std::vector<double> high = model.apply_shot_noise(uniform, 0.4, width, height);
    const std::vector<double> low = model.apply_shot_noise(uniform, 0.004, width, height);
    const double cv_high = coefficient_of_variation(high);
    const double cv_low = coefficient_of_variation(low);
    const double expected_high = 1.0 / std::sqrt(400.0);
    const double relative_error = std::fabs(cv_high - expected_high) / expected_high;

    CHECK(cv_high > 0.0);
    CHECK(relative_error < 0.30);
    CHECK(cv_low > cv_high);
    std::printf("poisson CV: lambda=400 -> %.6f (theory %.6f, rel err %.2f%%), "
                "lambda=4 -> %.6f (strictly larger)\n",
                cv_high, expected_high, relative_error * 100.0, cv_low);
}

void test_dose_scan_redline() {
    const int width = 64;
    const int height = 64;
    const std::vector<double> uniform(
        static_cast<std::size_t>(width * height), 1.0);
    const EuvStochasticParams params;
    const EuvStochasticModel model(params);

    const std::vector<double> out10 = model.apply_shot_noise(uniform, 10.0, width, height);
    const std::vector<double> out30 = model.apply_shot_noise(uniform, 30.0, width, height);
    const std::vector<double> out90 = model.apply_shot_noise(uniform, 90.0, width, height);
    const double cv10 = coefficient_of_variation(out10);
    const double cv30 = coefficient_of_variation(out30);
    const double cv90 = coefficient_of_variation(out90);

    /* 红线第 4 条：剂量增大 -> 相对噪声严格单调下降（不放宽阈值）。 */
    CHECK(cv10 > cv30);
    CHECK(cv30 > cv90);
    std::printf("redline-4 dose scan CV (10/30/90 mJ/cm^2): "
                "%.6f / %.6f / %.6f (strictly decreasing)\n",
                cv10, cv30, cv90);
}

void test_electron_blur() {
    const int width = 32;
    const int height = 32;
    EuvStochasticParams params;
    params.electron_blur_nm = 0.0;
    EuvStochasticModel zero_model(params);
    const std::size_t center = 16u * static_cast<std::size_t>(width) + 16u;

    /* sigma=0：输出与输入逐点一致。 */
    std::vector<double> spike(
        static_cast<std::size_t>(width * height), 0.0);
    spike[center] = 1.0;
    std::vector<double> identity_input = spike;
    identity_input[center] = 1.0;
    identity_input[3u] = 0.25;
    const std::vector<double> identity =
        zero_model.apply_electron_blur(identity_input, width, height, 2.0);
    CHECK(identity.size() == identity_input.size());
    for (std::size_t i = 0u; i < identity.size() && i < identity_input.size(); ++i) {
        CHECK(near(identity[i], identity_input[i], 1e-9));
    }

    /* electron_blur_nm=4, dx_nm=2 -> sigma_px=2；尖峰能量守恒。 */
    params.electron_blur_nm = 4.0;
    const EuvStochasticModel model(params);
    const std::vector<double> blurred =
        model.apply_electron_blur(spike, width, height, 2.0);
    const double energy_in = sum_values(spike);
    const double energy_out = sum_values(blurred);
    CHECK(blurred.size() == spike.size());
    CHECK(near(energy_out, energy_in, 1e-6));
    CHECK(blurred[center] < spike[center] - 0.1);
    const std::size_t neighbor = 16u * static_cast<std::size_t>(width) + 17u;
    CHECK(blurred[neighbor] > 1e-3);
    CHECK(blurred[neighbor] > spike[neighbor]);
    std::printf("electron blur: sigma_px=2, energy %.9f -> %.9f "
                "(delta %.3e), peak %.6f -> %.6f, neighbor -> %.6f\n",
                energy_in, energy_out, energy_out - energy_in,
                spike[center], blurred[center], blurred[neighbor]);

    /* 非法 dx_nm 退化为恒等拷贝，不崩溃。 */
    const std::vector<double> fallback =
        model.apply_electron_blur(spike, width, height, 0.0);
    CHECK(fallback.size() == spike.size());
    for (std::size_t i = 0u; i < fallback.size() && i < spike.size(); ++i) {
        CHECK(near(fallback[i], spike[i], 1e-9));
    }
}

void test_boundaries() {
    EuvStochasticParams invalid;
    invalid.electron_blur_nm = std::numeric_limits<double>::quiet_NaN();
    invalid.photons_per_unit = -1.0;
    const EuvStochasticModel model(invalid);

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const std::vector<double> mixed = {0.0, -2.0, 5.0, nan};
    const std::vector<double> noisy =
        model.apply_shot_noise(mixed, nan, 2, 2);
    CHECK(noisy.size() == mixed.size());
    CHECK(noisy[0] == 0.0); /* lambda=0 像素输出有限且为 0 */
    for (std::size_t i = 0u; i < noisy.size(); ++i) {
        CHECK(std::isfinite(noisy[i]));
        CHECK(noisy[i] >= 0.0 && noisy[i] <= 3.0);
    }
    const std::vector<double> blurred = model.apply_electron_blur(mixed, 2, 2, nan);
    CHECK(blurred.size() == mixed.size());
    for (std::size_t i = 0u; i < blurred.size(); ++i) {
        CHECK(std::isfinite(blurred[i]));
    }
    CHECK(model.apply_shot_noise(mixed, 30.0, 0, 2).empty());
    CHECK(model.apply_shot_noise(mixed, 30.0, 2, -1).empty());
    CHECK(model.apply_electron_blur(mixed, 0, 2, 1.0).empty());
    CHECK(model.apply_electron_blur(mixed, 2, 0, 1.0).empty());
}

void test_metadata() {
    const EuvStochasticParams params;
    const EuvStochasticModel model(params);
    const std::string text = model.metadata_json();
    EuvJson parsed;
    bool parsed_ok = false;
    try {
        parsed = EuvJson::parse(text); /* 显式使用 EuvJson::parse */
        parsed_ok = true;
    } catch (const EuvJsonError&) {
        parsed_ok = false;
    }
    CHECK(parsed_ok);
    CHECK(parsed.raw().is_array());
    CHECK(parsed.raw().size() == 3u);

    const char* const expected_keys[3] = {
        "stochastics.seed", "stochastics.electron_blur_nm",
        "stochastics.photons_per_unit"};
    for (std::size_t i = 0u; i < parsed.raw().size() && i < 3u; ++i) {
        const EuvJson item(parsed.raw().at(i));
        CHECK(item.get_string("key") == expected_keys[i]);
        CHECK(!item.get_string("value").empty());
        CHECK(!item.get_string("unit").empty());
        CHECK(item.get_string("source") == "assumption");
        CHECK(item.get_string("fidelity_level") == EuvConstants::fidelity_level);
        CHECK(!item.get_string("ref").empty());
    }
}

}  // namespace

int main() {
    test_relative_shot_noise();
    test_fixed_seed_reproducibility();
    test_poisson_statistics();
    test_dose_scan_redline();
    test_electron_blur();
    test_boundaries();
    test_metadata();

    if (g_failures != 0) {
        std::printf("test_stochastics: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_stochastics: all checks passed (teaching-scale L0 / "
                "non-engineering-grade)\n");
    return 0;
}
