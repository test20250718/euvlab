#ifndef EUVLAB_CORE_SRC_PHYSICS_CONSTANTS_H_
#define EUVLAB_CORE_SRC_PHYSICS_CONSTANTS_H_

#include <limits>

/*
 * PR1-03: teaching-scale physical constants and unit conversions.
 *
 * Source grades used below:
 *   - definition: exact SI unit prefixes / exact SI elementary charge.
 *   - literature-derived: published constant rounded for teaching use.
 *
 * Scope: constants and conversions only. No source, mask, imaging or resist
 * models are defined here. Values are rounded for teaching-scale calculations.
 */
struct EuvConstants {
    /* Metadata label for teaching-scale results. */
    static constexpr const char* fidelity_level = "teaching_v0.1";

    /* literature-derived: 13.5 nm EUV center wavelength used in teaching examples. */
    static constexpr double wavelength_nm = 13.5;

    /* literature-derived: h*c/e in eV*nm (CODATA rounded for teaching use). */
    static constexpr double hc_eV_nm = 1239.841984;

    /* definition: elementary charge, exact SI value since 2019, J per eV. */
    static constexpr double eV_to_J = 1.602176634e-19;

    /* definition: exact reciprocal of eV_to_J. */
    static constexpr double J_to_eV = 1.0 / eV_to_J;

    /* definition: SI nano prefix, metre per nanometre. */
    static constexpr double nm_to_m = 1.0e-9;

    /* definition: exact reciprocal of nm_to_m, nanometres per metre. */
    static constexpr double m_to_nm = 1.0 / nm_to_m;

    /* definition: SI milli prefix, joules per millijoule. */
    static constexpr double mJ_to_J = 1.0e-3;

    /* definition: SI centi prefix, metres per centimetre. */
    static constexpr double cm_to_m = 1.0e-2;

    /* definition: square centimetre to square metre, from cm_to_m. */
    static constexpr double cm2_to_m2 = cm_to_m * cm_to_m;

    /*
     * definition: 1 mJ/cm^2 = 1e-3 J / 1e-4 m^2 = 10 J/m^2.
     * Kept as a named constant so conversion formulas contain no bare factors.
     */
    static constexpr double dose_mJ_cm2_to_J_m2_factor = mJ_to_J / cm2_to_m2;

    /*
     * literature-derived formula: E[eV] = h*c[eV*nm] / lambda[nm].
     * Boundary convention: lambda <= 0 has no physical meaning here; return
     * +infinity so callers can detect it without exceptions or asserts.
     */
    static inline constexpr double photon_energy_eV(
        double wavelength_nm_value) noexcept {
        return wavelength_nm_value > 0.0
                   ? hc_eV_nm / wavelength_nm_value
                   : std::numeric_limits<double>::infinity();
    }

    /* definition formula: E[J] = E[eV] * eV_to_J. Same boundary convention. */
    static inline constexpr double photon_energy_J(
        double wavelength_nm_value) noexcept {
        return photon_energy_eV(wavelength_nm_value) * eV_to_J;
    }

    /*
     * literature-derived inverse: lambda[nm] = h*c[eV*nm] / E[eV].
     * Boundary convention: E <= 0 has no physical meaning here; return
     * +infinity so callers can detect it without exceptions or asserts.
     */
    static inline constexpr double wavelength_from_energy_eV(
        double energy_eV_value) noexcept {
        return energy_eV_value > 0.0
                   ? hc_eV_nm / energy_eV_value
                   : std::numeric_limits<double>::infinity();
    }

    /* definition formula: dose[J/m^2] = dose[mJ/cm^2] * named factor. */
    static inline constexpr double dose_mJ_cm2_to_J_m2(
        double dose_mJ_cm2_value) noexcept {
        return dose_mJ_cm2_value * dose_mJ_cm2_to_J_m2_factor;
    }

    /* definition formula: inverse of dose_mJ_cm2_to_J_m2. */
    static inline constexpr double dose_J_m2_to_mJ_cm2(
        double dose_J_m2_value) noexcept {
        return dose_J_m2_value / dose_mJ_cm2_to_J_m2_factor;
    }
};

#endif  // EUVLAB_CORE_SRC_PHYSICS_CONSTANTS_H_
