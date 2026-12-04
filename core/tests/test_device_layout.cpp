/*
 * PR6-03 XZ 教学布局测试：独立 main + CHECK 风格，不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只验证教学抽象单位 du 下的确定性布局、严格参数校验
 * 与 JSON 输出；不接真实机台参数，不声明物理精度。
 */

#include "DeviceLayout.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <set>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);   \
            ++g_failures;                                                      \
        }                                                                      \
    } while (false)

constexpr double kTolerance = 1.0e-9;

bool near(double actual, double expected, double tolerance = kTolerance) {
    return std::isfinite(actual) && std::isfinite(expected) &&
           std::fabs(actual - expected) <= tolerance;
}

bool near_vec(EuvDeviceVec2 actual,
              EuvDeviceVec2 expected,
              double tolerance = kTolerance) {
    return near(actual.x, expected.x, tolerance) &&
           near(actual.z, expected.z, tolerance);
}

EuvDeviceVec2 midpoint(EuvDeviceVec2 a, EuvDeviceVec2 b) {
    return EuvDeviceVec2{(a.x + b.x) / 2.0, (a.z + b.z) / 2.0};
}

const EuvDeviceComponent* find_component(const EuvDeviceLayout& layout,
                                         const std::string& id) {
    for (const EuvDeviceComponent& component : layout.components) {
        if (component.id == id) {
            return &component;
        }
    }
    return nullptr;
}

bool segment_reflects(const EuvDeviceComponent* component,
                      EuvDeviceVec2 center,
                      EuvDeviceVec2 incoming_reference,
                      EuvDeviceVec2 outgoing_reference) {
    if (component == nullptr || component->points.size() != 2u) {
        return false;
    }
    const EuvDeviceVec2 tangent = euv_device_vec_normalize(euv_device_vec_sub(
        component->points[1], component->points[0]));
    const EuvDeviceVec2 normal{-tangent.z, tangent.x};
    const EuvDeviceVec2 d_in = euv_device_vec_normalize(
        euv_device_vec_sub(center, incoming_reference));
    const EuvDeviceVec2 expected = euv_device_vec_normalize(
        euv_device_vec_sub(outgoing_reference, center));
    const EuvDeviceVec2 reflected = euv_device_reflect(d_in, normal, nullptr);
    return near_vec(reflected, expected, 1.0e-7);
}

bool same_points(const EuvDeviceComponent& a, const EuvDeviceComponent& b) {
    if (a.points.size() != b.points.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.points.size(); ++i) {
        if (a.points[i].x != b.points[i].x || a.points[i].z != b.points[i].z) {
            return false;
        }
    }
    return true;
}

bool same_components(const EuvDeviceLayout& a, const EuvDeviceLayout& b) {
    if (a.components.size() != b.components.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.components.size(); ++i) {
        const EuvDeviceComponent& left = a.components[i];
        const EuvDeviceComponent& right = b.components[i];
        if (left.id != right.id || left.kind != right.kind ||
            left.label != right.label ||
            left.fidelity_level != right.fidelity_level ||
            !same_points(left, right)) {
            return false;
        }
    }
    return true;
}

bool same_layout(const EuvDeviceLayout& a, const EuvDeviceLayout& b) {
    return same_components(a, b) && a.source.x == b.source.x &&
           a.source.z == b.source.z &&
           a.emission_half_angle_deg == b.emission_half_angle_deg &&
           a.dose_brightness_factor == b.dose_brightness_factor &&
           a.projection_spread_du == b.projection_spread_du &&
           a.params.sigma == b.params.sigma && a.params.dose == b.params.dose &&
           a.params.na == b.params.na &&
           a.params.defocus_nm == b.params.defocus_nm &&
           a.params.peb_diffusion_nm == b.params.peb_diffusion_nm;
}

bool build_layout(const nlohmann::json* config,
                  EuvDeviceLayout* out,
                  const char* label) {
    (void)label;
    std::string error = "sentinel";
    const bool ok = euv_device_build_layout(config, out, &error);
    CHECK(ok);
    CHECK(error.empty());
    return ok;
}

nlohmann::json with_path(const std::string& path, const nlohmann::json& value) {
    nlohmann::json root;
    if (path == "source.sigma" || path == "source.dose") {
        root["source"][path.substr(path.find('.') + 1)] = value;
    } else if (path == "optics.na" || path == "optics.defocus") {
        root["optics"][path.substr(path.find('.') + 1)] = value;
    } else {
        root["resist"]["peb"]["diffusion_nm"] = value;
    }
    return root;
}

void expect_invalid(const nlohmann::json& bad, const char* label) {
    (void)label;
    EuvDeviceLayout out;
    out.source = EuvDeviceVec2{-1.0, -2.0};
    out.emission_half_angle_deg = -123.0;
    out.dose_brightness_factor = -456.0;
    out.projection_spread_du = -789.0;
    out.params.sigma = -0.5;
    out.components.push_back(EuvDeviceComponent{
        "sentinel", EuvDeviceComponentKind::Stage,
        {EuvDeviceVec2{-3.0, -4.0}}, "sentinel", "teaching_v0.1"});
    const std::string before = euv_device_layout_to_json(out);

    std::string error = "untouched";
    const bool ok = euv_device_build_layout(&bad, &out, &error);
    CHECK(!ok);
    CHECK(!error.empty());
    CHECK(euv_device_layout_to_json(out) == before);
}

void test_default_layout() {
    EuvDeviceLayout layout;
    CHECK(build_layout(nullptr, &layout, "default"));

    const std::set<std::string> expected_ids = {
        "point_source",        "droplet_stream",      "laser_beam",
        "collector_mirror",    "illumination_mirror", "mask",
        "projection_mirror_1", "projection_mirror_2", "wafer", "stage"};
    std::set<std::string> actual_ids;
    for (const EuvDeviceComponent& component : layout.components) {
        actual_ids.insert(component.id);
        CHECK(component.fidelity_level == "teaching_v0.1");
        CHECK(!component.label.empty());
        CHECK(!component.points.empty());
        for (const EuvDeviceVec2& point : component.points) {
            CHECK(std::isfinite(point.x));
            CHECK(std::isfinite(point.z));
        }
    }
    CHECK(actual_ids == expected_ids);

    CHECK(near_vec(layout.source, {-220.0, 0.0}));
    const EuvDeviceComponent* source = find_component(layout, "point_source");
    CHECK(source != nullptr);
    if (source != nullptr) {
        CHECK(source->points.size() == 1u);
        CHECK(near_vec(source->points[0], {-220.0, 0.0}));
    }

    CHECK(near(layout.emission_half_angle_deg, 16.4));
    CHECK(near(layout.dose_brightness_factor, 1.0));
    CHECK(near(layout.projection_spread_du, 3.62));

    const EuvDeviceComponent* droplet = find_component(layout, "droplet_stream");
    CHECK(droplet != nullptr && droplet->points.size() == 2u);
    if (droplet != nullptr && droplet->points.size() == 2u) {
        CHECK(near_vec(droplet->points[0], {-220.0, 80.0}));
        CHECK(near_vec(droplet->points[1], {-220.0, -80.0}));
    }
    const EuvDeviceComponent* laser = find_component(layout, "laser_beam");
    CHECK(laser != nullptr && laser->points.size() == 2u);
    if (laser != nullptr && laser->points.size() == 2u) {
        CHECK(near_vec(laser->points[0], {-280.0, -50.0}));
        CHECK(near_vec(laser->points[1], {-220.0, 0.0}));
    }

    const EuvDeviceComponent* collector =
        find_component(layout, "collector_mirror");
    const EuvDeviceComponent* illumination =
        find_component(layout, "illumination_mirror");
    const EuvDeviceComponent* mask = find_component(layout, "mask");
    const EuvDeviceComponent* projection1 =
        find_component(layout, "projection_mirror_1");
    const EuvDeviceComponent* projection2 =
        find_component(layout, "projection_mirror_2");
    const EuvDeviceComponent* wafer = find_component(layout, "wafer");
    CHECK(collector != nullptr && illumination != nullptr && mask != nullptr &&
          projection1 != nullptr && projection2 != nullptr && wafer != nullptr);
    if (collector != nullptr && collector->points.size() == 2u) {
        CHECK(near_vec(midpoint(collector->points[0], collector->points[1]),
                       {-150.0, 0.0}));
    }
    if (illumination != nullptr && illumination->points.size() == 2u) {
        CHECK(near_vec(midpoint(illumination->points[0], illumination->points[1]),
                       {-60.0, 60.0}));
    }
    if (mask != nullptr && mask->points.size() == 2u) {
        CHECK(near_vec(midpoint(mask->points[0], mask->points[1]),
                       {60.0, 80.0}));
    }
    if (projection1 != nullptr && projection1->points.size() == 2u) {
        CHECK(near_vec(midpoint(projection1->points[0], projection1->points[1]),
                       {150.0, 20.0}));
    }
    if (projection2 != nullptr && projection2->points.size() == 2u) {
        CHECK(near_vec(midpoint(projection2->points[0], projection2->points[1]),
                       {200.0, -20.0}));
    }
    if (wafer != nullptr && wafer->points.size() == 2u) {
        CHECK(near_vec(midpoint(wafer->points[0], wafer->points[1]),
                       {250.0, -40.0}));
    }

    // 架构师对抗断言：每个反射式元件的中心光线必须按布局参考方向反射。
    CHECK(segment_reflects(collector, {-150.0, 0.0}, {-220.0, 0.0},
                           {-60.0, 60.0}));
    CHECK(segment_reflects(illumination, {-60.0, 60.0}, {-150.0, 0.0},
                           {60.0, 80.0}));
    CHECK(segment_reflects(mask, {60.0, 80.0}, {-60.0, 60.0},
                           {150.0, 20.0}));
    CHECK(segment_reflects(projection1, {150.0, 20.0}, {60.0, 80.0},
                           {200.0, -20.0}));
    CHECK(segment_reflects(projection2, {200.0, -20.0}, {150.0, 20.0},
                           {250.0, -40.0}));
}

void test_parameter_mapping_isolation() {
    EuvDeviceLayout base;
    CHECK(build_layout(nullptr, &base, "base"));

    const nlohmann::json sigma_config = with_path("source.sigma", 1.0);
    EuvDeviceLayout sigma;
    CHECK(build_layout(&sigma_config, &sigma, "sigma"));
    CHECK(near(sigma.emission_half_angle_deg, 20.0));
    CHECK(sigma.dose_brightness_factor == base.dose_brightness_factor);
    CHECK(sigma.projection_spread_du == base.projection_spread_du);
    CHECK(sigma.params.sigma == 1.0);
    CHECK(same_components(sigma, base));
    CHECK(sigma.source.x == base.source.x && sigma.source.z == base.source.z);

    const nlohmann::json dose_config = with_path("source.dose", 60.0);
    EuvDeviceLayout dose;
    CHECK(build_layout(&dose_config, &dose, "dose"));
    CHECK(near(dose.dose_brightness_factor, 2.0));
    CHECK(dose.emission_half_angle_deg == base.emission_half_angle_deg);
    CHECK(dose.projection_spread_du == base.projection_spread_du);
    CHECK(same_components(dose, base));

    const nlohmann::json na_config = with_path("optics.na", 0.2);
    EuvDeviceLayout na;
    CHECK(build_layout(&na_config, &na, "na"));
    CHECK(near(na.projection_spread_du, 4.4));
    CHECK(na.emission_half_angle_deg == base.emission_half_angle_deg);
    CHECK(na.dose_brightness_factor == base.dose_brightness_factor);
    CHECK(same_components(na, base));

    const nlohmann::json defocus_config = with_path("optics.defocus", 100.0);
    EuvDeviceLayout defocus;
    CHECK(build_layout(&defocus_config, &defocus, "defocus"));
    CHECK(near(defocus.params.defocus_nm, 100.0));
    CHECK(defocus.emission_half_angle_deg == base.emission_half_angle_deg);
    CHECK(defocus.dose_brightness_factor == base.dose_brightness_factor);
    CHECK(defocus.projection_spread_du == base.projection_spread_du);
    CHECK(defocus.source.x == base.source.x && defocus.source.z == base.source.z);

    for (const EuvDeviceLayout* layout : {&base, &defocus}) {
        const EuvDeviceComponent* wafer = find_component(*layout, "wafer");
        const EuvDeviceComponent* stage = find_component(*layout, "stage");
        CHECK(wafer != nullptr && stage != nullptr);
        if (wafer != nullptr && !wafer->points.empty()) {
            CHECK(near(wafer->points[0].z, layout == &base ? -60.0 : -55.0));
        }
        if (stage != nullptr && !stage->points.empty()) {
            CHECK(near(stage->points[0].z, layout == &base ? -87.0 : -82.0));
        }
    }
    CHECK(defocus.components.size() == base.components.size());
    for (std::size_t i = 0; i < base.components.size(); ++i) {
        if (base.components[i].id == "wafer" ||
            base.components[i].id == "stage") {
            CHECK(base.components[i].points.size() ==
                  defocus.components[i].points.size());
            for (std::size_t j = 0; j < base.components[i].points.size(); ++j) {
                CHECK(near(defocus.components[i].points[j].x,
                           base.components[i].points[j].x));
                CHECK(near(defocus.components[i].points[j].z,
                           base.components[i].points[j].z + 5.0));
            }
        } else {
            CHECK(same_points(base.components[i], defocus.components[i]));
        }
    }

    const nlohmann::json peb_config =
        with_path("resist.peb.diffusion_nm", 20.0);
    EuvDeviceLayout peb;
    CHECK(build_layout(&peb_config, &peb, "peb"));
    CHECK(near(peb.params.peb_diffusion_nm, 20.0));
    CHECK(!same_layout(peb, base));  // 仅 params 中记录 peb 元数据。
    CHECK(same_components(peb, base));
    CHECK(peb.emission_half_angle_deg == base.emission_half_angle_deg);
    CHECK(peb.projection_spread_du == base.projection_spread_du);
}

void test_strict_validation() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    expect_invalid(with_path("source.sigma", "0.7"), "sigma type");
    expect_invalid(with_path("source.sigma", nan), "sigma nan");
    expect_invalid(with_path("source.sigma", inf), "sigma inf");
    expect_invalid(with_path("source.sigma", 1.01), "sigma high");
    expect_invalid(with_path("source.sigma", -0.01), "sigma low");
    expect_invalid(with_path("source.dose", false), "dose type");
    expect_invalid(with_path("source.dose", nan), "dose nan");
    expect_invalid(with_path("source.dose", 100.01), "dose high");
    expect_invalid(with_path("optics.na", "x"), "na type");
    expect_invalid(with_path("optics.na", inf), "na inf");
    expect_invalid(with_path("optics.na", 0.09), "na low");
    expect_invalid(with_path("optics.na", 0.61), "na high");
    expect_invalid(with_path("optics.defocus", nullptr), "defocus type");
    expect_invalid(with_path("optics.defocus", nan), "defocus nan");
    expect_invalid(with_path("optics.defocus", -200.01), "defocus low");
    expect_invalid(with_path("optics.defocus", 200.01), "defocus high");
    expect_invalid(with_path("resist.peb.diffusion_nm", 30.01), "peb high");
    expect_invalid(with_path("resist.peb.diffusion_nm", -0.01), "peb low");
    expect_invalid(with_path("resist.peb.diffusion_nm", nan), "peb nan");

    nlohmann::json bad_root = nlohmann::json::array();
    expect_invalid(bad_root, "root array");

    EuvDeviceLayout out;
    CHECK(!euv_device_build_layout(nullptr, nullptr, nullptr));

    // 未知字段不影响构建；成功路径 error 必须清空。
    nlohmann::json extras = nlohmann::json::parse(
        R"({"source":{"sigma":0.5,"shape":"circle","unused":{"a":1}},)"
        R"("optics":{"na":0.4,"unknown":[1,2]},"resist":{"peb":{"diffusion_nm":7,"extra":true}},"other":"ignored"})");
    std::string error = "sentinel";
    CHECK(euv_device_build_layout(&extras, &out, &error));
    CHECK(error.empty());
    CHECK(near(out.emission_half_angle_deg, 14.0));
    CHECK(near(out.params.peb_diffusion_nm, 7.0));
}

void test_null_equals_empty_config() {
    EuvDeviceLayout null_layout;
    EuvDeviceLayout empty_layout;
    const nlohmann::json empty = nlohmann::json::object();
    CHECK(build_layout(nullptr, &null_layout, "null"));
    CHECK(build_layout(&empty, &empty_layout, "empty"));
    CHECK(same_layout(null_layout, empty_layout));
    CHECK(euv_device_layout_to_json(null_layout) ==
          euv_device_layout_to_json(empty_layout));
}

void test_json_output() {
    EuvDeviceLayout layout;
    CHECK(build_layout(nullptr, &layout, "json layout"));
    const std::string text = euv_device_layout_to_json(layout);
    nlohmann::json parsed;
    bool parsed_ok = false;
    try {
        parsed = nlohmann::json::parse(text);
        parsed_ok = true;
    } catch (const std::exception&) {
        parsed_ok = false;
    }
    CHECK(parsed_ok);
    if (!parsed_ok) {
        return;
    }
    CHECK(parsed.is_object());
    CHECK(parsed.contains("components"));
    CHECK(parsed.contains("mapping"));
    CHECK(parsed["components"].is_array());
    CHECK(parsed["components"].size() == layout.components.size());
    for (const nlohmann::json& item : parsed["components"]) {
        CHECK(item.contains("id") && item["id"].is_string());
        CHECK(item.contains("kind") && item["kind"].is_string());
        CHECK(item.contains("points") && item["points"].is_array());
        CHECK(item.contains("label") && item["label"].is_string());
        CHECK(item.contains("fidelity_level") &&
              item["fidelity_level"].is_string());
        CHECK(item["fidelity_level"].get<std::string>() == "teaching_v0.1");
        for (const nlohmann::json& point : item["points"]) {
            CHECK(point.is_array() && point.size() == 2);
            CHECK(point[0].is_number() && point[1].is_number());
        }
    }
    CHECK(parsed["mapping"]["source"].get<std::string>() == "assumption");
    CHECK(parsed["mapping"]["fidelity_level"].get<std::string>() ==
          "teaching_v0.1");
    CHECK(near(parsed["mapping"]["emission_half_angle_deg"].get<double>(),
               16.4));
    CHECK(near(parsed["mapping"]["dose_brightness_factor"].get<double>(), 1.0));
    CHECK(near(parsed["mapping"]["projection_spread_du"].get<double>(), 3.62));
    CHECK(near(parsed["mapping"]["defocus_offset_du"].get<double>(), 0.0));
    CHECK(near(parsed["mapping"]["peb_diffusion_nm"].get<double>(), 5.0));
}

void test_determinism() {
    const nlohmann::json config = nlohmann::json::parse(
        R"({"source":{"sigma":0.42,"dose":55},"optics":{"na":0.25,"defocus":-17},"resist":{"peb":{"diffusion_nm":12}}})");
    EuvDeviceLayout first;
    EuvDeviceLayout second;
    CHECK(build_layout(&config, &first, "first"));
    CHECK(build_layout(&config, &second, "second"));
    CHECK(same_layout(first, second));
    CHECK(euv_device_layout_to_json(first) == euv_device_layout_to_json(second));
}

}  // namespace

int main() {
    test_default_layout();
    test_parameter_mapping_isolation();
    test_strict_validation();
    test_null_equals_empty_config();
    test_json_output();
    test_determinism();

    if (g_failures != 0) {
        std::printf("test_device_layout: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_device_layout: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
