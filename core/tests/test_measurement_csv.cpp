/*
 * PR4-01 unit tests: measurement CSV round-trip, strict validation, comment/CRLF
 * handling, and system-temp file I/O. No test framework: CHECK prints the
 * source line and increments a failure counter; main() returns 1 if anything
 * failed. Thresholds are fixed in advance and are not relaxed to make tests pass.
 *
 * 精度话术：教学级 L0 量测 schema 自测，非工程级；客户实测数据仅本机使用。
 */

#include "MeasurementCsv.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace {

const char* const kHeader =
    "dose_mJ_cm2,defocus_nm,cd_nm,cd_sigma_nm,sample_count,source";

int g_failures = 0;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
            ++g_failures;                                                       \
        }                                                                       \
    } while (false)

bool has(const std::string& text, const char* needle) {
    return text.find(needle) != std::string::npos;
}

bool has_location_or_column(const std::string& error) {
    return has(error, "第") || has(error, "列") ||
           has(error, "dose_mJ_cm2") || has(error, "defocus_nm") ||
           has(error, "cd_nm") || has(error, "cd_sigma_nm") ||
           has(error, "sample_count") || has(error, "source");
}

EuvMeasurementPoint make_point(double dose, double defocus, double cd,
                               double sigma, int count,
                               const std::string& source) {
    EuvMeasurementPoint point;
    point.dose_mJ_cm2 = dose;
    point.defocus_nm = defocus;
    point.cd_nm = cd;
    point.cd_sigma_nm = sigma;
    point.sample_count = count;
    point.source = source;
    return point;
}

std::string csv_with_row(const std::string& row) {
    return std::string(kHeader) + "\n" + row + "\n";
}

bool same_point(const EuvMeasurementPoint& a, const EuvMeasurementPoint& b) {
    return a.dose_mJ_cm2 == b.dose_mJ_cm2 &&
           a.defocus_nm == b.defocus_nm &&
           a.cd_nm == b.cd_nm &&
           a.cd_sigma_nm == b.cd_sigma_nm &&
           a.sample_count == b.sample_count &&
           a.source == b.source;
}

void expect_reject(const char* name, const std::string& text) {
    EuvMeasurementSet out;
    out.points.push_back(make_point(1.0, 0.0, 1.0, 0.0, 1, "sentinel"));
    std::string error = "not-cleared";
    const bool ok = EuvMeasurementCsv::parse(text, out, &error);
    CHECK(!ok);
    CHECK(out.points.empty());
    CHECK(!error.empty());
    CHECK(has_location_or_column(error));
    std::printf("  reject %-22s: %s\n", name, error.c_str());
}

void test_roundtrip() {
    const std::string text =
        std::string(kHeader) + "\n" +
        "30,0,18.123456789012345,0.7,100,client_A\n" +
        "32.5,-10,17.5,0.9,80,client_B\n" +
        "35,10,16.25,0.6,60,\n";

    EuvMeasurementSet first;
    std::string error;
    CHECK(EuvMeasurementCsv::parse(text, first, &error));
    CHECK(error.empty());
    CHECK(first.points.size() == 3u);

    const std::string csv = EuvMeasurementCsv::to_csv(first);
    CHECK(has(csv, "fidelity_level=teaching_v0.1"));
    CHECK(has(csv, "non-engineering-grade"));
    CHECK(has(csv, "教学级 L0、非工程级；数据来自客户实测，不承诺绝对精度"));
    CHECK(has(csv, kHeader));

    EuvMeasurementSet second;
    error.clear();
    CHECK(EuvMeasurementCsv::parse(csv, second, &error));
    CHECK(error.empty());
    CHECK(second.points.size() == first.points.size());
    if (second.points.size() == first.points.size()) {
        for (std::size_t i = 0u; i < first.points.size(); ++i) {
            CHECK(same_point(first.points[i], second.points[i]));
        }
    }
    std::printf("CSV round-trip: 3 points, 6 fields compared exactly\n");
}

void test_utf8_bom() {
    const std::string bom("\xEF\xBB\xBF", 3u);
    const std::string row = "30,0,18,0.5,10,client_A";

    EuvMeasurementSet out;
    std::string error;
    CHECK(EuvMeasurementCsv::parse(bom + kHeader + "\n" + row + "\n",
                                   out, &error));
    CHECK(error.empty());
    CHECK(out.points.size() == 1u);
    if (out.points.size() == 1u) {
        CHECK(same_point(out.points[0],
                         make_point(30.0, 0.0, 18.0, 0.5, 10, "client_A")));
    }

    // BOM 后先出现注释行时也必须能找到表头。
    out.points.clear();
    error.clear();
    CHECK(EuvMeasurementCsv::parse(
        bom + "# euvlab measurement schema v0.1\n" + kHeader + "\n" + row +
            "\n",
        out, &error));
    CHECK(error.empty());
    CHECK(out.points.size() == 1u);

    std::printf("UTF-8 BOM: leading BOM accepted before header/comment\n");
}

void test_invalid_inputs() {
    expect_reject("empty file", "");
    expect_reject("empty header",
                  "\n30,0,18,0.5,10,client_A\n");
    expect_reject("missing dose column",
                  "defocus_nm,cd_nm,cd_sigma_nm,sample_count,source\n"
                  "0,18,0.5,10,client_A\n");
    expect_reject("NaN dose",
                  csv_with_row("NaN,0,18,0.5,10,client_A"));
    expect_reject("dose = 0",
                  csv_with_row("0,0,18,0.5,10,client_A"));
    expect_reject("cd = 0",
                  csv_with_row("30,0,0,0.5,10,client_A"));
    expect_reject("cd < 0",
                  csv_with_row("30,0,-1,0.5,10,client_A"));
    expect_reject("sigma < 0",
                  csv_with_row("30,0,18,-0.5,10,client_A"));
    expect_reject("sample_count = 0",
                  csv_with_row("30,0,18,0.5,0,client_A"));
    expect_reject("sample_count = 12.5",
                  csv_with_row("30,0,18,0.5,12.5,client_A"));
    expect_reject("unknown extra column",
                  std::string(kHeader) + ",extra_nm\n" +
                  "30,0,18,0.5,10,client_A,bogus\n");
    expect_reject("too few columns",
                  csv_with_row("30,0,18,0.5"));
}

void test_comments_and_crlf() {
    const std::string text =
        "# euvlab measurement comment\r\n"
        "\r\n" +
        std::string(kHeader) + "\r\n"
        "# mid-file comment\r\n"
        "30,0,18,0.5,10,client_A\r\n";

    EuvMeasurementSet out;
    std::string error;
    CHECK(EuvMeasurementCsv::parse(text, out, &error));
    CHECK(error.empty());
    CHECK(out.points.size() == 1u);
    if (!out.points.empty()) {
        CHECK(out.points[0].dose_mJ_cm2 == 30.0);
        CHECK(out.points[0].source == "client_A");
    }
    std::printf("comments and CRLF: parsed 1 point\n");
}

void test_file_roundtrip() {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        "euvlab_measurement_csv_roundtrip.csv";
    const std::string file = path.string();
    std::error_code ec;
    std::filesystem::remove(path, ec);

    EuvMeasurementSet set;
    set.points.push_back(
        make_point(30.123456789012345, -10.0, 18.0, 0.7, 100, "client_A"));
    set.points.push_back(
        make_point(32.5, 0.0, 17.25, 0.0, 1, "client_B, batch 1"));
    set.points.push_back(
        make_point(35.0, 7.75, 16.125, 0.25, 2, "line1\nline2"));

    std::string error;
    CHECK(EuvMeasurementCsv::write_file(file, set, &error));
    CHECK(error.empty());

    EuvMeasurementSet loaded;
    error.clear();
    CHECK(EuvMeasurementCsv::read_file(file, loaded, &error));
    CHECK(error.empty());
    CHECK(loaded.points.size() == set.points.size());
    if (loaded.points.size() == set.points.size()) {
        for (std::size_t i = 0u; i < set.points.size(); ++i) {
            CHECK(same_point(set.points[i], loaded.points[i]));
        }
    }
    std::printf("file round-trip: %s (%zu points)\n", file.c_str(),
                loaded.points.size());

    EuvMeasurementSet missing;
    error.clear();
    CHECK(!EuvMeasurementCsv::read_file(file + ".missing", missing, &error));
    CHECK(missing.points.empty());
    CHECK(!error.empty());
    CHECK(has(error, "无法打开"));

    const std::filesystem::path bad_dir =
        std::filesystem::temp_directory_path() /
        "euvlab_measurement_csv_no_such_dir";
    std::filesystem::remove_all(bad_dir, ec);
    error.clear();
    CHECK(!EuvMeasurementCsv::write_file(
        (bad_dir / "out.csv").string(), set, &error));
    CHECK(!error.empty());
    CHECK(has(error, "无法创建"));

    EuvMeasurementSet invalid;
    invalid.points.push_back(
        make_point(0.0, 0.0, 18.0, 0.5, 10, "client_A"));
    error.clear();
    CHECK(!EuvMeasurementCsv::write_file(file, invalid, &error));
    CHECK(!error.empty());
    CHECK(has(error, "dose_mJ_cm2"));

    std::filesystem::remove(path, ec);
    std::filesystem::remove_all(bad_dir, ec);
}

}  // namespace

int main() {
    test_roundtrip();
    test_utf8_bom();
    test_invalid_inputs();
    test_comments_and_crlf();
    test_file_roundtrip();

    if (g_failures != 0) {
        std::printf("test_measurement_csv: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_measurement_csv: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
