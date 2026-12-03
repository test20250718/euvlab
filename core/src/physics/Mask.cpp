/*
 * PR1-06: 1D binary thin-mask field and analytic diffraction orders.
 * See Mask.h for the coordinate convention, the parameter source grades and
 * the invalid-parameter clamping policy. No imaging / pupil / resist code lives
 * here (those are PR1-07+).
 *
 * 精度话术硬约束（逐字）：
 * 薄掩模近似在 13.5 nm EUV 下忽略吸收层相位与 3D 效应，是教学级（L0）模型，非工程级；M3D 效应不在本模型范围内（PR 后期另行评估）。
 */

#include "Mask.h"

#include "Constants.h"
#include "Json.h"

#include <cmath>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <utility>

namespace {

/* pi to double precision. */
constexpr double kPi = 3.141592653589793238462643383279502884;

/* Teaching allocation cap; see the invalid-parameter policy in Mask.h. */
constexpr int kMaxGridDimension = 1024;

/* Safety cap so a pathological max_order cannot allocate unbounded memory. */
constexpr int kMaxOrder = 4096;

bool is_power_of_two(int n) {
    return n > 0 && (n & (n - 1)) == 0;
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

}  // namespace

EuvThinMask::EuvThinMask(const EuvMaskParams& params)
    : params_(params) {
    /* --- invalid-parameter clamping (no throw, no crash) --- */
    if (!std::isfinite(params_.pitch_nm) || params_.pitch_nm <= 0.0) {
        params_.pitch_nm = EuvMaskParams().pitch_nm;
    }
    if (!std::isfinite(params_.cd_nm) || params_.cd_nm <= 0.0 ||
        params_.cd_nm >= params_.pitch_nm) {
        params_.cd_nm = params_.pitch_nm * 0.5;
    }
    params_.grid_width = sanitize_dimension(params_.grid_width);
    params_.grid_height = sanitize_dimension(params_.grid_height);
    if (!std::isfinite(params_.absorber_transmission)) {
        params_.absorber_transmission = 0.0;
    }
    if (params_.absorber_transmission < 0.0) {
        params_.absorber_transmission = 0.0;
    }
    if (params_.absorber_transmission > 1.0) {
        params_.absorber_transmission = 1.0;
    }
    if (!std::isfinite(params_.absorber_phase_rad)) {
        params_.absorber_phase_rad = 0.0;
    }

    fill_factor_ = params_.cd_nm / params_.pitch_nm;

    /*
     * absorber complex amplitude t_a = A * exp(i*phase). Default phase=0 and
     * A=0 give an ideal binary amplitude mask (absorber fully dark).
     */
    const double amplitude = params_.absorber_transmission;
    const double phase = params_.absorber_phase_rad;
    absorber_amplitude_ = EuvComplex(amplitude * std::cos(phase),
                                     amplitude * std::sin(phase));
}

bool EuvThinMask::is_absorber_at_nm(double x_nm) const {
    if (!std::isfinite(x_nm)) {
        return false;
    }
    const double period = params_.pitch_nm;
    double wrapped = std::fmod(x_nm, period);
    if (wrapped < 0.0) {
        wrapped += period;
    }
    /* Transparent [0, pitch-cd); absorber [pitch-cd, pitch). */
    return wrapped >= period - params_.cd_nm;
}

EuvComplex EuvThinMask::transmission_complex_at_nm(double x_nm) const {
    if (!std::isfinite(x_nm)) {
        return EuvComplex(0.0, 0.0);
    }
    return is_absorber_at_nm(x_nm) ? absorber_amplitude_
                                   : EuvComplex(1.0, 0.0);
}

double EuvThinMask::transmission_at_nm(double x_nm) const {
    return transmission_complex_at_nm(x_nm).re;
}

double EuvThinMask::phase_at_nm(double x_nm) const {
    if (!std::isfinite(x_nm)) {
        return 0.0;
    }
    return is_absorber_at_nm(x_nm) ? params_.absorber_phase_rad : 0.0;
}

double EuvThinMask::dx_nm() const {
    return params_.pitch_nm / static_cast<double>(params_.grid_width);
}

std::vector<EuvComplex> EuvThinMask::field_grid() const {
    const int width = params_.grid_width;
    const int height = params_.grid_height;
    const double dx = dx_nm();

    /*
     * Grid spans exactly ONE pitch period: width * (pitch/width) = pitch.
     * Sampling follows the frozen EuvGrid center-origin convention:
     *   x_nm(i) = (i - (width-1)/2) * dx_nm, dx_nm = pitch/grid_width.
     * Consequently the FFT frequency bins map directly to diffraction orders:
     * bin k <-> order +k, bin (width-k) <-> order -k.
     * The field is 1D: every row is identical (y direction is constant);
     * grid_height only provides 2D output compatibility.
     */
    std::vector<EuvComplex> field(static_cast<std::size_t>(width) *
                                  static_cast<std::size_t>(height));
    const double x_offset = static_cast<double>(width - 1) * 0.5;
    for (int j = 0; j < height; ++j) {
        const std::size_t row = static_cast<std::size_t>(j) *
                                static_cast<std::size_t>(width);
        for (int i = 0; i < width; ++i) {
            const double x_nm = (static_cast<double>(i) - x_offset) * dx;
            field[row + static_cast<std::size_t>(i)] =
                transmission_complex_at_nm(x_nm);
        }
    }
    return field;
}

std::vector<EuvThinMask::DiffractionOrder>
EuvThinMask::diffraction_orders(int max_order) const {
    std::vector<DiffractionOrder> orders;
    if (max_order < 0) {
        return orders;
    }
    if (max_order > kMaxOrder) {
        max_order = kMaxOrder;
    }
    orders.reserve(static_cast<std::size_t>(2 * max_order + 1));

    /*
     * Analytic Fourier series (self-derived from the textbook definition,
     * NOT copied from any reference code).  Period P = pitch_nm, absorber
     * width cd = f*P occupying [P-cd, P), transparent part [0, P-cd):
     *
     *   t(x)  = sum_m c_m * exp(+i*2*pi*m*x/P)
     *   c_m   = (1/P) * integral_0^P t(x) * exp(-i*2*pi*m*x/P) dx
     *
     * m = 0:  c_0 = (1-f) + t_a*f = 1 + (t_a-1)*f
     * m != 0: integral_0^{(1-f)P} e^{-i*w*x} dx = P*(1 - e^{+i*2*pi*m*f})/(i*2*pi*m)
     *         integral_{(1-f)P}^{P} e^{-i*w*x} dx = P*(e^{+i*2*pi*m*f} - 1)/(i*2*pi*m)
     *         => c_m = (t_a-1) * (e^{i*2*pi*m*f} - 1) / (i*2*pi*m)
     *                = (t_a-1) * f * sinc(m*f) * exp(+i*pi*m*f),
     *         where sinc(u) = sin(pi*u)/(pi*u).
     *
     * The textbook centered form (absorber centered at the origin, t(x) even)
     * is c_m = (t_a-1)*f*sinc(m*f) + delta_{m0}.  This mask places the absorber
     * at the period end so that transmission_at_nm(0)=1; that pure translation
     * adds the phase factor exp(+i*pi*m*f), which leaves every |c_m|, the m=0
     * value and the duty-cycle symmetry unchanged.
     *
     * 50% duty-cycle check (f = 1/2, t_a = 0):
     *   c_0 = 0.5;  m even, m!=0: sin(pi*m/2)=0 => |c_m|=0;
     *   m = +-1: |c_m| = 1/pi;  m = +-3: |c_m| = 1/(3*pi) (nonzero).
     */
    const EuvComplex delta = absorber_amplitude_ - EuvComplex(1.0, 0.0);
    for (int m = -max_order; m <= max_order; ++m) {
        DiffractionOrder order;
        order.order = m;
        order.frequency_cycles_per_nm =
            static_cast<double>(m) / params_.pitch_nm;
        if (m == 0) {
            order.amplitude = EuvComplex(1.0, 0.0) + delta * fill_factor_;
        } else {
            const double mf = static_cast<double>(m) * fill_factor_;
            const double sinc = (std::fabs(mf) < 1e-14)
                                    ? 1.0
                                    : std::sin(kPi * mf) / (kPi * mf);
            const EuvComplex phasor(std::cos(kPi * mf), std::sin(kPi * mf));
            order.amplitude = (delta * (fill_factor_ * sinc)) * phasor;
        }
        orders.push_back(order);
    }
    return orders;
}

std::string EuvThinMask::metadata_json() const {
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

    add("mask.pitch", format_number(params_.pitch_nm), "nm",
        "teaching-scale 1D line/space period placeholder, not a measured mask");
    add("mask.cd", format_number(params_.cd_nm), "nm",
        "teaching-scale absorber line width placeholder, not a measured mask");
    add("mask.grid_width", std::to_string(params_.grid_width), "samples",
        "teaching-scale power-of-two x sampling grid");
    add("mask.grid_height", std::to_string(params_.grid_height), "samples",
        "teaching-scale power-of-two y grid (1D pattern, constant along y)");
    add("mask.absorber_phase_rad", format_number(params_.absorber_phase_rad),
        "rad", "teaching-scale absorber phase placeholder; default 0 = binary amplitude");
    add("mask.absorber_transmission",
        format_number(params_.absorber_transmission), "dimensionless",
        "teaching-scale absorber amplitude transmission placeholder; 0 = ideal binary");

    return EuvJson(result).dump();
}
