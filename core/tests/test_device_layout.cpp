/*
 * PR7-02 XZ 教学布局 v2（拱形剖面）测试：独立 main + CHECK 风格，不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只验证教学抽象单位 du 下的确定性布局、焦点/锚点关系、
 * 严格参数校验与 JSON 输出；不接真实机台参数，不声明物理精度。
 */

#include "DeviceLayout.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>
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
constexpr double kAnchorTolerance = 1.0e-6;
constexpr double kDesignTolerance = 0.1;  // 反射镜端点与视觉稿锚点的偏差上限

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

double angle_between(EuvDeviceVec2 a, EuvDeviceVec2 b) {
    const double length_a = euv_device_vec_length(a);
    const double length_b = euv_device_vec_length(b);
    if (!(length_a > 0.0) || !(length_b > 0.0)) {
        return std::numeric_limits<double>::infinity();
    }
    double cosine = (a.x * b.x + a.z * b.z) / (length_a * length_b);
    if (cosine > 1.0) {
        cosine = 1.0;
    }
    if (cosine < -1.0) {
        cosine = -1.0;
    }
    return std::acos(cosine);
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

// 复用 euv_device_reflect，验证元件中心光线的入射→反射与设计出射夹角。
double reflection_angle(const EuvDeviceComponent* component,
                        EuvDeviceVec2 center,
                        EuvDeviceVec2 incoming_reference,
                        EuvDeviceVec2 outgoing_reference) {
    if (component == nullptr || component->points.size() != 2u) {
        return std::numeric_limits<double>::infinity();
    }
    const EuvDeviceVec2 tangent = euv_device_vec_normalize(euv_device_vec_sub(
        component->points[1], component->points[0]));
    const EuvDeviceVec2 normal{-tangent.z, tangent.x};
    const EuvDeviceVec2 d_in = euv_device_vec_normalize(
        euv_device_vec_sub(center, incoming_reference));
    const EuvDeviceVec2 expected = euv_device_vec_normalize(
        euv_device_vec_sub(outgoing_reference, center));
    const EuvDeviceVec2 reflected = euv_device_reflect(d_in, normal, nullptr);
    return angle_between(reflected, expected);
}

bool near_endpoint_set(const EuvDeviceComponent* component,
                       EuvDeviceVec2 a,
                       EuvDeviceVec2 b,
                       double tolerance) {
    if (component == nullptr || component->points.size() != 2u) {
        return false;
    }
    return (near_vec(component->points[0], a, tolerance) &&
            near_vec(component->points[1], b, tolerance)) ||
           (near_vec(component->points[0], b, tolerance) &&
            near_vec(component->points[1], a, tolerance));
}

// 从实际折线反推椭圆中心 / rx / rz / 两焦点，避免只断言写死的常量。
bool derive_collector_foci(const EuvDeviceComponent& collector,
                           EuvDeviceVec2* focus_a,
                           EuvDeviceVec2* focus_b,
                           double* center_x,
                           double* radius_x,
                           double* radius_z) {
    if (collector.points.size() != 15u) {
        return false;
    }
    const EuvDeviceVec2 first = collector.points.front();
    const EuvDeviceVec2 vertex = collector.points[7];  // θ=180°
    const double pi = std::acos(-1.0);
    const double theta = 145.0 * pi / 180.0;
    const double cosine = std::cos(theta);
    const double sine = std::sin(theta);
    const double rx = (first.x - vertex.x) / (1.0 + cosine);
    const double rz = first.z / sine;
    if (!std::isfinite(rx) || !std::isfinite(rz) || !(rx > 0.0) ||
        !(rz > 0.0) || rx <= rz) {
        return false;
    }
    const double cx = vertex.x + rx;
    const double c = std::sqrt(rx * rx - rz * rz);
    *focus_a = EuvDeviceVec2{cx - c, vertex.z};
    *focus_b = EuvDeviceVec2{cx + c, vertex.z};
    *center_x = cx;
    *radius_x = rx;
    *radius_z = rz;
    return true;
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
    CHECK(!error.empty());  // 可读中文错误
    CHECK(euv_device_layout_to_json(out) == before);
}

void test_component_order_and_anchors() {
    EuvDeviceLayout layout;
    CHECK(build_layout(nullptr, &layout, "default"));

    const std::vector<std::pair<std::string, EuvDeviceComponentKind> > expected = {
        {"point_source", EuvDeviceComponentKind::PointSource},
        {"droplet_stream", EuvDeviceComponentKind::DropletStream},
        {"laser_beam", EuvDeviceComponentKind::LaserBeam},
        {"collector_mirror", EuvDeviceComponentKind::MirrorPolyline},
        {"illumination_mirror", EuvDeviceComponentKind::MirrorPolyline},
        {"mask", EuvDeviceComponentKind::MaskSegment},
        {"projection_mirror_1", EuvDeviceComponentKind::MirrorPolyline},
        {"projection_mirror_2", EuvDeviceComponentKind::MirrorPolyline},
        {"wafer", EuvDeviceComponentKind::WaferSegment},
        {"stage", EuvDeviceComponentKind::Stage}};
    CHECK(layout.components.size() == expected.size());
    if (layout.components.size() == expected.size()) {
        for (std::size_t i = 0; i < expected.size(); ++i) {
            CHECK(layout.components[i].id == expected[i].first);
            CHECK(layout.components[i].kind == expected[i].second);
            CHECK(layout.components[i].fidelity_level == "teaching_v0.1");
            CHECK(!layout.components[i].label.empty());
            CHECK(!layout.components[i].points.empty());
            for (const EuvDeviceVec2& point : layout.components[i].points) {
                CHECK(std::isfinite(point.x));
                CHECK(std::isfinite(point.z));
                CHECK(point.x >= -280.0 - kAnchorTolerance);
                CHECK(point.x <= 250.0 + kAnchorTolerance);
                CHECK(point.z >= -80.0 - kAnchorTolerance);
                CHECK(point.z <= 80.0 + kAnchorTolerance);
            }
        }
    }

    CHECK(near_vec(layout.source, {-176.0, 0.0}));
    const EuvDeviceComponent* source = find_component(layout, "point_source");
    CHECK(source != nullptr && source->points.size() == 1u);
    if (source != nullptr && source->points.size() == 1u) {
        CHECK(near_vec(source->points[0], {-176.0, 0.0}));
    }
    CHECK(near(layout.emission_half_angle_deg, 16.4));
    CHECK(near(layout.dose_brightness_factor, 1.0));
    CHECK(near(layout.projection_spread_du, 3.62));

    const EuvDeviceComponent* droplet = find_component(layout, "droplet_stream");
    CHECK(droplet != nullptr);
    CHECK(near_endpoint_set(droplet, {-176.0, 70.0}, {-176.0, -40.0},
                            kAnchorTolerance));
    const EuvDeviceComponent* laser = find_component(layout, "laser_beam");
    CHECK(laser != nullptr);
    CHECK(near_endpoint_set(laser, {-280.0, 0.0}, {-176.0, 0.0},
                            kAnchorTolerance));
    if (laser != nullptr && laser->points.size() == 2u) {
        CHECK(near(laser->points[0].z, 0.0));
        CHECK(near(laser->points[1].z, 0.0));
        CHECK(laser->points[0].x < -213.0 && laser->points[1].x > -213.0);
    }

    // 椭圆弧：15 点、端点与顶点；再从折线反推焦点校验光源/IF 关系。
    const EuvDeviceComponent* collector =
        find_component(layout, "collector_mirror");
    CHECK(collector != nullptr);
    if (collector != nullptr) {
        CHECK(collector->points.size() == 15u);
        const double pi = std::acos(-1.0);
        const EuvDeviceVec2 expected_a{
            -123.0 + 90.0 * std::cos(145.0 * pi / 180.0),
            72.7 * std::sin(145.0 * pi / 180.0)};
        const EuvDeviceVec2 expected_b{
            -123.0 + 90.0 * std::cos(215.0 * pi / 180.0),
            72.7 * std::sin(215.0 * pi / 180.0)};
        CHECK(near_vec(collector->points.front(), expected_a,
                       kAnchorTolerance));
        CHECK(near_vec(collector->points.back(), expected_b, kAnchorTolerance));
        CHECK(near_vec(collector->points[7], {-213.0, 0.0}, kAnchorTolerance));
        EuvDeviceVec2 focus_a{0.0, 0.0};
        EuvDeviceVec2 focus_b{0.0, 0.0};
        double cx = 0.0;
        double rx = 0.0;
        double rz = 0.0;
        const bool derived =
            derive_collector_foci(*collector, &focus_a, &focus_b, &cx, &rx, &rz);
        CHECK(derived);
        if (derived) {
            CHECK(near(cx, -123.0, 1.0e-6));
            CHECK(near(rx, 90.0, 1.0e-6));
            CHECK(near(rz, 72.7, 1.0e-6));
            CHECK(euv_device_vec_length(
                      euv_device_vec_sub(focus_a, EuvDeviceVec2{-176.0, 0.0})) <
                  1.0);
            CHECK(euv_device_vec_length(
                      euv_device_vec_sub(focus_b, EuvDeviceVec2{-70.0, 0.0})) <
                  1.0);
        }
    }

    // 反射镜：端点与视觉稿锚点一致（无序比较），中心光线严格反射。
    const EuvDeviceComponent* illumination =
        find_component(layout, "illumination_mirror");
    CHECK(near_endpoint_set(illumination, {24.6, 50.6}, {-4.6, 37.4},
                            kDesignTolerance));
    CHECK(reflection_angle(illumination, {10.0, 44.0}, {-70.0, 0.0},
                           {95.0, 74.0}) < 1.0e-6);
    const EuvDeviceComponent* projection1 =
        find_component(layout, "projection_mirror_1");
    CHECK(near_endpoint_set(projection1, {129.6, 42.9}, {126.4, 21.1},
                            kDesignTolerance));
    CHECK(reflection_angle(projection1, {128.0, 32.0}, {95.0, 74.0},
                           {72.0, -8.0}) < 1.0e-6);
    const EuvDeviceComponent* projection2 =
        find_component(layout, "projection_mirror_2");
    CHECK(near_endpoint_set(projection2, {75.0, 2.6}, {69.0, -18.6},
                            kDesignTolerance));
    CHECK(reflection_angle(projection2, {72.0, -8.0}, {128.0, 32.0},
                           {95.0, -63.0}) < 1.0e-6);

    const EuvDeviceComponent* mask = find_component(layout, "mask");
    CHECK(near_endpoint_set(mask, {45.0, 74.0}, {145.0, 74.0},
                            kAnchorTolerance));
    if (mask != nullptr && mask->points.size() == 2u) {
        CHECK(near(mask->points[0].z, mask->points[1].z));
    }
    const EuvDeviceComponent* wafer = find_component(layout, "wafer");
    CHECK(near_endpoint_set(wafer, {55.0, -63.0}, {135.0, -63.0},
                            kAnchorTolerance));
    if (wafer != nullptr && wafer->points.size() == 2u) {
        CHECK(near(wafer->points[0].z, wafer->points[1].z));
    }
    const EuvDeviceComponent* stage = find_component(layout, "stage");
    CHECK(stage != nullptr && stage->points.size() == 5u);
    if (stage != nullptr && stage->points.size() == 5u) {
        CHECK(near_vec(stage->points[0], {45.0, -80.0}));
        CHECK(near_vec(stage->points[1], {145.0, -80.0}));
        CHECK(near_vec(stage->points[2], {145.0, -68.0}));
        CHECK(near_vec(stage->points[3], {45.0, -68.0}));
        CHECK(near_vec(stage->points[4], stage->points[0]));
    }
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
    nlohmann::json bad_source = nlohmann::json::parse(R"({"source":[]})");
    expect_invalid(bad_source, "source container");
    nlohmann::json bad_optics = nlohmann::json::parse(R"({"optics":"x"})");
    expect_invalid(bad_optics, "optics container");
    nlohmann::json bad_peb =
        nlohmann::json::parse(R"({"resist":{"peb":[]}})");
    expect_invalid(bad_peb, "peb container");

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

void test_defocus_extremes_are_finite() {
    for (int defocus : {-200, 200}) {
        const nlohmann::json config = with_path("optics.defocus", defocus);
        EuvDeviceLayout layout;
        CHECK(build_layout(&config, &layout, "defocus extreme"));
        const double offset = 0.05 * defocus;
        for (const EuvDeviceComponent& component : layout.components) {
            for (const EuvDeviceVec2& point : component.points) {
                CHECK(std::isfinite(point.x));
                CHECK(std::isfinite(point.z));
            }
        }
        const EuvDeviceComponent* wafer = find_component(layout, "wafer");
        const EuvDeviceComponent* stage = find_component(layout, "stage");
        CHECK(wafer != nullptr && stage != nullptr);
        if (wafer != nullptr && wafer->points.size() == 2u) {
            CHECK(near(wafer->points[0].z, -63.0 + offset));
            CHECK(near(wafer->points[1].z, -63.0 + offset));
        }
        if (stage != nullptr && stage->points.size() == 5u) {
            CHECK(near(stage->points[0].z, -80.0 + offset));
            CHECK(near(stage->points[2].z, -68.0 + offset));
        }
        const std::string text = euv_device_layout_to_json(layout);
        CHECK(text.find("nan") == std::string::npos);
        CHECK(text.find("inf") == std::string::npos);
    }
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
    CHECK(parsed.size() == 2u);  // 不新增响应顶层字段
    CHECK(parsed.contains("components"));
    CHECK(parsed.contains("mapping"));
    CHECK(parsed["components"].is_array());
    CHECK(parsed["components"].size() == 10u);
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
    const nlohmann::json& mapping = parsed["mapping"];
    CHECK(mapping["source"].get<std::string>() == "assumption");
    CHECK(mapping["fidelity_level"].get<std::string>() == "teaching_v0.1");
    CHECK(near(mapping["emission_half_angle_deg"].get<double>(), 16.4));
    CHECK(near(mapping["dose_brightness_factor"].get<double>(), 1.0));
    CHECK(near(mapping["projection_spread_du"].get<double>(), 3.62));
    CHECK(near(mapping["defocus_offset_du"].get<double>(), 0.0));
    CHECK(near(mapping["peb_diffusion_nm"].get<double>(), 5.0));
    CHECK(mapping.contains("if_x_du"));
    CHECK(mapping.contains("if_z_du"));
    CHECK(mapping.contains("collector_foci_du"));
    CHECK(near(mapping["if_x_du"].get<double>(), -70.0));
    CHECK(near(mapping["if_z_du"].get<double>(), 0.0));
    CHECK(mapping["collector_foci_du"].is_array());
    CHECK(mapping["collector_foci_du"].size() == 2u);
    if (mapping["collector_foci_du"].size() == 2u) {
        const nlohmann::json& focus_a = mapping["collector_foci_du"][0];
        const nlohmann::json& focus_b = mapping["collector_foci_du"][1];
        CHECK(focus_a.is_array() && focus_a.size() == 2);
        CHECK(focus_b.is_array() && focus_b.size() == 2);
        CHECK(near(focus_a[0].get<double>(), -176.054, 0.01));
        CHECK(near(focus_a[1].get<double>(), 0.0));
        CHECK(near(focus_b[0].get<double>(), -69.946, 0.01));
        CHECK(near(focus_b[1].get<double>(), 0.0));
    }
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
    test_component_order_and_anchors();
    test_parameter_mapping_isolation();
    test_strict_validation();
    test_defocus_extremes_are_finite();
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
