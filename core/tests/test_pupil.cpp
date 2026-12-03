/*
 * PR1-07 unit tests: teaching-scale (L0) geometric pupil and basic aberrations.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed. Thresholds are fixed in
 * advance and are not relaxed to make tests pass.
 *
 * Zernike verification route: ANALYTIC KNOWN POINTS (chosen instead of the
 * numerical-integration orthogonality route). Setting a coefficient to
 * 1/(2*pi) makes aberration_phase_rad() return the bare Z value, because
 * phase = 2*pi * (coefficient * Z).
 */

#include "Pupil.h"

#include "Constants.h"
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

constexpr double kTwoPi = 6.283185307179586476925286766559;
constexpr double kPi = kTwoPi * 0.5;

void test_cutoff_frequency() {
    const EuvPupil pupil{EuvPupilParams()};
    const double fc = pupil.cutoff_frequency_cycles_per_nm();
    const double expected = 0.33 / EuvConstants::wavelength_nm;

    CHECK(near(fc, expected, 1e-9));
    CHECK(near(fc, 0.0244444444444444, 1e-9));

    EuvPupilParams doubled_params;
    doubled_params.na = 2.0 * EuvPupilParams().na;
    const EuvPupil doubled{doubled_params};
    CHECK(near(doubled.cutoff_frequency_cycles_per_nm(), 2.0 * fc, 1e-9));

    /* Pass-band decision: center inside, 2*fc outside, boundary included. */
    CHECK(pupil.passes_frequency(0.0, 0.0));
    CHECK(pupil.passes_frequency(fc, 0.0));
    CHECK(!pupil.passes_frequency(2.0 * fc, 0.0));
    CHECK(!pupil.passes_frequency(0.0, 2.0 * fc));
    CHECK(pupil.passes_frequency(0.6 * fc, 0.6 * fc));   /* r ~ 0.85 fc */
    CHECK(!pupil.passes_frequency(0.8 * fc, 0.8 * fc));  /* r ~ 1.13 fc */

    std::printf("cutoff fc=%.12f cycles/nm (na=0.33, lambda=%.1f nm); "
                "na x2 -> %.12f\n",
                fc, EuvConstants::wavelength_nm,
                doubled.cutoff_frequency_cycles_per_nm());
}

void test_defocus_phase() {
    /*
     * Analytic convention under test:
     *   phi_defocus(fx, fy) = pi * lambda * defocus_nm * (fx^2 + fy^2).
     * Positive defocus gives positive phase; doubling defocus doubles phase.
     */
    const EuvPupil zero{EuvPupilParams()};
    CHECK(near(zero.defocus_phase_rad(0.0, 0.0), 0.0, 1e-9));

    EuvPupilParams p1;
    p1.defocus_nm = 50.0;
    EuvPupilParams p2;
    p2.defocus_nm = 100.0;
    EuvPupilParams pn;
    pn.defocus_nm = -50.0;
    const EuvPupil d1{p1};
    const EuvPupil d2{p2};
    const EuvPupil dn{pn};

    const double f = 0.5 * d1.cutoff_frequency_cycles_per_nm();
    const double phi1 = d1.defocus_phase_rad(f, 0.0);
    const double phi2 = d2.defocus_phase_rad(f, 0.0);
    const double analytic = kPi * EuvConstants::wavelength_nm * 50.0 * f * f;

    CHECK(phi1 > 0.0);
    CHECK(near(phi1, analytic, 1e-9));
    CHECK(near(phi2, 2.0 * phi1, 1e-9));
    CHECK(near(dn.defocus_phase_rad(f, 0.0), -phi1, 1e-9));

    /* Radially symmetric: same r at 60 degrees gives the same phase. */
    const double fx = 0.5 * f;
    const double fy = f * std::sqrt(3.0) * 0.5;
    CHECK(near(d1.defocus_phase_rad(fx, fy), phi1, 1e-9));

    std::printf("defocus phi(f=%.9f)=%.9f rad, 2x defocus=%.9f "
                "(analytic=%.9f)\n",
                f, phi1, phi2, analytic);
}

void test_zernike_analytic_points() {
    /*
     * Chosen route: analytic known points (not numerical orthogonality).
     * Coefficient 1/(2*pi) => aberration_phase_rad() == Z (in waves).
     * rho = 1 is approached from inside to avoid round-off at the edge.
     */
    const double sqrt3 = std::sqrt(3.0);
    const double sqrt5 = std::sqrt(5.0);
    const double sqrt6 = std::sqrt(6.0);

    EuvPupilParams p4;
    p4.zernike_defocus = 1.0 / kTwoPi;
    const EuvPupil z4{p4};
    const double fc = z4.cutoff_frequency_cycles_per_nm();
    const double f_near_edge = fc * (1.0 - 1e-9);

    CHECK(near(z4.aberration_phase_rad(0.0, 0.0), -sqrt3, 1e-9));       /* rho=0 */
    CHECK(near(z4.aberration_phase_rad(0.5 * fc, 0.0), -0.5 * sqrt3, 1e-9));
    CHECK(near(z4.aberration_phase_rad(f_near_edge, 0.0), sqrt3, 1e-6)); /* rho->1 */

    EuvPupilParams p11;
    p11.zernike_sphere = 1.0 / kTwoPi;
    const EuvPupil z11{p11};
    CHECK(near(z11.aberration_phase_rad(0.0, 0.0), sqrt5, 1e-9));       /* Z11(0)=sqrt5 */
    CHECK(near(z11.aberration_phase_rad(f_near_edge, 0.0), sqrt5, 1e-6));

    EuvPupilParams p5;
    p5.zernike_astig = 1.0 / kTwoPi;
    const EuvPupil z5{p5};
    CHECK(near(z5.aberration_phase_rad(0.5 * fc, 0.0), sqrt6 * 0.25, 1e-9));
    CHECK(near(z5.aberration_phase_rad(0.0, 0.5 * fc), -sqrt6 * 0.25, 1e-9));
    /* theta=45deg -> cos(2*theta)=0; the sin quadrature Z6 is not used. */
    const double diag = 0.5 * fc / std::sqrt(2.0);
    CHECK(near(z5.aberration_phase_rad(diag, diag), 0.0, 1e-9));

    /* Outside the unit pupil the aberration phase is zero. */
    CHECK(near(z4.aberration_phase_rad(2.0 * fc, 0.0), 0.0, 1e-12));
    CHECK(near(z11.aberration_phase_rad(2.0 * fc, 0.0), 0.0, 1e-12));

    std::printf("Zernike known points: Z4(0)=%.9f Z4(rho->1)=%.9f "
                "Z11(0)=%.9f Z5(rho=0.5,theta=0)=%.9f\n",
                z4.aberration_phase_rad(0.0, 0.0),
                z4.aberration_phase_rad(f_near_edge, 0.0),
                z11.aberration_phase_rad(0.0, 0.0),
                z5.aberration_phase_rad(0.5 * fc, 0.0));
}

void test_pupil_grid() {
    EuvPupilParams params;
    params.grid_width = 64;
    params.grid_height = 32; /* non-square, still power-of-two */
    const EuvPupil clear{params};
    const int width = clear.params().grid_width;
    const int height = clear.params().grid_height;
    const double fc = clear.cutoff_frequency_cycles_per_nm();
    const std::vector<EuvComplex> grid = clear.pupil_grid();

    CHECK(grid.size() == static_cast<std::size_t>(width) *
                             static_cast<std::size_t>(height));
    if (grid.size() != static_cast<std::size_t>(width) *
                           static_cast<std::size_t>(height)) {
        return;
    }

    int inside = 0;
    int outside = 0;
    for (int j = 0; j < height; ++j) {
        const double fy = (static_cast<double>(j) + 0.5) /
                          static_cast<double>(height) * 2.0 * fc - fc;
        for (int i = 0; i < width; ++i) {
            const double fx = (static_cast<double>(i) + 0.5) /
                              static_cast<double>(width) * 2.0 * fc - fc;
            const EuvComplex& value =
                grid[static_cast<std::size_t>(j) * static_cast<std::size_t>(width) +
                     static_cast<std::size_t>(i)];
            if (clear.passes_frequency(fx, fy)) {
                CHECK(near(value.re, 1.0, 1e-9));
                CHECK(near(value.im, 0.0, 1e-9));
                ++inside;
            } else {
                CHECK(value.re == 0.0);
                CHECK(value.im == 0.0);
                ++outside;
            }
        }
    }
    CHECK(inside > 0);
    CHECK(outside > 0);

    EuvPupilParams defocused_params = params;
    defocused_params.defocus_nm = 100.0;
    const EuvPupil defocused{defocused_params};
    const std::vector<EuvComplex> phase_grid = defocused.pupil_grid();
    CHECK(phase_grid.size() == grid.size());
    int phase_samples = 0;
    for (std::size_t k = 0u; k < phase_grid.size(); ++k) {
        if (euv_norm_sq(grid[k]) == 0.0) {
            CHECK(euv_norm_sq(phase_grid[k]) == 0.0);
        } else {
            CHECK(near(euv_abs(phase_grid[k]), 1.0, 1e-9));
            ++phase_samples;
        }
    }
    CHECK(phase_samples == inside);

    /* Phase at one pass-band sample equals the analytic defocus phase. */
    const double sample_fx = (32.0 + 0.5) / 64.0 * 2.0 * fc - fc;
    const double sample_fy = (16.0 + 0.5) / 32.0 * 2.0 * fc - fc;
    const EuvComplex& sample =
        phase_grid[16u * static_cast<std::size_t>(width) + 32u];
    CHECK(near(std::atan2(sample.im, sample.re),
               defocused.defocus_phase_rad(sample_fx, sample_fy), 1e-9));

    std::printf("pupil_grid %dx%d: inside=%d outside=%d, defocused |P|=1 "
                "samples=%d\n",
                width, height, inside, outside, phase_samples);
}

void test_invalid_parameters() {
    {
        EuvPupilParams bad;
        bad.na = 0.0;
        bad.grid_width = 63;   /* non power of two */
        bad.grid_height = 100; /* non power of two */
        bad.defocus_nm = std::numeric_limits<double>::quiet_NaN();
        bad.zernike_sphere = std::numeric_limits<double>::infinity();
        const EuvPupil pupil{bad};
        CHECK(near(pupil.params().na, 0.33, 1e-12));
        CHECK(pupil.params().grid_width == 32);
        CHECK(pupil.params().grid_height == 64);
        CHECK(pupil.params().defocus_nm == 0.0);
        CHECK(pupil.params().zernike_sphere == 0.0);
        CHECK(std::isfinite(pupil.cutoff_frequency_cycles_per_nm()));
        CHECK(pupil.cutoff_frequency_cycles_per_nm() > 0.0);
        CHECK(pupil.pupil_grid().size() == 32u * 64u);
    }
    {
        EuvPupilParams bad;
        bad.na = 1.0;
        const EuvPupil upper{bad};
        CHECK(near(upper.params().na, 0.33, 1e-12));
        CHECK(upper.cutoff_frequency_cycles_per_nm() > 0.0);
    }
    {
        EuvPupilParams bad;
        bad.na = std::numeric_limits<double>::quiet_NaN();
        bad.grid_width = 0;
        bad.grid_height = 4096;
        const EuvPupil pupil{bad};
        CHECK(near(pupil.params().na, 0.33, 1e-12));
        CHECK(pupil.params().grid_width == 1);
        CHECK(pupil.params().grid_height == 1024);
        CHECK(std::isfinite(pupil.cutoff_frequency_cycles_per_nm()));
        CHECK(pupil.cutoff_frequency_cycles_per_nm() > 0.0);
    }

    /* Non-finite query coordinates never crash or produce NaN. */
    const EuvPupil pupil{EuvPupilParams()};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    CHECK(!pupil.passes_frequency(nan, 0.0));
    CHECK(!pupil.passes_frequency(inf, 0.0));
    CHECK(std::isfinite(pupil.defocus_phase_rad(inf, 0.0)));
    CHECK(std::isfinite(pupil.aberration_phase_rad(nan, 0.0)));
}

void test_metadata() {
    const EuvPupil pupil{EuvPupilParams()};
    const std::string text = pupil.metadata_json();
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
    CHECK(parsed.raw().size() == 7u);
    const char* const expected_keys[7] = {
        "pupil.na", "pupil.defocus_nm", "pupil.zernike_defocus",
        "pupil.zernike_astig", "pupil.zernike_sphere",
        "pupil.grid_width", "pupil.grid_height"};
    for (std::size_t i = 0u; i < parsed.raw().size() && i < 7u; ++i) {
        const EuvJson item(parsed.raw().at(i));
        CHECK(item.raw().size() == 6u);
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
    test_cutoff_frequency();
    test_defocus_phase();
    test_zernike_analytic_points();
    test_pupil_grid();
    test_invalid_parameters();
    test_metadata();

    if (g_failures != 0) {
        std::printf("test_pupil: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_pupil: all checks passed (teaching-scale L0 / "
                "non-engineering-grade)\n");
    return 0;
}
