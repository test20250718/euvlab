/*
 * PR1-04 unit tests: teaching-scale, non-engineering-grade LPP source model.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed.
 */

#include "Source.h"

#include "Json.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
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

void test_spectrum_normalization() {
    const EuvSourceParams params;
    const EuvSpectrum spectrum(params);
    const double integral = spectrum.integrate(2000, 10.0, 20.0);
    /* Unit area is the stated convention of this teaching parameterization. */
    CHECK(near(integral, 1.0, 0.05));
    CHECK(near(spectrum.in_band_power_fraction(), 0.02, 0.0));
    CHECK(spectrum.integrate(1, 10.0, 20.0) == 0.0);
    CHECK(spectrum.integrate(2000, 20.0, 10.0) == 0.0);
    std::printf("spectrum integral[10,20] = %.9f (target 1 +/- 0.05)\n",
                integral);
}

void test_spectrum_contrast() {
    const EuvSourceParams params;
    const EuvSpectrum spectrum(params);
    const double center = spectrum.relative_intensity(13.5);
    const double off_band = spectrum.relative_intensity(15.5);
    CHECK(center > 3.0 * off_band);
    CHECK(off_band > 0.0);
    CHECK(spectrum.relative_intensity(9.0) == 0.0);
    CHECK(spectrum.relative_intensity(21.0) == 0.0);
    std::printf("spectrum center=%.6f off_band(15.5nm)=%.6f ratio=%.2f\n",
                center, off_band, center / off_band);
}

void test_expected_photons() {
    const EuvSourceParams params;
    const double area_nm2 = 1.0e6;
    const double base = EuvPhotonStats::expected_in_band_photons(params, area_nm2);
    CHECK(base > 0.0);

    EuvSourceParams doubled_dose = params;
    doubled_dose.dose_mJ_cm2 *= 2.0;
    const double by_dose =
        EuvPhotonStats::expected_in_band_photons(doubled_dose, area_nm2);
    CHECK(std::fabs(by_dose - 2.0 * base) <=
          1e-9 * std::fmax(1.0, by_dose));

    const double by_area =
        EuvPhotonStats::expected_in_band_photons(params, area_nm2 * 2.0);
    CHECK(std::fabs(by_area - 2.0 * base) <=
          1e-9 * std::fmax(1.0, by_area));

    EuvSourceParams invalid = params;
    invalid.dose_mJ_cm2 = 0.0;
    CHECK(EuvPhotonStats::expected_in_band_photons(invalid, area_nm2) == 0.0);
    invalid = params;
    invalid.dose_mJ_cm2 = -1.0;
    CHECK(EuvPhotonStats::expected_in_band_photons(invalid, area_nm2) == 0.0);
    invalid = params;
    invalid.wavelength_nm = 0.0;
    CHECK(EuvPhotonStats::expected_in_band_photons(invalid, area_nm2) == 0.0);
    invalid = params;
    invalid.in_band_fraction = 0.0;
    CHECK(EuvPhotonStats::expected_in_band_photons(invalid, area_nm2) == 0.0);
    invalid = params;
    invalid.in_band_fraction = 1.5;
    CHECK(EuvPhotonStats::expected_in_band_photons(invalid, area_nm2) == 0.0);
    CHECK(EuvPhotonStats::expected_in_band_photons(params, 0.0) == 0.0);
    CHECK(EuvPhotonStats::expected_in_band_photons(params, -1.0) == 0.0);

    std::printf("expected photons area=1e6nm^2 dose=30mJ/cm^2: %.6e\n", base);
}

void test_poisson_statistics(double lambda) {
    const std::size_t n = 20000u;
    const std::vector<std::uint64_t> samples =
        EuvPhotonStats::sample_series(lambda, 20261203u, n);
    CHECK(samples.size() == n);

    double sum = 0.0;
    for (std::size_t i = 0u; i < samples.size(); ++i) {
        sum += static_cast<double>(samples[i]);
    }
    const double mean = sum / static_cast<double>(samples.size());
    double squared_deviation_sum = 0.0;
    for (std::size_t i = 0u; i < samples.size(); ++i) {
        const double deviation =
            static_cast<double>(samples[i]) - mean;
        squared_deviation_sum += deviation * deviation;
    }
    const double variance = squared_deviation_sum /
                            static_cast<double>(samples.size());
    const double mean_error = std::fabs(mean - lambda) / lambda;
    const double variance_error = std::fabs(variance - lambda) / lambda;

    CHECK(mean_error < 0.03);
    CHECK(variance_error < 0.08);
    std::printf(
        "poisson lambda=%.1f path=%s n=%u mean=%.5f (rel err %.2f%%) "
        "var=%.5f (rel err %.2f%%)\n",
        lambda, lambda < 30.0 ? "Knuth" : "normal-approx",
        static_cast<unsigned int>(n), mean, mean_error * 100.0,
        variance, variance_error * 100.0);
}

void test_reproducibility() {
    const double lambda = 8.0;
    const std::uint64_t index = 17ull;
    const std::uint64_t first = EuvPhotonStats::sample_poisson(lambda, 777u, index);
    const std::uint64_t second = EuvPhotonStats::sample_poisson(lambda, 777u, index);
    CHECK(first == second);

    /* A single draw may coincide by chance; compare whole sequences. */
    int different = 0;
    for (std::uint64_t i = 0ull; i < 32ull; ++i) {
        if (EuvPhotonStats::sample_poisson(lambda, 777u, i) !=
            EuvPhotonStats::sample_poisson(lambda, 778u, i)) {
            ++different;
        }
    }
    CHECK(different > 16);

    const std::vector<std::uint64_t> series_a =
        EuvPhotonStats::sample_series(12.0, 4242u, 100u);
    const std::vector<std::uint64_t> series_b =
        EuvPhotonStats::sample_series(12.0, 4242u, 100u);
    CHECK(series_a.size() == series_b.size());
    for (std::size_t i = 0u; i < series_a.size() && i < series_b.size(); ++i) {
        CHECK(series_a[i] == series_b[i]);
    }
    CHECK(EuvPhotonStats::sample_poisson(0.0, 1u, 0u) == 0ull);
    CHECK(EuvPhotonStats::sample_poisson(-1.0, 1u, 0u) == 0ull);
}

void test_metadata() {
    const EuvSourceParams params;
    const std::string text = params.metadata_json();
    EuvJson parsed;
    CHECK(EuvJson::try_parse(text, parsed));
    CHECK(parsed.raw().is_array());
    CHECK(parsed.raw().size() == 5u);

    const char* const expected_keys[5] = {
        "source.wavelength", "source.dose", "source.in_band_fraction",
        "source.in_band_bandwidth_nm", "source.seed"};
    const char* const expected_sources[5] = {
        "literature", "assumption", "assumption", "assumption", "assumption"};
    for (std::size_t i = 0u;
         i < parsed.raw().size() && i < 5u; ++i) {
        const EuvJson item(parsed.raw().at(i));
        CHECK(item.get_string("key") == expected_keys[i]);
        CHECK(item.get_string("source") == expected_sources[i]);
        CHECK(!item.get_string("value").empty());
        CHECK(!item.get_string("unit").empty());
        CHECK(item.get_string("fidelity_level") == EuvConstants::fidelity_level);
        CHECK(!item.get_string("ref").empty());
    }
}

}  // namespace

int main() {
    test_spectrum_normalization();
    test_spectrum_contrast();
    test_expected_photons();
    test_poisson_statistics(8.0);
    test_poisson_statistics(100.0);
    test_reproducibility();
    test_metadata();

    if (g_failures != 0) {
        std::printf("test_source: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_source: all checks passed (teaching-scale / "
                "non-engineering-grade)\n");
    return 0;
}
