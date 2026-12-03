/*
 * PR1-02: in-house iterative radix-2 Cooley-Tukey FFT implementation.
 * See Fft.h for the frozen sign / normalization convention.
 */

#include "Fft.h"

#include <cmath>

namespace {

/* 2*pi to double precision; std::acos(-1.0) is not constexpr in C++17. */
constexpr double kTwoPi = 6.283185307179586476925286766559;

}  // namespace

bool EuvFft::is_power_of_two(std::size_t n) {
    return n != 0u && (n & (n - 1u)) == 0u;
}

bool EuvFft::fft1d(const std::vector<EuvComplex>& in,
                   std::vector<EuvComplex>& out,
                   bool inverse) {
    const std::size_t n = in.size();
    if (n == 0u || !is_power_of_two(n)) {
        out.clear();
        return false;
    }
    if (n == 1u) {
        out = in;
        return true;
    }

    /* Bit-reversal permutation: produce the input in butterfly order. */
    std::vector<EuvComplex> buffer = in;
    std::size_t j = 0u;
    for (std::size_t i = 0u; i < n - 1u; ++i) {
        if (i < j) {
            const EuvComplex tmp = buffer[i];
            buffer[i] = buffer[j];
            buffer[j] = tmp;
        }
        std::size_t bit = n >> 1u;
        while ((j & bit) != 0u) {
            j ^= bit;
            bit >>= 1u;
        }
        j ^= bit;
    }

    /* Iterative (non-recursive) Cooley-Tukey stages of length 2, 4, ... n. */
    const double sign = inverse ? 1.0 : -1.0;
    for (std::size_t len = 2u; len <= n; len <<= 1u) {
        const double angle = sign * kTwoPi / static_cast<double>(len);
        const EuvComplex twiddle_step(std::cos(angle), std::sin(angle));
        const std::size_t half = len >> 1u;
        for (std::size_t start = 0u; start < n; start += len) {
            EuvComplex twiddle(1.0, 0.0);
            for (std::size_t k = 0u; k < half; ++k) {
                const EuvComplex even = buffer[start + k];
                const EuvComplex odd = buffer[start + k + half] * twiddle;
                buffer[start + k] = even + odd;
                buffer[start + k + half] = even - odd;
                twiddle = twiddle * twiddle_step;
            }
        }
    }

    if (inverse) {
        const double inv_n = 1.0 / static_cast<double>(n);
        for (std::size_t i = 0u; i < n; ++i) {
            buffer[i] = buffer[i] * inv_n;
        }
    }

    out = std::move(buffer);
    return true;
}

bool EuvFft::fft2d(const std::vector<EuvComplex>& in,
                   std::vector<EuvComplex>& out,
                   int width,
                   int height,
                   bool inverse) {
    const std::size_t w = static_cast<std::size_t>(width);
    const std::size_t h = static_cast<std::size_t>(height);
    if (width <= 0 || height <= 0 || !is_power_of_two(w) ||
        !is_power_of_two(h) || in.size() != w * h) {
        out.clear();
        return false;
    }

    std::vector<EuvComplex> data = in;
    std::vector<EuvComplex> row(w);
    std::vector<EuvComplex> row_out;
    for (std::size_t y = 0u; y < h; ++y) {
        for (std::size_t x = 0u; x < w; ++x) {
            row[x] = data[y * w + x];
        }
        if (!fft1d(row, row_out, inverse)) {
            out.clear();
            return false;
        }
        for (std::size_t x = 0u; x < w; ++x) {
            data[y * w + x] = row_out[x];
        }
    }

    std::vector<EuvComplex> col(h);
    std::vector<EuvComplex> col_out;
    for (std::size_t x = 0u; x < w; ++x) {
        for (std::size_t y = 0u; y < h; ++y) {
            col[y] = data[y * w + x];
        }
        if (!fft1d(col, col_out, inverse)) {
            out.clear();
            return false;
        }
        for (std::size_t y = 0u; y < h; ++y) {
            data[y * w + x] = col_out[y];
        }
    }

    out = std::move(data);
    return true;
}
