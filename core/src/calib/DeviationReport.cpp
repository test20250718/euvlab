/*
 * PR4-06 偏差报告：自研 JSON / CSV 汇总，无外部报告库。
 * 教学级 L0 / 非工程级；不改 C ABI、不改 CLI/UI。
 *
 * 所有文本与统计都在本文件内生成：输出只依赖 input，不使用时钟、
 * 随机数或全局状态；相同输入逐字节可复现。
 */

#include "DeviationReport.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstddef>
#include <exception>
#include <iomanip>
#include <locale>
#include <sstream>
#include <utility>

namespace {

const char* const kDisclaimer =
    "teaching-scale L0 / non-engineering-grade; trend assistance only";

const char* const kCsvHeader =
    "section,key,dose_mJ_cm2,defocus_nm,measured_cd_nm,predicted_cd_nm,"
    "residual_nm,sigma_nm,sample_count,value,low,high,source,fidelity_level,"
    "note,provenance";

// 下列三个词只作为拒绝用的策略标记出现，绝不写进报告正文或错误文案。
const char* const kForbiddenPhrases[] = {"真值", "可流片", "绝对精度"};

bool contains_forbidden_phrase(const std::string& text) {
    for (const char* phrase : kForbiddenPhrases) {
        if (text.find(phrase) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool is_finite(double value) { return std::isfinite(value); }

std::string format_double(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(17) << value;
    return stream.str();
}

std::string format_int(int value) { return std::to_string(value); }

// 自写 CSV 字段转义：逗号、双引号、换行、回车需要加引号，内部双引号翻倍。
std::string escape_csv_field(const std::string& field) {
    if (field.find_first_of(",\"\n\r") == std::string::npos) {
        return field;
    }
    std::string escaped;
    escaped.reserve(field.size() + 2u);
    escaped.push_back('"');
    for (char ch : field) {
        if (ch == '"') {
            escaped.push_back('"');
        }
        escaped.push_back(ch);
    }
    escaped.push_back('"');
    return escaped;
}

std::string join_csv_row(const std::vector<std::string>& fields) {
    std::string row;
    for (std::size_t i = 0u; i < fields.size(); ++i) {
        if (i != 0u) {
            row.push_back(',');
        }
        row += escape_csv_field(fields[i]);
    }
    return row;
}

// 逐行拼接，行尾不额外加换行，保证行数 = 表头 + 数据行。
std::string join_csv_rows(const std::vector<std::string>& rows) {
    std::string csv;
    for (std::size_t i = 0u; i < rows.size(); ++i) {
        if (i != 0u) {
            csv.push_back('\n');
        }
        csv += rows[i];
    }
    return csv;
}

bool validate_input(const EuvDeviationReportInput& input, std::string& error) {
    if (input.report_id.empty()) {
        error = "invalid input: report_id is empty";
        return false;
    }
    if (input.fidelity_level.empty()) {
        error = "invalid input: fidelity_level is empty";
        return false;
    }
    if (input.fitted_params.empty()) {
        error = "invalid input: fitted_params is empty";
        return false;
    }
    if (input.comparisons.empty()) {
        error = "invalid input: comparisons is empty";
        return false;
    }

    if (contains_forbidden_phrase(input.report_id) ||
        contains_forbidden_phrase(input.fidelity_level)) {
        error = "invalid input: forbidden phrase in report metadata";
        return false;
    }
    for (std::size_t i = 0u; i < input.notes.size(); ++i) {
        if (contains_forbidden_phrase(input.notes[i])) {
            error = "invalid input: forbidden phrase in notes[" +
                    std::to_string(i) + "]";
            return false;
        }
    }

    for (std::size_t i = 0u; i < input.fitted_params.size(); ++i) {
        const EuvReportFittedParam& param = input.fitted_params[i];
        const std::string where =
            "fitted_params[" + std::to_string(i) + "].";
        if (param.key.empty() || param.unit.empty() || param.source.empty() ||
            param.fidelity_level.empty()) {
            error = "invalid input: " + where +
                    "key/unit/source/fidelity_level must be non-empty";
            return false;
        }
        if (!is_finite(param.value) || !is_finite(param.low) ||
            !is_finite(param.high)) {
            error = "invalid input: " + where + "value/low/high must be finite";
            return false;
        }
        if (param.low > param.high) {
            error = "invalid input: " + where + "low must be <= high";
            return false;
        }
        if (param.low > param.value || param.value > param.high) {
            error = "invalid input: " + where +
                    "value must be within [low, high]";
            return false;
        }
        if (contains_forbidden_phrase(param.key) ||
            contains_forbidden_phrase(param.unit) ||
            contains_forbidden_phrase(param.source) ||
            contains_forbidden_phrase(param.fidelity_level) ||
            contains_forbidden_phrase(param.note)) {
            error = "invalid input: forbidden phrase in " + where + "text field";
            return false;
        }
    }

    for (std::size_t i = 0u; i < input.comparisons.size(); ++i) {
        const EuvReportComparisonPoint& point = input.comparisons[i];
        const std::string where = "comparisons[" + std::to_string(i) + "].";
        if (!is_finite(point.dose_mJ_cm2) || !is_finite(point.defocus_nm) ||
            !is_finite(point.measured_cd_nm) ||
            !is_finite(point.predicted_cd_nm) || !is_finite(point.sigma_nm)) {
            error = "invalid input: " + where + "numeric fields must be finite";
            return false;
        }
        if (point.dose_mJ_cm2 <= 0.0) {
            error = "invalid input: " + where + "dose_mJ_cm2 must be > 0";
            return false;
        }
        if (point.measured_cd_nm <= 0.0) {
            error = "invalid input: " + where + "measured_cd_nm must be > 0";
            return false;
        }
        if (point.predicted_cd_nm <= 0.0) {
            error = "invalid input: " + where + "predicted_cd_nm must be > 0";
            return false;
        }
        if (point.sigma_nm < 0.0) {
            error = "invalid input: " + where + "sigma_nm must be >= 0";
            return false;
        }
        if (point.sample_count < 1) {
            error = "invalid input: " + where + "sample_count must be >= 1";
            return false;
        }
        if (point.source.empty()) {
            error = "invalid input: " + where + "source is empty";
            return false;
        }
        if (contains_forbidden_phrase(point.source)) {
            error = "invalid input: forbidden phrase in " + where + "source";
            return false;
        }
    }
    return true;
}

struct Summary {
    double mean_abs_error_nm = 0.0;
    double max_abs_error_nm = 0.0;
    double rmse_nm = 0.0;
};

// 用 max 归一化后再求均方，避免极端但有限的残差平方溢出；
// 均值用递推形式，保持结果与求和顺序一致且确定。
Summary compute_summary(const std::vector<EuvReportComparisonPoint>& points,
                        std::vector<double>& residuals,
                        std::vector<double>& abs_errors,
                        std::string& error) {
    Summary summary;
    residuals.resize(points.size());
    abs_errors.resize(points.size());
    double max_abs = 0.0;
    for (std::size_t i = 0u; i < points.size(); ++i) {
        residuals[i] = points[i].predicted_cd_nm - points[i].measured_cd_nm;
        if (!is_finite(residuals[i])) {
            error = "summary error: residual is not finite";
            return summary;
        }
        abs_errors[i] = std::abs(residuals[i]);
        if (abs_errors[i] > max_abs) {
            max_abs = abs_errors[i];
        }
    }
    summary.max_abs_error_nm = max_abs;
    if (max_abs == 0.0) {
        return summary;
    }

    double mean_abs = 0.0;
    double mean_scaled_square = 0.0;
    for (std::size_t i = 0u; i < points.size(); ++i) {
        const double weight = static_cast<double>(i + 1u);
        mean_abs += (abs_errors[i] - mean_abs) / weight;
        const double scaled = abs_errors[i] / max_abs;
        mean_scaled_square +=
            (scaled * scaled - mean_scaled_square) / weight;
    }
    summary.mean_abs_error_nm = mean_abs;
    summary.rmse_nm = max_abs * std::sqrt(mean_scaled_square);
    if (!is_finite(summary.mean_abs_error_nm) ||
        !is_finite(summary.max_abs_error_nm) ||
        !is_finite(summary.rmse_nm)) {
        error = "summary error: statistics are not finite";
    }
    return summary;
}

std::string fitted_provenance(const std::string& source) {
    return "fitted from " + source + "; interval: bootstrap from " + source;
}

std::string comparison_provenance(const std::string& source) {
    return "measurement source: " + source;
}

bool build_impl(const EuvDeviationReportInput& input,
                EuvDeviationReport& built,
                std::string& error) {
    if (!validate_input(input, error)) {
        return false;
    }

    std::vector<double> residuals;
    std::vector<double> abs_errors;
    const Summary summary =
        compute_summary(input.comparisons, residuals, abs_errors, error);
    if (!error.empty()) {
        return false;
    }

    nlohmann::ordered_json document = nlohmann::ordered_json::object();
    document["ok"] = true;
    document["report_id"] = input.report_id;
    document["fidelity_level"] = input.fidelity_level;
    document["disclaimer"] = kDisclaimer;

    nlohmann::ordered_json fitted = nlohmann::ordered_json::array();
    for (const EuvReportFittedParam& param : input.fitted_params) {
        nlohmann::ordered_json item = nlohmann::ordered_json::object();
        item["key"] = param.key;
        item["value"] = param.value;
        item["unit"] = param.unit;
        item["low"] = param.low;
        item["high"] = param.high;
        item["source"] = param.source;
        item["fidelity_level"] = param.fidelity_level;
        item["note"] = param.note;
        nlohmann::ordered_json provenance = nlohmann::ordered_json::object();
        provenance["value"] = "fitted from " + param.source;
        provenance["interval"] = "bootstrap from " + param.source;
        item["provenance"] = provenance;
        fitted.push_back(item);
    }
    document["fitted_params"] = fitted;

    nlohmann::ordered_json comparisons = nlohmann::ordered_json::array();
    for (std::size_t i = 0u; i < input.comparisons.size(); ++i) {
        const EuvReportComparisonPoint& point = input.comparisons[i];
        nlohmann::ordered_json item = nlohmann::ordered_json::object();
        item["dose_mJ_cm2"] = point.dose_mJ_cm2;
        item["defocus_nm"] = point.defocus_nm;
        item["measured_cd_nm"] = point.measured_cd_nm;
        item["predicted_cd_nm"] = point.predicted_cd_nm;
        item["residual_nm"] = residuals[i];
        item["sigma_nm"] = point.sigma_nm;
        item["sample_count"] = point.sample_count;
        item["source"] = point.source;
        item["provenance"] = comparison_provenance(point.source);
        comparisons.push_back(item);
    }
    document["comparisons"] = comparisons;

    nlohmann::ordered_json summary_json = nlohmann::ordered_json::object();
    summary_json["count"] = static_cast<int>(input.comparisons.size());
    summary_json["mean_abs_error_nm"] = summary.mean_abs_error_nm;
    summary_json["max_abs_error_nm"] = summary.max_abs_error_nm;
    summary_json["rmse_nm"] = summary.rmse_nm;
    summary_json["derived_from"] = "comparisons";
    document["summary"] = summary_json;

    nlohmann::ordered_json notes = nlohmann::ordered_json::array();
    for (const std::string& note : input.notes) {
        notes.push_back(note);
    }
    document["notes"] = notes;

    built.json = document.dump(2, ' ', false,
                               nlohmann::ordered_json::error_handler_t::replace);

    std::vector<std::string> rows;
    rows.push_back(kCsvHeader);
    for (const EuvReportFittedParam& param : input.fitted_params) {
        std::vector<std::string> fields(16u);
        fields[0] = "fitted";
        fields[1] = param.key;
        fields[9] = format_double(param.value);
        fields[10] = format_double(param.low);
        fields[11] = format_double(param.high);
        fields[12] = param.source;
        fields[13] = param.fidelity_level;
        fields[14] = param.note;
        fields[15] = fitted_provenance(param.source);
        rows.push_back(join_csv_row(fields));
    }
    for (std::size_t i = 0u; i < input.comparisons.size(); ++i) {
        const EuvReportComparisonPoint& point = input.comparisons[i];
        std::vector<std::string> fields(16u);
        fields[0] = "comparison";
        fields[2] = format_double(point.dose_mJ_cm2);
        fields[3] = format_double(point.defocus_nm);
        fields[4] = format_double(point.measured_cd_nm);
        fields[5] = format_double(point.predicted_cd_nm);
        fields[6] = format_double(residuals[i]);
        fields[7] = format_double(point.sigma_nm);
        fields[8] = format_int(point.sample_count);
        fields[12] = point.source;
        fields[15] = comparison_provenance(point.source);
        rows.push_back(join_csv_row(fields));
    }
    const char* const summary_keys[] = {
        "mean_abs_error", "max_abs_error", "rmse"};
    const double summary_values[] = {
        summary.mean_abs_error_nm, summary.max_abs_error_nm, summary.rmse_nm};
    for (std::size_t i = 0u; i < 3u; ++i) {
        std::vector<std::string> fields(16u);
        fields[0] = "summary";
        fields[1] = summary_keys[i];
        fields[9] = format_double(summary_values[i]);
        fields[12] = "derived_from: comparisons";
        fields[15] = "computed from comparison rows";
        rows.push_back(join_csv_row(fields));
    }
    built.csv = join_csv_rows(rows);

    return !built.json.empty() && !built.csv.empty();
}

}  // namespace

bool euv_build_deviation_report(const EuvDeviationReportInput& input,
                                EuvDeviationReport& output,
                                std::string* error) {
    std::string error_text;
    EuvDeviationReport built;
    bool ok = false;
    try {
        ok = build_impl(input, built, error_text);
    } catch (const std::exception& exception) {
        error_text = std::string("report generation failed: ") +
                     exception.what();
        ok = false;
    } catch (...) {
        error_text = "report generation failed: unknown exception";
        ok = false;
    }

    if (!ok) {
        if (error != nullptr) {
            *error = error_text.empty() ? "report generation failed"
                                        : error_text;
        }
        return false;
    }
    if (error != nullptr) {
        error->clear();
    }
    output = std::move(built);
    return true;
}
