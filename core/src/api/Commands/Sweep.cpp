/*
 * PR2-07: Bossung process window - dose/defocus sweep implementation.
 *
 * 精度话术硬约束（逐字）：教学级 L0 全链扫描，非工程级；不产出"真值/可流片"结论。
 * 每个格点独立可复现；不注册 CLI/euv_exec 命令（由架构师另行接入）。
 */

#include "Sweep.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace {

/*
 * 把 1D 光栅的透光区中心移到网格中心。薄掩模约定透光区为
 * x in [0, pitch-cd)，其中心 x_c = (pitch-cd)/2；成像网格中心对应 x=0，
 * 采样间距 dx = pitch/width，故循环平移像素数 shift = round(x_c/dx)。
 * 平移量只依赖掩模几何与网格间距，不依赖 dose/defocus，因此不会引入
 * 随扫描变量跳动的数值伪影；周期图样循环平移不改变亚像素 CD。
 */
int center_line_shift(const EuvMaskParams& mask, double dx_nm, int width) {
    if (!(dx_nm > 0.0) || !std::isfinite(dx_nm) || width <= 0) {
        return 0;
    }
    double pitch = std::isfinite(mask.pitch_nm) && mask.pitch_nm > 0.0
                       ? mask.pitch_nm
                       : 100.0;
    double cd = std::isfinite(mask.cd_nm) && mask.cd_nm > 0.0 &&
                        mask.cd_nm < pitch
                    ? mask.cd_nm
                    : 0.5 * pitch;
    const double center_x = 0.5 * (pitch - cd);
    const double raw = center_x / dx_nm;
    if (!std::isfinite(raw)) {
        return 0;
    }
    long long shifted = std::lround(raw);
    shifted %= static_cast<long long>(width);
    if (shifted < 0) {
        shifted += static_cast<long long>(width);
    }
    return static_cast<int>(shifted);
}

/* 提取整幅 aerial image 的中间行并做固定循环平移。 */
std::vector<double> centered_row(const std::vector<double>& intensity,
                                 int width, int height, int requested_row,
                                 int shift) {
    std::vector<double> row(static_cast<std::size_t>(width), 0.0);
    if (width <= 0 || height <= 0 || intensity.size() <
                                          static_cast<std::size_t>(width) *
                                              static_cast<std::size_t>(height)) {
        return row;
    }
    int row_index = std::min(std::max(requested_row, 0), height - 1);
    const std::size_t base = static_cast<std::size_t>(row_index) *
                             static_cast<std::size_t>(width);
    for (int x = 0; x < width; ++x) {
        const int source = (x + shift) % width;
        const double value = intensity[base + static_cast<std::size_t>(source)];
        row[static_cast<std::size_t>(x)] =
            std::isfinite(value) ? value : 0.0;
    }
    return row;
}

}  // namespace

EuvProcessSweep::EuvProcessSweep(const EuvMaskParams& mask,
                                 const EuvIlluminationParams& illumination,
                                 const EuvPupilParams& pupil,
                                 const EuvImagingParams& imaging)
    : mask_(mask), illumination_(illumination), pupil_(pupil),
      imaging_(imaging) {}

EuvProcessSweep::EuvProcessSweep(const EuvMaskParams& mask,
                                 const EuvIlluminationParams& illumination,
                                 const EuvPupilParams& pupil,
                                 const EuvImagingParams& imaging,
                                 const EuvSweepPhysicsParams& physics)
    : mask_(mask), illumination_(illumination), pupil_(pupil),
      imaging_(imaging), physics_(physics) {}

EuvSweepResult EuvProcessSweep::run(const EuvSweepGrid& grid) const {
    EuvSweepResult result;
    result.dose_count = static_cast<int>(grid.doses_mJ_cm2.size());
    result.defocus_count = static_cast<int>(grid.defocus_nm.size());

    /* 非法网格：空数组或含非有限值 -> valid=false，不产生伪 CD。 */
    if (result.dose_count <= 0 || result.defocus_count <= 0) {
        return result;
    }
    for (double dose : grid.doses_mJ_cm2) {
        if (!std::isfinite(dose)) {
            return result;
        }
    }
    for (double focus : grid.defocus_nm) {
        if (!std::isfinite(focus)) {
            return result;
        }
    }

    const std::size_t dose_count = static_cast<std::size_t>(result.dose_count);
    const std::size_t focus_count =
        static_cast<std::size_t>(result.defocus_count);
    if (dose_count > std::numeric_limits<std::size_t>::max() / focus_count) {
        return result; /* 尺寸溢出保护 */
    }
    result.cd_nm.assign(dose_count * focus_count, 0.0);

    const EuvDillExposure exposure(physics_.dill);
    const EuvPebDiffusion peb(physics_.peb);
    const EuvDevelopment development(physics_.develop);
    const EuvMetrics metrics(physics_.metrics);

    for (std::size_t fi = 0u; fi < focus_count; ++fi) {
        EuvPupilParams focus_pupil = pupil_;
        focus_pupil.defocus_nm = grid.defocus_nm[fi];
        const EuvAerialImage image(mask_, illumination_, focus_pupil, imaging_);
        const int width = image.width();
        const int height = image.height();
        const double dx_nm = image.dx_nm();
        const std::vector<double> intensity = image.intensity_nm();
        const int shift = center_line_shift(mask_, dx_nm, width);
        const std::vector<double> row =
            centered_row(intensity, width, height, grid.row, shift);

        if (width <= 0 || row.empty()) {
            continue; /* 该离焦行全部 CD=0，保持 row-major 尺寸不变 */
        }

        for (std::size_t di = 0u; di < dose_count; ++di) {
            EuvDillParams dose_params = physics_.dill;
            dose_params.dose_mJ_cm2 = grid.doses_mJ_cm2[di];
            const EuvDillExposure dose_exposure(dose_params);

            /* a/b) 曝光：当前 dose 下逐点酸代理量（row-major，width x 1）。 */
            std::vector<double> acid = dose_exposure.expose_grid(
                row, width, 1, physics_.exposure_depth_nm);

            /* c) PEB：1D 横向高斯扩散 + 一阶饱和反应。 */
            acid = peb.diffuse(acid, width, 1, dx_nm);

            /* d) 显影：剩余胶厚代理。 */
            const std::vector<double> thickness =
                development.develop_grid(acid, width, 1);

            /* e) CD：EuvMetrics 封装 PR2-04 的亚像素穿越定位。 */
            const double cd = metrics
                                  .cd_from_thickness(thickness, width, dx_nm,
                                                     physics_.resist_threshold)
                                  .value;
            result.cd_nm[fi * dose_count + di] =
                std::isfinite(cd) && cd >= 0.0 ? cd : 0.0;
        }
    }

    result.valid = true;
    return result;
}
