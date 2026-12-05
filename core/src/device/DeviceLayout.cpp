#include "DeviceLayout.h"

#include <cmath>
#include <cstddef>
#include <utility>

/*
 * PR7-02：教学布局 v2（拱形剖面，教学级 L0 / 非工程级）。
 *
 * 所有锚点与镜面长度均为内部固定教学常量；配置只映射发射半角 / 教学相对亮度 /
 * 投影宽度提示 / wafer-stage 的 Z 偏移与 peb 元数据，不作为真实机台尺寸输入。
 * 布局锚点见 docs/device/layout_v2.md；复用 DeviceGeometry 的向量与反射函数，
 * 不重造几何基础。中心孔 (-213,0) 仅为 UI 标注，不额外增减折线点数、
 * 不单独作为求交实体；θ=180° 的弧顶点仍是 15 点折线中的一点。
 */

namespace {

// 固定教学锚点，单位 du；PR7-02 v2 拱形布局，不随配置变化。
constexpr double kSourceX = -176.0;
constexpr double kSourceZ = 0.0;
constexpr double kDropletTopZ = 70.0;
constexpr double kDropletBottomZ = -40.0;
constexpr double kLaserStartX = -280.0;
constexpr double kLaserStartZ = 0.0;

// 椭圆收集镜：中心 (-123,0)，rx=90、rz=72.7，θ 145°..215° 共 15 点（步长 5°）。
// 凹面朝 +x；光源 (-176,0) 靠近左焦点，IF (-70,0) 靠近右焦点。
constexpr double kCollectorCenterX = -123.0;
constexpr double kCollectorCenterZ = 0.0;
constexpr double kCollectorRx = 90.0;
constexpr double kCollectorRz = 72.7;
constexpr int kCollectorPointCount = 15;
constexpr double kCollectorThetaStartDeg = 145.0;
constexpr double kCollectorThetaStepDeg = 5.0;

// IF 只作为追迹 waypoint / 画布标注，不进入 components[]。
constexpr double kIfX = -70.0;
constexpr double kIfZ = 0.0;

// 反射镜中心与线段长度（du）：长度取视觉锚点的教学近似，
// 端点由 make_reflective_segment() 按入射/出射参考方向推导。
constexpr double kIlluminationX = 10.0;
constexpr double kIlluminationZ = 44.0;
constexpr double kIlluminationLengthDu = 32.0;

constexpr double kMaskCenterX = 95.0;
constexpr double kMaskCenterZ = 74.0;
constexpr double kMaskStartX = 45.0;
constexpr double kMaskEndX = 145.0;
constexpr double kMaskZ = 74.0;

constexpr double kProjectionMirror1X = 128.0;
constexpr double kProjectionMirror1Z = 32.0;
constexpr double kProjectionMirror1LengthDu = 22.0;

constexpr double kProjectionMirror2X = 72.0;
constexpr double kProjectionMirror2Z = -8.0;
constexpr double kProjectionMirror2LengthDu = 22.0;

constexpr double kWaferStartX = 55.0;
constexpr double kWaferEndX = 135.0;
constexpr double kWaferZ = -63.0;

constexpr double kStageLeftX = 45.0;
constexpr double kStageRightX = 145.0;
constexpr double kStageBottomZ = -80.0;
constexpr double kStageTopZ = -68.0;

// 映射公式均来自教学假设，不是物理模型。
constexpr double kAngleBaseDeg = 8.0;
constexpr double kAngleSigmaSpanDeg = 12.0;
constexpr double kDoseReference = 30.0;
constexpr double kSpreadBaseDu = 2.0;
constexpr double kSpreadNaSpanDu = 6.0;
constexpr double kNaUpper = 0.6;
constexpr double kDefocusDuPerNm = 0.05;

constexpr char kFidelityLevel[] = "teaching_v0.1";
constexpr char kAssumptionSource[] = "assumption";

bool fail(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

const nlohmann::json* find_member(const nlohmann::json& parent,
                                  const char* key) {
    if (!parent.is_object()) {
        return nullptr;
    }
    const auto it = parent.find(key);
    return it == parent.end() ? nullptr : &(*it);
}

const nlohmann::json* find_path(const nlohmann::json& root,
                                const char* parent_key,
                                const char* child_key,
                                std::string* error) {
    const nlohmann::json* parent = find_member(root, parent_key);
    if (parent == nullptr) {
        return nullptr;
    }
    if (!parent->is_object()) {
        fail(error, std::string("字段 ") + parent_key + " 必须是 JSON 对象");
        return nullptr;
    }
    return find_member(*parent, child_key);
}

bool read_number(const nlohmann::json* node,
                 const std::string& path,
                 double lower,
                 double upper,
                 double* value,
                 std::string* error) {
    if (node == nullptr) {
        return true;  // 字段省略：保留教学默认值。
    }
    const std::string range = "[" + std::to_string(lower) + ", " +
                              std::to_string(upper) + "]";
    if (!node->is_number()) {
        return fail(error, "字段 " + path + " 必须是 JSON number");
    }
    double parsed = 0.0;
    try {
        parsed = node->get<double>();
    } catch (const std::exception& exception) {
        return fail(error, "字段 " + path + " 读取失败: " + exception.what());
    }
    if (!std::isfinite(parsed)) {
        return fail(error, "字段 " + path + " 必须是有限数");
    }
    if (parsed < lower || parsed > upper) {
        return fail(error, "字段 " + path + " 必须在 " + range + " 内");
    }
    *value = parsed;
    return true;
}

bool read_params(const nlohmann::json* config,
                 EuvDeviceLayoutParams* params,
                 std::string* error) {
    if (config == nullptr) {
        return true;
    }
    if (!config->is_object()) {
        return fail(error, "config 必须为 JSON object 或 nullptr");
    }

    std::string path_error;
    bool bad_container = false;
    const nlohmann::json* source_node = find_member(*config, "source");
    if (source_node != nullptr && !source_node->is_object()) {
        fail(&path_error, "字段 source 必须是 JSON 对象");
        bad_container = true;
    }
    const nlohmann::json* optics_node = find_member(*config, "optics");
    if (!bad_container && optics_node != nullptr && !optics_node->is_object()) {
        fail(&path_error, "字段 optics 必须是 JSON 对象");
        bad_container = true;
    }
    const nlohmann::json* resist_node = find_member(*config, "resist");
    if (!bad_container && resist_node != nullptr && !resist_node->is_object()) {
        fail(&path_error, "字段 resist 必须是 JSON 对象");
        bad_container = true;
    }
    if (bad_container) {
        return fail(error, path_error);
    }

    const nlohmann::json* sigma_node = find_path(*config, "source", "sigma", error);
    if (!read_number(sigma_node, "source.sigma", 0.0, 1.0, &params->sigma, error)) {
        return false;
    }
    const nlohmann::json* dose_node = find_path(*config, "source", "dose", error);
    if (!read_number(dose_node, "source.dose", 1.0, 100.0, &params->dose, error)) {
        return false;
    }
    const nlohmann::json* na_node = find_path(*config, "optics", "na", error);
    if (!read_number(na_node, "optics.na", 0.1, kNaUpper, &params->na, error)) {
        return false;
    }
    const nlohmann::json* defocus_node =
        find_path(*config, "optics", "defocus", error);
    if (!read_number(defocus_node, "optics.defocus", -200.0, 200.0,
                     &params->defocus_nm, error)) {
        return false;
    }
    const nlohmann::json* peb_node = nullptr;
    if (resist_node != nullptr) {
        const nlohmann::json* peb_parent = find_member(*resist_node, "peb");
        if (peb_parent != nullptr && !peb_parent->is_object()) {
            return fail(error, "字段 resist.peb 必须是 JSON 对象");
        }
        if (peb_parent != nullptr) {
            peb_node = find_member(*peb_parent, "diffusion_nm");
        }
    }
    if (!read_number(peb_node, "resist.peb.diffusion_nm", 0.0, 30.0,
                     &params->peb_diffusion_nm, error)) {
        return false;
    }
    return true;
}

EuvDeviceComponent make_component(const std::string& id,
                                  EuvDeviceComponentKind kind,
                                  std::vector<EuvDeviceVec2> points,
                                  const std::string& label) {
    EuvDeviceComponent component;
    component.id = id;
    component.kind = kind;
    component.points = std::move(points);
    component.label = label;
    component.fidelity_level = kFidelityLevel;
    return component;
}

// 用反射几何生成可反射线段：n ∝ d_in - d_out，线段垂直于 n。
// 复用 DeviceGeometry 的向量函数与 euv_device_reflect，并验证反射方向一致。
bool make_reflective_segment(EuvDeviceVec2 center,
                             EuvDeviceVec2 incoming_reference,
                             EuvDeviceVec2 outgoing_reference,
                             const char* id,
                             EuvDeviceComponentKind kind,
                             double length_du,
                             const char* label,
                             std::vector<EuvDeviceComponent>* components,
                             std::string* error) {
    const EuvDeviceVec2 d_in = euv_device_vec_normalize(
        euv_device_vec_sub(center, incoming_reference));
    const EuvDeviceVec2 d_out = euv_device_vec_normalize(
        euv_device_vec_sub(outgoing_reference, center));
    const EuvDeviceVec2 normal_raw = euv_device_vec_sub(d_in, d_out);
    if (!(euv_device_vec_length(normal_raw) > kEuvDeviceGeometryEpsilon)) {
        return fail(error, std::string("反射元件 ") + id +
                               " 的入射/出射参考方向退化");
    }
    const EuvDeviceVec2 normal = euv_device_vec_normalize(normal_raw);
    const EuvDeviceVec2 tangent =
        euv_device_vec_normalize(EuvDeviceVec2{-normal.z, normal.x});
    if (!(euv_device_vec_length(tangent) > kEuvDeviceGeometryEpsilon)) {
        return fail(error, std::string("反射元件 ") + id + " 的切线方向退化");
    }

    std::string reflect_error;
    const EuvDeviceVec2 reflected = euv_device_reflect(d_in, normal, &reflect_error);
    if (!reflect_error.empty() ||
        std::fabs(reflected.x - d_out.x) > kEuvDeviceGeometryEpsilon ||
        std::fabs(reflected.z - d_out.z) > kEuvDeviceGeometryEpsilon) {
        return fail(error, std::string("反射元件 ") + id + " 的反射校验失败: " +
                               reflect_error);
    }

    const EuvDeviceVec2 half = euv_device_vec_scale(tangent, length_du / 2.0);
    const EuvDeviceVec2 a = euv_device_vec_sub(center, half);
    const EuvDeviceVec2 b = euv_device_vec_add(center, half);
    components->push_back(make_component(id, kind, {a, b}, label));
    return true;
}

// θ=145°..215° 等分 15 点的椭圆弧顶点；中心孔不额外增减点数。
std::vector<EuvDeviceVec2> make_collector_arc() {
    std::vector<EuvDeviceVec2> points;
    points.reserve(static_cast<std::size_t>(kCollectorPointCount));
    const double pi = std::acos(-1.0);
    for (int i = 0; i < kCollectorPointCount; ++i) {
        const double theta_deg =
            kCollectorThetaStartDeg + kCollectorThetaStepDeg * i;
        const double theta = theta_deg * pi / 180.0;
        double x = kCollectorCenterX + kCollectorRx * std::cos(theta);
        double z = kCollectorCenterZ + kCollectorRz * std::sin(theta);
        // 顶点 θ=180° 按锚点契约精确落在 (-213,0)，消除 sin(π) 的浮点尾数。
        if (std::fabs(z) < 1.0e-9) {
            z = 0.0;
        }
        points.push_back(EuvDeviceVec2{x, z});
    }
    return points;
}

// 由椭圆参数推导两焦点，供 mapping.collector_foci_du 只读元数据使用。
std::vector<EuvDeviceVec2> collector_foci() {
    const double c = std::sqrt(kCollectorRx * kCollectorRx -
                               kCollectorRz * kCollectorRz);
    std::vector<EuvDeviceVec2> foci;
    foci.reserve(2u);
    foci.push_back(EuvDeviceVec2{kCollectorCenterX - c, kCollectorCenterZ});
    foci.push_back(EuvDeviceVec2{kCollectorCenterX + c, kCollectorCenterZ});
    return foci;
}

void add_segment_component(const std::string& id,
                           EuvDeviceComponentKind kind,
                           EuvDeviceVec2 a,
                           EuvDeviceVec2 b,
                           const std::string& label,
                           std::vector<EuvDeviceComponent>* components) {
    components->push_back(make_component(id, kind, {a, b}, label));
}

const char* kind_to_string(EuvDeviceComponentKind kind) {
    switch (kind) {
        case EuvDeviceComponentKind::PointSource:
            return "point_source";
        case EuvDeviceComponentKind::DropletStream:
            return "droplet_stream";
        case EuvDeviceComponentKind::LaserBeam:
            return "laser_beam";
        case EuvDeviceComponentKind::MirrorPolyline:
            return "mirror_polyline";
        case EuvDeviceComponentKind::MaskSegment:
            return "mask_segment";
        case EuvDeviceComponentKind::WaferSegment:
            return "wafer_segment";
        case EuvDeviceComponentKind::Stage:
            return "stage";
    }
    return "unknown_kind";
}

nlohmann::json point_to_json(EuvDeviceVec2 point) {
    nlohmann::json result = nlohmann::json::array();
    result.push_back(point.x);
    result.push_back(point.z);
    return result;
}

}  // namespace

bool euv_device_build_layout(const nlohmann::json* config,
                             EuvDeviceLayout* out,
                             std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    if (out == nullptr) {
        return fail(error, "输出指针 out 不能为空");
    }

    EuvDeviceLayoutParams params;
    if (!read_params(config, &params, error)) {
        return false;
    }

    EuvDeviceLayout built;
    built.params = params;
    built.source = EuvDeviceVec2{kSourceX, kSourceZ};
    built.emission_half_angle_deg =
        kAngleBaseDeg + kAngleSigmaSpanDeg * params.sigma;
    built.dose_brightness_factor = params.dose / kDoseReference;
    built.projection_spread_du =
        kSpreadBaseDu + kSpreadNaSpanDu * (kNaUpper - params.na);

    // 教学假设：defocus_nm -> wafer/stage 的 Z 偏移（du）；不改锚点的 X，
    // 也不改任何镜面（含投影镜）的锚点。
    const double defocus_offset_du = kDefocusDuPerNm * params.defocus_nm;

    std::vector<EuvDeviceComponent> components;
    components.reserve(10u);
    components.push_back(make_component(
        "point_source", EuvDeviceComponentKind::PointSource,
        {built.source}, "EUV 光源（教学示意）"));
    add_segment_component(
        "droplet_stream", EuvDeviceComponentKind::DropletStream,
        EuvDeviceVec2{kSourceX, kDropletTopZ},
        EuvDeviceVec2{kSourceX, kDropletBottomZ}, "锡滴流（教学示意）",
        &components);
    add_segment_component(
        "laser_beam", EuvDeviceComponentKind::LaserBeam,
        EuvDeviceVec2{kLaserStartX, kLaserStartZ}, built.source,
        "入射激光（教学示意）", &components);

    // 椭圆收集镜：15 点折线；中心孔仅 UI 标注，不参与求交实体构造。
    components.push_back(make_component(
        "collector_mirror", EuvDeviceComponentKind::MirrorPolyline,
        make_collector_arc(), "椭圆收集镜（教学弧）"));

    // IF 是 waypoint，不是组件；只作照明镜的入射参考方向。
    if (!make_reflective_segment(
            EuvDeviceVec2{kIlluminationX, kIlluminationZ},
            EuvDeviceVec2{kIfX, kIfZ},
            EuvDeviceVec2{kMaskCenterX, kMaskCenterZ},
            "illumination_mirror", EuvDeviceComponentKind::MirrorPolyline,
            kIlluminationLengthDu, "照明镜（教学折线）", &components, error)) {
        return false;
    }

    // 掩模是水平反射线段：与斜入射严格反射不自洽，属设计稿已知的
    // 6° 教学放大；PR7-03 用放宽的引导角处理，本卡只保证线段几何正确。
    add_segment_component(
        "mask", EuvDeviceComponentKind::MaskSegment,
        EuvDeviceVec2{kMaskStartX, kMaskZ},
        EuvDeviceVec2{kMaskEndX, kMaskZ}, "掩模（教学示意）", &components);

    if (!make_reflective_segment(
            EuvDeviceVec2{kProjectionMirror1X, kProjectionMirror1Z},
            EuvDeviceVec2{kMaskCenterX, kMaskCenterZ},
            EuvDeviceVec2{kProjectionMirror2X, kProjectionMirror2Z},
            "projection_mirror_1", EuvDeviceComponentKind::MirrorPolyline,
            kProjectionMirror1LengthDu, "投影镜 1（教学折线）", &components,
            error)) {
        return false;
    }
    // M2 出射参考固定为无 defocus 的晶圆中心：失焦只平移 wafer/stage 的 Z，
    // 不改镜面锚点；投影宽度提示只由 projection_spread_du 表达。
    if (!make_reflective_segment(
            EuvDeviceVec2{kProjectionMirror2X, kProjectionMirror2Z},
            EuvDeviceVec2{kProjectionMirror1X, kProjectionMirror1Z},
            EuvDeviceVec2{(kWaferStartX + kWaferEndX) / 2.0, kWaferZ},
            "projection_mirror_2", EuvDeviceComponentKind::MirrorPolyline,
            kProjectionMirror2LengthDu, "投影镜 2（教学折线）", &components,
            error)) {
        return false;
    }

    const double wafer_z = kWaferZ + defocus_offset_du;
    add_segment_component(
        "wafer", EuvDeviceComponentKind::WaferSegment,
        EuvDeviceVec2{kWaferStartX, wafer_z},
        EuvDeviceVec2{kWaferEndX, wafer_z},
        "晶圆胶层（教学示意）", &components);
    components.push_back(make_component(
        "stage", EuvDeviceComponentKind::Stage,
        {EuvDeviceVec2{kStageLeftX, kStageBottomZ + defocus_offset_du},
         EuvDeviceVec2{kStageRightX, kStageBottomZ + defocus_offset_du},
         EuvDeviceVec2{kStageRightX, kStageTopZ + defocus_offset_du},
         EuvDeviceVec2{kStageLeftX, kStageTopZ + defocus_offset_du},
         EuvDeviceVec2{kStageLeftX, kStageBottomZ + defocus_offset_du}},
        "平台示意框（教学示意）"));

    built.components = std::move(components);
    *out = std::move(built);
    return true;
}

std::string euv_device_layout_to_json(const EuvDeviceLayout& layout) {
    nlohmann::json root;
    root["components"] = nlohmann::json::array();
    for (const EuvDeviceComponent& component : layout.components) {
        nlohmann::json item;
        item["id"] = component.id;
        item["kind"] = kind_to_string(component.kind);
        item["points"] = nlohmann::json::array();
        for (const EuvDeviceVec2& point : component.points) {
            item["points"].push_back(point_to_json(point));
        }
        item["label"] = component.label;
        item["fidelity_level"] = component.fidelity_level;
        root["components"].push_back(std::move(item));
    }

    nlohmann::json mapping;
    mapping["emission_half_angle_deg"] = layout.emission_half_angle_deg;
    mapping["dose_brightness_factor"] = layout.dose_brightness_factor;
    mapping["projection_spread_du"] = layout.projection_spread_du;
    mapping["defocus_offset_du"] =
        kDefocusDuPerNm * layout.params.defocus_nm;
    mapping["peb_diffusion_nm"] = layout.params.peb_diffusion_nm;
    // PR7-02 只读元数据：IF waypoint 与椭圆焦点，均为教学假设推导。
    mapping["if_x_du"] = kIfX;
    mapping["if_z_du"] = kIfZ;
    nlohmann::json foci = nlohmann::json::array();
    for (const EuvDeviceVec2& focus : collector_foci()) {
        foci.push_back(point_to_json(focus));
    }
    mapping["collector_foci_du"] = std::move(foci);
    mapping["source"] = kAssumptionSource;
    mapping["fidelity_level"] = kFidelityLevel;
    root["mapping"] = std::move(mapping);
    return root.dump();
}
