#pragma once

/*
 * PR1-02: in-house iterative radix-2 Cooley-Tukey FFT (1D and 2D).
 *
 * FROZEN SIGN / NORMALIZATION CONVENTION:
 *   - Forward transform:  out[k] = sum_n in[n] * exp(-2*pi*i*k*n/N)
 *     (negative exponent, standard DSP / Fourier-optics convention).
 *   - Inverse transform:  out[n] = (1/N) * sum_k in[k] * exp(+2*pi*i*k*n/N)
 *     (positive exponent, divided by N).
 *   - 2D transform is separable and row-major: rows first, then columns.
 *     The inverse is divided by width * height (once per axis).
 *
 * Only EuvComplex from Vec.h is used; no std::complex, no FFTW/kissfft and
 * no other third-party FFT or math library. Twiddle factors are computed on
 * the fly with std::cos/std::sin. Sizes must be powers of two (ADR-07 and
 * frozen grid contract). This is a teaching-grade implementation; no claim
 * of engineering-grade accuracy is made.
 */

#include "Vec.h"

#include <cstddef>
#include <vector>

class EuvFft {
public:
    /* True only for n = 1, 2, 4, 8, ... (0 and negatives are false). */
    static bool is_power_of_two(std::size_t n);

    /*
     * 1D complex FFT. Returns false (and clears out) for size 0, for a
     * non-power-of-two size. Size 1 is copied unchanged.
     */
    static bool fft1d(const std::vector<EuvComplex>& in,
                      std::vector<EuvComplex>& out,
                      bool inverse);

    /*
     * 2D complex FFT, row-major indexing: index(x, y) = y * width + x.
     * width and height must both be powers of two; in.size() must equal
     * width * height. Any violation returns false and clears out.
     * Rows are transformed first, then columns.
     */
    static bool fft2d(const std::vector<EuvComplex>& in,
                      std::vector<EuvComplex>& out,
                      int width,
                      int height,
                      bool inverse);
};
