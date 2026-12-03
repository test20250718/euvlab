/*
 * PR1-03 unit tests: EuvConstants and teaching-scale unit conversions.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed.
 */

#include "Constants.h"

#include <cmath>
#include <cstdio>
#include <limits>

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

bool relative_near(double actual, double expected, double tolerance) {
    return std::fabs(actual - expected) <= tolerance * std::fabs(expected);
}

void test_euv_photon_energy() {
    const double energy_eV =
        EuvConstants::photon_energy_eV(EuvConstants::wavelength_nm);
    const double energy_J =
        EuvConstants::photon_energy_J(EuvConstants::wavelength_nm);

    CHECK(near(energy_eV, 91.84, 0.01));
    CHECK(relative_near(energy_J, energy_eV * EuvConstants::eV_to_J, 1e-12));
    std::printf("13.5 nm photon energy: %.6f eV, %.6e J\n", energy_eV, energy_J);
}

void test_constants_magnitude() {
    /* Accepted reference values; tolerance follows the task card (< 1e-6). */
    const double hc_eV_nm_reference = 1239.8419843320026;
    const double eV_to_J_reference = 1.602176634e-19;
    const double nm_to_m_reference = 1.0e-9;
    const double m_to_nm_reference = 1.0e9;

    CHECK(relative_near(EuvConstants::hc_eV_nm, hc_eV_nm_reference, 1e-6));
    CHECK(relative_near(EuvConstants::eV_to_J, eV_to_J_reference, 1e-6));
    CHECK(relative_near(EuvConstants::J_to_eV, 1.0 / eV_to_J_reference, 1e-6));
    CHECK(relative_near(EuvConstants::nm_to_m, nm_to_m_reference, 1e-6));
    CHECK(relative_near(EuvConstants::m_to_nm, m_to_nm_reference, 1e-6));
    CHECK(near(EuvConstants::J_to_eV * EuvConstants::eV_to_J, 1.0, 1e-12));
    CHECK(near(EuvConstants::dose_mJ_cm2_to_J_m2_factor, 10.0, 1e-12));
}

void test_roundtrips() {
    const double energies_eV[] = {1.0, 91.84, 500.0};
    for (double energy_eV : energies_eV) {
        const double wavelength =
            EuvConstants::wavelength_from_energy_eV(energy_eV);
        CHECK(wavelength > 0.0);
        CHECK(relative_near(
            EuvConstants::photon_energy_eV(wavelength), energy_eV, 1e-12));
    }

    const double lengths_nm[] = {1.0, 13.5, 100.0};
    for (double length_nm : lengths_nm) {
        CHECK(relative_near(
            (length_nm * EuvConstants::nm_to_m) * EuvConstants::m_to_nm,
            length_nm, 1e-12));
        CHECK(relative_near(
            (length_nm * EuvConstants::m_to_nm) * EuvConstants::nm_to_m,
            length_nm, 1e-12));
    }

    const double energies_for_unit[] = {1.0, 91.84, 1000.0};
    for (double energy_eV : energies_for_unit) {
        CHECK(relative_near(
            (energy_eV * EuvConstants::eV_to_J) * EuvConstants::J_to_eV,
            energy_eV, 1e-12));
        CHECK(relative_near(
            (energy_eV * EuvConstants::J_to_eV) * EuvConstants::eV_to_J,
            energy_eV, 1e-12));
    }

    const double doses_mJ_cm2[] = {0.0, 30.0, 100.0};
    for (double dose_mJ_cm2 : doses_mJ_cm2) {
        CHECK(relative_near(
            EuvConstants::dose_J_m2_to_mJ_cm2(
                EuvConstants::dose_mJ_cm2_to_J_m2(dose_mJ_cm2)),
            dose_mJ_cm2, 1e-12));
    }
    CHECK(near(EuvConstants::dose_mJ_cm2_to_J_m2(30.0), 300.0, 1e-12));
    CHECK(near(EuvConstants::dose_J_m2_to_mJ_cm2(300.0), 30.0, 1e-12));
}

void test_nonpositive_boundaries() {
    /*
     * Boundary convention from Constants.h: non-positive wavelength or energy
     * is rejected by returning +infinity; no assert and no exception is used.
     */
    const double positive_infinity = std::numeric_limits<double>::infinity();

    CHECK(EuvConstants::photon_energy_eV(0.0) == positive_infinity);
    CHECK(EuvConstants::photon_energy_eV(-13.5) == positive_infinity);
    CHECK(EuvConstants::photon_energy_J(0.0) == positive_infinity);
    CHECK(EuvConstants::photon_energy_J(-13.5) == positive_infinity);
    CHECK(EuvConstants::wavelength_from_energy_eV(0.0) == positive_infinity);
    CHECK(EuvConstants::wavelength_from_energy_eV(-91.84) == positive_infinity);
}

}  // namespace

int main() {
    std::printf("test_constants: fidelity_level=%s\n",
                EuvConstants::fidelity_level);
    test_euv_photon_energy();
    test_constants_magnitude();
    test_roundtrips();
    test_nonpositive_boundaries();

    if (g_failures != 0) {
        std::printf("test_constants: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_constants: all checks passed\n");
    return 0;
}
