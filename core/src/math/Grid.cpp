/*
 * PR1-01: EuvGrid implementation. See Grid.h for the frozen coordinate
 * convention and the bounds policy (index asserts, at clamps).
 */

#include "Grid.h"

#include <cassert>
#include <cmath>

namespace {

int clamp_index(int value, int upper_bound) {
    if (value < 0) {
        return 0;
    }
    if (value > upper_bound) {
        return upper_bound;
    }
    return value;
}

}  // namespace

EuvGrid::EuvGrid(int width, int height, double dx_nm, double dy_nm)
    : width_(width),
      height_(height),
      dx_nm_(dx_nm),
      dy_nm_(dy_nm),
      data_((width > 0 && height > 0)
                ? static_cast<std::size_t>(width) * static_cast<std::size_t>(height)
                : std::size_t{0},
            0.0) {
    assert(is_power_of_two(width_) && "EuvGrid width must be a power of two");
    assert(is_power_of_two(height_) && "EuvGrid height must be a power of two");
    assert(dx_nm_ > 0.0 && "EuvGrid dx_nm must be positive");
    assert(dy_nm_ > 0.0 && "EuvGrid dy_nm must be positive");
}

std::size_t EuvGrid::index(int x, int y) const {
    assert(contains(x, y) && "EuvGrid index out of range");
    return static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
           static_cast<std::size_t>(x);
}

double& EuvGrid::at(int x, int y) {
    return data_[index(clamp_index(x, width_ - 1), clamp_index(y, height_ - 1))];
}

const double& EuvGrid::at(int x, int y) const {
    return data_[index(clamp_index(x, width_ - 1), clamp_index(y, height_ - 1))];
}

bool EuvGrid::contains(int x, int y) const {
    return x >= 0 && x < width_ && y >= 0 && y < height_;
}

double EuvGrid::x_to_nm(int i) const {
    return (static_cast<double>(i) - static_cast<double>(width_ - 1) * 0.5) * dx_nm_;
}

double EuvGrid::y_to_nm(int j) const {
    return (static_cast<double>(j) - static_cast<double>(height_ - 1) * 0.5) * dy_nm_;
}

int EuvGrid::nm_to_x(double nm) const {
    return static_cast<int>(std::round(nm / dx_nm_ +
                                       static_cast<double>(width_ - 1) * 0.5));
}

int EuvGrid::nm_to_y(double nm) const {
    return static_cast<int>(std::round(nm / dy_nm_ +
                                       static_cast<double>(height_ - 1) * 0.5));
}

bool EuvGrid::is_power_of_two(int n) {
    return n > 0 && (n & (n - 1)) == 0;
}
