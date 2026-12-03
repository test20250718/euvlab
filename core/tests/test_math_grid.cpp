/*
 * PR1-01 unit tests: EuvGrid, EuvVec2, EuvComplex, EuvStats.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed.
 */

#include "Grid.h"
#include "Stats.h"
#include "Vec.h"

#include <cmath>
#include <cstdio>
#include <cstddef>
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

void test_grid_index_at_contains() {
    EuvGrid grid(8, 4);
    CHECK(grid.width() == 8);
    CHECK(grid.height() == 4);
    CHECK(grid.size() == 32u);
    CHECK(grid.dx_nm() == 1.0);
    CHECK(grid.dy_nm() == 1.0);

    /* row-major: index(3,2) = 2 * 8 + 3 = 19 */
    CHECK(grid.index(0, 0) == 0u);
    CHECK(grid.index(3, 2) == 19u);
    CHECK(grid.index(7, 3) == 31u);

    CHECK(grid.contains(0, 0));
    CHECK(grid.contains(3, 2));
    CHECK(grid.contains(7, 3));
    CHECK(!grid.contains(-1, 0));
    CHECK(!grid.contains(0, -1));
    CHECK(!grid.contains(8, 0));
    CHECK(!grid.contains(0, 4));

    grid.at(3, 2) = 42.0;
    CHECK(grid.at(3, 2) == 42.0);
    CHECK(grid.data()[19] == 42.0);

    /* at() clamps: (-1, 99) must land on (0, 3). */
    grid.at(-1, 99) = 7.0;
    CHECK(grid.at(0, 3) == 7.0);
    CHECK(grid.at(-1, 99) == 7.0);
    CHECK(grid.at(0, 0) == 0.0);
    CHECK(grid.at(-10, -10) == grid.at(0, 0));
    CHECK(grid.at(100, 100) == grid.at(7, 3));
}

void test_grid_physical_coordinates() {
    EuvGrid grid(8, 4, 2.0, 3.0);

    /* Center origin: width=8 has samples at -3.5 .. +3.5 pixels. */
    CHECK(near(grid.x_to_nm(3), -1.0, 1e-12));
    CHECK(near(grid.x_to_nm(4), 1.0, 1e-12));
    CHECK(near(grid.x_to_nm(3), -grid.x_to_nm(4), 1e-12));
    CHECK(near(grid.y_to_nm(1), -1.5, 1e-12));
    CHECK(near(grid.y_to_nm(2), 1.5, 1e-12));

    CHECK(grid.nm_to_x(-1.0) == 3);
    CHECK(grid.nm_to_x(1.0) == 4);
    CHECK(grid.nm_to_y(-1.5) == 1);
    CHECK(grid.nm_to_y(1.5) == 2);

    /* Round trip on every grid sample, x and y. */
    for (int i = 0; i < grid.width(); ++i) {
        const double nm = grid.x_to_nm(i);
        CHECK(grid.nm_to_x(nm) == i);
        CHECK(near(grid.x_to_nm(grid.nm_to_x(nm)), nm, 1e-12));
    }
    for (int j = 0; j < grid.height(); ++j) {
        const double nm = grid.y_to_nm(j);
        CHECK(grid.nm_to_y(nm) == j);
        CHECK(near(grid.y_to_nm(grid.nm_to_y(nm)), nm, 1e-12));
    }

    /* Round trip for an arbitrary physical value that lies on a sample. */
    const double sample_nm = grid.x_to_nm(5);
    CHECK(near(grid.x_to_nm(grid.nm_to_x(sample_nm)), sample_nm, 1e-12));

    /* A single-cell grid has its only sample at the origin. */
    EuvGrid single(1, 1);
    CHECK(near(single.x_to_nm(0), 0.0, 1e-12));
    CHECK(near(single.y_to_nm(0), 0.0, 1e-12));
    CHECK(single.nm_to_x(0.0) == 0);
}

void test_is_power_of_two() {
    CHECK(EuvGrid::is_power_of_two(1));
    CHECK(EuvGrid::is_power_of_two(2));
    CHECK(EuvGrid::is_power_of_two(256));
    CHECK(EuvGrid::is_power_of_two(1024));
    CHECK(!EuvGrid::is_power_of_two(0));
    CHECK(!EuvGrid::is_power_of_two(3));
    CHECK(!EuvGrid::is_power_of_two(1000));
    CHECK(!EuvGrid::is_power_of_two(-4));
}

void test_complex() {
    const EuvComplex a(3.0, 2.0);
    const EuvComplex b(1.0, -4.0);

    const EuvComplex sum = a + b;
    CHECK(near(sum.re, 4.0, 1e-12));
    CHECK(near(sum.im, -2.0, 1e-12));

    const EuvComplex diff = a - b;
    CHECK(near(diff.re, 2.0, 1e-12));
    CHECK(near(diff.im, 6.0, 1e-12));

    const EuvComplex product = a * b;  /* (11, -10) */
    CHECK(near(product.re, 11.0, 1e-12));
    CHECK(near(product.im, -10.0, 1e-12));

    const EuvComplex conjugate = euv_conj(a);
    CHECK(near(conjugate.re, 3.0, 1e-12));
    CHECK(near(conjugate.im, -2.0, 1e-12));

    CHECK(near(euv_norm_sq(a), 13.0, 1e-12));
    CHECK(near(euv_abs(a), std::sqrt(13.0), 1e-12));

    const EuvComplex scaled = a * 2.0;
    CHECK(near(scaled.re, 6.0, 1e-12));
    CHECK(near(scaled.im, 4.0, 1e-12));
}

void test_vec2() {
    const EuvVec2 u(3.0, 4.0);
    const EuvVec2 v(1.0, -2.0);

    CHECK(near(euv_dot(u, v), -5.0, 1e-12));
    CHECK(near(euv_length_sq(u), 25.0, 1e-12));
    CHECK(near(euv_length(u), 5.0, 1e-12));

    const EuvVec2 sum = u + v;
    CHECK(near(sum.x, 4.0, 1e-12));
    CHECK(near(sum.y, 2.0, 1e-12));

    const EuvVec2 diff = u - v;
    CHECK(near(diff.x, 2.0, 1e-12));
    CHECK(near(diff.y, 6.0, 1e-12));

    const EuvVec2 scaled = u * 2.0;
    const EuvVec2 scaled_left = 2.0 * u;
    CHECK(near(scaled.x, 6.0, 1e-12));
    CHECK(near(scaled.y, 8.0, 1e-12));
    CHECK(near(scaled_left.x, scaled.x, 1e-12));
    CHECK(near(scaled_left.y, scaled.y, 1e-12));
}

void test_stats() {
    const std::vector<double> values{1.0, 2.0, 3.0, 4.0};
    CHECK(near(EuvStats::mean(values), 2.5, 1e-12));
    CHECK(near(EuvStats::variance(values), 1.25, 1e-12));
    CHECK(near(EuvStats::stddev(values), std::sqrt(1.25), 1e-12));

    const std::vector<double> empty;
    CHECK(EuvStats::mean(empty) == 0.0);
    CHECK(EuvStats::variance(empty) == 0.0);
    CHECK(EuvStats::stddev(empty) == 0.0);

    const std::vector<EuvComplex> complex_values{
        EuvComplex(1.0, 2.0), EuvComplex(3.0, -4.0)};
    const EuvComplex complex_mean = EuvStats::mean_complex(complex_values);
    CHECK(near(complex_mean.re, 2.0, 1e-12));
    CHECK(near(complex_mean.im, -1.0, 1e-12));

    const std::vector<EuvComplex> empty_complex;
    const EuvComplex empty_mean = EuvStats::mean_complex(empty_complex);
    CHECK(empty_mean.re == 0.0);
    CHECK(empty_mean.im == 0.0);
}

}  // namespace

int main() {
    test_grid_index_at_contains();
    test_grid_physical_coordinates();
    test_is_power_of_two();
    test_complex();
    test_vec2();
    test_stats();

    if (g_failures != 0) {
        std::printf("test_math_grid: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_math_grid: all checks passed\n");
    return 0;
}
