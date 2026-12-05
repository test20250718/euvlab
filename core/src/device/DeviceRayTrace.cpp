#include "DeviceRayTrace.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

/*
 * PR7-03：教学布局 v2（拱形剖面）上的自研光线追迹。教学级 L0 / 非工程级。
 *
 * 路径顺序：
 *   source -> collector_mirror -> IF waypoint -> illumination_mirror -> mask
 *          -> projection_mirror_1 -> projection_mirror_2 -> wafer
 *
 * 发射从光源 (-176,0) 朝 -x 的有限扇面（基准方向 (-1,0)，半角由
 * layout.emission_half_angle_deg 决定）；中心光线命中椭圆收集镜顶点 (-213,0)。
 *
 * 教学引导（非物理追迹，见 docs/device/ray_trace_v2.md）：
 *   每面反射镜先按 DeviceGeometry 做严格镜面反射，再把出射方向朝"下一元件
 *   中心方向"拉回；拉回量上限按跳分别取 8° / 0.5° / 40° / 0.5° / 0.5°。
 *   40° 只用于水平掩模这一跳：斜入射严格反射与水平面不自洽，需要较大的
 *   教学修正才能接续到 M1。mask 的引导角虽放宽，bounces 仍照常 +1；
 *   IF 不是镜面，写入 points 作 waypoint 但不增加 bounces。
 *
 * IF 之后从 IF 点朝照明镜中心重新引导，并在照明镜切向按采样序号做确定性
 * 偏移，用来形成可观察的教学扇形；M2 -> wafer 的瞄准点同样按采样序号
 * 做确定性 Z 平移。这两处都是教学转折，不是物理光线行为。
 *
 * 不使用 <random>、时钟或全局可变状态；同一输入逐字节可复现。
 * intensity 是 du 路程上的教学相对衰减值，不是功率或反射率。
 */

namespace {

constexpr double kMinRayCount = 5.0;
constexpr double kMaxRayCount = 201.0;
constexpr double kIntensityDecayPerDu = 0.0015;

// 引导上限（度）：收集镜折线离散补偿 / 常规镜面 / 水平掩模特例。
constexpr double kCollectorGuideDeg = 8.0;
constexpr double kSmallGuideDeg = 0.5;
constexpr double kMaskGuideDeg = 40.0;

// IF 转向的教学扇形系数：瞄准点偏移 = kIfTurnSpreadFactor *
// projection_spread_du * tan(emission_half_angle) * u，沿照明镜切向。
constexpr double kIfTurnSpreadFactor = 1.3;
// M2 -> wafer 的确定性 Z 平移系数（沿用 PR6-04 的教学尺度）。
constexpr double kFinalSpreadFactor = 6.0;

constexpr std::size_t kUniformityBins = 8u;
// 掩模吸收带：掩模线段归一化参数 s ∈ [0,1]（从 points[0] 到 points[1]）。
// 这是教学示意的不透光条纹，不是真实掩模图案或吸收率模型；只由几何判定。
constexpr double kAbsorbSMin = 0.545;
constexpr double kAbsorbSMax = 0.555;
constexpr int kMaxBounces = 5;
// missed 光线在终止处追加的有限外推长度（du）：只用于折线绘制，不计入强度路径。
constexpr double kMissTrailDu = 120.0;

// IF 是 waypoint / 画布标注，不进 components[]；与 DeviceLayout.cpp 的
// 内部常量一致（docs/device/layout_v2.md §2 / §7）。
constexpr EuvDeviceVec2 kIfPoint{-70.0, 0.0};

constexpr char kFidelityLevel[] = "teaching_v0.1";
constexpr char kReasonWaferHit[] = "wafer_hit";
constexpr char kReasonMissed[] = "missed";
constexpr char kReasonMaskAbsorbed[] = "mask_absorbed";

const char* const kPathIds[] = {
    "collector_mirror", "illumination_mirror", "mask",
    "projection_mirror_1", "projection_mirror_2"};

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
                    "保证扇形朝 -x 方向");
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
    const EuvDeviceComponent* wafer = find_component(layout, "wafer");
    if (wafer == nullptr || wafer->points.size() < 2u) {
        return fail(error, "layout 缺少可用的 wafer 线段");
    }
    for (EuvDeviceVec2 point : wafer->points) {
        if (!is_finite_vec(point)) {
            return fail(error, "wafer 折线顶点含 NaN 或 inf");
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
    // 一般折线：用全部顶点的算术平均作为教学锚点近似（v2 布局中收集镜为多段）。
    EuvDeviceVec2 sum{0.0, 0.0};
    for (EuvDeviceVec2 point : component.points) {
        sum = euv_device_vec_add(sum, point);
    }
    return euv_device_vec_scale(sum, 1.0 / double(component.points.size()));
}

// stage=1..4 分别对应 illumination -> mask -> M1 -> M2 之后的瞄准点。
// wafer 段的确定性 Z 平移只作用于最后一段，按采样序号 u 线性变化。
EuvDeviceVec2 next_target(const EuvDeviceLayout& layout,
                          std::size_t stage,
                          double guide_offset_z) {
    // stage=1..3 的下一元件是 kPathIds[stage+1]；stage=4（M2）的下一元件是 wafer。
    const char* next_id =
        (stage == 4u) ? "wafer" : kPathIds[stage + 1u];
    const EuvDeviceComponent* component = find_component(layout, next_id);
    if (component == nullptr) {
        return EuvDeviceVec2{kIfPoint.x, kIfPoint.z};  // validate_layout 已挡住
    }
    EuvDeviceVec2 target = segment_midpoint(*component);
    if (stage == 4u) {  // projection_mirror_2 -> wafer：确定性 Z 平移
        target.z += guide_offset_z;
    }
    return target;
}

// "镜面反射 + 指向下一元件中心的小角度引导"：先把出射方向限制在严格反射
// 方向附近，再朝 guide 方向拉回，拉回角不超过 limit_rad。若反射本身就落在
// 允许范围内，则直接对齐 guide（教学近似），保证中心光线沿锚点走通。
EuvDeviceVec2 guide_reflection(EuvDeviceVec2 reflected,
                               EuvDeviceVec2 guide,
                               double limit_rad) {
    if (!is_finite_vec(reflected) || !is_finite_vec(guide)) {
        return reflected;
    }
    const double guide_length = euv_device_vec_length(guide);
    if (!(guide_length > kEuvDeviceGeometryEpsilon)) {
        return reflected;
    }
    const EuvDeviceVec2 unit_guide = euv_device_vec_scale(guide, 1.0 / guide_length);
    // delta = angle(reflected) - angle(guide)，旋转 -clamp(delta) 即朝 guide 拉回。
    const double delta = std::atan2(cross(unit_guide, reflected),
                                    dot(unit_guide, reflected));
    const double clamped = std::max(-limit_rad, std::min(limit_rad, delta));
    EuvDeviceVec2 result = rotate(reflected, -clamped);
    if (!is_finite_vec(result)) {
        return reflected;
    }
    return result;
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

// v2 的 wafer 是水平线段，所有命中点的 z 相同；教学均匀度按命中点的 x
// 坐标分箱（以 wafer 中点为中心、projection_spread_du 为半宽），仍为 [0,1]。
double compute_uniformity(const EuvDeviceLayout& layout,
                          const std::vector<EuvDeviceHit>& hits) {
    if (hits.empty()) {
        return 0.0;  // 无命中时定义 uniformity = 0
    }
    const EuvDeviceComponent* wafer = find_component(layout, "wafer");
    if (wafer == nullptr || !(layout.projection_spread_du > 0.0)) {
        return 0.0;
    }
    const double center_x = segment_midpoint(*wafer).x;
    const double low = center_x - layout.projection_spread_du;
    const double span = 2.0 * layout.projection_spread_du;
    if (!std::isfinite(low) || !std::isfinite(span) || !(span > 0.0)) {
        return 0.0;
    }

    std::size_t counts[kUniformityBins] = {0u};
    for (const EuvDeviceHit& hit : hits) {
        const double ratio = (hit.point.x - low) / span;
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

// 强度用的教学路程：直接由 points 逐段求和，包含 IF waypoint 的两段教学
// 转折，保证与测试独立重算的 path_length 一致。
double total_path_length(const EuvDeviceRay& ray) {
    double length = 0.0;
    for (std::size_t i = 0u; i + 1u < ray.points.size(); ++i) {
        length += euv_device_vec_length(
            euv_device_vec_sub(ray.points[i + 1u], ray.points[i]));
    }
    return length;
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
    // config 保留扩展位：本卡只校验类型，不读取任何字段（seed 只影响动画）。

    const int count = static_cast<int>(ray_count);
    const double pi = std::acos(-1.0);
    const double half_rad = layout.emission_half_angle_deg * (pi / 180.0);
    const double tan_half = std::tan(half_rad);
    const double collector_guide_rad = kCollectorGuideDeg * (pi / 180.0);
    const double small_guide_rad = kSmallGuideDeg * (pi / 180.0);
    const double mask_guide_rad = kMaskGuideDeg * (pi / 180.0);
    const double final_spread_du = kFinalSpreadFactor *
                                   layout.projection_spread_du * tan_half;
    const double if_turn_spread_du = kIfTurnSpreadFactor *
                                     layout.projection_spread_du * tan_half;

    const EuvDeviceComponent& illumination =
        *find_component(layout, "illumination_mirror");
    const EuvDeviceComponent& wafer = *find_component(layout, "wafer");

    EuvDeviceTraceResult result;
    result.rays.reserve(static_cast<std::size_t>(count));

    for (int id = 0; id < count; ++id) {
        const double u = -1.0 + 2.0 * double(id) / double(count - 1);
        const double theta = u * half_rad;

        EuvDeviceRay ray;
        ray.id = id;
        EuvDeviceVec2 origin = layout.source;
        // 朝 -x 的扇形：基准方向 (-1,0)，theta 为绕光源的有符号偏角。
        EuvDeviceVec2 direction{-std::cos(theta), std::sin(theta)};
        ray.points.push_back(origin);

        bool reached_wafer = false;
        bool absorbed = false;

        // ---- 第 0 跳：收集镜（15 点折线逐段求交 + 严格反射 + 8° 引导）----
        {
            const EuvDeviceComponent& component =
                *find_component(layout, kPathIds[0u]);
            EuvDeviceVec2 hit_point{0.0, 0.0};
            std::size_t segment_index = 0u;
            double t = 0.0;
            std::string hit_error;
            if (!euv_device_polyline_hit(origin, direction, component.points,
                                         &hit_point, &segment_index, &t,
                                         &hit_error)) {
                append_miss_trail(&ray, origin, direction);
                ray.terminated_reason = kReasonMissed;
                result.rays.push_back(std::move(ray));
                continue;
            }
            ray.points.push_back(hit_point);
            ++ray.bounces;

            const EuvDeviceVec2 a = component.points[segment_index];
            const EuvDeviceVec2 b = component.points[segment_index + 1u];
            const EuvDeviceVec2 tangent = euv_device_vec_normalize(
                euv_device_vec_sub(b, a));
            const EuvDeviceVec2 normal{-tangent.z, tangent.x};
            std::string reflect_error;
            const EuvDeviceVec2 reflected =
                euv_device_reflect(direction, normal, &reflect_error);
            if (reflect_error.empty()) {
                const EuvDeviceVec2 to_if =
                    euv_device_vec_sub(kIfPoint, hit_point);
                direction = guide_reflection(reflected, to_if,
                                             collector_guide_rad);
            }

            // IF waypoint：精确写入 (-70,0)，不是镜面反射，bounces 不增加。
            ray.points.push_back(kIfPoint);
            origin = kIfPoint;
        }

        // ---- IF 转向（教学转折，非物理）----
        // 从 IF 朝照明镜中心重新引导，并在照明镜切向按采样序号做确定性偏移，
        // 使扇形沿后续光路展开；该偏移不改任何布局锚点。
        {
            const EuvDeviceVec2 illum_mid = segment_midpoint(illumination);
            const EuvDeviceVec2 base = euv_device_vec_normalize(
                euv_device_vec_sub(illum_mid, kIfPoint));
            const EuvDeviceVec2 tangent{-base.z, base.x};
            const EuvDeviceVec2 aim = euv_device_vec_add(
                illum_mid, euv_device_vec_scale(
                               tangent, if_turn_spread_du * u));
            direction = euv_device_vec_normalize(
                euv_device_vec_sub(aim, kIfPoint));
        }

        // ---- 第 1..4 跳：照明镜 / 掩模 / M1 / M2 ----
        for (std::size_t stage = 1u; stage < 5u; ++stage) {
            const EuvDeviceComponent& component =
                *find_component(layout, kPathIds[stage]);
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

            const double offset_z = (stage == 4u) ? final_spread_du * u : 0.0;
            const EuvDeviceVec2 target = next_target(layout, stage, offset_z);
            const EuvDeviceVec2 guide =
                euv_device_vec_sub(target, hit_point);
            // 水平掩模这一跳单独放宽到 40°，其余沿用 0.5° 量级。
            const double limit_rad =
                (stage == 2u) ? mask_guide_rad : small_guide_rad;
            direction = guide_reflection(reflected, guide, limit_rad);
            origin = hit_point;
            ++ray.bounces;
        }

        // ---- 最后一段：M2 -> 水平 wafer ----
        if (!absorbed && ray.terminated_reason.empty() &&
            ray.bounces == kMaxBounces) {
            EuvDeviceVec2 hit_point{0.0, 0.0};
            std::size_t segment_index = 0u;
            double t = 0.0;
            std::string hit_error;
            if (euv_device_polyline_hit(origin, direction, wafer.points,
                                        &hit_point, &segment_index, &t,
                                        &hit_error)) {
                ray.points.push_back(hit_point);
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
                                std::exp(-kIntensityDecayPerDu *
                                         total_path_length(ray)));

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
