/*
 * PR0-03 session pool / command dispatch skeleton, extended by PR0-06 with the
 * unified EuvResult result JSON envelope. This translation unit implements the
 * frozen C ABI in core/include/euv/api.h; that header is unchanged.
 */

// Build the ABI implementation directly into the test executable: no import
// library is involved here, so the declarations must not be dllimport.
#define EUV_API_EXPORTS
#include <euv/api.h>

#include "Session.h"
#include "Json.h"
#include "Result.h"

#include "Constants.h"
#include "Imaging.h"

#include "Commands/ProcessWindow.h"
#include "Commands/Sweep.h"
#include "Develop.h"
#include "Faults.h"
#include "Metrology.h"
#include "Metrics.h"
#include "Peb.h"
#include "Resist.h"
#include "Timeline.h"
#include "DeviceSchema.h"
#include "DeviceLayout.h"
#include "DeviceRayTrace.h"
#include "DeviceTimeline.h"

#include "MeasurementCsv.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

const char kVersion[] = "0.1.0-pr0";
const char kEmpty[] = "";

using EuvCommandHandler = int32_t (*)(EuvSession&, const std::string&, std::string&);

struct EuvCommandEntry {
    const char* name;
    EuvCommandHandler handler;
};

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Deliberately minimal extraction of `"cmd":"name"`; real JSON parsing is PR0-04.
std::string extract_command(const char* json) {
    const std::string text(json);
    const std::string key("\"cmd\"");
    size_t pos = text.find(key);
    if (pos == std::string::npos) {
        return std::string();
    }
    pos += key.size();
    while (pos < text.size() && is_space(text[pos])) {
        ++pos;
    }
    if (pos >= text.size() || text[pos] != ':') {
        return std::string();
    }
    ++pos;
    while (pos < text.size() && is_space(text[pos])) {
        ++pos;
    }
    if (pos >= text.size() || text[pos] != '"') {
        return std::string();
    }
    ++pos;
    const size_t end = text.find('"', pos);
    if (end == std::string::npos) {
        return std::string();
    }
    return text.substr(pos, end - pos);
}

// PR0-06: build the failure JSON first, then read the error text back from
// that same JSON. euv_last_error() and the JSON "error" field are therefore
// identical by construction.
int32_t report_failure(EuvSession& session, int32_t code, const std::string& detail) {
    const std::string json = EuvResult::failure(code, detail);
    std::string message;
    if (!EuvResult::error_of(json, message)) {
        message = EuvResult::error_message(code);
    }
    session.set_last_result(json);
    session.set_last_error(message);
    return code;
}

int32_t command_version(EuvSession&, const std::string&, std::string& out_body) {
    out_body = "{\"version\":\"" + std::string(kVersion) + "\"}";
    return EUV_OK;
}

// PR1-09: the real (teaching-scale) imaging path replaces the PR0-07
// placeholder. Large sample arrays are never serialized into JSON (ADR-04);
// they are exposed through the euv_field("aerial", ...) snapshot instead.
std::string format_number(double value) {
    std::ostringstream stream;
    stream << std::setprecision(10) << (std::isfinite(value) ? value : 0.0);
    return stream.str();
}

/*
 * PR2-10: teaching-visible downstream defaults. PR2-07 established that the
 * bare physics defaults (Dill C=0.02, develop threshold=0.3, PEB
 * reaction_rate=1.0) never cross the Mack residual-thickness threshold and
 * would produce CD=0. Missing config fields therefore use this visible set.
 */
const char kTeachingNote[] = "teaching-scale / non-engineering-grade";
const char kLerTeachingNote[] = "LER from synthetic edge, teaching-scale";

/*
 * PR4-07 无数据模式：只判断标定数据可用性，不复用 fit_compare 的物理计算。
 * 文案固定，避免 UI/CLI 在缺数据时误把教学演示 CD 当成标定结论。
 */
const char kNoCalibrationNotice[] =
    "无标定数据；仅显示趋势；不输出绝对 CD 预测";
const char kCalibrationDataNotice[] =
    "已有标定数据，可用于实测与预测对比/拟合；仍为教学级 L0、非工程级，"
    "不作为工程级 CD 预测结论";
const char kNoDataTeachingNote[] =
    "教学级 L0 / 非工程级：calibration_status 只判断数据可用性，不执行物理计算；"
    "simulate 的教学演示结果不构成标定结论。";
constexpr double kTeachingDillC = 0.5;
constexpr double kTeachingDevelopThreshold = 0.7;
constexpr double kTeachingPebReactionRate = 0.02;
constexpr double kDefaultDose = 30.0;
constexpr double kDefaultTargetCd = 50.0;
constexpr double kDefaultNilsThreshold = 0.3;
constexpr int kDefaultSweepRow = 32;
constexpr std::uint32_t kDefaultLerSeed = 12345u;

struct EuvCoreConfig {
    EuvMaskParams mask;
    EuvIlluminationParams illumination;
    EuvPupilParams pupil;
    EuvImagingParams imaging;
    EuvSweepPhysicsParams physics;
    double dose = kDefaultDose;
    double target_cd_nm = kDefaultTargetCd;
    double nils_threshold = kDefaultNilsThreshold;
    EuvMetrologyParams metrology;
    int row = kDefaultSweepRow;
};

EuvCoreConfig parse_core_config(const EuvJson& config) {
    EuvCoreConfig core;

    const EuvJson mask_config = config.at("mask");
    core.mask.pitch_nm = mask_config.get_double(
        "pitch_nm", mask_config.get_double("pitch", core.mask.pitch_nm));
    core.mask.cd_nm = mask_config.get_double(
        "cd_nm", mask_config.get_double("cd", core.mask.cd_nm));

    const EuvJson source_config = config.at("source");
    const std::string shape = source_config.get_string("shape", "circle");
    if (shape == "annulus") {
        core.illumination.shape = EuvIlluminationShape::Annulus;
    } else if (shape == "dipole") {
        core.illumination.shape = EuvIlluminationShape::Dipole;
    } else {
        core.illumination.shape = EuvIlluminationShape::Circle;
    }
    core.illumination.sigma =
        source_config.get_double("sigma", core.illumination.sigma);
    const double dose = source_config.get_double("dose", kDefaultDose);
    core.dose = std::isfinite(dose) && dose > 0.0 ? dose : kDefaultDose;

    const EuvJson optics_config = config.at("optics");
    core.pupil.na = optics_config.get_double("na", core.pupil.na);
    core.pupil.defocus_nm = optics_config.get_double(
        "defocus_nm",
        optics_config.get_double("defocus", core.pupil.defocus_nm));

    const EuvJson resist = config.at("resist");
    const EuvJson dill = resist.at("dill");
    core.physics.dill.A = dill.get_double("a", core.physics.dill.A);
    core.physics.dill.B = dill.get_double("b", core.physics.dill.B);
    const double dill_c = dill.get_double("c", kTeachingDillC);
    core.physics.dill.C = std::isfinite(dill_c) && dill_c > 0.0
                              ? dill_c
                              : kTeachingDillC;
    core.physics.dill.thickness_nm =
        dill.get_double("thickness_nm", core.physics.dill.thickness_nm);

    const EuvJson peb = resist.at("peb");
    const double diffusion_nm =
        peb.get_double("diffusion_nm", core.physics.peb.diffusion_nm);
    core.physics.peb.diffusion_nm = std::isfinite(diffusion_nm) &&
                                            diffusion_nm >= 0.0
                                        ? diffusion_nm
                                        : core.physics.peb.diffusion_nm;
    const double reaction_rate =
        peb.get_double("reaction_rate", kTeachingPebReactionRate);
    core.physics.peb.reaction_rate = std::isfinite(reaction_rate) &&
                                             reaction_rate >= 0.0
                                         ? reaction_rate
                                         : kTeachingPebReactionRate;
    core.physics.peb.dt = peb.get_double("dt", core.physics.peb.dt);

    const EuvJson develop = resist.at("develop");
    const double threshold =
        develop.get_double("threshold", kTeachingDevelopThreshold);
    const double safe_threshold =
        std::isfinite(threshold) && threshold > 0.0 && threshold <= 1.0
            ? threshold
            : kTeachingDevelopThreshold;
    core.physics.develop.threshold = safe_threshold;
    core.physics.resist_threshold = safe_threshold;
    core.physics.develop.mack_n =
        develop.get_double("mack_n", core.physics.develop.mack_n);
    core.physics.develop.mack_m =
        develop.get_double("mack_m", core.physics.develop.mack_m);
    core.physics.develop.develop_time =
        develop.get_double("develop_time", core.physics.develop.develop_time);

    const EuvJson metrology = config.at("metrology");
    const EuvJson cd_config = metrology.at("cd");
    const double target = metrology.get_double(
        "target_cd_nm", cd_config.get_double("target_nm", kDefaultTargetCd));
    core.target_cd_nm =
        std::isfinite(target) && target > 0.0 ? target : kDefaultTargetCd;
    core.physics.metrics.target_cd_nm = core.target_cd_nm;

    const double nils_threshold =
        metrology.at("nils").get_double("threshold", kDefaultNilsThreshold);
    core.nils_threshold = std::isfinite(nils_threshold) &&
                                  nils_threshold > 0.0 &&
                                  nils_threshold < 1.0
                              ? nils_threshold
                              : kDefaultNilsThreshold;

    const EuvJson ler_config = metrology.at("ler");
    const int seed = ler_config.get_int(
        "seed", resist.at("shot_noise").get_int(
                    "seed", static_cast<int>(kDefaultLerSeed)));
    core.metrology.seed = static_cast<std::uint32_t>(seed);
    const double edge_sample =
        ler_config.get_double("edge_sample_nm", core.metrology.edge_sample_nm);
    core.metrology.edge_sample_nm =
        std::isfinite(edge_sample) && edge_sample > 0.0
            ? edge_sample
            : core.metrology.edge_sample_nm;
    const double correlation =
        ler_config.get_double("correlation_length_nm",
                              core.metrology.correlation_length_nm);
    core.metrology.correlation_length_nm =
        std::isfinite(correlation) && correlation > 0.0
            ? correlation
            : core.metrology.correlation_length_nm;
    const double amplitude =
        ler_config.get_double("amplitude_nm", core.metrology.ler_amplitude_nm);
    core.metrology.ler_amplitude_nm =
        std::isfinite(amplitude) && amplitude >= 0.0
            ? amplitude
            : core.metrology.ler_amplitude_nm;

    return core;
}

/* 与 PR2-07 扫描链一致：把透光区中心搬到网格中心，使 CD 提取锚点稳定。 */
int center_line_shift(const EuvMaskParams& mask, double dx_nm, int width) {
    if (!(dx_nm > 0.0) || !std::isfinite(dx_nm) || width <= 0) {
        return 0;
    }
    const double pitch = std::isfinite(mask.pitch_nm) && mask.pitch_nm > 0.0
                             ? mask.pitch_nm
                             : 100.0;
    const double cd = std::isfinite(mask.cd_nm) && mask.cd_nm > 0.0 &&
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

std::vector<double> centered_row(const std::vector<double>& intensity,
                                 int width, int height, int requested_row,
                                 int shift) {
    std::vector<double> row(static_cast<std::size_t>(width), 0.0);
    if (width <= 0 || height <= 0 ||
        intensity.size() <
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
        return row;
    }
    const int row_index = std::min(std::max(requested_row, 0), height - 1);
    const std::size_t base =
        static_cast<std::size_t>(row_index) * static_cast<std::size_t>(width);
    for (int x = 0; x < width; ++x) {
        const int source = (x + shift) % width;
        const double value =
            intensity[base + static_cast<std::size_t>(source)];
        row[static_cast<std::size_t>(x)] =
            std::isfinite(value) ? value : 0.0;
    }
    return row;
}

std::string json_string(const std::string& value) {
    try {
        return nlohmann::json(value).dump();
    } catch (...) {
        return "\"\"";
    }
}

std::vector<double> linspace(double from, double to, int steps) {
    std::vector<double> values;
    if (steps <= 0) {
        return values;
    }
    values.reserve(static_cast<std::size_t>(steps));
    if (steps == 1) {
        values.push_back(from);
        return values;
    }
    const double step = (to - from) / static_cast<double>(steps - 1);
    for (int i = 0; i < steps - 1; ++i) {
        values.push_back(from + step * static_cast<double>(i));
    }
    values.push_back(to); /* 终点逐字锁定，避免浮点累加漂移。 */
    return values;
}

/*
 * PR4-02: 实测 vs 预测教学对比。
 *
 * 设计要点：
 *   - 每个 defocus 组先取自身实测 dose 的 min..max；所有分组的 min/max 再取并集，
 *     生成唯一的 11 点剂量网格。这样 euv_field("fit_compare") 的 row0 只有一条
 *     剂量轴，所有离焦组的实测行与预测行都按同一 x 坐标对齐。
 *   - field 行 1..G 是实测 CD 落到最近剂量格点后的值；没有对应实测点的格点写 NaN。
 *     NaN 表示"该剂量格点无实测点"，UI 必须跳过非有限值，不能当成 0 来画。
 *   - 预测行由 EuvProcessSweep 逐组、逐格点重算，任一格点非有限或 <=0 即发散。
 */
constexpr int kFitCompareWidth = 11;

struct EuvFitCompareGroup {
    double defocus_nm = 0.0;
    std::vector<EuvMeasurementPoint> points;
    std::vector<double> measured_cd;
    std::vector<double> predicted_cd;
};

int nearest_dose_index(const std::vector<double>& doses, double dose) {
    int best = 0;
    double best_distance = std::numeric_limits<double>::infinity();
    for (int i = 0; i < static_cast<int>(doses.size()); ++i) {
        const double distance = std::fabs(dose - doses[i]);
        if (distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    return best;
}

int32_t command_fit_compare(EuvSession& session, const std::string& request,
                            std::string& out_body) {
    EuvJson document;
    if (!EuvJson::try_parse(request, document)) {
        session.set_last_error("fit_compare: malformed request JSON");
        return EUV_ERR_INVALID_ARG;
    }
    const EuvJson config = document.at("config");
    if (config.is_null()) {
        session.set_last_error("fit_compare: missing config object");
        return EUV_ERR_INVALID_ARG;
    }
    const std::string measurements = document.get_string("measurements", "");
    if (measurements.empty()) {
        session.set_last_error("fit_compare: measurements is empty; paste PR4-01 CSV text");
        return EUV_ERR_INVALID_ARG;
    }

    EuvMeasurementSet measurement_set;
    std::string csv_error;
    if (!EuvMeasurementCsv::parse(measurements, measurement_set, &csv_error)) {
        session.set_last_error("fit_compare: invalid measurements CSV: " + csv_error);
        return EUV_ERR_INVALID_ARG;
    }
    if (measurement_set.points.empty()) {
        session.set_last_error("fit_compare: measurements CSV has no data rows");
        return EUV_ERR_INVALID_ARG;
    }

    std::map<double, std::vector<EuvMeasurementPoint>> grouped;
    for (const EuvMeasurementPoint& point : measurement_set.points) {
        if (!std::isfinite(point.defocus_nm) ||
            !std::isfinite(point.dose_mJ_cm2) ||
            !std::isfinite(point.cd_nm) ||
            !std::isfinite(point.cd_sigma_nm)) {
            session.set_last_error(
                "fit_compare: measurement contains a non-finite value");
            return EUV_ERR_INVALID_ARG;
        }
        grouped[point.defocus_nm].push_back(point);
    }
    if (grouped.empty() || grouped.size() > 256u) {
        session.set_last_error("fit_compare: defocus group count out of range [1,256]");
        return EUV_ERR_INVALID_ARG;
    }

    double global_min = std::numeric_limits<double>::infinity();
    double global_max = -std::numeric_limits<double>::infinity();
    for (const auto& entry : grouped) {
        if (entry.second.empty()) {
            session.set_last_error("fit_compare: empty defocus group");
            return EUV_ERR_INVALID_ARG;
        }
        double group_min = std::numeric_limits<double>::infinity();
        double group_max = -std::numeric_limits<double>::infinity();
        for (const EuvMeasurementPoint& point : entry.second) {
            group_min = std::min(group_min, point.dose_mJ_cm2);
            group_max = std::max(group_max, point.dose_mJ_cm2);
        }
        if (!std::isfinite(group_min) || !std::isfinite(group_max) ||
            !(group_max > group_min)) {
            session.set_last_error(
                "fit_compare: each defocus group needs at least two distinct doses");
            return EUV_ERR_INVALID_ARG;
        }
        global_min = std::min(global_min, group_min);
        global_max = std::max(global_max, group_max);
    }
    const double dose_step =
        (global_max - global_min) / static_cast<double>(kFitCompareWidth - 1);
    if (!std::isfinite(dose_step) || !(dose_step > 0.0)) {
        session.set_last_error("fit_compare: cannot build a positive dose step");
        return EUV_ERR_INVALID_ARG;
    }
    const std::vector<double> doses =
        linspace(global_min, global_max, kFitCompareWidth);

    const EuvCoreConfig core = parse_core_config(config);
    std::vector<EuvFitCompareGroup> groups;
    groups.reserve(grouped.size());

    for (const auto& entry : grouped) {
        EuvFitCompareGroup group;
        group.defocus_nm = entry.first;
        group.points = entry.second;
        std::sort(group.points.begin(), group.points.end(),
                  [](const EuvMeasurementPoint& a, const EuvMeasurementPoint& b) {
                      if (a.dose_mJ_cm2 != b.dose_mJ_cm2) {
                          return a.dose_mJ_cm2 < b.dose_mJ_cm2;
                      }
                      if (a.cd_nm != b.cd_nm) {
                          return a.cd_nm < b.cd_nm;
                      }
                      return a.source < b.source;
                  });

        group.measured_cd.assign(kFitCompareWidth,
                                 std::numeric_limits<double>::quiet_NaN());
        std::vector<double> best_distance(
            kFitCompareWidth, std::numeric_limits<double>::infinity());
        for (const EuvMeasurementPoint& point : group.points) {
            const int index = nearest_dose_index(doses, point.dose_mJ_cm2);
            const double distance = std::fabs(point.dose_mJ_cm2 - doses[index]);
            if (distance < best_distance[index]) {
                best_distance[index] = distance;
                group.measured_cd[index] = point.cd_nm;
            }
        }

        EuvPupilParams pupil = core.pupil;
        pupil.defocus_nm = group.defocus_nm;
        EuvSweepGrid grid;
        grid.doses_mJ_cm2 = doses;
        grid.defocus_nm.assign(1, group.defocus_nm);
        grid.target_cd_nm = core.target_cd_nm;
        grid.row = core.row;

        const EuvProcessSweep sweep(core.mask, core.illumination, pupil,
                                    core.imaging, core.physics);
        const EuvSweepResult result = sweep.run(grid);
        if (!result.valid ||
            result.cd_nm.size() != static_cast<std::size_t>(kFitCompareWidth)) {
            session.set_last_error(
                "fit_compare: physics grid did not produce an 11-point CD row");
            return EUV_ERR_DIVERGENCE;
        }
        group.predicted_cd.assign(result.cd_nm.begin(), result.cd_nm.end());
        for (double cd : group.predicted_cd) {
            if (!std::isfinite(cd) || !(cd > 0.0)) {
                session.set_last_error(
                    "fit_compare: non-finite or non-positive predicted CD");
                return EUV_ERR_DIVERGENCE;
            }
        }
        groups.push_back(group);
    }

    // row-major: row0 剂量轴；row1..G 实测行；rowG+1..2G 预测行。
    std::vector<double> field;
    field.reserve(static_cast<std::size_t>(kFitCompareWidth) *
                  (1u + 2u * groups.size()));
    field.insert(field.end(), doses.begin(), doses.end());
    for (const EuvFitCompareGroup& group : groups) {
        field.insert(field.end(), group.measured_cd.begin(),
                     group.measured_cd.end());
    }
    for (const EuvFitCompareGroup& group : groups) {
        field.insert(field.end(), group.predicted_cd.begin(),
                     group.predicted_cd.end());
    }
    const int field_height = 1 + 2 * static_cast<int>(groups.size());
    session.field_store().store("fit_compare", field, kFitCompareWidth,
                                field_height, dose_step, 1.0);

    std::ostringstream body;
    body << "{\"status\":\"ok\""
         << ",\"fidelity_level\":\"" << EuvConstants::fidelity_level << "\""
         << ",\"axis\":\"dose\""
         << ",\"field_name\":\"fit_compare\""
         << ",\"field_width\":" << kFitCompareWidth
         << ",\"field_height\":" << field_height
         << ",\"field_dx\":" << format_number(dose_step)
         << ",\"field_dy\":1"
         << ",\"focus_groups\":[";
    for (std::size_t g = 0u; g < groups.size(); ++g) {
        if (g > 0u) {
            body << ',';
        }
        const EuvFitCompareGroup& group = groups[g];
        body << "{\"defocus_nm\":" << format_number(group.defocus_nm)
             << ",\"measured\":[";
        for (std::size_t i = 0u; i < group.points.size(); ++i) {
            if (i > 0u) {
                body << ',';
            }
            const EuvMeasurementPoint& point = group.points[i];
            body << "{\"dose\":" << format_number(point.dose_mJ_cm2)
                 << ",\"cd\":" << format_number(point.cd_nm)
                 << ",\"sigma\":" << format_number(point.cd_sigma_nm)
                 << ",\"count\":" << point.sample_count
                 << ",\"source\":" << json_string(point.source) << '}';
        }
        body << "],\"predicted\":[";
        for (int i = 0; i < kFitCompareWidth; ++i) {
            if (i > 0) {
                body << ',';
            }
            body << "{\"dose\":" << format_number(doses[i])
                 << ",\"cd\":" << format_number(group.predicted_cd[i]) << '}';
        }
        body << "]}";
    }
    body << "],\"notes\":[" << json_string(kTeachingNote) << ","
         << json_string("fit_compare: all defocus groups share one dose grid "
                        "(union of per-group dose min..max), so field row0 is "
                        "the only x axis")
         << "," << json_string("fit_compare: measured grid cells use the "
                               "nearest dose sample; NaN means no measurement "
                               "at that cell; UI must skip non-finite values")
         << "," << json_string("fit_compare: measurement source is "
                               "caller-provided and is not asserted as real "
                               "tool data")
         << "]}";
    out_body = body.str();
    return EUV_OK;
}

/*
 * PR4-07: 数据可用性探测。只做 CSV 结构校验与计数，绝不进入 EuvProcessSweep
 * 或其它物理路径；因此无数据时不存在"顺手算出 CD"的可能。
 * absolute_cd_prediction 恒为 JSON null：本命令从不给出绝对 CD 数值。
 */
std::string calibration_status_body(const std::string& status,
                                    const std::string& notice,
                                    std::size_t measurement_count,
                                    bool has_measurements) {
    std::ostringstream body;
    body << "{\"status\":" << json_string(status)
         << ",\"fidelity_level\":\"" << EuvConstants::fidelity_level << "\""
         << ",\"notice\":" << json_string(notice)
         << ",\"allowed\":[\"trend\",\"sensitivity\",\"shape\"";
    if (has_measurements) {
        body << ",\"comparison\",\"fit\"";
    }
    body << "]"
         << ",\"absolute_cd_prediction\":null";
    if (has_measurements) {
        body << ",\"measurement_count\":" << measurement_count;
    }
    body << ",\"notes\":[" << json_string(kTeachingNote) << ","
         << json_string(kNoDataTeachingNote) << "]}";
    return body.str();
}

int32_t command_calibration_status(EuvSession& session,
                                   const std::string& request,
                                   std::string& out_body) {
    EuvJson document;
    if (!EuvJson::try_parse(request, document)) {
        session.set_last_error("calibration_status: malformed request JSON");
        return EUV_ERR_INVALID_ARG;
    }
    const nlohmann::json& root = document.raw();
    if (!root.is_object()) {
        session.set_last_error("calibration_status: request JSON must be an object");
        return EUV_ERR_INVALID_ARG;
    }

    // 契约只把"字段缺失 / 空字符串"视为无数据；数字、null、数组等类型必须报错，
    // 否则 EuvJson::get_string 的类型回退会把非法请求静默降级成 trend_only。
    const auto measurements_it = root.find("measurements");
    if (measurements_it == root.end() ||
        (measurements_it->is_string() &&
         measurements_it->get<std::string>().empty())) {
        out_body = calibration_status_body("trend_only", kNoCalibrationNotice,
                                           0u, false);
        return EUV_OK;
    }
    if (!measurements_it->is_string()) {
        session.set_last_error(
            "calibration_status: measurements must be a JSON string");
        return EUV_ERR_INVALID_ARG;
    }
    const std::string measurements = measurements_it->get<std::string>();

    EuvMeasurementSet measurement_set;
    std::string csv_error;
    if (!EuvMeasurementCsv::parse(measurements, measurement_set, &csv_error)) {
        session.set_last_error("calibration_status: invalid measurements CSV: " +
                               csv_error);
        return EUV_ERR_INVALID_ARG;
    }
    if (measurement_set.points.empty()) {
        session.set_last_error(
            "calibration_status: invalid measurements CSV: 没有数据行");
        return EUV_ERR_INVALID_ARG;
    }

    out_body = calibration_status_body(
        "calibration_data_available", kCalibrationDataNotice,
        measurement_set.points.size(), true);
    return EUV_OK;
}

int32_t command_simulate(EuvSession& session, const std::string& request,
                         std::string& out_body) {
    EuvJson document;
    if (!EuvJson::try_parse(request, document)) {
        session.set_last_error("simulate: malformed request JSON");
        return EUV_ERR_INVALID_ARG;
    }
    const EuvJson config = document.at("config");
    if (config.is_null()) {
        session.set_last_error("simulate: missing config object");
        return EUV_ERR_INVALID_ARG;
    }

    const EuvCoreConfig core = parse_core_config(config);
    const EuvAerialImage image(core.mask, core.illumination, core.pupil,
                               core.imaging);
    const std::vector<double> aerial = image.intensity_nm();
    const int width = image.width();
    const int height = image.height();
    const double dx_nm = image.dx_nm();
    // 1D pattern: the y spacing equals the x spacing.
    session.field_store().store("aerial", aerial, width, height, dx_nm, dx_nm);

    double minimum = 0.0;
    double maximum = 0.0;
    double total = 0.0;
    if (!aerial.empty()) {
        minimum = aerial[0];
        maximum = aerial[0];
        for (double value : aerial) {
            const double safe = std::isfinite(value) ? value : 0.0;
            if (safe < minimum) {
                minimum = safe;
            }
            if (safe > maximum) {
                maximum = safe;
            }
            total += safe;
        }
    }
    const double mean = aerial.empty()
                            ? 0.0
                            : total / static_cast<double>(aerial.size());

    const int row_index = height > 0 ? height / 2 : 0;
    const std::vector<double> aerial_row =
        centered_row(aerial, width, height, row_index,
                     center_line_shift(core.mask, dx_nm, width));

    EuvDillParams dose_params = core.physics.dill;
    dose_params.dose_mJ_cm2 = core.dose;
    const EuvDillExposure exposure(dose_params);
    std::vector<double> acid = exposure.expose_grid(
        aerial_row, width, 1, core.physics.exposure_depth_nm);
    const EuvPebDiffusion peb(core.physics.peb);
    acid = peb.diffuse(acid, width, 1, dx_nm);
    const EuvDevelopment development(core.physics.develop);
    const std::vector<double> thickness =
        development.develop_grid(acid, width, 1);
    // 教学级 L0、非工程级：导出剩余胶厚与中心行 aerial 快照，供 UI 绘制胶轮廓并逐行对齐 CD。
    session.field_store().store("resist", thickness, width, 1, dx_nm, dx_nm);
    session.field_store().store("aerial_row", aerial_row, width, 1, dx_nm, dx_nm);

    const EuvMetrics metrics(core.physics.metrics);
    const std::vector<EuvMetricValue> values = metrics.all_from_profiles(
        aerial_row, thickness, width, dx_nm, core.nils_threshold,
        core.physics.resist_threshold);
    double nils = 0.0;
    double cd = 0.0;
    double epe = 0.0;
    for (const EuvMetricValue& value : values) {
        if (value.name == "NILS") {
            nils = value.value;
        } else if (value.name == "CD") {
            cd = value.value;
        } else if (value.name == "EPE") {
            epe = value.value;
        }
    }

    const EuvLineEdgeRoughness ler(core.metrology);
    const std::vector<double> edge = ler.synthetic_edge(256, core.dose);
    const EuvLineEdgeRoughness::LerStats ler_stats =
        ler.measure(edge, core.metrology.edge_sample_nm);
    const double ler_3sigma = ler_stats.ler_3sigma_nm;

    std::ostringstream body;
    body << "{\"status\":\"ok\""
         << ",\"fidelity_level\":\"" << EuvConstants::fidelity_level << "\""
         << ",\"width\":" << width
         << ",\"height\":" << height
         << ",\"dx_nm\":" << format_number(dx_nm)
         << ",\"aerial\":{\"min\":" << format_number(minimum)
         << ",\"max\":" << format_number(maximum)
         << ",\"mean\":" << format_number(mean) << "}"
         << ",\"metrics\":{\"cd_nm\":" << format_number(cd)
         << ",\"nils\":" << format_number(nils)
         << ",\"epe_nm\":" << format_number(epe)
         << ",\"ler_3sigma_nm\":" << format_number(ler_3sigma) << "}"
         << ",\"notes\":[" << json_string(kTeachingNote) << ","
         << json_string("thin-mask approximation at 13.5 nm EUV: absorber "
                        "phase and 3D mask effects are ignored; aerial "
                        "image, resist contour and CD/EPE/LER are taught "
                        "together, non-engineering-grade")
         << "," << json_string(kLerTeachingNote)
         << "]}";
    out_body = body.str();
    return EUV_OK;
}

int32_t command_sweep(EuvSession& session, const std::string& request,
                      std::string& out_body) {
    EuvJson document;
    if (!EuvJson::try_parse(request, document)) {
        session.set_last_error("sweep: malformed request JSON");
        return EUV_ERR_INVALID_ARG;
    }
    const EuvJson config = document.at("config");
    if (config.is_null()) {
        session.set_last_error("sweep: missing config object");
        return EUV_ERR_INVALID_ARG;
    }

    const std::string axis = document.get_string("axis", "dose");
    if (axis != "dose" && axis != "focus") {
        session.set_last_error("sweep: axis must be dose or focus");
        return EUV_ERR_INVALID_ARG;
    }
    const double default_from = axis == "dose" ? 24.0 : -100.0;
    const double default_to = axis == "dose" ? 36.0 : 100.0;
    const double from = document.get_double("from", default_from);
    const double to = document.get_double("to", default_to);
    const int steps = document.get_int("steps", 5);
    if (!std::isfinite(from) || !std::isfinite(to) || !(to > from) ||
        steps < 1 || steps > 11) {
        session.set_last_error(
            "sweep: require finite from<to and steps in [1,11]");
        return EUV_ERR_INVALID_ARG;
    }

    const EuvCoreConfig core = parse_core_config(config);
    EuvSweepGrid grid;
    if (axis == "dose") {
        grid.doses_mJ_cm2 = linspace(from, to, steps);
        grid.defocus_nm.assign(1, core.pupil.defocus_nm);
    } else {
        grid.doses_mJ_cm2.assign(1, core.dose);
        grid.defocus_nm = linspace(from, to, steps);
    }
    grid.target_cd_nm = core.target_cd_nm;
    grid.row = core.row;

    const EuvProcessSweep sweep(core.mask, core.illumination, core.pupil,
                                core.imaging, core.physics);
    const EuvSweepResult result = sweep.run(grid);
    if (!result.valid || result.cd_nm.size() != static_cast<std::size_t>(steps)) {
        session.set_last_error("sweep: physics grid did not produce a CD row");
        return EUV_ERR_DIVERGENCE;
    }

    std::ostringstream body;
    body << "{\"status\":\"ok\""
         << ",\"fidelity_level\":\"" << EuvConstants::fidelity_level << "\""
         << ",\"axis\":" << json_string(axis)
         << ",\"steps\":" << steps
         << ",\"cd_nm\":[";
    for (std::size_t i = 0u; i < result.cd_nm.size(); ++i) {
        if (i > 0u) {
            body << ',';
        }
        body << format_number(result.cd_nm[i]);
    }
    body << "],\"notes\":[" << json_string(kTeachingNote) << ","
         << json_string("dose/defocus grid uses teaching-visible resist "
                        "defaults; non-engineering-grade")
         << "]}";
    out_body = body.str();
    return EUV_OK;
}

int32_t command_process_window(EuvSession& session,
                               const std::string& request,
                               std::string& out_body) {
    EuvJson document;
    if (!EuvJson::try_parse(request, document)) {
        session.set_last_error("process_window: malformed request JSON");
        return EUV_ERR_INVALID_ARG;
    }
    const EuvJson config = document.at("config");
    if (config.is_null()) {
        session.set_last_error("process_window: missing config object");
        return EUV_ERR_INVALID_ARG;
    }

    const EuvCoreConfig core = parse_core_config(config);
    EuvSweepGrid grid;
    grid.doses_mJ_cm2.assign({24.0, 27.0, 30.0, 33.0, 36.0});
    grid.defocus_nm.assign({-100.0, -50.0, 0.0, 50.0, 100.0});
    grid.target_cd_nm = core.target_cd_nm;
    grid.row = core.row;

    const EuvProcessSweep sweep(core.mask, core.illumination, core.pupil,
                                core.imaging, core.physics);
    const EuvSweepResult cd_grid = sweep.run(grid);
    const EuvProcessWindowExtractor extractor(grid);
    const EuvProcessWindowResult window = extractor.extract(cd_grid);
    if (!window.valid || !cd_grid.valid) {
        session.set_last_error(
            "process_window: no teaching-window point within tolerance");
        return EUV_ERR_DIVERGENCE;
    }
    const std::string csv = extractor.to_csv(cd_grid);
    if (csv.empty()) {
        session.set_last_error("process_window: Bossung CSV is empty");
        return EUV_ERR_DIVERGENCE;
    }

    std::ostringstream body;
    body << "{\"status\":\"ok\""
         << ",\"fidelity_level\":\"" << EuvConstants::fidelity_level << "\""
         << ",\"dof_nm\":" << format_number(window.dof_nm)
         << ",\"el_percent\":" << format_number(window.el_percent)
         << ",\"best_dose\":" << format_number(window.best_dose)
         << ",\"best_focus\":" << format_number(window.best_focus)
         << ",\"csv\":" << json_string(csv)
         << ",\"notes\":[" << json_string(kTeachingNote) << ","
         << json_string("Bossung CSV: fixed teaching grid dose "
                        "{24,27,30,33,36}, defocus "
                        "{-100,-50,0,50,100}; non-engineering-grade")
         << "]}";
    out_body = body.str();
    return EUV_OK;
}

/*
 * PR5-06: `scenario` is the PR5 command already listed in 实现规划-v0.1.md §3.3.
 * It activates that JSON protocol only; the frozen C ABI and EuvField are
 * unchanged, and no field snapshot is exported. All numbers below are
 * teaching-assumption (source="assumption") model outputs, not engineering
 * truth; tu is an abstract teaching time unit, not physical seconds.
 */
const char kScenarioTeachingNote[] =
    "教学级 L0 / 非工程级：scenario 故障与时间轴回放均为教学假设"
    "（source=assumption）模型；tu 不绑定物理秒；不声明物理精度等级，"
    "不作为工程判断依据。";

/*
 * 回放是 UI 面板驱动的教学演示：样本数与 JSON 结果都留在界面可承受范围内。
 * 单纯按 size_t 上限接受 sample_count 会让恶意/误输入触发巨量 reserve，
 * 因此命令层显式封顶；PR5-05 的 Faults 模块本身不设这个 UI 回放上限。
 */
constexpr std::size_t kMaxScenarioSamples = 4096u;

std::string json_number17(double value) {
    std::ostringstream stream;
    stream << std::setprecision(17) << (std::isfinite(value) ? value : 0.0);
    return stream.str();
}

/* Strict field readers: absent fields keep the EuvFaultConfig default; a
 * present field with the wrong JSON type, a negative integer or a non-finite
 * number is an error instead of a silent fallback. */
bool scenario_uint_field(const nlohmann::json& config, const char* key,
                         std::uint64_t max_value, std::uint64_t& out,
                         std::string& error) {
    const auto found = config.find(key);
    if (found == config.end()) {
        return true;
    }
    if (!found->is_number_integer() || found->is_number_float()) {
        error = std::string("scenario: config.") + key +
                " must be a JSON integer";
        return false;
    }
    std::uint64_t value = 0u;
    if (found->is_number_unsigned()) {
        value = found->get<std::uint64_t>();
    } else {
        const std::int64_t signed_value = found->get<std::int64_t>();
        if (signed_value < 0) {
            error = std::string("scenario: config.") + key +
                    " must be a non-negative integer";
            return false;
        }
        value = static_cast<std::uint64_t>(signed_value);
    }
    if (value > max_value) {
        error = std::string("scenario: config.") + key + " is out of range";
        return false;
    }
    out = value;
    return true;
}

bool scenario_double_field(const nlohmann::json& config, const char* key,
                           double& out, std::string& error) {
    const auto found = config.find(key);
    if (found == config.end()) {
        return true;
    }
    if (!found->is_number()) {
        error = std::string("scenario: config.") + key +
                " must be a finite JSON number";
        return false;
    }
    const double value = found->get<double>();
    if (!std::isfinite(value)) {
        error = std::string("scenario: config.") + key +
                " must be a finite JSON number";
        return false;
    }
    out = value;
    return true;
}

int32_t command_scenario(EuvSession& session, const std::string& request,
                         std::string& out_body) {
    EuvJson document;
    if (!EuvJson::try_parse(request, document)) {
        session.set_last_error("scenario: malformed request JSON");
        return EUV_ERR_INVALID_ARG;
    }
    const nlohmann::json& root = document.raw();
    if (!root.is_object()) {
        session.set_last_error("scenario: request JSON must be an object");
        return EUV_ERR_INVALID_ARG;
    }

    const auto fault_it = root.find("fault");
    if (fault_it == root.end() || !fault_it->is_string()) {
        session.set_last_error("scenario: fault must be a non-empty string");
        return EUV_ERR_INVALID_ARG;
    }
    const std::string fault = fault_it->get<std::string>();
    EuvFaultKind kind = EuvFaultKind::None;
    if (fault == "none") {
        kind = EuvFaultKind::None;
    } else if (fault == "source_power_drop") {
        kind = EuvFaultKind::SourcePowerDrop;
    } else if (fault == "stage_desync") {
        kind = EuvFaultKind::StageDesync;
    } else if (fault == "contamination_spike") {
        kind = EuvFaultKind::ContaminationSpike;
    } else if (fault == "combined") {
        kind = EuvFaultKind::Combined;
    } else {
        session.set_last_error("scenario: unknown fault: " + fault);
        return EUV_ERR_INVALID_ARG;
    }

    EuvFaultConfig config;
    std::string error;
    const auto config_it = root.find("config");
    if (config_it != root.end()) {
        if (!config_it->is_object()) {
            session.set_last_error("scenario: config must be a JSON object");
            return EUV_ERR_INVALID_ARG;
        }
        const nlohmann::json& cfg = *config_it;
        std::uint64_t integer_value =
            static_cast<std::uint64_t>(config.sample_count);
        if (!scenario_uint_field(cfg, "sample_count",
                                 static_cast<std::uint64_t>(
                                     kMaxScenarioSamples),
                                 integer_value, error)) {
            session.set_last_error(
                "scenario: config.sample_count must be in [2, 4096]");
            return EUV_ERR_INVALID_ARG;
        }
        config.sample_count = static_cast<std::size_t>(integer_value);
        integer_value = static_cast<std::uint64_t>(config.seed);
        if (!scenario_uint_field(cfg, "seed",
                                 static_cast<std::uint64_t>(
                                     std::numeric_limits<std::uint32_t>::max()),
                                 integer_value, error)) {
            session.set_last_error(error);
            return EUV_ERR_INVALID_ARG;
        }
        config.seed = static_cast<std::uint32_t>(integer_value);

        if (!scenario_double_field(cfg, "sample_period_tu",
                                   config.sample_period_tu, error) ||
            !scenario_double_field(cfg, "source_drop_start",
                                   config.source_drop_start, error) ||
            !scenario_double_field(cfg, "source_drop_duration",
                                   config.source_drop_duration, error) ||
            !scenario_double_field(cfg, "source_drop_factor",
                                   config.source_drop_factor, error) ||
            !scenario_double_field(cfg, "desync_start",
                                   config.desync_start, error) ||
            !scenario_double_field(cfg, "desync_duration",
                                   config.desync_duration, error) ||
            !scenario_double_field(cfg, "desync_offset",
                                   config.desync_offset, error) ||
            !scenario_double_field(cfg, "contamination_spike_start",
                                   config.contamination_spike_start, error) ||
            !scenario_double_field(cfg, "contamination_spike_duration",
                                   config.contamination_spike_duration, error) ||
            !scenario_double_field(cfg, "contamination_spike_factor",
                                   config.contamination_spike_factor, error)) {
            session.set_last_error(error);
            return EUV_ERR_INVALID_ARG;
        }
    }

    // 回放时间轴要求正步长；Faults 允许 period=0，但 Timeline 只接受 step>0。
    if (!std::isfinite(config.sample_period_tu) ||
        !(config.sample_period_tu > 0.0)) {
        session.set_last_error(
            "scenario: config.sample_period_tu must be finite and > 0 "
            "(replay timeline requires a positive step)");
        return EUV_ERR_INVALID_ARG;
    }
    if (config.sample_count < 2u) {
        session.set_last_error("scenario: config.sample_count must be >= 2");
        return EUV_ERR_INVALID_ARG;
    }

    EuvFaultResult result;
    std::string fault_error;
    if (euv_fault_run(config, kind, &result, &fault_error) !=
        EuvFaultStatus::Ok) {
        session.set_last_error("scenario: " + fault_error);
        return EUV_ERR_INVALID_ARG;
    }
    for (const EuvFaultEvent& event : result.events) {
        if (!std::isfinite(event.time) || event.time < 0.0) {
            session.set_last_error(
                "scenario: 回放时间轴要求事件时间非负；EuvTimeline 不接受负时间");
            return EUV_ERR_INVALID_ARG;
        }
    }

    EuvTimeline timeline;
    if (timeline.set_step(config.sample_period_tu) != EuvTimelineStatus::Ok) {
        session.set_last_error("scenario: cannot set replay timeline step");
        return EUV_ERR_INVALID_ARG;
    }
    for (const EuvFaultEvent& event : result.events) {
        if (timeline.enqueue(event.id, event.time, event.id) !=
            EuvTimelineStatus::Ok) {
            session.set_last_error("scenario: cannot enqueue fault event");
            return EUV_ERR_INVALID_ARG;
        }
    }
    const double end_time =
        static_cast<double>(config.sample_count - 1u) * config.sample_period_tu;
    if (!std::isfinite(end_time)) {
        session.set_last_error("scenario: replay end_time is not finite");
        return EUV_ERR_INVALID_ARG;
    }
    if (timeline.replay_to(end_time) != EuvTimelineStatus::Ok) {
        session.set_last_error("scenario: replay timeline failed");
        return EUV_ERR_INVALID_ARG;
    }

    const std::string script = euv_fault_script_json(config, kind, result);
    std::ostringstream body;
    body << "{\"status\":\"ok\""
         << ",\"fidelity_level\":\"teaching_v0.1\""
         << ",\"teaching_scale\":true"
         << ",\"non_engineering_grade\":true"
         << ",\"scenario\":" << json_string(fault)
         << ",\"seed\":" << config.seed
         << ",\"sample_count\":" << config.sample_count
         << ",\"sample_period_tu\":" << json_number17(config.sample_period_tu)
         << ",\"end_time\":" << json_number17(end_time)
         << ",\"events\":[";
    for (std::size_t i = 0u; i < result.events.size(); ++i) {
        if (i > 0u) {
            body << ',';
        }
        const EuvFaultEvent& event = result.events[i];
        body << "{\"id\":" << json_string(event.id)
             << ",\"time\":" << json_number17(event.time)
             << ",\"magnitude\":" << json_number17(event.magnitude)
             << ",\"duration\":" << json_number17(event.duration) << '}';
    }
    body << "],\"samples\":[";
    for (std::size_t i = 0u; i < result.samples.size(); ++i) {
        if (i > 0u) {
            body << ',';
        }
        const EuvFaultSample& sample = result.samples[i];
        body << "{\"time\":" << json_number17(sample.time)
             << ",\"source_power_factor\":"
             << json_number17(sample.source_power_factor)
             << ",\"sync_error\":" << json_number17(sample.sync_error)
             << ",\"transmission_factor\":"
             << json_number17(sample.transmission_factor)
             << ",\"source_drop_active\":"
             << (sample.source_drop_active ? "true" : "false")
             << ",\"desync_active\":"
             << (sample.desync_active ? "true" : "false")
             << ",\"contamination_spike_active\":"
             << (sample.contamination_spike_active ? "true" : "false")
             << '}';
    }
    body << "],\"timeline\":{\"step_tu\":"
         << json_number17(timeline.step()) << ",\"end_time\":"
         << json_number17(end_time) << ",\"processed_events\":[";
    const std::vector<EuvTimelineEvent>& processed = timeline.processed_events();
    for (std::size_t i = 0u; i < processed.size(); ++i) {
        if (i > 0u) {
            body << ',';
        }
        const EuvTimelineEvent& event = processed[i];
        body << "{\"id\":" << json_string(event.id)
             << ",\"time\":" << json_number17(event.time)
             << ",\"sequence\":" << event.sequence
             << ",\"payload\":" << json_string(event.payload) << '}';
    }
    body << "],\"pending_count\":" << timeline.pending_count() << '}'
         << ",\"script\":" << json_string(script)
         << ",\"notes\":[" << json_string(kTeachingNote) << ','
         << json_string(kScenarioTeachingNote) << "]}";
    out_body = body.str();
    return EUV_OK;
}

/*
 * PR6-06：`device_view` 命令接线。教学级 L0 / 非工程级；只组装 PR6-01~05
 * 的教学结果，不改 C ABI、不改 EuvField、不改既有命令语义。
 * 每次请求都重新 build_layout + trace_rays：DeviceTimeline 会原地修改
 * layout 与 trace，复用已施加过时序的对象会破坏可复现性。
 */
const char kDeviceViewTeachingNote[] =
    "2D front view XZ; du/tu are teaching-scale abstract units";

int32_t command_device_view(EuvSession& session, const std::string& request,
                            std::string& out_body) {
    const auto fail = [&session](const std::string& detail) -> int32_t {
        session.set_last_error(std::string("device_view: ") +
                               (detail.empty() ? std::string("invalid request")
                                               : detail));
        return EUV_ERR_INVALID_ARG;
    };

    const nlohmann::json root = nlohmann::json::parse(request, nullptr, false);
    if (root.is_discarded()) {
        return fail("malformed request JSON");
    }

    EuvDeviceViewRequest view_request;
    std::string error;
    if (euv_device_view_validate_request(root, &view_request, &error) !=
        EuvDeviceViewStatus::Ok) {
        return fail(error);
    }
    const nlohmann::json* config =
        view_request.has_config ? &root.at("config") : nullptr;
    if (config != nullptr && !config->is_object()) {
        return fail("字段 config 必须是 JSON 对象");
    }

    EuvDeviceLayout layout;
    if (!euv_device_build_layout(config, &layout, &error)) {
        return fail(error);
    }
    EuvDeviceTraceResult trace;
    if (!euv_device_trace_rays(layout,
                               static_cast<double>(view_request.ray_count),
                               config, &trace, &error)) {
        return fail(error);
    }
    EuvDeviceAnimation animation;
    if (!euv_device_apply_timeline(view_request.time_tu, view_request.seed,
                                   view_request.fault, &layout, &trace,
                                   &animation, &error)) {
        return fail(error);
    }

    const nlohmann::json layout_json =
        nlohmann::json::parse(euv_device_layout_to_json(layout), nullptr, false);
    const nlohmann::json trace_json =
        nlohmann::json::parse(euv_device_trace_to_json(trace), nullptr, false);
    const nlohmann::json animation_json =
        nlohmann::json::parse(euv_device_animation_to_json(animation), nullptr,
                              false);
    if (layout_json.is_discarded() || trace_json.is_discarded() ||
        animation_json.is_discarded()) {
        // 内部序列化失败属于实现错误，交给 execute() 的 catch 映射为 INTERNAL。
        throw std::runtime_error("device_view: internal JSON serialization failed");
    }

    // 固定字段顺序 + nlohmann 固定键序输出；同请求逐字节可复现。
    // notes 由 execute() 的响应信封统一注入，body 内不重复。
    std::ostringstream body;
    body << "{\"status\":\"ok\""
         << ",\"fidelity_level\":\"teaching_v0.1\""
         << ",\"teaching_scale\":true"
         << ",\"non_engineering_grade\":true"
         << ",\"plane\":\"XZ\""
         << ",\"units\":\"du\""
         << ",\"time_tu\":" << json_number17(view_request.time_tu)
         << ",\"seed\":" << view_request.seed
         << ",\"fault\":" << json_string(view_request.fault)
         << ",\"components\":" << layout_json.at("components").dump()
         << ",\"mapping\":" << layout_json.at("mapping").dump()
         << ",\"rays\":" << trace_json.at("rays").dump()
         << ",\"hits\":" << trace_json.at("hits").dump()
         << ",\"metrics\":" << trace_json.at("metrics").dump()
         << ",\"animation\":" << animation_json.dump() << '}';
    out_body = body.str();
    return EUV_OK;
}

const EuvCommandEntry kCommands[] = {
    {"version", &command_version},
    {"simulate", &command_simulate},
    {"sweep", &command_sweep},
    {"process_window", &command_process_window},
    {"fit_compare", &command_fit_compare},
    {"calibration_status", &command_calibration_status},
    {"scenario", &command_scenario},
    {"device_view", &command_device_view}
};

EuvCommandHandler find_command(const std::string& name) {
    for (const EuvCommandEntry& entry : kCommands) {
        if (name == entry.name) {
            return entry.handler;
        }
    }
    return nullptr;
}

// PR3-06 修复：会话池原先是无锁的全局 vector<unique_ptr>，UI worker 线程与
// 并行测试同时调用 euv_create/destroy 会数据竞争甚至访问违例。这里改为
// 互斥保护 + shared_ptr 快照：find_session 返回共享所有权，即使另一线程
// 同时 destroy 该句柄，本次调用中的会话对象仍保持有效。C ABI 契约不变；
// 调用方仍不得在 destroy 后继续使用 euv_exec/euv_field 返回的字符串指针。
std::mutex& session_mutex() {
    static std::mutex mutex;
    return mutex;
}

std::vector<std::shared_ptr<EuvSession>>& session_pool() {
    static std::vector<std::shared_ptr<EuvSession>> pool;
    return pool;
}

std::shared_ptr<EuvSession> find_session(int32_t handle) {
    if (handle < 0) {
        return std::shared_ptr<EuvSession>();
    }
    std::lock_guard<std::mutex> lock(session_mutex());
    std::vector<std::shared_ptr<EuvSession>>& pool = session_pool();
    const size_t index = static_cast<size_t>(handle);
    if (index >= pool.size()) {
        return std::shared_ptr<EuvSession>();
    }
    return pool[index];
}

}  // namespace

int32_t EuvSession::execute(const char* json) {
    try {
        last_error_.clear();
        last_result_.clear();
        // PR1-09: every euv_exec call invalidates previously exported
        // snapshots, including malformed/failed commands. This is the
        // frozen "valid until the next euv_exec" lifetime contract.
        field_store_.clear();

        if (json == nullptr) {
            return report_failure(*this, EUV_ERR_INVALID_ARG, "null command request");
        }

        const std::string command = extract_command(json);
        if (command.empty()) {
            return report_failure(*this, EUV_ERR_INVALID_ARG,
                                  "missing or malformed \"cmd\" field");
        }

        EuvCommandHandler handler = find_command(command);
        if (handler == nullptr) {
            return report_failure(*this, EUV_ERR_NOT_IMPLEMENTED,
                                  "unknown command: " + command);
        }

        std::string reply;
        const int32_t status = handler(*this, std::string(json), reply);
        if (status != EUV_OK) {
            const std::string detail = last_error_.empty()
                                           ? std::string("command failed: ") + command
                                           : last_error_;
            return report_failure(*this, status, detail);
        }
        // PR4-07: carry the honesty statement in the envelope notes as well;
        // existing commands keep their byte-identical empty notes array.
        const std::vector<std::string> notes =
            command == "calibration_status"
                ? std::vector<std::string>{kTeachingNote, kNoDataTeachingNote}
                : command == "scenario"
                      ? std::vector<std::string>{kTeachingNote,
                                                 kScenarioTeachingNote}
                      : command == "device_view"
                            ? std::vector<std::string>{
                                  kTeachingNote, kDeviceViewTeachingNote}
                            : std::vector<std::string>();
        set_last_result(EuvResult::success(reply, notes));
        return status;
    } catch (...) {
        // Nothing may escape across the C ABI.
        try {
            report_failure(*this, EUV_ERR_INTERNAL,
                           "internal error while executing command");
        } catch (...) {
        }
        return EUV_ERR_INTERNAL;
    }
}

extern "C" EUV_API int32_t euv_create(void) {
    try {
        std::lock_guard<std::mutex> lock(session_mutex());
        std::vector<std::shared_ptr<EuvSession>>& pool = session_pool();
        for (size_t i = 0; i < pool.size(); ++i) {
            if (!pool[i]) {
                pool[i] = std::make_shared<EuvSession>();
                return static_cast<int32_t>(i);
            }
        }
        if (pool.size() >= static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
            return EUV_ERR_INTERNAL;
        }
        pool.emplace_back(std::make_shared<EuvSession>());
        return static_cast<int32_t>(pool.size() - 1);
    } catch (...) {
        return EUV_ERR_INTERNAL;
    }
}

extern "C" EUV_API void euv_destroy(int32_t handle) {
    try {
        if (handle < 0) {
            return;
        }
        std::lock_guard<std::mutex> lock(session_mutex());
        std::vector<std::shared_ptr<EuvSession>>& pool = session_pool();
        const size_t index = static_cast<size_t>(handle);
        if (index < pool.size()) {
            pool[index].reset();  // slot stays available for reuse
        }
    } catch (...) {
        // No exception may escape across the C ABI.
    }
}

extern "C" EUV_API int32_t euv_exec(int32_t handle, const char* json, const char** result) {
    if (result != nullptr) {
        *result = kEmpty;
    }
    try {
        std::shared_ptr<EuvSession> session = find_session(handle);
        if (session == nullptr) {
            return EUV_ERR_INVALID_ARG;
        }
        const int32_t status = session->execute(json);
        if (result != nullptr) {
            *result = session->last_result().c_str();
        }
        return status;
    } catch (...) {
        return EUV_ERR_INTERNAL;
    }
}

extern "C" EUV_API int32_t euv_field(int32_t handle, const char* name, EuvField* out) {
    try {
        if (name == nullptr || name[0] == '\0' || out == nullptr) {
            return EUV_ERR_INVALID_ARG;
        }
        std::shared_ptr<EuvSession> session = find_session(handle);
        if (session == nullptr) {
            return EUV_ERR_INVALID_ARG;
        }
        if (!session->field_store().get(name, out)) {
            // Frozen choice for this card: an unknown snapshot name is
            // reported as NOT_IMPLEMENTED (there is no such exported field),
            // not INVALID_ARG -- the arguments themselves are well formed.
            session->set_last_error(std::string("euv_field: unknown field: ") + name);
            return EUV_ERR_NOT_IMPLEMENTED;
        }
        session->clear_last_error();
        return EUV_OK;
    } catch (...) {
        return EUV_ERR_INTERNAL;
    }
}

extern "C" EUV_API int32_t euv_cancel(int32_t handle) {
    try {
        std::shared_ptr<EuvSession> session = find_session(handle);
        if (session == nullptr) {
            return EUV_ERR_INVALID_ARG;
        }
        session->cancel();
        return EUV_OK;
    } catch (...) {
        return EUV_ERR_INTERNAL;
    }
}

extern "C" EUV_API const char* euv_last_error(int32_t handle) {
    try {
        std::shared_ptr<EuvSession> session = find_session(handle);
        return session == nullptr ? kEmpty : session->last_error().c_str();
    } catch (...) {
        return kEmpty;
    }
}

extern "C" EUV_API const char* euv_version(void) {
    return kVersion;
}
