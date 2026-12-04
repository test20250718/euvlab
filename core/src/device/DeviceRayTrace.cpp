#include "DeviceRayTrace.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

/*
 * PR6-04：自研 XZ 前视图教学光线追迹。教学级 L0 / 非工程级。
 *
 * 固定反射路径：
 *   collector_mirror -> illumination_mirror -> mask -> projection_mirror_1
 *   -> projection_mirror_2 -> wafer
 * 每一步只从 PR6-03 布局里取现成组件折线，不重新生成镜面线段。
 *
 * 教学引导（非物理）：严格镜面反射在 60 du 短镜面上会让度级扇形的绝大多数
 * 光线在前两跳即脱靶，无法形成可观察的教学扇形。因此本卡在调用
 * euv_device_reflect 取得实际反射方向后，把出射方向限制在“指向下一元件
 * 中心”的设计方向附近 ±kGuideLimitDeg 内。中心光线本来就是按参考入射/出射
 * 方向构造的，其实际反射方向与设计方向一致，故中心光线严格沿上述路径反射。
 * 最后一段把瞄准点按采样序号做确定性 Z 平移，产生随扇形角变化的命中分布。
 * 以上均为教学示意，不表示物理光学、像差、数值孔径或真实机台行为。
 */

namespace {

constexpr double kMinRayCount = 5.0;
constexpr double kMaxRayCount = 201.0;
constexpr double kIntensityDecayPerDu = 0.0015;
constexpr double kGuideLimitDeg = 0.5;
constexpr double kGuideSpreadFactor = 6.0;
constexpr std::size_t kUniformityBins = 8u;
// 掩模吸收带：掩模线段归一化参数 s ∈ [0,1]（从 points[0] 到 points[1]）。
// 这是教学示意的不透光条纹，不是真实掩模图案或吸收率模型。
constexpr double kAbsorbSMin = 0.545;
constexpr double kAbsorbSMax = 0.555;
constexpr int kMaxBounces = 5;
// missed 光线在终止处追加的外推长度（du）：只用于折线绘制，不计入强度路径。
constexpr double kMissTrailDu = 120.0;

constexpr char kFidelityLevel[] = "teaching_v0.1";
constexpr char kReasonWaferHit[] = "wafer_hit";
constexpr char kReasonMissed[] = "missed";
constexpr char kReasonMaskAbsorbed[] = "mask_absorbed";

const char* const kPathIds[] = {
    "collector_mirror", "illumination_mirror", "mask",
    "projection_mirror_1", "projection_mirror_2", "wafer"};

bool fail(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

bool is_finite_vec(EuvDeviceVec2 v) {
    return std::isfinite(v.x) && std::isfinite(v.z);
}

double dot(EuvDeviceVec2 a, EuvDeviceVec2 b) {
    return a.x * b.x + a.z * b.z;
}

double cross(EuvDeviceVec2 a, EuvDeviceVec2 b) {
    return a.x * b.z - a.z * b.x;
}

EuvDeviceVec2 rotate(EuvDeviceVec2 v, double angle_rad) {
    const double c = std::cos(angle_rad);
    const double s = std::sin(angle_rad);
    return EuvDeviceVec2{v.x * c - v.z * s, v.x * s + v.z * c};
}

double clamp01(double value) {
    if (!std::isfinite(value) || value <= 0.0) {
        return 0.0;
    }
    return value >= 1.0 ? 1.0 : value;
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

bool validate_layout(const EuvDeviceLayout& layout, std::string* error) {
    if (!is_finite_vec(layout.source)) {
        return fail(error, "layout.source 含 NaN 或 inf");
    }
    const double half = layout.emission_half_angle_deg;
    if (!std::isfinite(half) || !(half > 0.0) || !(half < 90.0)) {
        return fail(error,
                    "layout.emission_half_angle_deg 必须是 (0,90) 内的有限数，"
                    "保证扇形朝 +x 方向");
    }
    if (!std::isfinite(layout.dose_brightness_factor) ||
        layout.dose_brightness_factor < 0.0) {
        return fail(error,
                    "layout.dose_brightness_factor 必须是非负有限数");
    }
    if (!std::isfinite(layout.projection_spread_du) ||
        layout.projection_spread_du < 0.0) {
        return fail(error, "layout.projection_spread_du 必须是非负有限数");
    }
    for (const char* id : kPathIds) {
        const EuvDeviceComponent* component = find_component(layout, id);
        if (component == nullptr) {
            return fail(error, std::string("layout 缺少路径组件 ") + id);
        }
        if (component->points.size() < 2u) {
            return fail(error,
                        std::string("路径组件 ") + id + " 的折线点数必须 >= 2");
        }
        for (EuvDeviceVec2 point : component->points) {
            if (!is_finite_vec(point)) {
                return fail(error,
                            std::string("路径组件 ") + id +
                                " 的折线顶点含 NaN 或 inf");
            }
        }
    }
    // 吸收带用线段归一化参数判定：掩模线段退化时该参数无意义，必须显式拒绝。
    const EuvDeviceComponent* mask = find_component(layout, "mask");
    if (mask == nullptr || mask->points.size() < 2u) {
        return fail(error, "layout 缺少可用的 mask 线段");
    }
    const double mask_length = euv_device_vec_length(
        euv_device_vec_sub(mask->points[1u], mask->points[0u]));
    if (!std::isfinite(mask_length) ||
        !(mask_length > kEuvDeviceGeometryEpsilon)) {
        return fail(error, "mask 线段退化，无法判定吸收带");
    }
    return true;
}

EuvDeviceVec2 segment_midpoint(const EuvDeviceComponent& component) {
    EuvDeviceVec2 first = component.points.front();
    EuvDeviceVec2 last = component.points.back();
    if (component.points.size() == 2u) {
        return EuvDeviceVec2{(first.x + last.x) / 2.0,
                             (first.z + last.z) / 2.0};
    }
    // 一般折线：用全部顶点的算术平均作为教学锚点近似（本卡只用两点线段）。
    EuvDeviceVec2 sum{0.0, 0.0};
    for (EuvDeviceVec2 point : component.points) {
        sum = euv_device_vec_add(sum, point);
    }
    return euv_device_vec_scale(sum, 1.0 / double(component.points.size()));
}

EuvDeviceVec2 next_target(const EuvDeviceLayout& layout,
                          std::size_t stage,
                          double guide_offset_z) {
    const EuvDeviceComponent* component =
        find_component(layout, kPathIds[stage + 1]);
    EuvDeviceVec2 target = segment_midpoint(*component);
    if (stage + 1u == 5u) {  // projection_mirror_2 -> wafer：确定性教学投影宽度
        target.z += guide_offset_z;
    }
    return target;
}

// 把掩模命中点投影到线段参数 s ∈ [0,1]，判定是否落在教学吸收带内。
// s 只依赖几何，不依赖光线 id / seed / 时钟；调用前 validate_layout 已保证线段非退化。
bool mask_hit_in_absorption_band(const EuvDeviceComponent& mask,
                                 EuvDeviceVec2 hit_point,
                                 bool* in_band,
                                 std::string* error) {
    if (in_band == nullptr || mask.points.size() < 2u) {
        return fail(error, "掩模吸收带判定参数无效");
    }
    const EuvDeviceVec2 a = mask.points[0u];
    const EuvDeviceVec2 ab = euv_device_vec_sub(mask.points[1u], a);
    const EuvDeviceVec2 ap = euv_device_vec_sub(hit_point, a);
    const double length_sq = dot(ab, ab);
    if (!std::isfinite(length_sq) ||
        !(length_sq > kEuvDeviceGeometryEpsilon * kEuvDeviceGeometryEpsilon)) {
        return fail(error, "mask 线段退化，无法判定吸收带");
    }
    const double s = dot(ap, ab) / length_sq;
    if (!std::isfinite(s)) {
        return fail(error, "掩模吸收带参数非有限");
    }
    *in_band = s >= kAbsorbSMin && s <= kAbsorbSMax;
    return true;
}

double compute_uniformity(const EuvDeviceLayout& layout,
                          const std::vector<EuvDeviceHit>& hits) {
    if (hits.empty()) {
        return 0.0;  // 无命中时定义 uniformity = 0
    }
    const EuvDeviceComponent* wafer = find_component(layout, "wafer");
    if (wafer == nullptr || !(layout.projection_spread_du > 0.0)) {
        return 0.0;
    }
    const double center_z = segment_midpoint(*wafer).z;
    const double low = center_z - layout.projection_spread_du;
    const double span = 2.0 * layout.projection_spread_du;
    if (!std::isfinite(low) || !std::isfinite(span) || !(span > 0.0)) {
        return 0.0;
    }

    std::size_t counts[kUniformityBins] = {0u};
    for (const EuvDeviceHit& hit : hits) {
        const double ratio = (hit.point.z - low) / span;
        if (!std::isfinite(ratio)) {
            continue;
        }
        double scaled = std::floor(ratio * double(kUniformityBins));
        if (scaled < 0.0) {
            scaled = 0.0;
        } else if (scaled >= double(kUniformityBins)) {
            scaled = double(kUniformityBins - 1u);
        }
        ++counts[static_cast<std::size_t>(scaled)];
    }

    const double uniform = 1.0 / double(kUniformityBins);
    double variance = 0.0;
    for (std::size_t count : counts) {
        const double probability = double(count) / double(hits.size());
        const double deviation = probability - uniform;
        variance += deviation * deviation;
    }
    variance /= double(kUniformityBins);
    const double max_variance =
        (double(kUniformityBins) - 1.0) /
        (double(kUniformityBins) * double(kUniformityBins));
    return clamp01(1.0 - variance / max_variance);
}

// missed 时光线已无后续交点；沿当前前向方向追加固定长度的教学外推点，
// 保证每条 rays[].points 至少两个顶点，便于前端画折线。该点不是命中点，
// 也不计入强度衰减使用的路径长度。
void append_miss_trail(EuvDeviceRay* ray,
                       EuvDeviceVec2 origin,
                       EuvDeviceVec2 direction) {
    const EuvDeviceVec2 trail = euv_device_vec_add(
        origin, euv_device_vec_scale(direction, kMissTrailDu));
    ray->points.push_back(trail);
}

nlohmann::json point_to_json(EuvDeviceVec2 point) {
    nlohmann::json result = nlohmann::json::array();
    result.push_back(point.x);
    result.push_back(point.z);
    return result;
}

}  // namespace

bool euv_device_trace_rays(const EuvDeviceLayout& layout,
                           double ray_count,
                           const nlohmann::json* config,
                           EuvDeviceTraceResult* out,
                           std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    if (out == nullptr) {
        return fail(error, "输出指针 out 不能为空");
    }
    if (config != nullptr && !config->is_object()) {
        return fail(error, "config 必须为 JSON object 或 nullptr");
    }
    if (!std::isfinite(ray_count)) {
        return fail(error, "字段 ray_count 必须是有限数");
    }
    if (std::floor(ray_count) != ray_count) {
        return fail(error, "字段 ray_count 必须是整数");
    }
    if (!(ray_count >= kMinRayCount && ray_count <= kMaxRayCount)) {
        return fail(error, "字段 ray_count 必须在 [5, 201] 内");
    }
    if (!validate_layout(layout, error)) {
        return false;
    }

    const int count = static_cast<int>(ray_count);
    const double half_rad = layout.emission_half_angle_deg * (std::acos(-1.0) / 180.0);
    const double guide_limit_rad = kGuideLimitDeg * (std::acos(-1.0) / 180.0);
    const double guide_spread_du = kGuideSpreadFactor *
                                   layout.projection_spread_du *
                                   std::tan(half_rad);

    EuvDeviceTraceResult result;
    result.rays.reserve(static_cast<std::size_t>(count));

    for (int id = 0; id < count; ++id) {
        const double u = -1.0 + 2.0 * double(id) / double(count - 1);
        const double theta = u * half_rad;

        EuvDeviceRay ray;
        ray.id = id;
        EuvDeviceVec2 origin = layout.source;
        EuvDeviceVec2 direction{std::cos(theta), std::sin(theta)};
        ray.points.push_back(origin);

        double total_length = 0.0;
        bool reached_wafer = false;
        bool absorbed = false;

        for (std::size_t stage = 0u; stage < 5u; ++stage) {
            const EuvDeviceComponent& component = *find_component(layout, kPathIds[stage]);
            EuvDeviceVec2 hit_point{0.0, 0.0};
            std::size_t segment_index = 0u;
            double t = 0.0;
            std::string hit_error;
            if (!euv_device_polyline_hit(origin, direction, component.points,
                                         &hit_point, &segment_index, &t,
                                         &hit_error)) {
                append_miss_trail(&ray, origin, direction);
                ray.terminated_reason = kReasonMissed;
                break;
            }
            ray.points.push_back(hit_point);
            total_length += t;

            if (stage == 2u) {
                bool in_band = false;
                std::string band_error;
                if (!mask_hit_in_absorption_band(component, hit_point,
                                                 &in_band, &band_error)) {
                    append_miss_trail(&ray, origin, direction);
                    ray.terminated_reason = kReasonMissed;
                    break;
                }
                if (in_band) {
                    absorbed = true;
                    ray.terminated_reason = kReasonMaskAbsorbed;
                    break;
                }
            }

            const EuvDeviceVec2 a = component.points[segment_index];
            const EuvDeviceVec2 b = component.points[segment_index + 1u];
            const EuvDeviceVec2 tangent = euv_device_vec_normalize(
                euv_device_vec_sub(b, a));
            const EuvDeviceVec2 normal{-tangent.z, tangent.x};
            std::string reflect_error;
            const EuvDeviceVec2 reflected =
                euv_device_reflect(direction, normal, &reflect_error);
            if (!reflect_error.empty()) {
                append_miss_trail(&ray, origin, direction);
                ray.terminated_reason = kReasonMissed;
                break;
            }

            const double guide_offset_z =
                (stage == 4u) ? guide_spread_du * u : 0.0;
            const EuvDeviceVec2 target =
                next_target(layout, stage, guide_offset_z);
            const EuvDeviceVec2 guide = euv_device_vec_normalize(
                euv_device_vec_sub(target, hit_point));
            const double delta = std::atan2(cross(guide, reflected),
                                            dot(guide, reflected));
            const double clamped = std::max(-guide_limit_rad,
                                            std::min(guide_limit_rad, delta));
            direction = rotate(guide, clamped);
            origin = hit_point;
            ++ray.bounces;
        }

        if (!absorbed && ray.terminated_reason.empty() &&
            ray.bounces == kMaxBounces) {
            const EuvDeviceComponent& wafer = *find_component(layout, "wafer");
            EuvDeviceVec2 hit_point{0.0, 0.0};
            std::size_t segment_index = 0u;
            double t = 0.0;
            std::string hit_error;
            if (euv_device_polyline_hit(origin, direction, wafer.points,
                                        &hit_point, &segment_index, &t,
                                        &hit_error)) {
                ray.points.push_back(hit_point);
                total_length += t;
                reached_wafer = true;
                ray.terminated_reason = kReasonWaferHit;
            } else {
                append_miss_trail(&ray, origin, direction);
                ray.terminated_reason = kReasonMissed;
            }
        }
        if (ray.terminated_reason.empty()) {
            append_miss_trail(&ray, origin, direction);
            ray.terminated_reason = kReasonMissed;
        }

        ray.intensity = clamp01(layout.dose_brightness_factor *
                                std::exp(-kIntensityDecayPerDu * total_length));

        if (reached_wafer) {
            EuvDeviceHit hit;
            hit.ray_id = ray.id;
            hit.point = ray.points.back();
            hit.intensity = ray.intensity;
            result.hits.push_back(hit);
        }
        result.rays.push_back(std::move(ray));
    }

    result.throughput = clamp01(double(result.hits.size()) / double(count));
    result.uniformity = compute_uniformity(layout, result.hits);
    *out = std::move(result);
    return true;
}

std::string euv_device_trace_to_json(const EuvDeviceTraceResult& result) {
    nlohmann::json root;
    root["fidelity_level"] = kFidelityLevel;
    root["plane"] = "XZ";
    root["units"] = "du";

    root["rays"] = nlohmann::json::array();
    for (const EuvDeviceRay& ray : result.rays) {
        nlohmann::json item;
        item["id"] = ray.id;
        item["points"] = nlohmann::json::array();
        for (EuvDeviceVec2 point : ray.points) {
            item["points"].push_back(point_to_json(point));
        }
        item["intensity"] = ray.intensity;
        item["bounces"] = ray.bounces;
        item["terminated_reason"] = ray.terminated_reason;
        root["rays"].push_back(std::move(item));
    }

    root["hits"] = nlohmann::json::array();
    for (const EuvDeviceHit& hit : result.hits) {
        nlohmann::json item;
        item["ray_id"] = hit.ray_id;
        item["component"] = "wafer";
        item["x"] = hit.point.x;
        item["z"] = hit.point.z;
        item["intensity"] = hit.intensity;
        root["hits"].push_back(std::move(item));
    }

    nlohmann::json metrics;
    metrics["ray_count"] = static_cast<int>(result.rays.size());
    metrics["hit_count"] = static_cast<int>(result.hits.size());
    metrics["throughput"] = result.throughput;
    metrics["uniformity"] = result.uniformity;
    root["metrics"] = std::move(metrics);

    return root.dump();
}
