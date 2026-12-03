/*
 * PR1-08 unit tests: teaching-scale (L0) scalar Hopkins aerial image.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed. Thresholds are fixed in
 * advance and are not relaxed to make tests pass.
 *
 * Symmetry note: with the frozen mask convention (transparent [0,pitch-cd)),
 * a binary amplitude 50% grating is symmetric about x=+/-pitch/4 rather than
 * the grid origin x=0. The required grid-center mirror test therefore uses
 * the same 50% duty geometry with absorber_phase_rad=pi, which makes the
 * sampled field odd about x=0 and the intensity even; the binary amplitude
 * case is checked about its true pitch/4 axis. The half-pixel center offset
 * (x_i = (i-(w-1)/2)*dx) is reflected in the discrete mirror index; all rows
 * are checked with the same 1e-6 tolerance.
 */

#include "Imaging.h"

#include "Constants.h"
#include "Fft.h"
#include "Json.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <limits>
#include <string>
#include <vector>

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

int signed_bin(int index, int size) {
    if (size == 1) {
        return 0;
    }
    const int half = (size + 1) / 2;
    return index < half ? index : index - size;
}

double min_value(const std::vector<double>& values) {
    double value = std::numeric_limits<double>::infinity();
    for (const double item : values) {
        if (item < value) {
            value = item;
        }
    }
    return value;
}

double max_value(const std::vector<double>& values) {
    double value = -std::numeric_limits<double>::infinity();
    for (const double item : values) {
        if (item > value) {
            value = item;
        }
    }
    return value;
}

double contrast(const std::vector<double>& values) {
    const double lo = min_value(values);
    const double hi = max_value(values);
    return hi > 0.0 ? (hi - lo) / hi : 0.0;
}

bool all_finite_nonnegative(const std::vector<double>& values) {
    for (const double item : values) {
        if (!std::isfinite(item) || item < 0.0) {
            return false;
        }
    }
    return true;
}

EuvMaskParams grating_mask() {
    EuvMaskParams params;
    params.pitch_nm = 100.0;
    params.cd_nm = 50.0;
    params.grid_width = 64;
    params.grid_height = 64;
    params.absorber_transmission = 0.0;
    return params;
}

EuvImagingParams unified_grid() {
    EuvImagingParams params;
    params.grid_width = 64;
    params.grid_height = 64;
    params.dose_scale = 1.0;
    return params;
}

void test_uniform_clear_mask() {
    EuvMaskParams mask_params = grating_mask();
    mask_params.absorber_transmission = 1.0; /* 全透光 */
    EuvIlluminationParams illum;
    illum.shape = EuvIlluminationShape::Circle;
    illum.sigma = 0.7;
    illum.grid_width = 32; /* 故意与成像网格不同：构造时必须被统一覆盖 */
    illum.grid_height = 32;
    EuvPupilParams pupil;
    pupil.grid_width = 128; /* 同上 */

    const EuvAerialImage image(mask_params, illum, pupil, unified_grid());
    const std::vector<double> values = image.intensity_nm();
    CHECK(values.size() == static_cast<std::size_t>(64 * 64));
    CHECK(image.width() == 64 && image.height() == 64);
    CHECK(near(image.dx_nm(), 100.0 / 64.0, 1e-12));

    const double lo = min_value(values);
    const double hi = max_value(values);
    const double spread = hi - lo;
    CHECK(spread <= 1e-6);
    CHECK(near(lo, 1.0, 1e-6));
    CHECK(near(hi, 1.0, 1e-6));
    CHECK(all_finite_nonnegative(values));
    std::printf("[uniform] min=%.12f max=%.12f spread=%.3e\n", lo, hi, spread);
}

void test_point_symmetry() {
    /*
     * Frozen Mask.h convention: transparent [0, pitch-cd), absorber at the
     * period end. A binary amplitude 50% grating is therefore symmetric about
     * x = +/- pitch/4, NOT about the grid origin x=0. To test the required
     * grid-center mirror I(x) ~ I(width-1-x) with the same 50% duty line/space
     * geometry, we set absorber_phase_rad=pi and absorber_transmission=1:
     * the field is then odd about x=0 (t(-x)=-t(x)) and its intensity is even.
     * The binary amplitude case is additionally checked about its own
     * physical symmetry axis (mirror index (31-x) mod 64 for this grid).
     */
    EuvIlluminationParams illum;
    illum.shape = EuvIlluminationShape::Circle;
    illum.sigma = 0.7; /* 对称圆形光源、零离焦 */
    EuvPupilParams pupil;
    pupil.defocus_nm = 0.0;

    EuvMaskParams phase_grating = grating_mask();
    phase_grating.absorber_transmission = 1.0;
    phase_grating.absorber_phase_rad = 3.14159265358979323846;
    const EuvAerialImage image(phase_grating, illum, pupil, unified_grid());
    const std::vector<double> values = image.intensity_nm();
    const int width = image.width();
    const int height = image.height();
    double worst = 0.0;
    for (int y = 0; y < height; ++y) {
        const std::size_t base = static_cast<std::size_t>(y) *
                                 static_cast<std::size_t>(width);
        for (int x = 0; x < width; ++x) {
            const double error = std::fabs(
                values[base + static_cast<std::size_t>(x)] -
                values[base + static_cast<std::size_t>(width - 1 - x)]);
            if (error > worst) {
                worst = error;
            }
        }
    }
    CHECK(worst <= 1e-6);
    CHECK(all_finite_nonnegative(values));
    std::printf("[symmetry] pi-phase 50%% grating max |I(x)-I(w-1-x)| = %.3e\n",
                worst);

    const std::vector<double> amplitude =
        EuvAerialImage(grating_mask(), illum, pupil, unified_grid()).intensity_nm();
    double worst_amplitude = 0.0;
    for (int y = 0; y < height; ++y) {
        const std::size_t base = static_cast<std::size_t>(y) *
                                 static_cast<std::size_t>(width);
        for (int x = 0; x < width; ++x) {
            const int mirror = (width / 2 - 1 - x + width) % width;
            const double error = std::fabs(
                amplitude[base + static_cast<std::size_t>(x)] -
                amplitude[base + static_cast<std::size_t>(mirror)]);
            if (error > worst_amplitude) {
                worst_amplitude = error;
            }
        }
    }
    CHECK(worst_amplitude <= 1e-6);
    std::printf("[symmetry] binary-amplitude 50%% grating about pitch/4 axis = %.3e\n",
                worst_amplitude);
}

/*
 * Independent re-computation of the same Hopkins integral with the PR1-02 FFT,
 * used as an FFT self-consistency oracle for the near-coherent point source.
 */
std::vector<double> direct_hopkins_reference(
    const EuvMaskParams& mask_params,
    const EuvIlluminationParams& illum_params,
    const EuvPupilParams& pupil_params,
    const EuvImagingParams& imaging_params) {
    const int width = imaging_params.grid_width;
    const int height = imaging_params.grid_height;
    EuvMaskParams effective_mask = mask_params;
    effective_mask.grid_width = width;
    effective_mask.grid_height = height;
    EuvIlluminationParams effective_illum = illum_params;
    effective_illum.grid_width = width;
    effective_illum.grid_height = height;
    EuvPupilParams effective_pupil = pupil_params;
    effective_pupil.grid_width = width;
    effective_pupil.grid_height = height;

    const EuvThinMask mask(effective_mask);
    const EuvIllumination illumination(effective_illum);
    const EuvPupil pupil(effective_pupil);
    const double dx = mask.dx_nm();
    const double fc = pupil.cutoff_frequency_cycles_per_nm();
    const std::size_t count = static_cast<std::size_t>(width) * height;

    std::vector<EuvComplex> spectrum;
    EuvFft::fft2d(mask.field_grid(), spectrum, width, height, false);
    const std::vector<double> weights = illumination.sampled_grid();

    std::vector<double> result(count, 0.0);
    double clear_reference = 0.0;
    for (int j = 0; j < height; ++j) {
        const double sy = (static_cast<double>(j) + 0.5) /
                          static_cast<double>(height) * 2.0 - 1.0;
        for (int i = 0; i < width; ++i) {
            const std::size_t source_index = static_cast<std::size_t>(j) *
                                             static_cast<std::size_t>(width) +
                                             static_cast<std::size_t>(i);
            const double weight = weights[source_index];
            if (!(weight > 0.0)) {
                continue;
            }
            const double sx = (static_cast<double>(i) + 0.5) /
                              static_cast<double>(width) * 2.0 - 1.0;
            if (pupil.passes_frequency(-sx * fc, -sy * fc)) {
                clear_reference += weight;
            }

            std::vector<EuvComplex> filtered(count, EuvComplex(0.0, 0.0));
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    const std::size_t index = static_cast<std::size_t>(y) *
                                              static_cast<std::size_t>(width) +
                                              static_cast<std::size_t>(x);
                    const double fx = static_cast<double>(signed_bin(x, width)) /
                                      (static_cast<double>(width) * dx);
                    const double fy = static_cast<double>(signed_bin(y, height)) /
                                      (static_cast<double>(height) * dx);
                    const double flx = fx - sx * fc;
                    const double fly = fy - sy * fc;
                    if (!pupil.passes_frequency(flx, fly)) {
                        continue;
                    }
                    const double phase = pupil.defocus_phase_rad(flx, fly) +
                                         pupil.aberration_phase_rad(flx, fly);
                    filtered[index] =
                        spectrum[index] *
                        EuvComplex(std::cos(phase), std::sin(phase));
                }
            }
            std::vector<EuvComplex> amplitude;
            EuvFft::fft2d(filtered, amplitude, width, height, true);
            for (std::size_t index = 0u; index < count; ++index) {
                result[index] += weight * euv_norm_sq(amplitude[index]);
            }
        }
    }
    if (!(clear_reference > 0.0)) {
        return std::vector<double>(count, 0.0);
    }
    for (std::size_t index = 0u; index < count; ++index) {
        result[index] /= clear_reference;
        /* Same [0,1] clamp as the library's normalized aerial image. */
        result[index] = std::min(1.0, std::max(0.0, result[index]));
    }
    return result;
}

void test_near_coherent_fft_consistency() {
    /*
     * 64x64 center-of-cell 光源采样最近半径为 sqrt(2)/(2*64) ~ 0.0110；
     * sigma=0.01 会得到空光源，故取 sigma=0.03（仅 4 个采样点），
     * 仍是近相干点光源且权重非零。
     */
    EuvIlluminationParams illum;
    illum.shape = EuvIlluminationShape::Circle;
    illum.sigma = 0.03;
    EuvPupilParams pupil;
    pupil.defocus_nm = 0.0;

    const EuvAerialImage image(grating_mask(), illum, pupil, unified_grid());
    const std::vector<double> values = image.intensity_nm();
    const std::vector<double> reference =
        direct_hopkins_reference(grating_mask(), illum, pupil, unified_grid());
    CHECK(reference.size() == values.size());
    double worst = 0.0;
    for (std::size_t i = 0u; i < values.size() && i < reference.size(); ++i) {
        worst = std::max(worst, std::fabs(values[i] - reference[i]));
    }
    CHECK(all_finite_nonnegative(values));
    CHECK(min_value(values) >= 0.0);
    CHECK(max_value(values) <= 1.0);
    CHECK(std::isfinite(min_value(values)) && std::isfinite(max_value(values)));
    CHECK(worst <= 1e-9); /* 与自研 2D FFT 的独立积分逐点一致 */
    std::printf("[near-coherent] min=%.9f max=%.9f "
                "max|image-2D-FFT-reference|=%.3e\n",
                min_value(values), max_value(values), worst);
}

void test_illumination_switch() {
    EuvIlluminationParams narrow;
    narrow.shape = EuvIlluminationShape::Circle;
    narrow.sigma = 0.3;
    EuvIlluminationParams wide = narrow;
    wide.sigma = 0.9;
    const EuvPupilParams pupil;

    const std::vector<double> a =
        EuvAerialImage(grating_mask(), narrow, pupil, unified_grid()).intensity_nm();
    const std::vector<double> b =
        EuvAerialImage(grating_mask(), wide, pupil, unified_grid()).intensity_nm();
    CHECK(a.size() == b.size());
    double l1 = 0.0;
    for (std::size_t i = 0u; i < a.size() && i < b.size(); ++i) {
        l1 += std::fabs(a[i] - b[i]);
    }
    const double mean_l1 = l1 / static_cast<double>(a.size());
    CHECK(all_finite_nonnegative(a));
    CHECK(all_finite_nonnegative(b));
    /* 预先固定的阈值：照明切换必须改变 aerial image，不允许完全相同。 */
    CHECK(mean_l1 > 1e-4);
    std::printf("[sigma switch] contrast(0.3)=%.9f contrast(0.9)=%.9f "
                "mean L1=%.9f\n",
                contrast(a), contrast(b), mean_l1);
}

void test_defocus_nils() {
    EuvIlluminationParams illum;
    illum.shape = EuvIlluminationShape::Circle;
    illum.sigma = 0.7;
    EuvPupilParams focused;
    focused.defocus_nm = 0.0;
    EuvPupilParams defocused = focused;
    defocused.defocus_nm = 200.0; /* 教学量级离焦，位于 100-300 nm 区间 */

    const EuvAerialImage sharp(grating_mask(), illum, focused, unified_grid());
    const EuvAerialImage blurred(grating_mask(), illum, defocused, unified_grid());
    const double threshold = 0.3;
    const int row = 32;
    const double nils_sharp = sharp.nils(threshold, row);
    const double nils_blurred = blurred.nils(threshold, row);

    CHECK(nils_sharp > 0.0); /* 必须有穿越点，否则该红线无意义 */
    CHECK(nils_blurred > 0.0);
    CHECK(nils_blurred < nils_sharp); /* 严格小于，不放宽阈值 */
    CHECK(all_finite_nonnegative(sharp.intensity_nm()));
    CHECK(all_finite_nonnegative(blurred.intensity_nm()));
    std::printf("[redline #2] NILS(defocus=0)=%.9f NILS(defocus=200nm)=%.9f "
                "ratio=%.6f\n",
                nils_sharp, nils_blurred,
                nils_sharp > 0.0 ? nils_blurred / nils_sharp : 0.0);
}

void test_invalid_parameters() {
    EuvMaskParams mask = grating_mask();
    mask.pitch_nm = std::numeric_limits<double>::quiet_NaN();
    mask.cd_nm = -1.0;
    EuvIlluminationParams illum;
    illum.sigma = std::numeric_limits<double>::quiet_NaN();
    EuvPupilParams pupil;
    pupil.na = std::numeric_limits<double>::quiet_NaN();
    EuvImagingParams imaging;
    imaging.grid_width = 0;
    imaging.grid_height = 63;
    imaging.dose_scale = std::numeric_limits<double>::quiet_NaN();

    const EuvAerialImage image(mask, illum, pupil, imaging);
    const std::vector<double> values = image.intensity_nm();
    CHECK(image.width() == 1);
    CHECK(image.height() == 32);
    CHECK(values.size() == static_cast<std::size_t>(image.width() * image.height()));
    CHECK(all_finite_nonnegative(values));
    CHECK(near(image.nils(0.3, 0), 0.0, 1e-12));
    CHECK(near(image.nils(0.3, 999), 0.0, 1e-12));
    CHECK(near(image.nils(std::numeric_limits<double>::quiet_NaN(), 0), 0.0, 1e-12));
}

void test_metadata_json() {
    const EuvAerialImage image(grating_mask(), EuvIlluminationParams(),
                               EuvPupilParams(), unified_grid());
    const std::string text = image.metadata_json();
    bool parsed = false;
    try {
        const EuvJson json = EuvJson::parse(text);
        parsed = json.raw().is_array() && !json.raw().empty() &&
                 json.raw().front().is_object();
        if (parsed) {
            for (const auto& item : json.raw()) {
                parsed = parsed && item.contains("key") &&
                         item.contains("value") && item.contains("unit") &&
                         item.contains("source") &&
                         item.contains("fidelity_level") &&
                         item.contains("ref");
            }
        }
    } catch (const std::exception& error) {
        std::printf("metadata parse exception: %s\n", error.what());
        parsed = false;
    }
    CHECK(parsed);
    CHECK(text.find("scalar_hopkins_source_integration") != std::string::npos);
    CHECK(text.find(EuvConstants::fidelity_level) != std::string::npos);
    CHECK(text.find("非工程级") != std::string::npos);
}

}  // namespace

int main() {
    test_uniform_clear_mask();
    test_point_symmetry();
    test_near_coherent_fft_consistency();
    test_illumination_switch();
    test_defocus_nils();
    test_invalid_parameters();
    test_metadata_json();

    if (g_failures != 0) {
        std::printf("test_imaging FAILED: %d check(s)\n", g_failures);
        return 1;
    }
    std::printf("test_imaging ALL PASS\n");
    return 0;
}
