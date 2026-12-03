#pragma once

/*
 * PR1-01: in-house 2D vector and complex arithmetic (header-only).
 *
 * Design notes:
 *   - Everything is inline; no external math library and no std::complex.
 *     Only <cmath> from the C++ standard library is used (ADR-07: self-written math).
 *   - C++ types use the Euv prefix (task card section 0, rule 4).
 *   - Free helper functions also use the euv_ prefix to avoid collisions with
 *     global C library names such as abs()/conj().
 */

#include <cmath>

struct EuvVec2 {
    double x = 0.0;
    double y = 0.0;

    EuvVec2() = default;
    EuvVec2(double x_value, double y_value) : x(x_value), y(y_value) {}
};

inline EuvVec2 operator+(const EuvVec2& a, const EuvVec2& b) {
    return EuvVec2(a.x + b.x, a.y + b.y);
}

inline EuvVec2 operator-(const EuvVec2& a, const EuvVec2& b) {
    return EuvVec2(a.x - b.x, a.y - b.y);
}

inline EuvVec2 operator-(const EuvVec2& a) {
    return EuvVec2(-a.x, -a.y);
}

inline EuvVec2 operator*(const EuvVec2& a, double scale) {
    return EuvVec2(a.x * scale, a.y * scale);
}

inline EuvVec2 operator*(double scale, const EuvVec2& a) {
    return EuvVec2(a.x * scale, a.y * scale);
}

inline double euv_dot(const EuvVec2& a, const EuvVec2& b) {
    return a.x * b.x + a.y * b.y;
}

inline double euv_length_sq(const EuvVec2& a) {
    return euv_dot(a, a);
}

inline double euv_length(const EuvVec2& a) {
    return std::sqrt(euv_length_sq(a));
}

struct EuvComplex {
    double re = 0.0;
    double im = 0.0;

    EuvComplex() = default;
    EuvComplex(double re_value, double im_value) : re(re_value), im(im_value) {}
};

inline EuvComplex operator+(const EuvComplex& a, const EuvComplex& b) {
    return EuvComplex(a.re + b.re, a.im + b.im);
}

inline EuvComplex operator-(const EuvComplex& a, const EuvComplex& b) {
    return EuvComplex(a.re - b.re, a.im - b.im);
}

inline EuvComplex operator-(const EuvComplex& a) {
    return EuvComplex(-a.re, -a.im);
}

inline EuvComplex operator*(const EuvComplex& a, const EuvComplex& b) {
    return EuvComplex(a.re * b.re - a.im * b.im,
                      a.re * b.im + a.im * b.re);
}

inline EuvComplex operator*(const EuvComplex& a, double scale) {
    return EuvComplex(a.re * scale, a.im * scale);
}

inline EuvComplex operator*(double scale, const EuvComplex& a) {
    return EuvComplex(a.re * scale, a.im * scale);
}

inline EuvComplex euv_conj(const EuvComplex& z) {
    return EuvComplex(z.re, -z.im);
}

inline double euv_norm_sq(const EuvComplex& z) {
    return z.re * z.re + z.im * z.im;
}

inline double euv_abs(const EuvComplex& z) {
    return std::sqrt(euv_norm_sq(z));
}
