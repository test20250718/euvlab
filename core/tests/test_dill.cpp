/*
 * PR2-01 unit tests: teaching-scale L0 Dill single-layer exposure.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed.
 */

#include "Resist.h"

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

void test_analytic_solution() {
    const EuvDillParams params;
    const EuvDillExposure exposure(params);

    const double actual = exposure.acid_concentration(1.0, 0.0);
    const double expected = 1.0 - std::exp(-params.C * params.dose_mJ_cm2);
    CHECK(near(actual, expected, 1e-9));
    CHECK(exposure.acid_concentration(0.0, 0.0) == 0.0);

    EuvDillParams doubled_c = params;
    doubled_c.C *= 2.0;
    const EuvDillExposure doubled_exposure(doubled_c);
    const double with_doubled_c = doubled_exposure.acid_concentration(1.0, 0.0);
    CHECK(with_doubled_c > actual);

    std::printf("analytic I=1 z=0: acid=%.12f expected=%.12f diff=%.3e; "
                "C x2 acid=%.12f\n",
                actual, expected, std::fabs(actual - expected),
                with_doubled_c);
}

void test_dose_and_intensity_monotonicity() {
    const EuvDillParams base;
    const std::vector<double> doses = {10.0, 30.0, 60.0};
    std::vector<double> acid_by_dose;
    for (std::size_t i = 0u; i < doses.size(); ++i) {
        EuvDillParams params = base;
        params.dose_mJ_cm2 = doses[i];
        const EuvDillExposure exposure(params);
        const double acid = exposure.acid_concentration(1.0, 0.0);
        CHECK(std::isfinite(acid));
        acid_by_dose.push_back(acid);
        if (i > 0u) {
            CHECK(acid > acid_by_dose[i - 1u]);
        }
    }

    const EuvDillExposure exposure(base);
    const std::vector<double> intensities = {0.2, 0.5, 1.0};
    std::vector<double> acid_by_intensity;
    for (std::size_t i = 0u; i < intensities.size(); ++i) {
        const double acid = exposure.acid_concentration(intensities[i], 0.0);
        CHECK(std::isfinite(acid));
        acid_by_intensity.push_back(acid);
        if (i > 0u) {
            CHECK(acid > acid_by_intensity[i - 1u]);
        }
    }

    std::printf("dose 10/30/60 mJ/cm^2 acid: %.9f / %.9f / %.9f\n",
                acid_by_dose[0u], acid_by_dose[1u], acid_by_dose[2u]);
    std::printf("intensity 0.2/0.5/1.0 acid: %.9f / %.9f / %.9f\n",
                acid_by_intensity[0u], acid_by_intensity[1u],
                acid_by_intensity[2u]);
}

void test_depth_attenuation() {
    const EuvDillParams params;
    const EuvDillExposure exposure(params);

    CHECK(near(exposure.intensity_at_depth(1.0, 0.0), 1.0, 1e-9));
    CHECK(near(exposure.intensity_at_depth(0.37, 0.0), 0.37, 1e-9));

    double previous = exposure.intensity_at_depth(1.0, 0.0);
    for (int depth = 5; depth <= 100; depth += 5) {
        const double current =
            exposure.intensity_at_depth(1.0, static_cast<double>(depth));
        CHECK(std::isfinite(current));
        CHECK(current <= previous);
        previous = current;
    }
    std::printf("depth attenuation I0=1: z=0 %.9f z=30 %.9f z=100 %.9f\n",
                exposure.intensity_at_depth(1.0, 0.0),
                exposure.intensity_at_depth(1.0, 30.0),
                exposure.intensity_at_depth(1.0, 100.0));

    EuvDillParams no_absorption = params;
    no_absorption.A = 0.0;
    no_absorption.B = 0.0;
    const EuvDillExposure no_absorption_exposure(no_absorption);
    CHECK(near(no_absorption_exposure.intensity_at_depth(0.75, 0.0), 0.75,
               1e-9));
    CHECK(near(no_absorption_exposure.intensity_at_depth(0.75, 30.0), 0.75,
               1e-9));
    CHECK(near(no_absorption_exposure.intensity_at_depth(0.75, 1000.0), 0.75,
               1e-9));

    EuvDillParams only_b = params;
    only_b.A = 0.0;
    only_b.B = 0.05;
    const EuvDillExposure only_b_exposure(only_b);
    const double depth = 30.0;
    const double actual = only_b_exposure.intensity_at_depth(1.0, depth);
    const double expected = std::exp(-only_b.B * depth);
    CHECK(near(actual, expected, 1e-9));
    std::printf("B-only exponential z=30: actual=%.12f expected=%.12f "
                "diff=%.3e\n",
                actual, expected, std::fabs(actual - expected));

    CHECK(near(exposure.acid_concentration(1.0, -5.0),
               exposure.acid_concentration(1.0, 0.0), 0.0));
    CHECK(near(exposure.intensity_at_depth(1.0, -5.0),
               exposure.intensity_at_depth(1.0, 0.0), 0.0));
}

void test_expose_grid() {
    const EuvDillParams params;
    const EuvDillExposure exposure(params);
    const int width = 4;
    const int height = 3;
    const std::size_t count = static_cast<std::size_t>(width) *
                              static_cast<std::size_t>(height);
    const double depth = 10.0;

    const std::vector<double> uniform(count, 0.5);
    const std::vector<double> uniform_result =
        exposure.expose_grid(uniform, width, height, depth);
    CHECK(uniform_result.size() == count);
    const double uniform_expected =
        exposure.acid_concentration(0.5, depth);
    for (std::size_t i = 0u; i < uniform_result.size(); ++i) {
        CHECK(near(uniform_result[i], uniform_expected, 1e-9));
        CHECK(near(uniform_result[i], uniform_result[0u], 0.0));
    }

    std::vector<double> mixed;
    mixed.reserve(count);
    for (std::size_t i = 0u; i < count; ++i) {
        mixed.push_back(static_cast<double>(i % 3u) * 0.5);
    }
    const std::vector<double> mixed_result =
        exposure.expose_grid(mixed, width, height, depth);
    CHECK(mixed_result.size() == count);
    for (std::size_t i = 0u; i < mixed_result.size() && i < count; ++i) {
        CHECK(near(mixed_result[i],
                   exposure.acid_concentration(mixed[i], depth), 1e-9));
    }

    const std::vector<double> short_result =
        exposure.expose_grid(std::vector<double>(2u, 1.0), width, height, depth);
    CHECK(short_result.size() == count);
    CHECK(exposure.expose_grid(uniform, 0, height, depth).empty());
    CHECK(exposure.expose_grid(uniform, width, -1, depth).empty());

    std::printf("expose_grid uniform %.9f, mixed[0..2] %.9f / %.9f / %.9f, "
                "size=%u\n",
                uniform_result[0u], mixed_result[0u], mixed_result[1u],
                mixed_result[2u], static_cast<unsigned int>(
                                      mixed_result.size()));
}

void test_invalid_parameters() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    EuvDillParams invalid;
    invalid.A = -1.0;
    invalid.B = nan;
    invalid.C = 0.0;
    invalid.thickness_nm = -5.0;
    invalid.dose_mJ_cm2 = inf;
    const EuvDillExposure exposure(invalid);

    const double acid = exposure.acid_concentration(1.0, 0.0);
    const double attenuated = exposure.intensity_at_depth(1.0, 20.0);
    const std::vector<double> grid =
        exposure.expose_grid(std::vector<double>(4u, nan), 2, 2, nan);
    CHECK(std::isfinite(acid));
    CHECK(acid >= 0.0);
    CHECK(acid <= 1.0);
    CHECK(std::isfinite(attenuated));
    CHECK(attenuated >= 0.0);
    CHECK(grid.size() == 4u);
    for (std::size_t i = 0u; i < grid.size(); ++i) {
        CHECK(std::isfinite(grid[i]));
        CHECK(grid[i] >= 0.0);
        CHECK(grid[i] <= 1.0);
    }
    CHECK(exposure.acid_concentration(nan, nan) == 0.0);
    CHECK(exposure.intensity_at_depth(nan, nan) == 0.0);

    EuvDillParams negative_dose;
    negative_dose.dose_mJ_cm2 = -1.0;
    const EuvDillExposure no_dose(negative_dose);
    CHECK(no_dose.acid_concentration(1.0, 0.0) == 0.0);

    std::printf("invalid params: acid=%.9f attenuated=%.9f grid[0]=%.9f "
                "(all finite)\n",
                acid, attenuated, grid[0u]);
}

void test_metadata() {
    const EuvDillParams params;
    const EuvDillExposure exposure(params);
    const std::string text = exposure.metadata_json();
    EuvJson parsed;
    CHECK(EuvJson::try_parse(text, parsed));
    CHECK(parsed.raw().is_array());
    CHECK(parsed.raw().size() == 5u);

    const char* const expected_keys[5u] = {
        "resist.dill_a", "resist.dill_b", "resist.dill_c",
        "resist.thickness_nm", "resist.dose_mJ_cm2"};
    const char* const expected_units[5u] = {
        "1/nm", "1/nm", "cm^2/mJ", "nm", "mJ/cm^2"};
    for (std::size_t i = 0u; i < parsed.raw().size() && i < 5u; ++i) {
        const EuvJson item(parsed.raw().at(i));
        CHECK(item.get_string("key") == expected_keys[i]);
        CHECK(item.get_string("value") != "");
        CHECK(item.get_string("unit") == expected_units[i]);
        CHECK(item.get_string("source") == "assumption");
        CHECK(item.get_string("fidelity_level") == EuvConstants::fidelity_level);
        CHECK(item.get_string("ref").find(
                  "teaching-scale Dill ABC placeholder, not measured resist") !=
              std::string::npos);
    }
    std::printf("metadata_json: %u entries, fidelity_level=%s\n",
                static_cast<unsigned int>(parsed.raw().size()),
                EuvConstants::fidelity_level);
}

}  // namespace

int main() {
    test_analytic_solution();
    test_dose_and_intensity_monotonicity();
    test_depth_attenuation();
    test_expose_grid();
    test_invalid_parameters();
    test_metadata();

    if (g_failures != 0) {
        std::printf("test_dill: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_dill: all checks passed (teaching-scale / "
                "non-engineering-grade)\n");
    return 0;
}
