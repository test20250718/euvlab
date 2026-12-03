#pragma once

/*
 * PR1-01: 2D sampling grid for the imaging chain.
 *
 * FROZEN COORDINATE CONVENTION (must stay identical in all later PR1 cards):
 *   - Indices (x, y) are integer, row-major: x in [0, width), y in [0, height).
 *   - The physical origin (0, 0) nm is the CENTER of the grid, NOT the
 *     top-left corner.
 *   - x_to_nm(i) = (i - (width  - 1) / 2) * dx_nm
 *   - y_to_nm(j) = (j - (height - 1) / 2) * dy_nm
 *   - nm_to_x / nm_to_y are the round-to-nearest inverses. They are NOT
 *     clamped, so a physical position outside the field can return an index
 *     outside [0, width) / [0, height).
 *   - For an even power-of-two size W, sample W/2 sits at +dx_nm/2; there is
 *     no sample exactly at zero. For W = 1 the single sample sits at zero.
 *
 * BOUNDS POLICY:
 *   - index(x, y) asserts (debug) that contains(x, y) is true.
 *   - at(x, y) CLAMPS each coordinate into the valid range, then indexes.
 *   - contains(x, y) performs no clamping; it is the raw range predicate.
 *
 * Grid dimensions must be powers of two (frozen contract, task card section 2);
 * the constructor asserts this, and is_power_of_two() is available as a tool.
 */

#include <cstddef>
#include <vector>

class EuvGrid {
public:
    EuvGrid(int width, int height, double dx_nm = 1.0, double dy_nm = 1.0);

    int width() const { return width_; }
    int height() const { return height_; }

    /* Total number of samples (width * height), not a byte count. */
    std::size_t size() const { return data_.size(); }

    double dx_nm() const { return dx_nm_; }
    double dy_nm() const { return dy_nm_; }

    /* Row-major linear index; asserts on out-of-range input. */
    std::size_t index(int x, int y) const;

    /* Bounds-clamped element access. */
    double& at(int x, int y);
    const double& at(int x, int y) const;

    bool contains(int x, int y) const;

    double x_to_nm(int i) const;
    double y_to_nm(int j) const;
    int nm_to_x(double nm) const;
    int nm_to_y(double nm) const;

    static bool is_power_of_two(int n);

    const std::vector<double>& data() const { return data_; }
    std::vector<double>& data() { return data_; }

private:
    int width_;
    int height_;
    double dx_nm_;
    double dy_nm_;
    std::vector<double> data_;
};
