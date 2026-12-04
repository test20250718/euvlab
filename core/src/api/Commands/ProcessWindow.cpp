/*
 * PR2-07: Bossung process window extraction implementation.
 *
 * 精度话术硬约束（逐字）：教学级 L0 工艺窗口提取，非工程级；
 * 以下 DoF/EL 定义与插值算法是教学简化，不是工业标准。
 */

#include "ProcessWindow.h"

#include "Constants.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace {

/*
 * 线性细化一个容差区间的单侧边界。
 * inside[a] 为 true、outside[a-1] 为 false 时，在 dev 的两点之间找 dev=tolerance
 * 的位置；插值因子钳到 [0,1]（不外推，避免伪大窗口）。
 * 边界不可插值时退回到已知内侧格点坐标。
 */
double refine_boundary(double x_inside, double dev_inside,
                       double x_outside, double dev_outside,
                       double tolerance) {
    const double span = dev_outside - dev_inside;
    if (!(std::fabs(span) > 0.0) || !std::isfinite(span)) {
        return x_inside;
    }
    double fraction = (tolerance - dev_inside) / span;
    if (!std::isfinite(fraction)) {
        return x_inside;
    }
    fraction = std::min(1.0, std::max(0.0, fraction));
    return x_outside + fraction * (x_inside - x_outside);
}

/*
 * 扫描一条轴：返回所有连续合格区间中最大的插值宽度。
 * axis 是 x 坐标数组，dev 是与 axis 对齐的 |CD-target|，tolerance 为容差。
 */
double widest_run(const std::vector<double>& axis,
                  const std::vector<double>& dev, double tolerance) {
    double best = 0.0;
    const std::size_t n = axis.size();
    std::size_t i = 0u;
    while (i < n) {
        if (!(dev[i] <= tolerance)) {
            ++i;
            continue;
        }
        const std::size_t first = i;
        while (i + 1u < n && dev[i + 1u] <= tolerance) {
            ++i;
        }
        const std::size_t last = i;

        double left = axis[first];
        if (first > 0u) {
            left = refine_boundary(axis[first], dev[first],
                                   axis[first - 1u], dev[first - 1u],
                                   tolerance);
        }
        double right = axis[last];
        if (last + 1u < n) {
            right = refine_boundary(axis[last], dev[last],
                                    axis[last + 1u], dev[last + 1u],
                                    tolerance);
        }
        const double width = right - left;
        if (std::isfinite(width) && width > best) {
            best = width;
        }
        ++i;
    }
    return best;
}

/* 三点抛物线细化的偏移量（单位：格点），非法或退化时返回 0。 */
double parabolic_offset(double previous, double center, double next) {
    if (!std::isfinite(previous) || !std::isfinite(center) ||
        !std::isfinite(next)) {
        return 0.0;
    }
    const double denominator = previous - 2.0 * center + next;
    if (!(denominator > 0.0) || !std::isfinite(denominator)) {
        return 0.0;
    }
    double offset = 0.5 * (previous - next) / denominator;
    if (!std::isfinite(offset)) {
        return 0.0;
    }
    return std::min(0.5, std::max(-0.5, offset));
}

}  // namespace

EuvProcessWindowExtractor::EuvProcessWindowExtractor(
    const EuvSweepGrid& grid, double tolerance_nm)
    : grid_(grid) {
    target_cd_nm_ = std::isfinite(grid_.target_cd_nm) &&
                            grid_.target_cd_nm > 0.0
                        ? grid_.target_cd_nm
                        : 50.0;
    const double default_tolerance = 0.1 * target_cd_nm_;
    tolerance_nm_ = std::isfinite(tolerance_nm) && tolerance_nm > 0.0
                        ? tolerance_nm
                        : default_tolerance;
}

EuvProcessWindowResult EuvProcessWindowExtractor::extract(
    const EuvSweepResult& sweep) const {
    EuvProcessWindowResult result;
    if (!sweep.valid || sweep.dose_count <= 0 || sweep.defocus_count <= 0 ||
        sweep.cd_nm.size() < static_cast<std::size_t>(sweep.dose_count) *
                                 static_cast<std::size_t>(sweep.defocus_count) ||
        grid_.doses_mJ_cm2.size() < static_cast<std::size_t>(sweep.dose_count) ||
        grid_.defocus_nm.size() <
            static_cast<std::size_t>(sweep.defocus_count)) {
        return result;
    }
    for (double value : sweep.cd_nm) {
        if (!std::isfinite(value) || value < 0.0) {
            return result;
        }
    }
    for (std::size_t i = 0u; i < static_cast<std::size_t>(sweep.dose_count); ++i) {
        if (!std::isfinite(grid_.doses_mJ_cm2[i]) ||
            grid_.doses_mJ_cm2[i] <= 0.0) {
            return result;
        }
    }
    for (std::size_t i = 0u;
         i < static_cast<std::size_t>(sweep.defocus_count); ++i) {
        if (!std::isfinite(grid_.defocus_nm[i])) {
            return result;
        }
    }

    const std::size_t dose_count = static_cast<std::size_t>(sweep.dose_count);
    const std::size_t focus_count =
        static_cast<std::size_t>(sweep.defocus_count);

    /* dev: row-major，与 sweep.cd_nm 同尺寸。 */
    std::vector<double> dev(dose_count * focus_count, 0.0);
    std::size_t best_index = 0u;
    double best_dev = std::numeric_limits<double>::infinity();
    bool any_inside = false;
    for (std::size_t fi = 0u; fi < focus_count; ++fi) {
        for (std::size_t di = 0u; di < dose_count; ++di) {
            const std::size_t index = fi * dose_count + di;
            dev[index] = std::fabs(sweep.cd_nm[index] - target_cd_nm_);
            if (dev[index] <= tolerance_nm_) {
                any_inside = true;
            }
            /*
             * 并列最小（容差平台）时选更靠近网格中心的格点作 best：
             * 避免抛物线细化把平台边缘误判成偏心的单点最优。
             */
            const double center_distance =
                std::fabs(static_cast<double>(fi) -
                          0.5 * static_cast<double>(focus_count - 1u)) +
                std::fabs(static_cast<double>(di) -
                          0.5 * static_cast<double>(dose_count - 1u));
            const std::size_t best_fi = best_index / dose_count;
            const std::size_t best_di = best_index % dose_count;
            const double best_center_distance =
                std::fabs(static_cast<double>(best_fi) -
                          0.5 * static_cast<double>(focus_count - 1u)) +
                std::fabs(static_cast<double>(best_di) -
                          0.5 * static_cast<double>(dose_count - 1u));
            if (dev[index] < best_dev ||
                (dev[index] == best_dev &&
                 center_distance < best_center_distance)) {
                best_dev = dev[index];
                best_index = index;
            }
        }
    }
    if (!any_inside) {
        return result; /* 无合格格点：valid=false，其余 0 */
    }

    /* DoF：对每个 dose（列）沿 defocus 轴求最大连续合格区间宽度。 */
    double dof = 0.0;
    std::vector<double> column_dev(focus_count, 0.0);
    for (std::size_t di = 0u; di < dose_count; ++di) {
        for (std::size_t fi = 0u; fi < focus_count; ++fi) {
            column_dev[fi] = dev[fi * dose_count + di];
        }
        dof = std::max(dof, widest_run(grid_.defocus_nm, column_dev,
                                       tolerance_nm_));
    }

    /* EL：对每个 defocus（行）沿 dose 轴求最大连续合格区间宽度 / 中心 dose。 */
    double el = 0.0;
    std::vector<double> row_dev(dose_count, 0.0);
    for (std::size_t fi = 0u; fi < focus_count; ++fi) {
        for (std::size_t di = 0u; di < dose_count; ++di) {
            row_dev[di] = dev[fi * dose_count + di];
        }
        std::size_t i = 0u;
        while (i < dose_count) {
            if (!(row_dev[i] <= tolerance_nm_)) {
                ++i;
                continue;
            }
            const std::size_t first = i;
            while (i + 1u < dose_count && row_dev[i + 1u] <= tolerance_nm_) {
                ++i;
            }
            const std::size_t last = i;
            double left = grid_.doses_mJ_cm2[first];
            if (first > 0u) {
                left = refine_boundary(grid_.doses_mJ_cm2[first], row_dev[first],
                                       grid_.doses_mJ_cm2[first - 1u],
                                       row_dev[first - 1u], tolerance_nm_);
            }
            double right = grid_.doses_mJ_cm2[last];
            if (last + 1u < dose_count) {
                right = refine_boundary(grid_.doses_mJ_cm2[last], row_dev[last],
                                        grid_.doses_mJ_cm2[last + 1u],
                                        row_dev[last + 1u], tolerance_nm_);
            }
            const double center_dose = 0.5 * (left + right);
            const double width = right - left;
            if (center_dose > 0.0 && std::isfinite(width) && width > 0.0) {
                el = std::max(el, 100.0 * width / center_dose);
            }
            ++i;
        }
    }

    /* best 格点 + 相邻三点抛物线细化（教学简化，钳回网格范围）。 */
    const std::size_t best_fi = best_index / dose_count;
    const std::size_t best_di = best_index % dose_count;
    double best_focus = grid_.defocus_nm[best_fi];
    double best_dose = grid_.doses_mJ_cm2[best_di];
    if (best_fi > 0u && best_fi + 1u < focus_count) {
        const double offset = parabolic_offset(
            dev[(best_fi - 1u) * dose_count + best_di], dev[best_index],
            dev[(best_fi + 1u) * dose_count + best_di]);
        const double step = 0.5 * (grid_.defocus_nm[best_fi + 1u] -
                                   grid_.defocus_nm[best_fi - 1u]);
        best_focus += offset * step;
    }
    if (best_di > 0u && best_di + 1u < dose_count) {
        const double offset = parabolic_offset(dev[best_index - 1u],
                                               dev[best_index],
                                               dev[best_index + 1u]);
        const double step = 0.5 * (grid_.doses_mJ_cm2[best_di + 1u] -
                                   grid_.doses_mJ_cm2[best_di - 1u]);
        best_dose += offset * step;
    }
    best_focus = std::min(std::max(best_focus, grid_.defocus_nm.front()),
                          grid_.defocus_nm.back());
    best_dose = std::min(std::max(best_dose, grid_.doses_mJ_cm2.front()),
                         grid_.doses_mJ_cm2.back());

    result.dof_nm = std::isfinite(dof) && dof >= 0.0 ? dof : 0.0;
    result.el_percent = std::isfinite(el) && el >= 0.0 ? el : 0.0;
    result.best_focus = best_focus;
    result.best_dose = best_dose;
    result.valid = true;
    return result;
}

std::string EuvProcessWindowExtractor::to_csv(
    const EuvSweepResult& sweep) const {
    std::ostringstream out;
    out << std::setprecision(10);
    out << "# PR2-07 Bossung CSV; teaching-scale L0 / non-engineering-grade; "
           "fidelity_level=" << EuvConstants::fidelity_level << '\n';
    out << "# target_cd_nm=" << target_cd_nm_
        << "; tolerance_nm=+/-" << tolerance_nm_
        << "; cd unit=nm; columns=dose, rows=defocus; "
           "index=defocus*dose_count+dose\n";
    out << "defocus_nm";
    const int dose_count = sweep.valid ? sweep.dose_count : 0;
    for (int di = 0; di < dose_count; ++di) {
        out << ",dose_" << (di + 1);
    }
    const std::size_t needed = static_cast<std::size_t>(dose_count) *
                               static_cast<std::size_t>(sweep.defocus_count);
    const int focus_count = sweep.valid && sweep.defocus_count > 0 &&
                                    sweep.cd_nm.size() >= needed
                                ? sweep.defocus_count
                                : 0;
    for (int fi = 0; fi < focus_count; ++fi) {
        out << '\n';
        const double focus = static_cast<std::size_t>(fi) <
                                     grid_.defocus_nm.size()
                                 ? grid_.defocus_nm[static_cast<std::size_t>(fi)]
                                 : 0.0;
        out << focus;
        for (int di = 0; di < dose_count; ++di) {
            const std::size_t index =
                static_cast<std::size_t>(fi) * static_cast<std::size_t>(dose_count) +
                static_cast<std::size_t>(di);
            out << ',' << sweep.cd_nm[index];
        }
    }
    return out.str();
}
