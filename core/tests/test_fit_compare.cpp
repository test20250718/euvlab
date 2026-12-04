/*
 * PR4-02 unit tests: fit_compare JSON envelope + euv_field("fit_compare").
 *
 * 教学级 L0 / 非工程级。CSV 中的 CD 是近似教学值，source 明确写
 * synthetic_test（含一个带逗号/引号的转义样例），不声称来自真实机台。
 * 独立 main + CHECK 风格；不依赖测试框架。
 */

// The ABI implementation is linked into the test binary, not imported.
#define EUV_API_EXPORTS
#include <euv/api.h>

#include "Json.h"

#include <cmath>
#include <cstdio>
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

const char kConfig[] = R"({
    "mode":"teaching",
    "source":{"shape":"circle","sigma":0.3,"dose":30.0,"wavelength":13.5},
    "mask":{"type":"1d_line_space","pitch":100.0,"cd":50.0},
    "optics":{"na":0.33,"defocus":0.0},
    "resist":{
        "dill":{"a":0.001,"b":0.05,"c":0.5,"thickness_nm":30.0},
        "peb":{"diffusion_nm":5.0,"reaction_rate":0.02,"dt":1.0},
        "develop":{"threshold":0.7,"mack_n":4.0,"mack_m":0.0,"develop_time":30.0},
        "shot_noise":{"enabled":true,"seed":12345}
    },
    "metrology":{
        "target_cd_nm":50.0,
        "cd":{"target_nm":50.0},
        "nils":{"threshold":0.3},
        "ler":{"seed":12345,"amplitude_nm":1.0,"edge_sample_nm":2.0,"correlation_length_nm":20.0}
    }
})";

const char kCsv[] =
    "dose_mJ_cm2,defocus_nm,cd_nm,cd_sigma_nm,sample_count,source\n"
    "26,-50,55.0,0.8,10,synthetic_test\\, batch \\\"A\\\"\n"
    "30,-50,52.0,0.7,12,synthetic_test\n"
    "34,-50,54.0,0.6,9,synthetic_test\n"
    "26,50,55.5,0.8,10,synthetic_test\n"
    "30,50,52.5,0.7,12,synthetic_test\n"
    "34,50,54.5,0.6,9,synthetic_test\n";

const char kHeader[] =
    "dose_mJ_cm2,defocus_nm,cd_nm,cd_sigma_nm,sample_count,source\n";

std::string make_request(const std::string& measurements) {
    nlohmann::json request;
    request["cmd"] = "fit_compare";
    request["config"] = nlohmann::json::parse(kConfig);
    request["measurements"] = measurements;
    return request.dump();
}

// Copy the JSON reply before any further ABI call, as required by the ABI.
std::string exec_and_copy(int32_t handle, const std::string& request,
                          int32_t& status) {
    const char* raw = nullptr;
    status = euv_exec(handle, request.c_str(), &raw);
    return raw != nullptr ? std::string(raw) : std::string();
}

void test_fit_compare_ok_and_field() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }

    int32_t status = EUV_ERR_INTERNAL;
    const std::string json = exec_and_copy(handle, make_request(kCsv), status);
    CHECK(status == EUV_OK);

    EuvJson document;
    const bool parsed = EuvJson::try_parse(json, document);
    CHECK(parsed);
    if (!parsed) {
        euv_destroy(handle);
        return;
    }
    CHECK(document.get_bool("ok", false));
    const nlohmann::json& result = document.raw()["result"];
    CHECK(result.value("status", std::string()) == "ok");
    CHECK(result.value("fidelity_level", std::string()) == "teaching_v0.1");
    CHECK(result.value("axis", std::string()) == "dose");
    CHECK(result.value("field_name", std::string()) == "fit_compare");
    CHECK(result.value("field_width", 0) == 11);
    CHECK(result.value("field_height", 0) == 5);
    CHECK(result.value("field_dx", 0.0) > 0.0);
    CHECK(result.value("field_dy", 0) == 1);

    const nlohmann::json& groups = result["focus_groups"];
    CHECK(groups.is_array());
    CHECK(groups.size() == 2u);
    if (!groups.is_array() || groups.size() != 2u) {
        euv_destroy(handle);
        return;
    }

    for (std::size_t g = 0u; g < groups.size(); ++g) {
        const nlohmann::json& group = groups[g];
        const double focus = group.value("defocus_nm", 0.0);
        CHECK(std::isfinite(focus));
        CHECK(g == 0u ? std::fabs(focus + 50.0) < 1e-9
                      : std::fabs(focus - 50.0) < 1e-9);

        const nlohmann::json& measured = group["measured"];
        const nlohmann::json& predicted = group["predicted"];
        CHECK(measured.is_array());
        CHECK(predicted.is_array());
        CHECK(measured.size() == 3u);
        CHECK(predicted.size() == 11u);
        if (!measured.is_array() || !predicted.is_array() ||
            measured.size() != 3u || predicted.size() != 11u) {
            continue;
        }

        double previous_dose = -1.0e100;
        for (const auto& sample : predicted) {
            const double dose = sample.value("dose", 0.0);
            const double cd = sample.value("cd", 0.0);
            CHECK(std::isfinite(dose));
            CHECK(std::isfinite(cd));
            CHECK(cd > 0.0);
            CHECK(dose > previous_dose);
            previous_dose = dose;
        }
        CHECK(std::fabs(predicted[0].value("dose", 0.0) - 26.0) < 1e-6);
        CHECK(std::fabs(predicted[10].value("dose", 0.0) - 34.0) < 1e-6);

        for (const auto& sample : measured) {
            CHECK(std::isfinite(sample.value("dose", 0.0)));
            CHECK(std::isfinite(sample.value("cd", 0.0)));
            CHECK(std::isfinite(sample.value("sigma", 0.0)));
            CHECK(sample.value("count", 0) > 0);
            CHECK(!sample.value("source", std::string()).empty());
        }
    }

    // source 含逗号与双引号时必须在 JSON 中正确转义并还原。
    const std::string source =
        groups[0]["measured"][0].value("source", std::string());
    CHECK(source == "synthetic_test, batch \"A\"");
    if (source != "synthetic_test, batch \"A\"") {
        std::printf("  source round-trip: [%s]\n", source.c_str());
    }

    bool has_nan_note = false;
    for (const auto& note : result["notes"]) {
        if (note.get<std::string>().find("NaN") != std::string::npos) {
            has_nan_note = true;
        }
    }
    CHECK(has_nan_note);

    EuvField field = {nullptr, 0, 0, 0.0f, 0.0f};
    CHECK(euv_field(handle, "fit_compare", &field) == EUV_OK);
    CHECK(field.data != nullptr);
    CHECK(field.width == 11);
    CHECK(field.height == 5);
    CHECK(std::fabs(static_cast<double>(field.dx_nm) -
                    result.value("field_dx", 0.0)) < 1e-4);
    CHECK(field.dy_nm == 1.0f);
    if (field.data == nullptr || field.width != 11 || field.height != 5) {
        euv_destroy(handle);
        return;
    }

    const std::vector<float> values(
        field.data, field.data + static_cast<std::size_t>(field.width) *
                                     static_cast<std::size_t>(field.height));

    // row0：唯一的剂量轴，严格递增。
    for (int i = 0; i < 11; ++i) {
        CHECK(std::isfinite(values[i]));
        if (i > 0) {
            CHECK(values[i] > values[i - 1]);
        }
    }
    CHECK(std::fabs(values[0] - 26.0f) < 1e-4f);
    CHECK(std::fabs(values[10] - 34.0f) < 1e-4f);

    // row1/row2：实测点落在 26/30/34，步长 0.8，对应格点索引 0/5/10；
    // 其余格点必须是 NaN（该剂量点没有对应实测点）。
    for (int row = 1; row <= 2; ++row) {
        for (int i = 0; i < 11; ++i) {
            const float value = values[static_cast<std::size_t>(row) * 11u + i];
            const bool expected_measured = (i == 0 || i == 5 || i == 10);
            CHECK(expected_measured == std::isfinite(value));
            if (expected_measured) {
                CHECK(value > 0.0f);
            }
        }
    }
    CHECK(std::fabs(values[11 + 0] - 55.0f) < 1e-4f);
    CHECK(std::fabs(values[11 + 5] - 52.0f) < 1e-4f);
    CHECK(std::fabs(values[11 + 10] - 54.0f) < 1e-4f);

    // row3/row4：预测行必须全部有限且为正，和实测行共享 row0 剂量坐标。
    for (int row = 3; row <= 4; ++row) {
        for (int i = 0; i < 11; ++i) {
            const float value = values[static_cast<std::size_t>(row) * 11u + i];
            CHECK(std::isfinite(value));
            CHECK(value > 0.0f);
        }
    }

    std::printf("fit_compare JSON: groups=2, measured=3/group, "
                "predicted=11/group, doses 26..34 step=%.4f\n",
                result.value("field_dx", 0.0));
    std::printf("fit_compare field: 11x5 row0 monotone; "
                "measured cells 0/5/10 finite, others NaN; "
                "predicted rows all finite\n");

    euv_destroy(handle);
}

void expect_reject(const char* label, const std::string& measurements) {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    if (handle < 0) {
        return;
    }
    int32_t status = EUV_OK;
    (void)exec_and_copy(handle, make_request(measurements), status);
    CHECK(status != 0);
    const char* error = euv_last_error(handle);
    CHECK(error != nullptr);
    CHECK(error != nullptr && std::string(error).size() > 0u);
    if (error != nullptr) {
        std::printf("  reject %-18s: %s\n", label, error);
    }
    euv_destroy(handle);
}

void test_fit_compare_rejects_bad_input() {
    expect_reject("empty", "");
    expect_reject("bad csv", "dose,defocus\n30,0\n");
    expect_reject("non-finite dose",
                  std::string(kHeader) + "NaN,0,50,1,10,synthetic_test\n");
    expect_reject("no data rows", kHeader);
}

}  // namespace

int main() {
    test_fit_compare_ok_and_field();
    test_fit_compare_rejects_bad_input();

    if (g_failures != 0) {
        std::printf("test_fit_compare: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_fit_compare: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
