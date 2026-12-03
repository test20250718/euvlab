#pragma once

/*
 * PR1-01: header-only statistical helpers.
 *
 * EMPTY INPUT POLICY: every function returns 0 (EuvComplex(0, 0) for
 * mean_complex) instead of asserting or dividing by zero.
 *
 * VARIANCE DEFINITION: population variance, i.e. the sum of squared
 * deviations divided by N (not N-1). stddev is its square root.
 */

#include "Vec.h"

#include <cmath>
#include <cstddef>
#include <vector>

class EuvStats {
public:
    static double mean(const std::vector<double>& values) {
        if (values.empty()) {
            return 0.0;
        }
        double sum = 0.0;
        for (double value : values) {
            sum += value;
        }
        return sum / static_cast<double>(values.size());
    }

    /* Population variance: average of squared deviations from the mean. */
    static double variance(const std::vector<double>& values) {
        if (values.empty()) {
            return 0.0;
        }
        const double average = mean(values);
        double sum = 0.0;
        for (double value : values) {
            const double deviation = value - average;
            sum += deviation * deviation;
        }
        return sum / static_cast<double>(values.size());
    }

    static double stddev(const std::vector<double>& values) {
        return std::sqrt(variance(values));
    }

    /* Complex mean: the arithmetic mean of real and imaginary parts. */
    static EuvComplex mean_complex(const std::vector<EuvComplex>& values) {
        if (values.empty()) {
            return EuvComplex(0.0, 0.0);
        }
        double re_sum = 0.0;
        double im_sum = 0.0;
        for (const EuvComplex& value : values) {
            re_sum += value.re;
            im_sum += value.im;
        }
        const double divisor = static_cast<double>(values.size());
        return EuvComplex(re_sum / divisor, im_sum / divisor);
    }
};
