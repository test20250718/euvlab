/*
 * PR1-05 unit tests: teaching-scale, non-engineering-grade illumination
 * shapes. No test framework: CHECK prints the source line and increments a
 * failure counter; main() returns 1 if anything failed.
 *
 * This card verifies that shape switching changes the IMAGING INPUT (the
 * sampled illumination grid). It does not compute or assert aerial images;
 * that integration check belongs to PR1-11.
 */

#include "Illumination.h"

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

EuvIllumination make_shape(EuvIlluminationShape shape, double sigma = 0.7) {
    EuvIlluminationParams params;
    params.shape = shape;
    params.sigma = sigma;
    return EuvIllumination(params);
}

void check_normalization(const char* name, const EuvIllumination& illum) {
    const std::vector<double> grid = illum.sampled_grid();
    CHECK(grid.size() == static_cast<std::size_t>(64 * 64));
    double sum = 0.0;
    for (std::size_t i = 0u; i < grid.size(); ++i) {
        CHECK(std::isfinite(grid[i]));
        CHECK(grid[i] >= 0.0);
        sum += grid[i];
    }
    CHECK(near(sum, 1.0, 1e-9));
    CHECK(near(illum.total_weight(), 1.0, 1e-9));
    std::printf("  %-7s grid=%u sum=%.12f total_weight=%.12f Mx=%.6f My=%.6f\n",
                name, static_cast<unsigned int>(grid.size()), sum,
                illum.total_weight(), illum.second_moment_x(),
                illum.second_moment_y());
}

void test_normalization() {
    std::printf("normalization (tolerance 1e-9):\n");
    check_normalization("Circle", make_shape(EuvIlluminationShape::Circle));
    check_normalization("Annulus", make_shape(EuvIlluminationShape::Annulus));
    check_normalization("Dipole", make_shape(EuvIlluminationShape::Dipole));
}

void test_circle() {
    const EuvIllumination circle = make_shape(EuvIlluminationShape::Circle);
    const std::vector<double> grid = circle.sampled_grid();
    const std::size_t width = 64u;
    const std::size_t height = 64u;
    CHECK(grid.size() == width * height);

    int asymmetric = 0;
    for (std::size_t y = 0u; y < height; ++y) {
        for (std::size_t x = 0u; x < width; ++x) {
            const std::size_t center = y * width + x;
            if (!near(grid[center], grid[y * width + (width - 1u - x)], 1e-12)) {
                ++asymmetric;
            }
            if (!near(grid[center], grid[(height - 1u - y) * width + x], 1e-12)) {
                ++asymmetric;
            }
        }
    }
    CHECK(asymmetric == 0);

    /* Raw unnormalized intensity: center inside sigma=0.7, corner outside. */
    CHECK(circle.intensity_at_normalized(0.0, 0.0) >
          circle.intensity_at_normalized(0.95, 0.95));

    const EuvIllumination narrow = make_shape(EuvIlluminationShape::Circle, 0.3);
    const EuvIllumination wide = make_shape(EuvIlluminationShape::Circle, 0.9);
    CHECK(wide.second_moment_x() > narrow.second_moment_x() + 0.05);
    CHECK(wide.second_moment_y() > narrow.second_moment_y() + 0.05);
    std::printf("circle symmetry failures=%d center_I=%.1f corner_I=%.1f "
                "Mx(sigma=0.3)=%.6f Mx(sigma=0.9)=%.6f\n",
                asymmetric, circle.intensity_at_normalized(0.0, 0.0),
                circle.intensity_at_normalized(0.95, 0.95),
                narrow.second_moment_x(), wide.second_moment_x());
}

void test_annulus() {
    const EuvIllumination ring = make_shape(EuvIlluminationShape::Annulus);
    /* Defaults: sigma_inner=0.3, sigma=0.7, ring midpoint radius 0.5. */
    CHECK(ring.intensity_at_normalized(0.0, 0.0) == 0.0);
    CHECK(ring.intensity_at_normalized(0.15, 0.0) == 0.0);
    CHECK(ring.intensity_at_normalized(0.5, 0.0) > 0.0);
    CHECK(ring.intensity_at_normalized(0.8, 0.0) == 0.0);
    std::printf("annulus I(0,0)=%.1f I(0.15,0)=%.1f I(0.5,0)=%.1f "
                "I(0.8,0)=%.1f\n",
                ring.intensity_at_normalized(0.0, 0.0),
                ring.intensity_at_normalized(0.15, 0.0),
                ring.intensity_at_normalized(0.5, 0.0),
                ring.intensity_at_normalized(0.8, 0.0));
}

void test_dipole() {
    const EuvIllumination dipole = make_shape(EuvIlluminationShape::Dipole);
    /* Defaults: offset=0.6, radius=0.25, so +/-(0.6,0) are pole centers. */
    CHECK(dipole.intensity_at_normalized(0.6, 0.0) > 0.0);
    CHECK(dipole.intensity_at_normalized(-0.6, 0.0) > 0.0);
    CHECK(dipole.intensity_at_normalized(0.0, 0.0) == 0.0);

    const std::vector<double> grid = dipole.sampled_grid();
    const std::size_t width = 64u;
    const std::size_t height = 64u;
    int asymmetric_x = 0;
    int asymmetric_y = 0;
    for (std::size_t y = 0u; y < height; ++y) {
        for (std::size_t x = 0u; x < width; ++x) {
            const std::size_t center = y * width + x;
            if (!near(grid[center], grid[(height - 1u - y) * width + x], 1e-12)) {
                ++asymmetric_x;
            }
            if (!near(grid[center], grid[y * width + (width - 1u - x)], 1e-12)) {
                ++asymmetric_y;
            }
        }
    }
    CHECK(asymmetric_x == 0);
    CHECK(asymmetric_y == 0);
    std::printf("dipole I(+0.6,0)=%.1f I(-0.6,0)=%.1f I(0,0)=%.1f "
                "x_asym=%d y_asym=%d\n",
                dipole.intensity_at_normalized(0.6, 0.0),
                dipole.intensity_at_normalized(-0.6, 0.0),
                dipole.intensity_at_normalized(0.0, 0.0), asymmetric_x,
                asymmetric_y);
}

void test_shape_difference() {
    const EuvIllumination circle = make_shape(EuvIlluminationShape::Circle);
    const EuvIllumination ring = make_shape(EuvIlluminationShape::Annulus);
    const EuvIllumination dipole = make_shape(EuvIlluminationShape::Dipole);
    const std::vector<double> grid_c = circle.sampled_grid();
    const std::vector<double> grid_a = ring.sampled_grid();
    const std::vector<double> grid_d = dipole.sampled_grid();
    CHECK(grid_c.size() == grid_a.size());
    CHECK(grid_a.size() == grid_d.size());

    /* Red-line basis: shape switching must change the imaging input.
     * Thresholds are fixed in advance: L1 > 0.05 and |delta second moment| >
     * 0.01 at sigma=0.7, 64x64. They are not relaxed to make tests pass. */
    const auto compare = [](const char* name_a, const char* name_b,
                            const std::vector<double>& a,
                            const std::vector<double>& b,
                            double moment_a, double moment_b) {
        int different = 0;
        double l1 = 0.0;
        for (std::size_t i = 0u; i < a.size() && i < b.size(); ++i) {
            const double delta = std::fabs(a[i] - b[i]);
            if (delta > 1e-15) {
                ++different;
            }
            l1 += delta;
        }
        CHECK(different > 0);
        CHECK(l1 > 0.05);
        CHECK(std::fabs(moment_a - moment_b) > 0.01);
        std::printf("  %s vs %-7s different=%d L1=%.6f |dMx|=%.6f\n",
                    name_a, name_b, different, l1,
                    std::fabs(moment_a - moment_b));
    };

    std::printf("shape difference at sigma=0.7 (L1>0.05, |dMx|>0.01):\n");
    compare("Circle ", "Annulus", grid_c, grid_a, circle.second_moment_x(),
            ring.second_moment_x());
    compare("Circle ", "Dipole", grid_c, grid_d, circle.second_moment_x(),
            dipole.second_moment_x());
    compare("Annulus", "Dipole", grid_a, grid_d, ring.second_moment_x(),
            dipole.second_moment_x());
}

void test_invalid_parameters() {
    /*
     * Clamp/zero policy (see Illumination.h): sigma <= 0 or non-finite makes
     * Circle/Annulus empty; sigma_inner >= sigma makes Annulus empty;
     * non-power-of-two sizes clamp DOWN (63 -> 32), <=0 clamps to 1.
     */
    {
        EuvIlluminationParams params;
        params.sigma = 0.0;
        const EuvIllumination illum(params);
        double sum = 0.0;
        const std::vector<double> grid = illum.sampled_grid();
        for (std::size_t i = 0u; i < grid.size(); ++i) {
            CHECK(std::isfinite(grid[i]));
            sum += grid[i];
        }
        CHECK(sum == 0.0);
        CHECK(illum.total_weight() == 0.0);
        CHECK(std::isfinite(illum.second_moment_x()));
        CHECK(std::isfinite(illum.second_moment_y()));
    }
    {
        EuvIlluminationParams params;
        params.sigma = -1.0;
        const EuvIllumination illum(params);
        CHECK(illum.total_weight() == 0.0);
        CHECK(illum.intensity_at_normalized(0.0, 0.0) == 0.0);
    }
    {
        EuvIlluminationParams params;
        params.sigma = std::numeric_limits<double>::quiet_NaN();
        const EuvIllumination illum(params);
        CHECK(illum.total_weight() == 0.0);
        CHECK(std::isfinite(illum.second_moment_x()));
    }
    {
        EuvIlluminationParams params;
        params.shape = EuvIlluminationShape::Annulus;
        params.sigma_inner = params.sigma;
        const EuvIllumination illum(params);
        CHECK(illum.total_weight() == 0.0);
        CHECK(illum.intensity_at_normalized(0.5, 0.0) == 0.0);
    }
    {
        EuvIlluminationParams params;
        params.grid_width = 63;
        params.grid_height = 63;
        const EuvIllumination illum(params);
        const std::vector<double> grid = illum.sampled_grid();
        CHECK(grid.size() == static_cast<std::size_t>(32 * 32));
        double sum = 0.0;
        for (std::size_t i = 0u; i < grid.size(); ++i) {
            CHECK(std::isfinite(grid[i]));
            sum += grid[i];
        }
        CHECK(near(sum, 1.0, 1e-9));
        CHECK(std::isfinite(illum.second_moment_x()));
        std::printf("invalid grid 63x63 -> %ux%u, sum=%.12f\n",
                    static_cast<unsigned int>(32), static_cast<unsigned int>(32),
                    sum);
    }
    {
        EuvIlluminationParams params;
        params.grid_width = 0;
        params.grid_height = 0;
        const EuvIllumination illum(params);
        CHECK(illum.sampled_grid().size() == 1u);
        CHECK(std::isfinite(illum.total_weight()));
        CHECK(std::isfinite(illum.second_moment_y()));
    }
    {
        EuvIlluminationParams params;
        params.shape = EuvIlluminationShape::Dipole;
        params.dipole_offset = 0.0;
        const EuvIllumination illum(params);
        CHECK(illum.total_weight() == 0.0);
        CHECK(illum.intensity_at_normalized(0.0, 0.0) == 0.0);
        CHECK(illum.intensity_at_normalized(
                  std::numeric_limits<double>::quiet_NaN(), 0.0) == 0.0);
    }
}

void test_metadata() {
    const EuvIllumination illum{EuvIlluminationParams()};
    const std::string text = illum.metadata_json();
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
        "illumination.shape", "illumination.sigma", "illumination.sigma_inner",
        "illumination.dipole_offset", "illumination.dipole_radius",
        "illumination.grid_width", "illumination.grid_height"};
    for (std::size_t i = 0u; i < parsed.raw().size() && i < 7u; ++i) {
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
    test_normalization();
    test_circle();
    test_annulus();
    test_dipole();
    test_shape_difference();
    test_invalid_parameters();
    test_metadata();

    if (g_failures != 0) {
        std::printf("test_illumination: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_illumination: all checks passed (teaching-scale / "
                "non-engineering-grade)\n");
    return 0;
}
