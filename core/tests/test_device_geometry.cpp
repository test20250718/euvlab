/*
 * PR6-02 几何基础测试：独立 main + CHECK 风格，不依赖测试框架。
 *
 * 教学级 L0 / 非工程级：只验证 XZ 教学抽象单位 du 下的线段求交、反射、
 * 折线命中与点到线段距离；不接真实机台参数，不声明物理精度。
 */

#include "DeviceGeometry.h"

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

constexpr double kTestTolerance = 1.0e-7;

bool near(double actual, double expected, double tolerance = kTestTolerance) {
    if (!std::isfinite(actual) || !std::isfinite(expected)) {
        return false;
    }
    return std::fabs(actual - expected) <= tolerance;
}

bool near_vec(EuvDeviceVec2 actual,
              EuvDeviceVec2 expected,
              double tolerance = kTestTolerance) {
    return near(actual.x, expected.x, tolerance) &&
           near(actual.z, expected.z, tolerance);
}

EuvDeviceVec2 untouched_point() {
    return EuvDeviceVec2{-777.0, -888.0};
}

void expect_hit(EuvDeviceVec2 origin,
                EuvDeviceVec2 direction,
                const EuvDeviceSegment& segment,
                EuvDeviceVec2 expected_point,
                double expected_t,
                const char* label) {
    (void)label;
    EuvDeviceVec2 point = untouched_point();
    double t = -777.0;
    std::string error = "untouched";
    const bool ok = euv_device_ray_segment_intersect(
        origin, direction, segment, &point, &t, &error);
    CHECK(ok);
    CHECK(error.empty());
    CHECK(near_vec(point, expected_point));
    CHECK(near(t, expected_t));
}

void expect_no_hit(EuvDeviceVec2 origin,
                   EuvDeviceVec2 direction,
                   const EuvDeviceSegment& segment,
                   const char* label) {
    (void)label;
    EuvDeviceVec2 point = untouched_point();
    double t = -777.0;
    std::string error = "untouched";
    const bool ok = euv_device_ray_segment_intersect(
        origin, direction, segment, &point, &t, &error);
    CHECK(!ok);
    CHECK(!error.empty());
    CHECK(point.x == -777.0 && point.z == -888.0);
    CHECK(t == -777.0);
}

void test_vector_helpers() {
    const EuvDeviceVec2 sum = euv_device_vec_add({1.0, 2.0}, {3.0, -4.0});
    CHECK(near_vec(sum, {4.0, -2.0}));
    const EuvDeviceVec2 diff = euv_device_vec_sub({1.0, 2.0}, {3.0, -4.0});
    CHECK(near_vec(diff, {-2.0, 6.0}));
    const EuvDeviceVec2 scaled = euv_device_vec_scale({3.0, -4.0}, 0.5);
    CHECK(near_vec(scaled, {1.5, -2.0}));
    CHECK(near(euv_device_vec_length({3.0, -4.0}), 5.0));
    CHECK(near_vec(euv_device_vec_normalize({3.0, -4.0}), {0.6, -0.8}));
    // 退化向量稳定返回零向量，不制造 NaN。
    CHECK(near_vec(euv_device_vec_normalize({0.0, 0.0}), {0.0, 0.0}));
}

void test_horizontal_forward_hit() {
    const EuvDeviceSegment segment{{10.0, -1.0}, {10.0, 1.0}};
    expect_hit({0.0, 0.0}, {1.0, 0.0}, segment, {10.0, 0.0}, 10.0,
               "horizontal ray / vertical segment");
}

void test_parallel_and_reverse() {
    // 平行：z=2 的水平段与 z=0 的水平射线无唯一交点。
    expect_no_hit({0.0, 0.0}, {1.0, 0.0},
                  EuvDeviceSegment{{5.0, 2.0}, {10.0, 2.0}}, "parallel");

    // 反向：目标段在射线起点背后，t 为负，不算命中。
    expect_no_hit({0.0, 0.0}, {-1.0, 0.0},
                  EuvDeviceSegment{{10.0, -1.0}, {10.0, 1.0}}, "reverse");

    // 同向但段在背后：同样必须拒绝。
    expect_no_hit({0.0, 0.0}, {1.0, 0.0},
                  EuvDeviceSegment{{-10.0, -1.0}, {-10.0, 1.0}},
                  "behind-origin");
}

void test_endpoint_hits() {
    // 端点命中算命中：起点端点与终点端点各一次。
    expect_hit({0.0, 0.0}, {1.0, 0.0},
               EuvDeviceSegment{{10.0, 0.0}, {10.0, 2.0}},
               {10.0, 0.0}, 10.0, "segment start endpoint");
    expect_hit({0.0, 0.0}, {1.0, 0.0},
               EuvDeviceSegment{{10.0, -2.0}, {10.0, 0.0}},
               {10.0, 0.0}, 10.0, "segment end endpoint");

    // 明显超出端点（超出容差）仍不算命中。
    expect_no_hit({0.0, 0.0}, {1.0, 0.0},
                  EuvDeviceSegment{{10.0, 0.000001}, {10.0, 2.0}},
                  "just outside endpoint");
}

void test_invalid_inputs() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    expect_no_hit({0.0, 0.0}, {1.0, 0.0},
                  EuvDeviceSegment{{10.0, 0.0}, {10.0, 0.0}},
                  "zero-length segment");
    expect_no_hit({0.0, 0.0}, {0.0, 0.0},
                  EuvDeviceSegment{{10.0, -1.0}, {10.0, 1.0}},
                  "zero direction");
    expect_no_hit({0.0, 0.0}, {nan, 0.0},
                  EuvDeviceSegment{{10.0, -1.0}, {10.0, 1.0}},
                  "NaN direction");
    expect_no_hit({nan, 0.0}, {1.0, 0.0},
                  EuvDeviceSegment{{10.0, -1.0}, {10.0, 1.0}},
                  "NaN origin");
    expect_no_hit({0.0, 0.0}, {1.0, 0.0},
                  EuvDeviceSegment{{nan, -1.0}, {10.0, 1.0}},
                  "NaN segment endpoint");
    expect_no_hit({0.0, 0.0}, {inf, 0.0},
                  EuvDeviceSegment{{10.0, -1.0}, {10.0, 1.0}},
                  "inf direction");

    // error 指针可为空，仍然安全失败。
    CHECK(!euv_device_ray_segment_intersect(
        {0.0, 0.0}, {0.0, 0.0},
        EuvDeviceSegment{{10.0, -1.0}, {10.0, 1.0}},
        nullptr, nullptr, nullptr));
}

void test_reflection() {
    std::string error = "untouched";
    EuvDeviceVec2 reflected = euv_device_reflect({1.0, 0.0}, {-1.0, 0.0}, &error);
    CHECK(error.empty());
    CHECK(near_vec(reflected, {-1.0, 0.0}));

    // 45° 入射：法线方向固定，按镜面反射翻转 z 分量。
    reflected = euv_device_reflect({1.0, -1.0}, {0.0, 1.0}, &error);
    CHECK(error.empty());
    CHECK(near_vec(reflected, {1.0, 1.0}));
    CHECK(near(euv_device_vec_length(reflected), std::sqrt(2.0)));

    // 非单位法线先归一化，结果应与单位法线一致。
    const EuvDeviceVec2 scaled_normal_reflection =
        euv_device_reflect({1.0, -1.0}, {0.0, 5.0}, &error);
    CHECK(error.empty());
    CHECK(near_vec(scaled_normal_reflection, {1.0, 1.0}));

    // 退化法线：返回原方向且写 error。
    error = "untouched";
    reflected = euv_device_reflect({1.0, -1.0}, {0.0, 0.0}, &error);
    CHECK(!error.empty());
    CHECK(reflected.x == 1.0 && reflected.z == -1.0);

    const double nan = std::numeric_limits<double>::quiet_NaN();
    error = "untouched";
    reflected = euv_device_reflect({1.0, -1.0}, {nan, 0.0}, &error);
    CHECK(!error.empty());
    CHECK(reflected.x == 1.0 && reflected.z == -1.0);
}

void test_polyline_hit() {
    // 折线依次经过 x=-5（背后）、x=5、x=20；最近前向交点在 x=5。
    const std::vector<EuvDeviceVec2> points{
        {-5.0, -10.0}, {-5.0, 10.0}, {5.0, 10.0},
        {5.0, -10.0},  {20.0, -10.0}, {20.0, 10.0}};

    EuvDeviceVec2 point = untouched_point();
    std::size_t index = static_cast<std::size_t>(-1);
    double t = -777.0;
    std::string error = "untouched";
    const bool ok = euv_device_polyline_hit(
        {0.0, 0.0}, {1.0, 0.0}, points, &point, &index, &t, &error);
    CHECK(ok);
    CHECK(error.empty());
    CHECK(near_vec(point, {5.0, 0.0}));
    CHECK(index == 2u);
    CHECK(near(t, 5.0));

    // 空折线与单点折线均失败且 error 非空。
    point = untouched_point();
    index = static_cast<std::size_t>(-1);
    t = -777.0;
    error = "untouched";
    CHECK(!euv_device_polyline_hit({0.0, 0.0}, {1.0, 0.0}, {},
                                   &point, &index, &t, &error));
    CHECK(!error.empty());
    CHECK(point.x == -777.0 && point.z == -888.0);
    CHECK(index == static_cast<std::size_t>(-1));
    CHECK(t == -777.0);

    error = "untouched";
    CHECK(!euv_device_polyline_hit(
        {0.0, 0.0}, {1.0, 0.0}, std::vector<EuvDeviceVec2>{{10.0, 0.0}},
        nullptr, nullptr, nullptr, &error));
    CHECK(!error.empty());

    // NaN 顶点与退化段均明确失败。
    const double nan = std::numeric_limits<double>::quiet_NaN();
    error = "untouched";
    CHECK(!euv_device_polyline_hit(
        {0.0, 0.0}, {1.0, 0.0},
        std::vector<EuvDeviceVec2>{{nan, -1.0}, {10.0, 1.0}},
        nullptr, nullptr, nullptr, &error));
    CHECK(!error.empty());

    error = "untouched";
    CHECK(!euv_device_polyline_hit(
        {0.0, 0.0}, {1.0, 0.0},
        std::vector<EuvDeviceVec2>{{10.0, -1.0}, {10.0, -1.0}, {10.0, 1.0}},
        nullptr, nullptr, nullptr, &error));
    CHECK(!error.empty());

    // 全在背后则没有前向交点。
    error = "untouched";
    CHECK(!euv_device_polyline_hit(
        {0.0, 0.0}, {1.0, 0.0},
        std::vector<EuvDeviceVec2>{{-10.0, -1.0}, {-10.0, 1.0}},
        nullptr, nullptr, nullptr, &error));
    CHECK(!error.empty());
}

void test_point_segment_distance() {
    // 垂足在线段内：垂距为 5 du。
    CHECK(near(euv_device_point_segment_distance(
                   {5.0, 5.0}, EuvDeviceSegment{{0.0, 0.0}, {10.0, 0.0}}),
               5.0));

    // 垂足在线段外：取到最近端点的距离，同样是 5 du。
    CHECK(near(euv_device_point_segment_distance(
                   {-3.0, 4.0}, EuvDeviceSegment{{0.0, 0.0}, {10.0, 0.0}}),
               5.0));
    CHECK(near(euv_device_point_segment_distance(
                   {13.0, 4.0}, EuvDeviceSegment{{0.0, 0.0}, {10.0, 0.0}}),
               5.0));

    // 退化线段退化为点到端点距离。
    CHECK(near(euv_device_point_segment_distance(
                   {3.0, 4.0}, EuvDeviceSegment{{1.0, 1.0}, {1.0, 1.0}}),
               std::sqrt(13.0)));

    const double nan = std::numeric_limits<double>::quiet_NaN();
    CHECK(std::isnan(euv_device_point_segment_distance(
        {nan, 0.0}, EuvDeviceSegment{{0.0, 0.0}, {10.0, 0.0}})));
}

void test_determinism() {
    const EuvDeviceSegment segment{{10.0, -1.0}, {10.0, 1.0}};
    EuvDeviceVec2 first_point{0.0, 0.0};
    double first_t = 0.0;
    EuvDeviceVec2 second_point{0.0, 0.0};
    double second_t = 0.0;

    for (int i = 0; i < 8; ++i) {
        CHECK(euv_device_ray_segment_intersect(
            {0.0, 0.0}, {1.0, 0.0}, segment, &first_point, &first_t, nullptr));
        CHECK(euv_device_ray_segment_intersect(
            {0.0, 0.0}, {1.0, 0.0}, segment, &second_point, &second_t, nullptr));
    }
    CHECK(first_point.x == second_point.x);
    CHECK(first_point.z == second_point.z);
    CHECK(first_t == second_t);
}

}  // namespace

int main() {
    test_vector_helpers();
    test_horizontal_forward_hit();
    test_parallel_and_reverse();
    test_endpoint_hits();
    test_invalid_inputs();
    test_reflection();
    test_polyline_hit();
    test_point_segment_distance();
    test_determinism();

    if (g_failures != 0) {
        std::printf("test_device_geometry: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_device_geometry: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
