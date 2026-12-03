/*
 * PR1-05: illumination source shapes. See Illumination.h for the normalized
 * pupil coordinate convention, the intensity convention and the invalid
 * parameter policy. No imaging or aerial-image computation lives here.
 */

#include "Illumination.h"

#include "Constants.h"
#include "Json.h"

#include <cmath>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <utility>

namespace {

/* Teaching allocation cap; see the invalid-parameter policy in the header. */
constexpr int kMaxGridDimension = 1024;

/* Non-positive and non-finite radii are treated as "no support" (zero). */
double sanitize_radius(double value) {
    if (!std::isfinite(value) || value <= 0.0) {
        return 0.0;
    }
    return value;
}

/* Clamp to [1, 1024], then round DOWN to a power of two (63 -> 32). */
int sanitize_dimension(int value) {
    if (value <= 0) {
        return 1;
    }
    if (value > kMaxGridDimension) {
        return kMaxGridDimension;
    }
    int result = 1;
    while (result <= value / 2) {
        result *= 2;
    }
    return result;
}

/* Stable textual form used by metadata_json(). */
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

const char* shape_name(EuvIlluminationShape shape) {
    switch (shape) {
        case EuvIlluminationShape::Circle:
            return "Circle";
        case EuvIlluminationShape::Annulus:
            return "Annulus";
        case EuvIlluminationShape::Dipole:
            return "Dipole";
    }
    return "Circle";
}

}  // namespace

EuvIllumination::EuvIllumination(const EuvIlluminationParams& params)
    : params_(params) {
    params_.sigma = sanitize_radius(params_.sigma);
    params_.sigma_inner = sanitize_radius(params_.sigma_inner);
    params_.dipole_offset = sanitize_radius(params_.dipole_offset);
    params_.dipole_radius = sanitize_radius(params_.dipole_radius);
    params_.grid_width = sanitize_dimension(params_.grid_width);
    params_.grid_height = sanitize_dimension(params_.grid_height);

    const int width = params_.grid_width;
    const int height = params_.grid_height;
    const std::size_t count = static_cast<std::size_t>(width) *
                              static_cast<std::size_t>(height);
    sampled_.assign(count, 0.0);

    /* First pass: raw 0/1 intensities and their discrete sum. */
    double raw_sum = 0.0;
    for (int y = 0; y < height; ++y) {
        const double fy =
            (static_cast<double>(y) + 0.5) / static_cast<double>(height) * 2.0 - 1.0;
        for (int x = 0; x < width; ++x) {
            const double fx =
                (static_cast<double>(x) + 0.5) / static_cast<double>(width) * 2.0 - 1.0;
            const std::size_t offset =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                static_cast<std::size_t>(x);
            const double intensity = intensity_at_normalized(fx, fy);
            sampled_[offset] = intensity;
            raw_sum += intensity;
        }
    }

    /* Second pass: normalize to discrete sum 1 and accumulate moments. */
    if (raw_sum > 0.0 && std::isfinite(raw_sum)) {
        double moments_x = 0.0;
        double moments_y = 0.0;
        for (int y = 0; y < height; ++y) {
            const double fy =
                (static_cast<double>(y) + 0.5) / static_cast<double>(height) * 2.0 - 1.0;
            for (int x = 0; x < width; ++x) {
                const double fx =
                    (static_cast<double>(x) + 0.5) / static_cast<double>(width) * 2.0 - 1.0;
                const std::size_t offset =
                    static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                    static_cast<std::size_t>(x);
                const double weight = sampled_[offset] / raw_sum;
                sampled_[offset] = weight;
                total_weight_ += weight;
                moments_x += fx * fx * weight;
                moments_y += fy * fy * weight;
            }
        }
        if (total_weight_ > 0.0) {
            second_moment_x_ = moments_x / total_weight_;
            second_moment_y_ = moments_y / total_weight_;
        }
    }
}

double EuvIllumination::intensity_at_normalized(double fx, double fy) const {
    if (!std::isfinite(fx) || !std::isfinite(fy)) {
        return 0.0;
    }
    const double radius_squared = fx * fx + fy * fy;
    const double sigma_squared = params_.sigma * params_.sigma;

    switch (params_.shape) {
        case EuvIlluminationShape::Circle:
            return (params_.sigma > 0.0 && radius_squared <= sigma_squared)
                       ? 1.0
                       : 0.0;

        case EuvIlluminationShape::Annulus: {
            const double inner_squared = params_.sigma_inner * params_.sigma_inner;
            const bool has_ring = params_.sigma_inner > 0.0 &&
                                  params_.sigma_inner < params_.sigma;
            return (has_ring && radius_squared >= inner_squared &&
                    radius_squared <= sigma_squared)
                       ? 1.0
                       : 0.0;
        }

        case EuvIlluminationShape::Dipole: {
            const bool has_poles = params_.dipole_offset > 0.0 &&
                                   params_.dipole_radius > 0.0;
            if (!has_poles) {
                return 0.0;
            }
            const double pole_squared = params_.dipole_radius * params_.dipole_radius;
            const double dx_plus = fx - params_.dipole_offset;
            const double dx_minus = fx + params_.dipole_offset;
            const bool in_plus = dx_plus * dx_plus + fy * fy <= pole_squared;
            const bool in_minus = dx_minus * dx_minus + fy * fy <= pole_squared;
            return (in_plus || in_minus) ? 1.0 : 0.0;
        }
    }
    return 0.0;
}

std::vector<double> EuvIllumination::sampled_grid() const {
    return sampled_;
}

double EuvIllumination::total_weight() const {
    return total_weight_;
}

double EuvIllumination::second_moment_x() const {
    return second_moment_x_;
}

double EuvIllumination::second_moment_y() const {
    return second_moment_y_;
}

std::string EuvIllumination::metadata_json() const {
    nlohmann::json result = nlohmann::json::array();

    const auto add = [&result](const std::string& key,
                               const std::string& value,
                               const std::string& unit,
                               const std::string& ref) {
        nlohmann::json item;
        item["key"] = key;
        item["value"] = value;
        item["unit"] = unit;
        item["source"] = "assumption";
        item["fidelity_level"] = EuvConstants::fidelity_level;
        item["ref"] = ref;
        result.push_back(std::move(item));
    };

    add("illumination.shape", shape_name(params_.shape), "enum",
        "teaching placeholder; shape selector, not a measured source");
    add("illumination.sigma", format_number(params_.sigma), "pupil radius",
        "teaching placeholder; normalized outer radius, not a measured setting");
    add("illumination.sigma_inner", format_number(params_.sigma_inner),
        "pupil radius", "teaching placeholder; normalized annulus inner radius");
    add("illumination.dipole_offset", format_number(params_.dipole_offset),
        "pupil radius", "teaching placeholder; normalized dipole center offset");
    add("illumination.dipole_radius", format_number(params_.dipole_radius),
        "pupil radius", "teaching placeholder; normalized dipole disk radius");
    add("illumination.grid_width", std::to_string(params_.grid_width), "samples",
        "teaching placeholder; power-of-two frequency sampling grid");
    add("illumination.grid_height", std::to_string(params_.grid_height), "samples",
        "teaching placeholder; power-of-two frequency sampling grid");

    return EuvJson(result).dump();
}
