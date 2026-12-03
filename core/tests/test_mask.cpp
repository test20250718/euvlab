/*
 * PR1-06 unit tests: teaching-scale thin-mask diffraction. No test framework:
 * CHECK prints the source line and increments a failure counter; main() returns
 * 1 if anything failed. Thresholds are fixed in advance and are not relaxed to
 * make tests pass. FFT consistency is checked with the in-house PR1-02 FFT.
 */

#include "Mask.h"

#include "Constants.h"
#include "Fft.h"
#include "Json.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <exception>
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

const EuvThinMask::DiffractionOrder& order_at(
    const std::vector<EuvThinMask::DiffractionOrder>& orders, int m) {
    /* diffraction_orders(4) -> indices 0..8 correspond to orders -4..+4. */
    return orders[static_cast<std::size_t>(m + 4)];
}

void test_diffraction_50pct() {
    const EuvThinMask mask{EuvMaskParams()};
    const std::vector<EuvThinMask::DiffractionOrder> orders =
        mask.diffraction_orders(4);

    CHECK(orders.size() == 9u);
    if (orders.size() != 9u) {
        return;
    }

    const double inv_pi = 1.0 / 3.14159265358979323846;
    std::printf("diffraction orders (50%% duty, t_abs=0):\n");
    for (std::size_t i = 0u; i < orders.size(); ++i) {
        const EuvThinMask::DiffractionOrder& d = orders[i];
        std::printf("  m=%+d  amp=(%+.9f,%+.9f) |amp|=%.9f  f=%.6f /nm\n",
                    d.order, d.amplitude.re, d.amplitude.im,
                    euv_abs(d.amplitude), d.frequency_cycles_per_nm);
        CHECK(d.order == static_cast<int>(i) - 4);
        CHECK(std::isfinite(d.amplitude.re));
        CHECK(std::isfinite(d.amplitude.im));
        CHECK(std::isfinite(d.frequency_cycles_per_nm));
        CHECK(near(d.frequency_cycles_per_nm,
                   static_cast<double>(d.order) / mask.params().pitch_nm, 1e-12));
    }

    /* 0th order = t_abs*f + 1*(1-f) = 0.5 for t_abs=0, f=0.5. */
    CHECK(near(order_at(orders, 0).amplitude.re, 0.5, 1e-12));
    CHECK(near(order_at(orders, 0).amplitude.im, 0.0, 1e-12));

    /* Even orders (m != 0) vanish under 50% duty-cycle symmetry. */
    CHECK(euv_abs(order_at(orders, 2).amplitude) < 1e-12);
    CHECK(euv_abs(order_at(orders, -2).amplitude) < 1e-12);
    CHECK(euv_abs(order_at(orders, 4).amplitude) < 1e-12);
    CHECK(euv_abs(order_at(orders, -4).amplitude) < 1e-12);

    /* Odd orders are nonzero: |c_1| = 1/pi, |c_3| = 1/(3*pi). */
    CHECK(near(euv_abs(order_at(orders, 1).amplitude), inv_pi, 1e-9));
    CHECK(near(euv_abs(order_at(orders, -1).amplitude), inv_pi, 1e-9));
    CHECK(near(euv_abs(order_at(orders, 3).amplitude), inv_pi / 3.0, 1e-9));
    CHECK(near(euv_abs(order_at(orders, -3).amplitude), inv_pi / 3.0, 1e-9));
    CHECK(euv_abs(order_at(orders, 1).amplitude) >
          euv_abs(order_at(orders, 3).amplitude));

    /* Conjugate symmetry of a real amplitude mask: c_{-m} = conj(c_m). */
    CHECK(near(order_at(orders, -1).amplitude.re,
               order_at(orders, 1).amplitude.re, 1e-12));
    CHECK(near(order_at(orders, -1).amplitude.im,
               -order_at(orders, 1).amplitude.im, 1e-12));
}

void test_transmission() {
    const EuvThinMask mask{EuvMaskParams()};
    const double pitch = mask.params().pitch_nm;

    /* Transparent region at x=0, absorber at x=0.75*pitch (50% duty). */
    CHECK(near(mask.transmission_at_nm(0.0), 1.0, 1e-12));
    CHECK(near(mask.transmission_at_nm(pitch * 0.75), 0.0, 1e-12));
    CHECK(near(mask.phase_at_nm(0.0), 0.0, 1e-12));
    CHECK(near(mask.phase_at_nm(pitch * 0.75), 0.0, 1e-12));

    /* Periodic repetition: t(x) == t(x + pitch) == t(x + 2*pitch). */
    const double samples[] = {-125.0, -50.0, 0.0, 13.0, 49.9, 50.1, 75.0, 125.0};
    for (double x : samples) {
        const double t0 = mask.transmission_at_nm(x);
        CHECK(near(t0, mask.transmission_at_nm(x + pitch), 1e-12));
        CHECK(near(t0, mask.transmission_at_nm(x + 2.0 * pitch), 1e-12));
        CHECK(near(t0, mask.transmission_at_nm(x - pitch), 1e-12));
    }

    /* Non-finite coordinate is safe. */
    CHECK(std::isfinite(mask.transmission_at_nm(
        std::numeric_limits<double>::quiet_NaN())));
    CHECK(std::isfinite(mask.transmission_at_nm(
        std::numeric_limits<double>::infinity())));

    /* Phase-bearing absorber: t_a = 1 * exp(i*pi/3). */
    EuvMaskParams phase_params;
    phase_params.absorber_transmission = 1.0;
    phase_params.absorber_phase_rad = 3.14159265358979323846 / 3.0;
    const EuvThinMask phase_mask{phase_params};
    CHECK(near(phase_mask.transmission_at_nm(0.0), 1.0, 1e-12));
    CHECK(near(phase_mask.transmission_at_nm(pitch * 0.75), 0.5, 1e-12));
    CHECK(near(phase_mask.phase_at_nm(pitch * 0.75),
               phase_params.absorber_phase_rad, 1e-12));
    const std::vector<EuvComplex> phase_field = phase_mask.field_grid();
    const int w = phase_mask.params().grid_width;
    std::size_t absorber_index = 0u; /* i=0 maps to x ~ -pitch/2 -> absorber */
    CHECK(near(phase_field[absorber_index].im,
               std::sin(phase_params.absorber_phase_rad), 1e-9));
    /* row 1, column 64 -> x ~ +0.4 nm, transparent region. */
    CHECK(near(phase_field[static_cast<std::size_t>(w) + 64u].re, 1.0, 1e-12));

    std::printf("transmission t(0)=%.1f t(0.75P)=%.1f phase_absorber=%.6f\n",
                mask.transmission_at_nm(0.0),
                mask.transmission_at_nm(pitch * 0.75),
                phase_mask.phase_at_nm(pitch * 0.75));
}

void test_field_grid() {
    const EuvThinMask mask{EuvMaskParams()};
    const int w = mask.params().grid_width;
    const int h = mask.params().grid_height;
    const double dx = mask.dx_nm();
    const std::vector<EuvComplex> field = mask.field_grid();

    CHECK(field.size() == static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    CHECK(near(dx, mask.params().pitch_nm / static_cast<double>(w), 1e-9));
    if (field.size() != static_cast<std::size_t>(w) * static_cast<std::size_t>(h)) {
        return;
    }

    const double x_offset = static_cast<double>(w - 1) * 0.5;
    int mismatch = 0;
    int row_mismatch = 0;
    for (int j = 0; j < h; ++j) {
        const std::size_t row = static_cast<std::size_t>(j) *
                                static_cast<std::size_t>(w);
        for (int i = 0; i < w; ++i) {
            const double x_nm = (static_cast<double>(i) - x_offset) * dx;
            const EuvComplex& value = field[row + static_cast<std::size_t>(i)];
            if (!near(value.re, mask.transmission_at_nm(x_nm), 1e-9) ||
                !near(value.im, 0.0, 1e-9)) {
                ++mismatch;
            }
            if (!near(value.re, field[static_cast<std::size_t>(i)].re, 1e-12)) {
                ++row_mismatch;
            }
        }
    }
    CHECK(mismatch == 0);
    CHECK(row_mismatch == 0);
    std::printf("field_grid %dx%d size=%u dx=%.9f mismatch=%d row_mismatch=%d\n",
                w, h, static_cast<unsigned int>(field.size()), dx, mismatch,
                row_mismatch);
}

void test_fft_consistency() {
    const EuvThinMask mask{EuvMaskParams()};
    const int w = mask.params().grid_width;
    const int h = mask.params().grid_height;
    const std::vector<EuvComplex> field = mask.field_grid();

    std::vector<EuvComplex> input(field.size());
    for (std::size_t i = 0u; i < field.size(); ++i) {
        input[i] = EuvComplex(field[i].re, 0.0);
    }
    std::vector<EuvComplex> spectrum;
    const bool ok = EuvFft::fft2d(input, spectrum, w, h, false);
    CHECK(ok);
    CHECK(spectrum.size() == field.size());
    if (!ok || spectrum.size() != field.size()) {
        return;
    }

    double total = 0.0;
    double off_y = 0.0;
    double row0 = 0.0;
    double main3 = 0.0;
    for (int ky = 0; ky < h; ++ky) {
        for (int kx = 0; kx < w; ++kx) {
            const double power = euv_norm_sq(
                spectrum[static_cast<std::size_t>(ky) * static_cast<std::size_t>(w) +
                         static_cast<std::size_t>(kx)]);
            total += power;
            if (ky != 0) {
                off_y += power;
            } else {
                row0 += power;
                if (kx == 0 || kx == 1 || kx == w - 1) {
                    main3 += power;
                }
            }
        }
    }

    const double s0 = std::sqrt(euv_norm_sq(spectrum[0]));
    const double s1 = std::sqrt(euv_norm_sq(spectrum[1]));
    const double sm1 = std::sqrt(euv_norm_sq(
        spectrum[static_cast<std::size_t>(w - 1)]));
    const double s2 = std::sqrt(euv_norm_sq(spectrum[2]));
    const double s3 = std::sqrt(euv_norm_sq(spectrum[3]));
    const double sm3 = std::sqrt(euv_norm_sq(
        spectrum[static_cast<std::size_t>(w - 3)]));

    /* 1D pattern: y-direction energy exists only in bin 0. */
    CHECK(total > 0.0);
    CHECK(off_y < 1e-9 * total);
    /* Main energy sits at x bins 0 and +-1 (fixed 85% threshold). */
    CHECK(main3 > 0.85 * row0);
    CHECK(s0 > s1);
    CHECK(s1 > 10.0 * s2); /* even orders are near zero */
    CHECK(s1 > s3);
    CHECK(s3 > s2);
    CHECK(std::fabs(s1 - sm1) < 0.05 * s1);
    CHECK(std::fabs(s3 - sm3) < 0.05 * s3);

    std::printf("FFT |F(0,0)|=%.3f |F(1,0)|=%.3f |F(-1,0)|=%.3f "
                "|F(2,0)|=%.3g |F(3,0)|=%.3f main{0,+/-1}=%.4f "
                "off_y/total=%.3g\n",
                s0, s1, sm1, s2, s3, main3 / row0, off_y / total);
}

void test_invalid_parameters() {
    {
        EuvMaskParams params;
        params.cd_nm = params.pitch_nm * 2.0; /* cd >= pitch */
        const EuvThinMask mask{params};
        const std::vector<EuvComplex> field = mask.field_grid();
        const std::vector<EuvThinMask::DiffractionOrder> orders =
            mask.diffraction_orders(2);
        CHECK(near(mask.params().cd_nm, mask.params().pitch_nm * 0.5, 1e-12));
        CHECK(field.size() == static_cast<std::size_t>(
                                  mask.params().grid_width * mask.params().grid_height));
        CHECK(std::isfinite(mask.dx_nm()));
        CHECK(mask.dx_nm() > 0.0);
        CHECK(std::isfinite(mask.transmission_at_nm(0.0)));
        for (std::size_t i = 0u; i < field.size(); ++i) {
            CHECK(std::isfinite(field[i].re));
            CHECK(std::isfinite(field[i].im));
        }
        for (std::size_t i = 0u; i < orders.size(); ++i) {
            CHECK(std::isfinite(orders[i].amplitude.re));
            CHECK(std::isfinite(orders[i].amplitude.im));
        }
    }
    {
        EuvMaskParams params;
        params.grid_width = 63; /* non power of two */
        params.grid_height = 100;
        const EuvThinMask mask{params};
        CHECK(mask.params().grid_width == 32);
        CHECK(mask.params().grid_height == 64);
        const std::vector<EuvComplex> field = mask.field_grid();
        CHECK(field.size() == 32u * 64u);
        CHECK(near(mask.dx_nm(), mask.params().pitch_nm / 32.0, 1e-12));
        for (std::size_t i = 0u; i < field.size(); ++i) {
            CHECK(std::isfinite(field[i].re));
            CHECK(std::isfinite(field[i].im));
        }
        std::printf("invalid grid 63x100 -> %dx%d field=%u dx=%.6f\n",
                    mask.params().grid_width, mask.params().grid_height,
                    static_cast<unsigned int>(field.size()), mask.dx_nm());
    }
    {
        EuvMaskParams params;
        params.pitch_nm = -5.0;
        params.cd_nm = -1.0;
        params.grid_width = 0;
        params.grid_height = 0;
        params.absorber_phase_rad = std::numeric_limits<double>::quiet_NaN();
        params.absorber_transmission =
            std::numeric_limits<double>::quiet_NaN();
        const EuvThinMask mask{params};
        CHECK(near(mask.params().pitch_nm, 100.0, 1e-12));
        CHECK(near(mask.params().cd_nm, 50.0, 1e-12));
        CHECK(mask.params().grid_width == 1);
        CHECK(mask.params().grid_height == 1);
        CHECK(mask.params().absorber_phase_rad == 0.0);
        CHECK(mask.params().absorber_transmission == 0.0);
        CHECK(mask.field_grid().size() == 1u);
        CHECK(std::isfinite(mask.diffraction_orders(0)[0].amplitude.re));
    }
}

void test_metadata() {
    const EuvThinMask mask{EuvMaskParams()};
    const std::string text = mask.metadata_json();
    EuvJson parsed;
    bool parsed_ok = false;
    try {
        parsed = EuvJson::parse(text);
        parsed_ok = true;
    } catch (const std::exception&) {
        parsed_ok = false;
    }
    CHECK(parsed_ok);
    if (!parsed_ok) {
        return;
    }
    CHECK(parsed.raw().is_array());
    CHECK(parsed.raw().size() == 6u);
    const char* const expected_keys[6] = {
        "mask.pitch", "mask.cd", "mask.grid_width", "mask.grid_height",
        "mask.absorber_phase_rad", "mask.absorber_transmission"};
    for (std::size_t i = 0u; i < parsed.raw().size() && i < 6u; ++i) {
        const EuvJson item(parsed.raw().at(i));
        CHECK(item.get_string("key") == expected_keys[i]);
        CHECK(item.get_string("source") == "assumption");
        CHECK(!item.get_string("value").empty());
        CHECK(!item.get_string("unit").empty());
        CHECK(item.get_string("fidelity_level") == EuvConstants::fidelity_level);
        CHECK(!item.get_string("ref").empty());
    }
}

}  // namespace

int main() {
    test_diffraction_50pct();
    test_transmission();
    test_field_grid();
    test_fft_consistency();
    test_invalid_parameters();
    test_metadata();

    if (g_failures != 0) {
        std::printf("test_mask: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_mask: all checks passed (teaching-scale / "
                "non-engineering-grade; M3D out of scope)\n");
    return 0;
}
