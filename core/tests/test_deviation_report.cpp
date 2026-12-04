/*
 * PR4-06 unit tests: 自研偏差报告（JSON / CSV）。
 * 独立 main + CHECK 风格；不依赖测试框架。
 * 教学级 L0 / 非工程级：验证字段齐全、可复现、禁用话术、溯源与失败语义。
 */

#include "DeviationReport.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstddef>
#include <cstdio>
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

const char* const kCsvHeader =
    "section,key,dose_mJ_cm2,defocus_nm,measured_cd_nm,predicted_cd_nm,"
    "residual_nm,sigma_nm,sample_count,value,low,high,source,fidelity_level,"
    "note,provenance";

bool contains_banned(const std::string& text) {
    const char* const phrases[] = {"真值", "可流片", "绝对精度"};
    for (const char* phrase : phrases) {
        if (text.find(phrase) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::string current;
    for (char ch : text) {
        if (ch == '\n') {
            lines.push_back(current);
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    if (!current.empty()) {
        lines.push_back(current);
    }
    return lines;
}

// 仅供测试使用的最小 CSV 行解析器，覆盖本报告自写的引号转义规则。
std::vector<std::string> split_csv_line(const std::string& line) {
    std::vector<std::string> fields;
    std::string current;
    bool quoted = false;
    for (std::size_t i = 0u; i < line.size(); ++i) {
        const char ch = line[i];
        if (quoted) {
            if (ch == '"') {
                if (i + 1u < line.size() && line[i + 1u] == '"') {
                    current.push_back('"');
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                current.push_back(ch);
            }
        } else if (ch == '"') {
            quoted = true;
        } else if (ch == ',') {
            fields.push_back(current);
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    fields.push_back(current);
    return fields;
}

EuvDeviationReportInput make_valid_input() {
    EuvDeviationReportInput input;
    input.report_id = "PR4-06-demo";
    input.fidelity_level = "teaching-scale L0 / non-engineering-grade";

    EuvReportFittedParam slope;
    slope.key = "dose_to_cd_slope";
    slope.value = -0.12;
    slope.low = -0.18;
    slope.high = -0.06;
    slope.unit = "nm/(mJ/cm2)";
    slope.source = "lab notebook A, 2026-12-01";
    slope.fidelity_level = "L0";
    slope.note = "comma, quote \" and semicolon";
    input.fitted_params.push_back(slope);

    EuvReportFittedParam offset;
    offset.key = "cd_offset";
    offset.value = 12.5;
    offset.low = 11.0;
    offset.high = 14.0;
    offset.unit = "nm";
    offset.source = "synthetic teaching set";
    offset.fidelity_level = "L0";
    offset.note = "non-engineering illustration";
    input.fitted_params.push_back(offset);

    EuvReportComparisonPoint first;
    first.dose_mJ_cm2 = 20.0;
    first.defocus_nm = 0.0;
    first.measured_cd_nm = 50.0;
    first.predicted_cd_nm = 52.0;
    first.sigma_nm = 1.5;
    first.sample_count = 3;
    first.source = "metrology run A";
    input.comparisons.push_back(first);

    EuvReportComparisonPoint second;
    second.dose_mJ_cm2 = 25.0;
    second.defocus_nm = 20.0;
    second.measured_cd_nm = 45.0;
    second.predicted_cd_nm = 44.0;
    second.sigma_nm = 2.0;
    second.sample_count = 4;
    second.source = "metrology run A";
    input.comparisons.push_back(second);

    EuvReportComparisonPoint third;
    third.dose_mJ_cm2 = 30.0;
    third.defocus_nm = -20.0;
    third.measured_cd_nm = 40.0;
    third.predicted_cd_nm = 43.0;
    third.sigma_nm = 0.5;
    third.sample_count = 2;
    third.source = "metrology run B";
    input.comparisons.push_back(third);

    input.notes.push_back("trend assistance only");
    input.notes.push_back("非工程级");
    return input;
}

void expect_failure(const EuvDeviationReportInput& input,
                    const std::string& label) {
    EuvDeviationReport output;
    output.json = "keep-json";
    output.csv = "keep-csv";
    std::string error = "unset";
    const bool result = euv_build_deviation_report(input, output, &error);
    if (result || error.empty() || output.json != "keep-json" ||
        output.csv != "keep-csv" || contains_banned(error)) {
        std::printf("FAIL invalid case: %s\n", label.c_str());
        ++g_failures;
    }
}

void test_normal_report() {
    const EuvDeviationReportInput input = make_valid_input();
    EuvDeviationReport output;
    std::string error = "unset";
    CHECK(euv_build_deviation_report(input, output, &error));
    CHECK(error.empty());
    CHECK(!output.json.empty());
    CHECK(!output.csv.empty());
    CHECK(!contains_banned(output.json));
    CHECK(!contains_banned(output.csv));

    nlohmann::json document;
    try {
        document = nlohmann::json::parse(output.json);
    } catch (...) {
        CHECK(false);
        return;
    }
    CHECK(document.at("ok") == true);
    CHECK(document.at("report_id") == input.report_id);
    CHECK(document.at("fidelity_level") == input.fidelity_level);
    CHECK(document.at("disclaimer") ==
          "teaching-scale L0 / non-engineering-grade; trend assistance only");

    CHECK(document.at("fitted_params").size() == 2u);
    CHECK(document.at("fitted_params")[0].at("key") == "dose_to_cd_slope");
    CHECK(document.at("fitted_params")[0].at("unit") == "nm/(mJ/cm2)");
    CHECK(document.at("fitted_params")[0].at("value") == -0.12);
    CHECK(document.at("fitted_params")[0].at("low") == -0.18);
    CHECK(document.at("fitted_params")[0].at("high") == -0.06);
    CHECK(document.at("fitted_params")[0].at("provenance").at("value") ==
          "fitted from " + input.fitted_params[0].source);
    CHECK(document.at("fitted_params")[0].at("provenance").at("interval") ==
          "bootstrap from " + input.fitted_params[0].source);

    CHECK(document.at("comparisons").size() == 3u);
    CHECK(document.at("comparisons")[0].at("residual_nm") == 2.0);
    CHECK(document.at("comparisons")[1].at("residual_nm") == -1.0);
    CHECK(document.at("comparisons")[2].at("residual_nm") == 3.0);
    CHECK(document.at("comparisons")[0].at("sample_count") == 3);
    CHECK(document.at("comparisons")[0].at("provenance") ==
          "measurement source: " + input.comparisons[0].source);

    const nlohmann::json summary = document.at("summary");
    CHECK(summary.at("count") == 3);
    CHECK(summary.at("derived_from") == "comparisons");
    CHECK(std::abs(summary.at("mean_abs_error_nm").get<double>() - 2.0) <
          1e-12);
    CHECK(std::abs(summary.at("max_abs_error_nm").get<double>() - 3.0) <
          1e-12);
    CHECK(std::abs(summary.at("rmse_nm").get<double>() -
                   std::sqrt(14.0 / 3.0)) < 1e-12);
    CHECK(document.at("notes").size() == 2u);
    CHECK(document.at("notes")[1] == "非工程级");

    const std::vector<std::string> lines = split_lines(output.csv);
    CHECK(lines.size() == 9u);
    CHECK(lines[0] == kCsvHeader);
    for (std::size_t i = 1u; i < lines.size(); ++i) {
        const std::vector<std::string> fields = split_csv_line(lines[i]);
        CHECK(fields.size() == 16u);
        CHECK(!fields[15].empty());
    }
    const std::vector<std::string> fitted_row = split_csv_line(lines[1]);
    CHECK(fitted_row[0] == "fitted");
    CHECK(fitted_row[1] == "dose_to_cd_slope");
    CHECK(fitted_row[14] == input.fitted_params[0].note);
    CHECK(fitted_row[15] ==
          "fitted from " + input.fitted_params[0].source +
              "; interval: bootstrap from " + input.fitted_params[0].source);
    const std::vector<std::string> comparison_row = split_csv_line(lines[3]);
    CHECK(comparison_row[0] == "comparison");
    CHECK(std::abs(std::stod(comparison_row[6]) - 2.0) < 1e-12);

    const std::vector<std::string> mean_row = split_csv_line(lines[6]);
    const std::vector<std::string> max_row = split_csv_line(lines[7]);
    const std::vector<std::string> rmse_row = split_csv_line(lines[8]);
    CHECK(mean_row[0] == "summary");
    CHECK(mean_row[1] == "mean_abs_error");
    CHECK(max_row[1] == "max_abs_error");
    CHECK(rmse_row[1] == "rmse");
    CHECK(std::abs(std::stod(mean_row[9]) - 2.0) < 1e-12);
    CHECK(std::abs(std::stod(max_row[9]) - 3.0) < 1e-12);
    CHECK(std::abs(std::stod(rmse_row[9]) - std::sqrt(14.0 / 3.0)) < 1e-12);
    CHECK(mean_row[12] == "derived_from: comparisons");
    CHECK(mean_row[15] == "computed from comparison rows");
}

void test_csv_newline_escape() {
    EuvDeviationReportInput input = make_valid_input();
    input.fitted_params[0].note = "first line\nsecond, \"quoted\" line";
    EuvDeviationReport output;
    std::string error;
    CHECK(euv_build_deviation_report(input, output, &error));
    CHECK(output.csv.find("\"first line\nsecond, \"\"quoted\"\" line\"") !=
          std::string::npos);
    nlohmann::json document;
    try {
        document = nlohmann::json::parse(output.json);
    } catch (...) {
        CHECK(false);
        return;
    }
    CHECK(document.at("fitted_params")[0].at("note") ==
          input.fitted_params[0].note);
}

void test_reproducible() {
    const EuvDeviationReportInput input = make_valid_input();
    EuvDeviationReport first;
    EuvDeviationReport second;
    std::string first_error;
    std::string second_error;
    CHECK(euv_build_deviation_report(input, first, &first_error));
    CHECK(euv_build_deviation_report(input, second, &second_error));
    CHECK(first.json == second.json);
    CHECK(first.csv == second.csv);
}

void test_banned_phrases() {
    const char* const phrases[] = {"真值", "可流片", "绝对精度"};
    for (const char* phrase : phrases) {
        EuvDeviationReportInput input = make_valid_input();
        input.fitted_params[0].note = std::string("bad ") + phrase;
        expect_failure(input, "fitted note");

        input = make_valid_input();
        input.fitted_params[1].source = std::string("src ") + phrase;
        expect_failure(input, "fitted source");

        input = make_valid_input();
        input.comparisons[0].source = std::string("src ") + phrase;
        expect_failure(input, "comparison source");

        input = make_valid_input();
        input.notes[0] = phrase;
        expect_failure(input, "notes");

        input = make_valid_input();
        input.report_id = phrase;
        expect_failure(input, "report_id");

        input = make_valid_input();
        input.fidelity_level = phrase;
        expect_failure(input, "fidelity_level");
    }

    const char* const allowed[] = {
        "非工程级", "教学级 L0",
        "teaching-scale L0 / non-engineering-grade"};
    for (const char* text : allowed) {
        EuvDeviationReportInput input = make_valid_input();
        input.fitted_params[0].note = text;
        EuvDeviationReport output;
        std::string error;
        CHECK(euv_build_deviation_report(input, output, &error));
        CHECK(!contains_banned(output.json));
        CHECK(!contains_banned(output.csv));
    }

    EuvDeviationReportInput input = make_valid_input();
    input.report_id = "teaching-scale L0 / non-engineering-grade";
    EuvDeviationReport output;
    std::string error;
    CHECK(euv_build_deviation_report(input, output, &error));
    CHECK(!contains_banned(output.json));
    CHECK(!contains_banned(output.csv));
}

void test_validation_and_failure_semantics() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    EuvDeviationReportInput input = make_valid_input();
    input.report_id.clear();
    expect_failure(input, "empty report_id");

    input = make_valid_input();
    input.fidelity_level.clear();
    expect_failure(input, "empty fidelity_level");

    input = make_valid_input();
    input.fitted_params.clear();
    expect_failure(input, "empty fitted_params");

    input = make_valid_input();
    input.comparisons.clear();
    expect_failure(input, "empty comparisons");

    input = make_valid_input();
    input.fitted_params[0].key.clear();
    expect_failure(input, "empty fitted key");

    input = make_valid_input();
    input.fitted_params[0].unit.clear();
    expect_failure(input, "empty fitted unit");

    input = make_valid_input();
    input.fitted_params[0].source.clear();
    expect_failure(input, "empty fitted source");

    input = make_valid_input();
    input.fitted_params[0].fidelity_level.clear();
    expect_failure(input, "empty fitted fidelity_level");

    input = make_valid_input();
    input.fitted_params[0].value = nan;
    expect_failure(input, "NaN fitted value");

    input = make_valid_input();
    input.fitted_params[0].low = inf;
    expect_failure(input, "inf fitted low");

    input = make_valid_input();
    input.fitted_params[1].high = nan;
    expect_failure(input, "NaN fitted high");

    input = make_valid_input();
    input.fitted_params[0].low = -0.01;
    expect_failure(input, "low > value");

    input = make_valid_input();
    input.fitted_params[0].value = -0.01;
    expect_failure(input, "value > high");

    input = make_valid_input();
    input.fitted_params[0].low = 5.0;
    input.fitted_params[0].high = 1.0;
    expect_failure(input, "low > high");

    input = make_valid_input();
    input.comparisons[0].dose_mJ_cm2 = 0.0;
    expect_failure(input, "dose = 0");

    input = make_valid_input();
    input.comparisons[0].dose_mJ_cm2 = -1.0;
    expect_failure(input, "dose < 0");

    input = make_valid_input();
    input.comparisons[0].measured_cd_nm = 0.0;
    expect_failure(input, "measured cd = 0");

    input = make_valid_input();
    input.comparisons[0].measured_cd_nm = -2.0;
    expect_failure(input, "measured cd < 0");

    input = make_valid_input();
    input.comparisons[0].predicted_cd_nm = 0.0;
    expect_failure(input, "predicted cd = 0");

    input = make_valid_input();
    input.comparisons[0].predicted_cd_nm = -2.0;
    expect_failure(input, "predicted cd < 0");

    input = make_valid_input();
    input.comparisons[0].sigma_nm = -0.1;
    expect_failure(input, "sigma < 0");

    input = make_valid_input();
    input.comparisons[0].sample_count = 0;
    expect_failure(input, "sample_count = 0");

    input = make_valid_input();
    input.comparisons[0].sample_count = -1;
    expect_failure(input, "sample_count < 0");

    input = make_valid_input();
    input.comparisons[0].source.clear();
    expect_failure(input, "empty comparison source");

    input = make_valid_input();
    input.comparisons[1].dose_mJ_cm2 = nan;
    expect_failure(input, "NaN dose");

    input = make_valid_input();
    input.comparisons[1].defocus_nm = nan;
    expect_failure(input, "NaN defocus");

    input = make_valid_input();
    input.comparisons[1].measured_cd_nm = inf;
    expect_failure(input, "inf measured cd");

    input = make_valid_input();
    input.comparisons[1].predicted_cd_nm = inf;
    expect_failure(input, "inf predicted cd");

    input = make_valid_input();
    input.comparisons[1].sigma_nm = nan;
    expect_failure(input, "NaN sigma");

    // error 指针为空时也要安全失败，且 output 不变。
    input = make_valid_input();
    input.report_id.clear();
    EuvDeviationReport output;
    output.json = "keep-json";
    output.csv = "keep-csv";
    CHECK(!euv_build_deviation_report(input, output, nullptr));
    CHECK(output.json == "keep-json");
    CHECK(output.csv == "keep-csv");
}

}  // namespace

int main() {
    test_normal_report();
    test_csv_newline_escape();
    test_reproducible();
    test_banned_phrases();
    test_validation_and_failure_semantics();
    if (g_failures != 0) {
        std::printf("test_deviation_report: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf(
        "test_deviation_report: all checks passed "
        "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
