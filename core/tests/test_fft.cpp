/*
 * PR1-02 unit tests: in-house radix-2 1D/2D FFT.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed.
 */

#include "Fft.h"
#include "Vec.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <vector>

namespace {

int g_failures = 0;
double g_max_roundtrip_1d = 0.0;
double g_max_roundtrip_2d = 0.0;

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

double two_pi() {
    return 2.0 * std::acos(-1.0);
}

EuvComplex known_sample(std::size_t n) {
    const double t = static_cast<double>(n);
    return EuvComplex(0.1 * t + 0.5 * std::sin(0.3 * t),
                      0.25 * std::cos(0.7 * t) - 0.02 * t);
}

void test_is_power_of_two_and_size_one() {
    CHECK(EuvFft::is_power_of_two(1u));
    CHECK(EuvFft::is_power_of_two(2u));
    CHECK(EuvFft::is_power_of_two(64u));
    CHECK(EuvFft::is_power_of_two(1024u));
    CHECK(!EuvFft::is_power_of_two(0u));
    CHECK(!EuvFft::is_power_of_two(3u));
    CHECK(!EuvFft::is_power_of_two(30u));

    const std::vector<EuvComplex> one{EuvComplex(3.0, -2.0)};
    std::vector<EuvComplex> out;
    CHECK(EuvFft::fft1d(one, out, false));
    CHECK(out.size() == 1u);
    CHECK(near(out[0].re, 3.0, 1e-12));
    CHECK(near(out[0].im, -2.0, 1e-12));
    CHECK(EuvFft::fft1d(one, out, true));
    CHECK(near(out[0].re, 3.0, 1e-12));
    CHECK(near(out[0].im, -2.0, 1e-12));
}

void test_single_frequency() {
    const std::size_t n = 64u;
    const std::size_t k0 = 5u;
    std::vector<EuvComplex> in(n);
    for (std::size_t i = 0u; i < n; ++i) {
        const double angle = two_pi() * static_cast<double>(k0) *
                             static_cast<double>(i) / static_cast<double>(n);
        in[i] = EuvComplex(std::cos(angle), std::sin(angle));
    }

    std::vector<EuvComplex> out;
    CHECK(EuvFft::fft1d(in, out, false));
    CHECK(out.size() == n);
    const double peak_error = euv_abs(out[k0] - EuvComplex(static_cast<double>(n), 0.0));
    CHECK(peak_error < 1e-6);
    double max_leakage = 0.0;
    for (std::size_t k = 0u; k < n; ++k) {
        if (k != k0) {
            const double leakage = euv_abs(out[k]);
            if (leakage > max_leakage) {
                max_leakage = leakage;
            }
            CHECK(leakage < 1e-6);
        }
    }
    std::printf("single_frequency: peak_error=%.3e max_leakage=%.3e\n",
                peak_error, max_leakage);
}

void test_delta_and_parseval() {
    const std::size_t n = 64u;
    std::vector<EuvComplex> in(n);
    in[0] = EuvComplex(1.0, 0.0);

    std::vector<EuvComplex> out;
    CHECK(EuvFft::fft1d(in, out, false));
    for (std::size_t k = 0u; k < n; ++k) {
        CHECK(near(euv_abs(out[k]), 1.0, 1e-6));
    }

    /* Parseval: time-domain energy == frequency-domain energy / N. */
    std::vector<EuvComplex> signal(n);
    double time_energy = 0.0;
    for (std::size_t i = 0u; i < n; ++i) {
        signal[i] = known_sample(i);
        time_energy += euv_norm_sq(signal[i]);
    }
    CHECK(EuvFft::fft1d(signal, out, false));
    double freq_energy = 0.0;
    for (std::size_t k = 0u; k < n; ++k) {
        freq_energy += euv_norm_sq(out[k]);
    }
    CHECK(near(time_energy, freq_energy / static_cast<double>(n), 1e-6));
}

void test_roundtrip_1d() {
    const std::size_t n = 64u;
    std::vector<EuvComplex> in(n);
    for (std::size_t i = 0u; i < n; ++i) {
        in[i] = known_sample(i);
    }
    std::vector<EuvComplex> spectrum;
    std::vector<EuvComplex> restored;
    CHECK(EuvFft::fft1d(in, spectrum, false));
    CHECK(EuvFft::fft1d(spectrum, restored, true));
    CHECK(restored.size() == n);
    for (std::size_t i = 0u; i < n; ++i) {
        const double error = euv_abs(restored[i] - in[i]);
        if (error > g_max_roundtrip_1d) {
            g_max_roundtrip_1d = error;
        }
        CHECK(error < 1e-6);
    }
}

void test_roundtrip_2d() {
    const int width = 16;
    const int height = 8;
    const std::size_t count = static_cast<std::size_t>(width) *
                              static_cast<std::size_t>(height);
    std::vector<EuvComplex> in(count);
    for (std::size_t y = 0u; y < static_cast<std::size_t>(height); ++y) {
        for (std::size_t x = 0u; x < static_cast<std::size_t>(width); ++x) {
            in[y * static_cast<std::size_t>(width) + x] =
                known_sample(y * static_cast<std::size_t>(width) + x);
        }
    }

    std::vector<EuvComplex> spectrum;
    std::vector<EuvComplex> restored;
    CHECK(EuvFft::fft2d(in, spectrum, width, height, false));
    CHECK(spectrum.size() == count);
    CHECK(EuvFft::fft2d(spectrum, restored, width, height, true));
    CHECK(restored.size() == count);
    for (std::size_t i = 0u; i < count; ++i) {
        const double error = euv_abs(restored[i] - in[i]);
        if (error > g_max_roundtrip_2d) {
            g_max_roundtrip_2d = error;
        }
        CHECK(error < 1e-6);
    }
}

void test_delta_2d() {
    const int width = 16;
    const int height = 8;
    const std::size_t count = static_cast<std::size_t>(width) *
                              static_cast<std::size_t>(height);
    std::vector<EuvComplex> in(count);
    in[0] = EuvComplex(1.0, 0.0);

    std::vector<EuvComplex> out;
    CHECK(EuvFft::fft2d(in, out, width, height, false));
    CHECK(out.size() == count);
    for (std::size_t i = 0u; i < count; ++i) {
        CHECK(near(euv_abs(out[i]), 1.0, 1e-6));
    }
}

void test_invalid_inputs() {
    std::vector<EuvComplex> out{EuvComplex(9.0, 9.0)};

    std::vector<EuvComplex> bad_1d(30u);
    CHECK(!EuvFft::fft1d(bad_1d, out, false));
    CHECK(out.empty());

    out.assign(1u, EuvComplex(9.0, 9.0));
    std::vector<EuvComplex> empty;
    CHECK(!EuvFft::fft1d(empty, out, false));
    CHECK(out.empty());

    out.assign(1u, EuvComplex(9.0, 9.0));
    CHECK(!EuvFft::fft1d(empty, out, true));
    CHECK(out.empty());

    std::vector<EuvComplex> wrong_size(127u);
    CHECK(!EuvFft::fft2d(wrong_size, out, 16, 8, false));
    CHECK(out.empty());

    std::vector<EuvComplex> good_size(128u);
    CHECK(!EuvFft::fft2d(good_size, out, 6, 8, false));
    CHECK(out.empty());

    out.assign(1u, EuvComplex(9.0, 9.0));
    CHECK(!EuvFft::fft2d(good_size, out, 0, 8, false));
    CHECK(out.empty());

    out.assign(1u, EuvComplex(9.0, 9.0));
    CHECK(!EuvFft::fft2d(good_size, out, 16, 12, true));
    CHECK(out.empty());

    std::vector<EuvComplex> one{EuvComplex(2.0, 1.0)};
    CHECK(EuvFft::fft2d(one, out, 1, 1, false));
    CHECK(out.size() == 1u);
    CHECK(near(out[0].re, 2.0, 1e-12));
    CHECK(near(out[0].im, 1.0, 1e-12));
}

}  // namespace

int main() {
    test_is_power_of_two_and_size_one();
    test_single_frequency();
    test_delta_and_parseval();
    test_roundtrip_1d();
    test_roundtrip_2d();
    test_delta_2d();
    test_invalid_inputs();

    std::printf("max roundtrip error: 1d=%.3e 2d=%.3e\n",
                g_max_roundtrip_1d, g_max_roundtrip_2d);
    if (g_failures != 0) {
        std::printf("test_fft: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_fft: all checks passed\n");
    return 0;
}
