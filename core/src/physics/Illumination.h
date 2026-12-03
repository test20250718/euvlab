#ifndef EUVLAB_CORE_SRC_PHYSICS_ILLUMINATION_H_
#define EUVLAB_CORE_SRC_PHYSICS_ILLUMINATION_H_

#include <string>
#include <vector>

/*
 * PR1-05: illumination source shapes in NORMALIZED PUPIL (frequency) space.
 *
 * Scope and precision contract: teaching-scale, non-engineering-grade
 * parameterized illumination shapes. Coordinates (fx, fy) use the pupil
 * radius as unit length with the origin at the pupil center; this is NOT the
 * nanometre spatial domain of EuvGrid (PR1-01). This card produces only the
 * illumination sampling grid (the imaging-chain input). It does NOT compute
 * an aerial image; Hopkins/SOCS imaging is PR1-08.
 *
 * Source grades are written on every parameter below, and the same grades are
 * emitted in metadata_json(). No "engineering-grade" or "truth" claim is made.
 */

enum class EuvIlluminationShape {
    Circle,
    Annulus,
    Dipole
};

struct EuvIlluminationParams {
    /*
     * assumption: teaching-scale shape selector; this enumeration is a simple
     * modeling choice, not a measured source. Purpose: chooses which pupil
     * support (Circle / Annulus / Dipole) is sampled.
     */
    EuvIlluminationShape shape = EuvIlluminationShape::Circle;

    /*
     * assumption: teaching-scale outer radius / partial coherence factor,
     * normalized to pupil radius; order-of-magnitude placeholder, not a
     * measured illuminator setting. Purpose: outer radius of Circle and
     * Annulus supports.
     */
    double sigma = 0.7;

    /*
     * assumption: teaching-scale inner radius of the annulus, normalized to
     * pupil radius; order-of-magnitude placeholder, not a measured value.
     * Purpose: inner radius of the Annulus support only.
     */
    double sigma_inner = 0.3;

    /*
     * assumption: teaching-scale dipole center offset, normalized to pupil
     * radius; order-of-magnitude placeholder, not a measured value.
     * Purpose: x coordinate of the two dipole disk centers (+/- offset, 0).
     */
    double dipole_offset = 0.6;

    /*
     * assumption: teaching-scale dipole disk radius, normalized to pupil
     * radius; order-of-magnitude placeholder, not a measured value.
     * Purpose: radius of each of the two dipole disks.
     */
    double dipole_radius = 0.25;

    /*
     * assumption: teaching-scale sampling grid size (power of two, frozen
     * contract of task card section 2); order-of-magnitude placeholder.
     * Purpose: number of frequency-space samples per row / column.
     */
    int grid_width = 64;
    int grid_height = 64;
};

/*
 * Teaching-scale illumination sampler.
 *
 * INVALID-PARAMETER POLICY (no crash, no exception thrown by this module):
 *   - Grid sizes <= 0 clamp to 1; sizes > 1024 clamp to 1024; other
 *     non-power-of-two sizes clamp DOWN to the nearest power of two
 *     (e.g. 63 -> 32). The 1024 cap keeps the teaching allocation bounded.
 *   - sigma <= 0 or non-finite clamps to 0: Circle and Annulus then have no
 *     support and return zero intensity everywhere.
 *   - sigma_inner <= 0, sigma_inner >= sigma, or non-finite sets the Annulus
 *     support to zero (empty ring), not an error.
 *   - dipole_offset <= 0, dipole_radius <= 0, or non-finite sets the Dipole
 *     support to zero (empty source), not an error.
 *   - Non-finite query coordinates return zero intensity.
 * The sanitized values are what metadata_json() reports.
 *
 * INTENSITY CONVENTION: intensity_at_normalized() returns RAW, unnormalized
 * intensity: exactly 1 inside the selected support and 0 outside (sharp
 * boundary, no smoothing). sampled_grid() returns the same sampling divided
 * by the discrete sum so its elements sum to 1; that is the form consumed by
 * the imaging chain.
 *
 * GRID CONVENTION: row-major (row y, column x), center-of-cell sampling
 *   fx = (x + 0.5) / grid_width  * 2 - 1,
 *   fy = (y + 0.5) / grid_height * 2 - 1.
 * The sample set covers [-1, 1) in both axes; there is no sample exactly at
 * (0, 0) for even power-of-two sizes.
 */
class EuvIllumination {
public:
    explicit EuvIllumination(const EuvIlluminationParams& params);

    /* Raw intensity (0 or 1) at a normalized pupil coordinate. */
    double intensity_at_normalized(double fx, double fy) const;

    /* Normalized row-major sampling grid; sum of all elements is 1. */
    std::vector<double> sampled_grid() const;

    /* Sum of sampled_grid(); 1 for a non-empty source, 0 for an empty one. */
    double total_weight() const;

    /* Second moments of the normalized grid: sum(f^2 * w) / sum(w). */
    double second_moment_x() const;
    double second_moment_y() const;

    /* Six-field metadata array: key/value/unit/source/fidelity_level/ref. */
    std::string metadata_json() const;

private:
    EuvIlluminationParams params_;
    std::vector<double> sampled_;
    double total_weight_ = 0.0;
    double second_moment_x_ = 0.0;
    double second_moment_y_ = 0.0;
};

#endif  // EUVLAB_CORE_SRC_PHYSICS_ILLUMINATION_H_
