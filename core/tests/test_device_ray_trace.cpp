/*
 * PR7-03 光线追迹 v2 测试：独立 main + CHECK 风格，不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只验证拱形布局 v2 上的朝 -x 发射、IF waypoint、
 * 五跳路径、掩模吸收带的几何判定与相对指标；不接真实机台参数，不声明物理精度。
 */

#include "DeviceRayTrace.h"

#include "DeviceLayout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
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
constexpr std::size_t kBins = 8u;
const EuvDeviceVec2 kIfPoint{-70.0, 0.0};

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

bool is_reason(const std::string& reason) {
    return reason == "wafer_hit" || reason == "missed" ||
           reason == "mask_absorbed";
}

bool build_layout(const nlohmann::json* config, EuvDeviceLayout* out) {
    std::string error;
    const bool ok = euv_device_build_layout(config, out, &error);
    if (!ok) {
        std::printf("FAIL layout build: %s\n", error.c_str());
        ++g_failures;
    }
    return ok;
}

bool same_result(const EuvDeviceTraceResult& a,
                 const EuvDeviceTraceResult& b) {
    if (a.rays.size() != b.rays.size() || a.hits.size() != b.hits.size() ||
        a.throughput != b.throughput || a.uniformity != b.uniformity) {
        return false;
    }
    for (std::size_t i = 0; i < a.rays.size(); ++i) {
        const EuvDeviceRay& left = a.rays[i];
        const EuvDeviceRay& right = b.rays[i];
        if (left.id != right.id || left.intensity != right.intensity ||
            left.bounces != right.bounces ||
            left.terminated_reason != right.terminated_reason ||
            left.points.size() != right.points.size()) {
            return false;
        }
        for (std::size_t j = 0; j < left.points.size(); ++j) {
            if (left.points[j].x != right.points[j].x ||
                left.points[j].z != right.points[j].z) {
                return false;
            }
        }
    }
    for (std::size_t i = 0; i < a.hits.size(); ++i) {
        if (a.hits[i].ray_id != b.hits[i].ray_id ||
            a.hits[i].point.x != b.hits[i].point.x ||
            a.hits[i].point.z != b.hits[i].point.z ||
            a.hits[i].intensity != b.hits[i].intensity) {
            return false;
        }
    }
    return true;
}

const EuvDeviceComponent* find_component(const EuvDeviceLayout& layout,
                                         const char* id) {
    for (const EuvDeviceComponent& component : layout.components) {
        if (component.id == id) {
            return &component;
        }
    }
    return nullptr;
}

bool point_on_polyline(const EuvDeviceVec2& point,
                       const EuvDeviceComponent& component,
                       double tolerance = 1.0e-7) {
    for (std::size_t i = 0u; i + 1u < component.points.size(); ++i) {
        const EuvDeviceVec2& a = component.points[i];
        const EuvDeviceVec2& b = component.points[i + 1u];
        const EuvDeviceVec2 ab{b.x - a.x, b.z - a.z};
        const EuvDeviceVec2 ap{point.x - a.x, point.z - a.z};
        const double length_sq = ab.x * ab.x + ab.z * ab.z;
        if (!(length_sq > 0.0)) {
            continue;
        }
        const double t = (ap.x * ab.x + ap.z * ab.z) / length_sq;
        if (t < -tolerance || t > 1.0 + tolerance) {
            continue;
        }
        if (near_vec(point, EuvDeviceVec2{a.x + t * ab.x, a.z + t * ab.z},
                     tolerance)) {
            return true;
        }
    }
    return false;
}

// 架构师对抗检查：从光线折线独立重算掩模命中点的线段归一化参数 s，
// 验证吸收只由几何区间决定，不由光线 id 决定。v2 路径中 mask 命中点是
// points[4]（起点/收集镜/IF/照明镜/掩模）。
double mask_hit_s(const EuvDeviceLayout& layout, const EuvDeviceRay& ray) {
    if (ray.points.size() < 5u) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const EuvDeviceComponent* mask = find_component(layout, "mask");
    if (mask == nullptr || mask->points.size() < 2u) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const EuvDeviceVec2 a = mask->points.front();
    const EuvDeviceVec2 b = mask->points.back();
    const EuvDeviceVec2 ab{b.x - a.x, b.z - a.z};
    const EuvDeviceVec2 ap{ray.points[4u].x - a.x, ray.points[4u].z - a.z};
    const double length_sq = ab.x * ab.x + ab.z * ab.z;
    if (!(length_sq > 0.0)) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    return (ap.x * ab.x + ap.z * ab.z) / length_sq;
}

bool in_absorption_band(double s) {
    return std::isfinite(s) && s >= 0.545 && s <= 0.555;
}

// v2 的 wafer 是水平线段：教学均匀度按命中点 x 分箱（见 ray_trace_v2.md）。
// 这里独立重算分箱方差，不直接读 uniformity。
std::vector<std::size_t> hit_bins(const EuvDeviceLayout& layout,
                                  const EuvDeviceTraceResult& result) {
    const EuvDeviceComponent* wafer = find_component(layout, "wafer");
    const double center_x =
        (wafer->points.front().x + wafer->points.back().x) / 2.0;
    const double low = center_x - layout.projection_spread_du;
    const double span = 2.0 * layout.projection_spread_du;
    std::vector<std::size_t> counts(kBins, 0u);
    for (const EuvDeviceHit& hit : result.hits) {
        double scaled = std::floor((hit.point.x - low) / span * double(kBins));
        if (scaled < 0.0) {
            scaled = 0.0;
        } else if (scaled >= double(kBins)) {
            scaled = double(kBins - 1u);
        }
        ++counts[static_cast<std::size_t>(scaled)];
    }
    return counts;
}

double hit_bin_variance(const EuvDeviceLayout& layout,
                        const EuvDeviceTraceResult& result) {
    if (result.hits.empty()) {
        return 0.0;
    }
    const std::vector<std::size_t> counts = hit_bins(layout, result);
    double variance = 0.0;
    for (std::size_t count : counts) {
        const double p = double(count) / double(result.hits.size());
        const double deviation = p - 1.0 / double(kBins);
        variance += deviation * deviation;
    }
    return variance / double(kBins);
}

double path_length(const EuvDeviceRay& ray) {
    double length = 0.0;
    for (std::size_t i = 0u; i + 1u < ray.points.size(); ++i) {
        length += euv_device_vec_length(
            euv_device_vec_sub(ray.points[i + 1u], ray.points[i]));
    }
    return length;
}

void check_reasons_and_intensity(const EuvDeviceTraceResult& result,
                                 int expected_count) {
    CHECK(static_cast<int>(result.rays.size()) == expected_count);
    for (const EuvDeviceRay& ray : result.rays) {
        CHECK(ray.points.size() >= 2u);
        CHECK(is_reason(ray.terminated_reason));
        CHECK(std::isfinite(ray.intensity));
        CHECK(ray.intensity >= 0.0 && ray.intensity <= 1.0);
        CHECK(ray.bounces >= 0 && ray.bounces <= 5);
        for (EuvDeviceVec2 point : ray.points) {
            CHECK(std::isfinite(point.x) && std::isfinite(point.z));
            // 天线断言：顶点在允许窗口内（missed 外推点允许越出世界窗口，
            // 但仍须落在测试约定的有限包围盒内）。
            CHECK(point.x >= -280.0 && point.x <= 400.0);
            CHECK(point.z >= -160.0 && point.z <= 160.0);
        }
    }
    for (const EuvDeviceHit& hit : result.hits) {
        CHECK(std::isfinite(hit.intensity));
        CHECK(hit.intensity >= 0.0 && hit.intensity <= 1.0);
        CHECK(std::isfinite(hit.point.x) && std::isfinite(hit.point.z));
        CHECK(near(hit.point.z, -63.0, 1.0e-6));  // v2 wafer 水平
    }
    CHECK(std::isfinite(result.throughput));
    CHECK(result.throughput >= 0.0 && result.throughput <= 1.0);
    CHECK(std::isfinite(result.uniformity));
    CHECK(result.uniformity >= 0.0 && result.uniformity <= 1.0);
}

void test_default_layout() {
    EuvDeviceLayout layout;
    CHECK(build_layout(nullptr, &layout));
    EuvDeviceTraceResult result;
    std::string error;
    CHECK(euv_device_trace_rays(layout, 21.0, nullptr, &result, &error));
    CHECK(error.empty());
    check_reasons_and_intensity(result, 21);

    int wafer_hits = 0;
    int mask_absorbed = 0;
    int missed = 0;
    int reached_collector = 0;
    for (const EuvDeviceRay& ray : result.rays) {
        if (ray.terminated_reason == "wafer_hit") {
            ++wafer_hits;
        }
        if (ray.terminated_reason == "mask_absorbed") {
            ++mask_absorbed;
        }
        if (ray.terminated_reason == "missed") {
            ++missed;
        }
        if (ray.points.size() >= 2u) {
            ++reached_collector;
        }
    }
    // 默认配置下三类终止原因均存在；真实分布见 docs/device/ray_trace_v2.md。
    CHECK(wafer_hits > 0);
    CHECK(mask_absorbed > 0);
    CHECK(missed > 0);
    CHECK(reached_collector >= 3);
    CHECK(result.hits.size() == static_cast<std::size_t>(wafer_hits));
    CHECK(near(result.throughput, double(wafer_hits) / 21.0));

    // 中心光线（u=0）：朝 -x 命中收集镜，经过 IF waypoint，五跳到晶圆。
    const EuvDeviceRay& center = result.rays[10];
    CHECK(center.terminated_reason == "wafer_hit");
    CHECK(center.bounces == 5);
    CHECK(center.points.size() == 8u);
    if (center.points.size() >= 2u) {
        CHECK(center.points[1u].x < layout.source.x);  // 朝 -x 发射
    }
    if (center.points.size() >= 3u) {
        CHECK(near_vec(center.points[2u], kIfPoint, 1.0e-12));
    }
    if (center.points.size() == 8u) {
        const EuvDeviceComponent* collector =
            find_component(layout, "collector_mirror");
        const EuvDeviceComponent* illumination =
            find_component(layout, "illumination_mirror");
        const EuvDeviceComponent* mask = find_component(layout, "mask");
        const EuvDeviceComponent* m1 =
            find_component(layout, "projection_mirror_1");
        const EuvDeviceComponent* m2 =
            find_component(layout, "projection_mirror_2");
        const EuvDeviceComponent* wafer = find_component(layout, "wafer");
        CHECK(point_on_polyline(center.points[1u], *collector));
        CHECK(near_vec(center.points[3u],
                       EuvDeviceVec2{10.0, 44.0}, 1.0e-6));
        CHECK(point_on_polyline(center.points[4u], *mask));
        CHECK(near_vec(center.points[5u],
                       EuvDeviceVec2{128.0, 32.0}, 1.0e-6));
        CHECK(near_vec(center.points[6u],
                       EuvDeviceVec2{72.0, -8.0}, 1.0e-6));
        CHECK(point_on_polyline(center.points[7u], *wafer));
        CHECK(illumination != nullptr && m1 != nullptr && m2 != nullptr);
    }

    // 所有命中收集镜的光线都必须把 IF 精确写为 waypoint，且不增加 bounces。
    for (const EuvDeviceRay& ray : result.rays) {
        if (ray.points.size() >= 3u) {
            CHECK(near_vec(ray.points[2u], kIfPoint, 1.0e-12));
        }
    }
}

void test_determinism() {
    EuvDeviceLayout layout;
    CHECK(build_layout(nullptr, &layout));
    EuvDeviceTraceResult first;
    EuvDeviceTraceResult second;
    std::string error;
    CHECK(euv_device_trace_rays(layout, 81.0, nullptr, &first, &error));
    CHECK(error.empty());
    CHECK(euv_device_trace_rays(layout, 81.0, nullptr, &second, &error));
    CHECK(error.empty());
    CHECK(same_result(first, second));
    CHECK(euv_device_trace_to_json(first) == euv_device_trace_to_json(second));
}

void test_ray_count_validation() {
    EuvDeviceLayout layout;
    CHECK(build_layout(nullptr, &layout));
    const double valid[] = {5.0, 21.0, 81.0, 201.0};
    for (double count : valid) {
        EuvDeviceTraceResult result;
        std::string error;
        CHECK(euv_device_trace_rays(layout, count, nullptr, &result, &error));
        CHECK(error.empty());
        CHECK(result.rays.size() == static_cast<std::size_t>(count));
        check_reasons_and_intensity(result, static_cast<int>(count));
    }

    const double invalid[] = {4.0, 202.0, 21.5,
                              std::numeric_limits<double>::quiet_NaN(),
                              std::numeric_limits<double>::infinity()};
    for (double count : invalid) {
        EuvDeviceTraceResult result;
        result.throughput = -7.0;
        result.uniformity = -9.0;
        result.rays.push_back(EuvDeviceRay{});
        std::string error;
        CHECK(!euv_device_trace_rays(layout, count, nullptr, &result, &error));
        CHECK(!error.empty());
        CHECK(result.rays.size() == 1u);
        CHECK(result.throughput == -7.0);
        CHECK(result.uniformity == -9.0);
    }

    nlohmann::json bad_config = nlohmann::json::array();
    EuvDeviceTraceResult result;
    std::string error;
    CHECK(!euv_device_trace_rays(layout, 21.0, &bad_config, &result, &error));
    CHECK(!error.empty());
    CHECK(result.rays.empty());
    CHECK(!euv_device_trace_rays(layout, 21.0, nullptr, nullptr, &error));
    CHECK(!error.empty());
}

void test_bin_variance_and_mechanisms() {
    EuvDeviceLayout layout;
    CHECK(build_layout(nullptr, &layout));
    EuvDeviceTraceResult r21;
    EuvDeviceTraceResult r81;
    std::string error;
    CHECK(euv_device_trace_rays(layout, 21.0, nullptr, &r21, &error));
    CHECK(euv_device_trace_rays(layout, 81.0, nullptr, &r81, &error));

    const double var21 = hit_bin_variance(layout, r21);
    const double var81 = hit_bin_variance(layout, r81);
    CHECK(std::isfinite(var21) && std::isfinite(var81));
    CHECK(var21 > 0.0);
    CHECK(var81 < var21);
    CHECK(r81.uniformity > r21.uniformity);

    // 机理 1：教学衰减按路径长度单调，较长路径的相对强度更低。
    double shortest = std::numeric_limits<double>::infinity();
    double longest = 0.0;
    double intensity_short = 0.0;
    double intensity_long = 0.0;
    for (const EuvDeviceRay& ray : r81.rays) {
        if (ray.terminated_reason != "wafer_hit") {
            continue;
        }
        const double length = path_length(ray);
        if (length < shortest) {
            shortest = length;
            intensity_short = ray.intensity;
        }
        if (length > longest) {
            longest = length;
            intensity_long = ray.intensity;
        }
    }
    CHECK(longest > shortest + 1.0e-9);
    CHECK(intensity_long < intensity_short);
    CHECK(near(intensity_short,
               layout.dose_brightness_factor *
                   std::exp(-0.0015 * shortest),
               1.0e-12));

    // 机理 2：扇形角改变（sigma 0.2 -> 1.0）导致命中分箱分布改变。
    nlohmann::json narrow;
    narrow["source"] = nlohmann::json{{"sigma", 0.2}};
    nlohmann::json wide;
    wide["source"] = nlohmann::json{{"sigma", 1.0}};
    EuvDeviceLayout narrow_layout;
    EuvDeviceLayout wide_layout;
    CHECK(build_layout(&narrow, &narrow_layout));
    CHECK(build_layout(&wide, &wide_layout));
    CHECK(narrow_layout.emission_half_angle_deg <
          wide_layout.emission_half_angle_deg);
    EuvDeviceTraceResult narrow_result;
    EuvDeviceTraceResult wide_result;
    CHECK(euv_device_trace_rays(narrow_layout, 81.0, nullptr, &narrow_result,
                                &error));
    CHECK(euv_device_trace_rays(wide_layout, 81.0, nullptr, &wide_result,
                                &error));
    const std::vector<std::size_t> narrow_bins = hit_bins(narrow_layout, narrow_result);
    const std::vector<std::size_t> wide_bins = hit_bins(wide_layout, wide_result);
    CHECK(narrow_result.hits.size() != wide_result.hits.size() ||
          narrow_bins != wide_bins);
}

void test_json_schema() {
    EuvDeviceLayout layout;
    CHECK(build_layout(nullptr, &layout));
    EuvDeviceTraceResult result;
    std::string error;
    CHECK(euv_device_trace_rays(layout, 21.0, nullptr, &result, &error));
    const std::string text = euv_device_trace_to_json(result);
    CHECK(!text.empty());
    nlohmann::json root = nlohmann::json::parse(text, nullptr, false);
    CHECK(!root.is_discarded());
    if (root.is_discarded()) {
        return;
    }
    CHECK(root["fidelity_level"].is_string());
    CHECK(root["plane"].is_string() && root["plane"] == "XZ");
    CHECK(root["units"].is_string() && root["units"] == "du");
    CHECK(root["rays"].is_array());
    CHECK(root["hits"].is_array());
    CHECK(root["metrics"].is_object());
    CHECK(root["metrics"]["ray_count"].is_number_integer());
    CHECK(root["metrics"]["hit_count"].is_number_integer());
    CHECK(root["metrics"]["throughput"].is_number());
    CHECK(root["metrics"]["uniformity"].is_number());
    CHECK(root["metrics"]["ray_count"] == 21);
    CHECK(root["metrics"]["hit_count"] == static_cast<int>(result.hits.size()));

    std::size_t parsed_hits = 0u;
    for (const nlohmann::json& ray : root["rays"]) {
        CHECK(ray["id"].is_number_integer());
        CHECK(ray["points"].is_array());
        CHECK(ray["intensity"].is_number());
        CHECK(ray["bounces"].is_number_integer());
        CHECK(ray["terminated_reason"].is_string());
        CHECK(is_reason(ray["terminated_reason"].get<std::string>()));
        for (const nlohmann::json& point : ray["points"]) {
            CHECK(point.is_array() && point.size() == 2u);
            CHECK(point[0].is_number() && point[1].is_number());
        }
        if (ray["terminated_reason"] == "wafer_hit") {
            ++parsed_hits;
        }
    }
    CHECK(parsed_hits == result.hits.size());
    for (const nlohmann::json& hit : root["hits"]) {
        CHECK(hit["ray_id"].is_number_integer());
        CHECK(hit["component"].is_string() && hit["component"] == "wafer");
        CHECK(hit["x"].is_number() && hit["z"].is_number());
        CHECK(hit["intensity"].is_number());
    }

    EuvDeviceTraceResult empty;
    nlohmann::json empty_root = nlohmann::json::parse(
        euv_device_trace_to_json(empty), nullptr, false);
    CHECK(!empty_root.is_discarded());
    if (!empty_root.is_discarded()) {
        CHECK(empty_root["metrics"]["ray_count"] == 0);
        CHECK(empty_root["metrics"]["throughput"] == 0.0);
        CHECK(empty_root["metrics"]["uniformity"] == 0.0);
    }
}

void test_mask_absorption_band() {
    EuvDeviceLayout layout;
    CHECK(build_layout(nullptr, &layout));
    EuvDeviceTraceResult result;
    std::string error;
    CHECK(euv_device_trace_rays(layout, 81.0, nullptr, &result, &error));

    int absorbed = 0;
    int passing = 0;
    for (const EuvDeviceRay& ray : result.rays) {
        const double s = mask_hit_s(layout, ray);
        if (ray.terminated_reason == "mask_absorbed") {
            ++absorbed;
            // 吸收光线必须真的落在掩模吸收带里。
            CHECK(in_absorption_band(s));
            CHECK(ray.points.size() == 5u);  // 到 mask 即终止
        } else if (ray.terminated_reason == "wafer_hit") {
            ++passing;
            // 穿过掩模并最终到晶圆的光线不得落在吸收带里。
            CHECK(std::isfinite(s));
            CHECK(!in_absorption_band(s));
        }
    }
    CHECK(absorbed > 0);
    CHECK(passing > 0);

    // 对抗样例：中心光线 s=0.5 不在吸收带内，必须走完五跳到晶圆。
    const double center_s = mask_hit_s(layout, result.rays[40]);
    CHECK(near(center_s, 0.5, 1.0e-9));
    CHECK(result.rays[40].terminated_reason == "wafer_hit");

    // 吸收带不依赖光线 id：相邻 id 若落在同一区间，必须得到同样的吸收判定。
    int adjacent_in_band = 0;
    int adjacent_absorbed = 0;
    for (std::size_t i = 0u; i + 1u < result.rays.size(); ++i) {
        const double s0 = mask_hit_s(layout, result.rays[i]);
        const double s1 = mask_hit_s(layout, result.rays[i + 1u]);
        if (in_absorption_band(s0) && in_absorption_band(s1)) {
            ++adjacent_in_band;
            if (result.rays[i].terminated_reason == "mask_absorbed" &&
                result.rays[i + 1u].terminated_reason == "mask_absorbed") {
                ++adjacent_absorbed;
            }
        }
    }
    CHECK(adjacent_in_band > 0);
    CHECK(adjacent_absorbed == adjacent_in_band);

    // 退化掩模线段必须被拒绝，且不得写出部分结果。
    EuvDeviceLayout broken = layout;
    EuvDeviceComponent* mask = nullptr;
    for (EuvDeviceComponent& component : broken.components) {
        if (component.id == "mask") {
            mask = &component;
            break;
        }
    }
    CHECK(mask != nullptr);
    if (mask != nullptr && mask->points.size() == 2u) {
        mask->points[1u] = mask->points[0u];
        EuvDeviceTraceResult untouched;
        untouched.throughput = -1.0;
        CHECK(!euv_device_trace_rays(broken, 21.0, nullptr, &untouched, &error));
        CHECK(!error.empty());
        CHECK(untouched.rays.empty());
        CHECK(untouched.throughput == -1.0);
    }
}

void test_layout_validation() {
    EuvDeviceLayout layout;
    CHECK(build_layout(nullptr, &layout));
    layout.emission_half_angle_deg = 100.0;
    EuvDeviceTraceResult result;
    std::string error;
    CHECK(!euv_device_trace_rays(layout, 21.0, nullptr, &result, &error));
    CHECK(!error.empty());
    CHECK(result.rays.empty());
}

void test_adversarial_cases() {
    EuvDeviceLayout layout;
    CHECK(build_layout(nullptr, &layout));

    // seed 变化不改追迹几何：config 只校验类型，不读取字段。
    nlohmann::json seed_a = nlohmann::json{{"seed", 1}};
    nlohmann::json seed_b = nlohmann::json{{"seed", 987654321}};
    EuvDeviceTraceResult a;
    EuvDeviceTraceResult b;
    std::string error;
    CHECK(euv_device_trace_rays(layout, 81.0, &seed_a, &a, &error));
    CHECK(euv_device_trace_rays(layout, 81.0, &seed_b, &b, &error));
    CHECK(same_result(a, b));
    CHECK(euv_device_trace_to_json(a) == euv_device_trace_to_json(b));

    // config=nullptr 与空对象一致。
    nlohmann::json empty_object = nlohmann::json::object();
    EuvDeviceTraceResult c;
    EuvDeviceTraceResult d;
    CHECK(euv_device_trace_rays(layout, 81.0, nullptr, &c, &error));
    CHECK(euv_device_trace_rays(layout, 81.0, &empty_object, &d, &error));
    CHECK(same_result(c, d));

    // 边界 ray_count=5 / 201 不崩，全部顶点有限且在约定包围盒内。
    for (double count : {5.0, 201.0}) {
        EuvDeviceTraceResult edge;
        CHECK(euv_device_trace_rays(layout, count, nullptr, &edge, &error));
        CHECK(error.empty());
        check_reasons_and_intensity(edge, static_cast<int>(count));
    }
}

}  // namespace

int main() {
    test_default_layout();
    test_determinism();
    test_ray_count_validation();
    test_bin_variance_and_mechanisms();
    test_json_schema();
    test_mask_absorption_band();
    test_layout_validation();
    test_adversarial_cases();
    if (g_failures != 0) {
        std::printf("test_device_ray_trace: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_device_ray_trace: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
