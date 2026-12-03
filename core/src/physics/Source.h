#ifndef EUVLAB_CORE_SRC_PHYSICS_SOURCE_H_
#define EUVLAB_CORE_SRC_PHYSICS_SOURCE_H_

#include "Constants.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

/*
 * PR1-04: parameterized LPP (laser-produced plasma) source model.
 *
 * Scope and precision contract: this is a teaching-scale, non-engineering-grade
 * parameterized shape. The spectrum is NOT a measured LPP spectrum. Every
 * assumption carries a source grade in the comments and in metadata_json().
 */
struct EuvSourceParams {
    /*
     * literature: 13.5 nm EUV center wavelength reused from EuvConstants.
     * Purpose: center of the parametric in-band window and photon energy input.
     */
    double wavelength_nm = EuvConstants::wavelength_nm;

    /*
     * assumption: teaching-scale dose of 30 mJ/cm^2 (no measured process data).
     * Purpose: converts to J/m^2 through EuvConstants for photon statistics.
     */
    double dose_mJ_cm2 = 30.0;

    /*
     * assumption: teaching placeholder for in-band share of total source
     * power (order of magnitude used for tin LPP teaching examples, not a
     * measured LPP spectrum). Must lie in (0, 1] for photon statistics.
     * Purpose: scales expected in-band photon count.
     */
    double in_band_fraction = 0.02;

    /*
     * assumption: teaching placeholder for the in-band half-width in nm.
     * Purpose: finite support of the in-band spectral window around
     * wavelength_nm; not derived from measured plasma emission.
     */
    double in_band_bandwidth_nm = 0.3;

    /*
     * assumption: fixed default seed for reproducible teaching runs.
     * Purpose: seeds the deterministic in-house PRNG; no random_device or
     * wall-clock entropy is used anywhere in this module.
     */
    std::uint32_t seed = 12345u;

    /*
     * Compact JSON array with six fields per entry:
     * key / value / unit / source / fidelity_level / ref.
     * Keys follow data/examples/params_v0.1.json ("source." prefix).
     */
    std::string metadata_json() const;
};

/*
 * Teaching-scale, non-engineering-grade parametric spectrum.
 *
 * Formula (u = (lambda - center) / h, h = in_band_bandwidth_nm):
 *   in-band:    A * [ (1 + cos(pi*u)) / 2 ]^32 , |u| <= 1, else 0
 *   background: B on [10 nm, 20 nm], 0 outside
 * A and B are chosen so that the integral over [10, 20] nm is 1:
 *   integral of the window over [-1, 1] = 2 * (63!!/64!!) ~= 0.1986935,
 *   hence A = in_band_fraction / (h * 0.1986935), B = (1 - in_band_fraction)/10.
 * This is a smooth finite-support teaching shape, not a measured spectrum.
 * If the window extends beyond [10, 20] nm, its half-width is clipped to the
 * overlap so the unit-area convention is preserved.
 */
class EuvSpectrum {
public:
    explicit EuvSpectrum(const EuvSourceParams& params);

    double relative_intensity(double wavelength_nm) const;

    /* Returns the stored assumption, not an area inferred from the shape. */
    double in_band_power_fraction() const { return params_.in_band_fraction; }

    /*
     * Composite trapezoidal rule. samples < 2 or an empty/reversed interval
     * returns 0. No extrapolation outside the defined background window.
     */
    double integrate(int samples, double lambda_min, double lambda_max) const;

private:
    EuvSourceParams params_;
    double in_band_halfwidth_nm_ = 0.0;
    double in_band_peak_ = 0.0;
    double background_level_ = 0.0;
};

/*
 * Teaching-scale photon statistics. All randomness is deterministic:
 * xorshift32 (Marsaglia) seeded by a splitmix64-style mixer from the caller's
 * seed and sample index only. No random_device, clock, or global state.
 */
class EuvPhotonStats {
public:
    /*
     * Expected in-band photon count. Invalid inputs (dose <= 0, area <= 0,
     * wavelength <= 0, in_band_fraction outside (0, 1]) return 0.
     * Area conversion uses the named constant 1 nm^2 = 1e-18 m^2; dose
     * conversion and photon energy are delegated to EuvConstants.
     */
    static double expected_in_band_photons(const EuvSourceParams& params,
                                           double area_nm2);

    /*
     * Deterministic Poisson sampler. lambda <= 0, non-finite lambda, or
     * lambda >= 9e18 returns 0. lambda < 30 uses Knuth's product method with
     * a 1e6-iteration cap; lambda >= 30 uses a Box-Muller normal approximation
     * (mean lambda, variance lambda) rounded to nearest integer and clamped at
     * zero. The latter is an approximation, not an exact Poisson deviate.
     */
    static std::uint64_t sample_poisson(double lambda, std::uint32_t seed,
                                        std::uint64_t index);

    /* Batch sampler; element i uses sample_poisson(lambda, seed, i). */
    static std::vector<std::uint64_t> sample_series(double lambda,
                                                    std::uint32_t seed,
                                                    std::size_t n);
};

#endif  // EUVLAB_CORE_SRC_PHYSICS_SOURCE_H_
