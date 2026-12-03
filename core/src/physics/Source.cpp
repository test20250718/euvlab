#include "Source.h"

#include "Json.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

/* Teaching background support; fixed by this parameterization. */
constexpr double kOutOfBandMinNm = 10.0;
constexpr double kOutOfBandMaxNm = 20.0;
constexpr double kOutOfBandSpanNm = kOutOfBandMaxNm - kOutOfBandMinNm;

/*
 * Integral of [(1 + cos(pi*u))/2]^32 over u in [-1, 1]:
 * 2 * (63!!/64!!) = 0.1986935074959338 (computed by double-factorial ratio).
 */
constexpr double kWindowIntegralFactor = 0.1986935074959338;
constexpr int kWindowPower = 32;

/* definition: 1 nm^2 = (1e-9 m)^2 = 1e-18 m^2. */
constexpr double kNm2ToM2 = 1.0e-18;

/* PRNG constants (all algorithm-internal, named to avoid bare magic numbers). */
constexpr double kTwoPowMinus24 = 1.0 / 16777216.0;
constexpr std::uint64_t kSplitMixConstant = 0x9E3779B97F4A7C15ull;
constexpr std::uint64_t kSplitMixMul1 = 0xBF58476D1CE4E5B9ull;
constexpr std::uint64_t kSplitMixMul2 = 0x94D049BB133111EBull;
constexpr std::uint64_t kKnuthIterationLimit = 1000000ull;
constexpr double kPoissonSmallLambda = 30.0;
constexpr double kMaxSupportedLambda = 9.0e18;
constexpr double kPi = 3.141592653589793238462643383279;
constexpr double kTwoPi = 6.283185307179586476925286766559;

double clamp_fraction(double value) {
    if (value <= 0.0) {
        return 0.0;
    }
    return value > 1.0 ? 1.0 : value;
}

/* Stable textual form used by metadata_json(); integers get a ".0" suffix. */
std::string format_number(double value) {
    std::ostringstream stream;
    stream << value;
    std::string text = stream.str();
    if (text.find('.') == std::string::npos &&
        text.find('e') == std::string::npos &&
        text.find('E') == std::string::npos) {
        text += ".0";
    }
    return text;
}

/* splitmix64-style avalanche, used only to seed the per-index xorshift32. */
std::uint32_t make_state(std::uint32_t seed, std::uint64_t index) {
    std::uint64_t z = (static_cast<std::uint64_t>(seed) << 32) ^ index;
    z += kSplitMixConstant;
    z = (z ^ (z >> 30)) * kSplitMixMul1;
    z = (z ^ (z >> 27)) * kSplitMixMul2;
    z ^= z >> 31;
    const std::uint32_t state = static_cast<std::uint32_t>(z ^ (z >> 32));
    return state == 0u ? 1u : state;
}

/* Marsaglia xorshift32; state 0 is forbidden by make_state(). */
std::uint32_t next_u32(std::uint32_t& state) {
    std::uint32_t x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return x;
}

/* Open interval (0, 1): 24 random bits shifted by half a unit. */
double uniform_open(std::uint32_t& state) {
    return (static_cast<double>(next_u32(state) >> 8) + 0.5) * kTwoPowMinus24;
}

}  // namespace

std::string EuvSourceParams::metadata_json() const {
    nlohmann::json result = nlohmann::json::array();

    const auto add = [&result](const std::string& key,
                               const std::string& value,
                               const std::string& unit,
                               const std::string& source,
                               const std::string& ref) {
        nlohmann::json item;
        item["key"] = key;
        item["value"] = value;
        item["unit"] = unit;
        item["source"] = source;
        item["fidelity_level"] = EuvConstants::fidelity_level;
        item["ref"] = ref;
        result.push_back(std::move(item));
    };

    add("source.wavelength", format_number(wavelength_nm), "nm", "literature",
        "EUV lithography teaching overview; docs/schema/config_v0.1.json");
    add("source.dose", format_number(dose_mJ_cm2), "mJ/cm^2", "assumption",
        "data/examples/params_v0.1.json (teaching default)");
    add("source.in_band_fraction", format_number(in_band_fraction),
        "dimensionless", "assumption",
        "teaching placeholder; not a measured LPP spectrum");
    add("source.in_band_bandwidth_nm", format_number(in_band_bandwidth_nm),
        "nm", "assumption", "teaching placeholder; not a measured LPP spectrum");
    add("source.seed", std::to_string(seed), "dimensionless", "assumption",
        "teaching placeholder; fixed seed for reproducibility");

    return EuvJson(result).dump();
}

EuvSpectrum::EuvSpectrum(const EuvSourceParams& params) : params_(params) {
    double half_width = params.in_band_bandwidth_nm;
    if (half_width <= 0.0) {
        half_width = 0.0;
    }
    if (params.wavelength_nm - half_width < kOutOfBandMinNm) {
        half_width = params.wavelength_nm - kOutOfBandMinNm;
    }
    if (params.wavelength_nm + half_width > kOutOfBandMaxNm) {
        half_width = kOutOfBandMaxNm - params.wavelength_nm;
    }
    in_band_halfwidth_nm_ = half_width > 0.0 ? half_width : 0.0;

    const double fraction = clamp_fraction(params.in_band_fraction);
    in_band_peak_ = in_band_halfwidth_nm_ > 0.0
                        ? fraction / (in_band_halfwidth_nm_ *
                                      kWindowIntegralFactor)
                        : 0.0;
    background_level_ = (1.0 - fraction) / kOutOfBandSpanNm;
}

double EuvSpectrum::relative_intensity(double wavelength_nm) const {
    double intensity = 0.0;
    if (wavelength_nm >= kOutOfBandMinNm &&
        wavelength_nm <= kOutOfBandMaxNm) {
        intensity += background_level_;
    }

    if (in_band_halfwidth_nm_ > 0.0) {
        const double delta =
            std::fabs(wavelength_nm - params_.wavelength_nm);
        if (delta < in_band_halfwidth_nm_) {
            const double cosine = 0.5 * (1.0 + std::cos(
                kPi * delta / in_band_halfwidth_nm_));
            double shape = 1.0;
            for (int power = 0; power < kWindowPower; ++power) {
                shape *= cosine;
            }
            intensity += in_band_peak_ * shape;
        }
    }
    return intensity;
}

double EuvSpectrum::integrate(int samples, double lambda_min,
                              double lambda_max) const {
    if (samples < 2 || !(lambda_max > lambda_min)) {
        return 0.0;
    }

    const double step = (lambda_max - lambda_min) /
                        static_cast<double>(samples - 1);
    double total = 0.5 * (relative_intensity(lambda_min) +
                          relative_intensity(lambda_max));
    for (int index = 1; index < samples - 1; ++index) {
        total += relative_intensity(lambda_min +
                                    static_cast<double>(index) * step);
    }
    return total * step;
}

double EuvPhotonStats::expected_in_band_photons(
    const EuvSourceParams& params, double area_nm2) {
    if (params.dose_mJ_cm2 <= 0.0 || area_nm2 <= 0.0 ||
        params.wavelength_nm <= 0.0 || params.in_band_fraction <= 0.0 ||
        params.in_band_fraction > 1.0) {
        return 0.0;
    }

    const double photon_energy_J =
        EuvConstants::photon_energy_J(params.wavelength_nm);
    if (!(photon_energy_J > 0.0) || !std::isfinite(photon_energy_J)) {
        return 0.0;
    }

    const double dose_J_m2 =
        EuvConstants::dose_mJ_cm2_to_J_m2(params.dose_mJ_cm2);
    const double area_m2 = area_nm2 * kNm2ToM2;
    return dose_J_m2 * area_m2 * params.in_band_fraction / photon_energy_J;
}

std::uint64_t EuvPhotonStats::sample_poisson(double lambda,
                                             std::uint32_t seed,
                                             std::uint64_t index) {
    if (!(lambda > 0.0) || !std::isfinite(lambda) ||
        lambda >= kMaxSupportedLambda) {
        return 0ull;
    }

    std::uint32_t state = make_state(seed, index);
    if (lambda < kPoissonSmallLambda) {
        /* Knuth product method, capped to guarantee termination. */
        const double threshold = std::exp(-lambda);
        double product = 1.0;
        std::uint64_t count = 0ull;
        for (std::uint64_t iteration = 0ull;
             iteration < kKnuthIterationLimit; ++iteration) {
            ++count;
            product *= uniform_open(state);
            if (product <= threshold) {
                break;
            }
        }
        return count > 0ull ? count - 1ull : 0ull;
    }

    /*
     * Normal approximation for large lambda: mean = lambda, variance =
     * lambda. Rounding is floor(x + 0.5); this is an approximation, not an
     * exact Poisson deviate.
     */
    const double u1 = uniform_open(state);
    const double u2 = uniform_open(state);
    const double standard_normal =
        std::sqrt(-2.0 * std::log(u1)) * std::cos(kTwoPi * u2);
    const double estimate = lambda + std::sqrt(lambda) * standard_normal;
    const double rounded = std::floor(estimate + 0.5);
    if (!(rounded > 0.0) || rounded >= kMaxSupportedLambda) {
        return 0ull;
    }
    return static_cast<std::uint64_t>(rounded);
}

std::vector<std::uint64_t> EuvPhotonStats::sample_series(double lambda,
                                                         std::uint32_t seed,
                                                         std::size_t n) {
    std::vector<std::uint64_t> samples;
    samples.reserve(n);
    for (std::size_t index = 0u; index < n; ++index) {
        samples.push_back(sample_poisson(
            lambda, seed, static_cast<std::uint64_t>(index)));
    }
    return samples;
}
