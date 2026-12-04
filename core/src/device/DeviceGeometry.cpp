#include "DeviceGeometry.h"

#include <cmath>
#include <limits>

/*
 * PR6-02：自研 2D 几何基础实现。
 * 教学级 L0 / 非工程级：只描述 XZ 教学抽象单位 du 下的线段/折线/反射数学，
 * 不接真实机台参数，不声明物理精度。
 */

namespace {

constexpr double kEps = kEuvDeviceGeometryEpsilon;

double cross(EuvDeviceVec2 a, EuvDeviceVec2 b) {
    return a.x * b.z - a.z * b.x;
}

double dot(EuvDeviceVec2 a, EuvDeviceVec2 b) {
    return a.x * b.x + a.z * b.z;
}

bool is_finite_vec(EuvDeviceVec2 v) {
    return std::isfinite(v.x) && std::isfinite(v.z);
}

bool set_error(std::string* error, const char* message) {
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

void clear_error(std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
}

double nan_value() {
    return std::numeric_limits<double>::quiet_NaN();
}

}  // namespace

EuvDeviceVec2 euv_device_vec_add(EuvDeviceVec2 a, EuvDeviceVec2 b) {
    return EuvDeviceVec2{a.x + b.x, a.z + b.z};
}

EuvDeviceVec2 euv_device_vec_sub(EuvDeviceVec2 a, EuvDeviceVec2 b) {
    return EuvDeviceVec2{a.x - b.x, a.z - b.z};
}

EuvDeviceVec2 euv_device_vec_scale(EuvDeviceVec2 v, double scale) {
    return EuvDeviceVec2{v.x * scale, v.z * scale};
}

double euv_device_vec_length(EuvDeviceVec2 v) {
    // hypot 比 sqrt(x*x+z*z) 更不容易在中间步骤溢出。
    return std::hypot(v.x, v.z);
}

EuvDeviceVec2 euv_device_vec_normalize(EuvDeviceVec2 v) {
    const double length = euv_device_vec_length(v);
    // 零向量/退化/非有限输入统一返回零向量，避免产生 NaN 方向。
    if (!std::isfinite(length) || !(length > kEps)) {
        return EuvDeviceVec2{0.0, 0.0};
    }
    return euv_device_vec_scale(v, 1.0 / length);
}

bool euv_device_ray_segment_intersect(
    EuvDeviceVec2 origin,
    EuvDeviceVec2 direction,
    const EuvDeviceSegment& segment,
    EuvDeviceVec2* point,
    double* t,
    std::string* error) {
    clear_error(error);

    if (!is_finite_vec(origin) || !is_finite_vec(direction) ||
        !is_finite_vec(segment.a) || !is_finite_vec(segment.b)) {
        return set_error(error, "射线原点/方向或线段端点包含 NaN 或 inf");
    }

    const EuvDeviceVec2 segment_vec = euv_device_vec_sub(segment.b, segment.a);
    const double direction_length = euv_device_vec_length(direction);
    const double segment_length = euv_device_vec_length(segment_vec);

    if (!std::isfinite(direction_length) || !(direction_length > kEps)) {
        return set_error(error, "射线方向为零向量或长度小于 epsilon");
    }
    if (!std::isfinite(segment_length) || !(segment_length > kEps)) {
        return set_error(error, "线段长度为零或小于 epsilon");
    }

    // 仅用单位向量做平行判定，避免方向/线段缩放影响阈值；
    // 对外返回的 t 仍按传入 direction 参数化。
    const EuvDeviceVec2 direction_unit =
        euv_device_vec_scale(direction, 1.0 / direction_length);
    const EuvDeviceVec2 segment_unit =
        euv_device_vec_scale(segment_vec, 1.0 / segment_length);
    const double sin_angle = cross(direction_unit, segment_unit);

    if (!std::isfinite(sin_angle) || std::fabs(sin_angle) <= kEps) {
        return set_error(error, "射线与线段平行或近似平行，无唯一交点");
    }

    const EuvDeviceVec2 from_origin = euv_device_vec_sub(segment.a, origin);
    // lambda 是沿单位方向的距离，mu 是沿单位线段方向的有向距离。
    const double lambda = cross(from_origin, segment_unit) / sin_angle;
    const double mu = cross(from_origin, direction_unit) / sin_angle;
    const double ray_t = lambda / direction_length;

    if (!std::isfinite(lambda) || !std::isfinite(mu) ||
        !std::isfinite(ray_t)) {
        return set_error(error, "交点计算超出有限数值范围");
    }

    // 严格前向：t == epsilon 也不算命中。
    if (!(ray_t > kEps)) {
        return set_error(error, "交点不在射线前向（t <= epsilon）");
    }

    // 端点命中算命中；kEps 仅吸收教学级浮点往返误差。
    if (mu < -kEps || mu > segment_length + kEps) {
        return set_error(error, "交点在线段有限范围之外");
    }

    const EuvDeviceVec2 hit =
        euv_device_vec_add(origin, euv_device_vec_scale(direction, ray_t));
    if (!is_finite_vec(hit)) {
        return set_error(error, "交点包含 NaN 或 inf");
    }

    // 失败路径不写任何输出；成功路径才落盘。
    if (point != nullptr) {
        *point = hit;
    }
    if (t != nullptr) {
        *t = ray_t;
    }
    return true;
}

EuvDeviceVec2 euv_device_reflect(EuvDeviceVec2 direction,
                                 EuvDeviceVec2 normal,
                                 std::string* error) {
    clear_error(error);

    if (!is_finite_vec(direction)) {
        set_error(error, "入射方向包含 NaN 或 inf");
        return direction;
    }

    const double normal_length = euv_device_vec_length(normal);
    if (!std::isfinite(normal_length) || !(normal_length > kEps)) {
        set_error(error, "法线为零向量、非有限或长度小于 epsilon");
        return direction;
    }

    const EuvDeviceVec2 unit_normal =
        euv_device_vec_scale(normal, 1.0 / normal_length);
    const double projection = dot(direction, unit_normal);
    if (!std::isfinite(projection)) {
        set_error(error, "反射投影超出有限数值范围");
        return direction;
    }

    const EuvDeviceVec2 reflected = euv_device_vec_sub(
        direction, euv_device_vec_scale(unit_normal, 2.0 * projection));
    if (!is_finite_vec(reflected)) {
        set_error(error, "反射结果包含 NaN 或 inf");
        return direction;
    }
    return reflected;
}

bool euv_device_polyline_hit(
    EuvDeviceVec2 origin,
    EuvDeviceVec2 direction,
    const std::vector<EuvDeviceVec2>& points,
    EuvDeviceVec2* point,
    std::size_t* segment_index,
    double* t,
    std::string* error) {
    clear_error(error);

    if (!is_finite_vec(origin) || !is_finite_vec(direction)) {
        return set_error(error, "射线原点或方向包含 NaN 或 inf");
    }
    if (points.size() < 2) {
        return set_error(error, "折线点数必须 >= 2");
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (!is_finite_vec(points[i])) {
            return set_error(error, "折线顶点包含 NaN 或 inf");
        }
    }

    bool found = false;
    double best_t = 0.0;
    EuvDeviceVec2 best_point{0.0, 0.0};
    std::size_t best_index = 0;

    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        const EuvDeviceSegment segment{points[i], points[i + 1]};
        const EuvDeviceVec2 segment_vec =
            euv_device_vec_sub(segment.b, segment.a);
        if (!(euv_device_vec_length(segment_vec) > kEps)) {
            return set_error(error, "折线含零长度或小于 epsilon 的退化段");
        }

        EuvDeviceVec2 candidate_point{0.0, 0.0};
        double candidate_t = 0.0;
        std::string segment_error;
        if (!euv_device_ray_segment_intersect(origin, direction, segment,
                                              &candidate_point, &candidate_t,
                                              &segment_error)) {
            // 平行、反向或落在段外的段不构成候选，不视为整条折线失败。
            continue;
        }

        // 相同 t 保留较早段，保证逐位可复现。
        if (!found || candidate_t < best_t) {
            found = true;
            best_t = candidate_t;
            best_point = candidate_point;
            best_index = i;
        }
    }

    if (!found) {
        return set_error(error, "射线与折线无严格前向交点");
    }

    if (point != nullptr) {
        *point = best_point;
    }
    if (segment_index != nullptr) {
        *segment_index = best_index;
    }
    if (t != nullptr) {
        *t = best_t;
    }
    return true;
}

double euv_device_point_segment_distance(EuvDeviceVec2 point,
                                         const EuvDeviceSegment& segment) {
    if (!is_finite_vec(point) || !is_finite_vec(segment.a) ||
        !is_finite_vec(segment.b)) {
        return nan_value();
    }

    const EuvDeviceVec2 segment_vec = euv_device_vec_sub(segment.b, segment.a);
    const double segment_length = euv_device_vec_length(segment_vec);
    if (!std::isfinite(segment_length) || !(segment_length > kEps)) {
        // 退化线段退化为点到端点距离，不在此函数写 error（无 error 参数）。
        return euv_device_vec_length(euv_device_vec_sub(point, segment.a));
    }

    const EuvDeviceVec2 segment_unit =
        euv_device_vec_scale(segment_vec, 1.0 / segment_length);
    const double projection =
        dot(euv_device_vec_sub(point, segment.a), segment_unit);

    double clamped = projection;
    if (clamped < 0.0) {
        clamped = 0.0;
    } else if (clamped > segment_length) {
        clamped = segment_length;
    }

    const EuvDeviceVec2 closest = euv_device_vec_add(
        segment.a, euv_device_vec_scale(segment_unit, clamped));
    const double distance =
        euv_device_vec_length(euv_device_vec_sub(point, closest));
    return std::isfinite(distance) ? distance : nan_value();
}
