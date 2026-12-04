#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "MeasurementCsv.h"   // EuvMeasurementPoint

/*
 * PR4-05 不确定带：自研 bootstrap + 参数区间传播。
 * 教学级 L0 / 非工程级；不改 C ABI、不改 CLI/UI。
 *
 * 调用方提供两个回调：
 *   - fit_once(points, &error)：对一组量测点拟合一次，返回参数向量；
 *   - predict(params, &error)：给定参数向量，返回预测格点上的数值向量。
 * 所有随机性只来自 options.seed 与 replicate 序号，不使用 random_device、
 * 时钟或全局状态；相同输入与种子逐位可复现。
 */

struct EuvBootstrapOptions {
    std::uint32_t seed = 12345u;
    int replicates = 200;
    double alpha = 0.05;        // central 1-alpha interval, e.g. 95%
};

struct EuvInterval {
    double low = 0.0;
    double high = 0.0;
};

struct EuvUncertaintyResult {
    bool valid = false;
    std::vector<EuvInterval> parameter_intervals;  // size n
    std::vector<EuvInterval> prediction_intervals; // size m
    std::vector<double> parameter_stddev;          // size n
    std::vector<double> prediction_point;          // predict(point_estimate)
    int successful_replicates = 0;
    std::string message;
};

using EuvFitOnceFn = std::function<std::vector<double>(
    const std::vector<EuvMeasurementPoint>& points, std::string* error)>;
using EuvPredictFn = std::function<std::vector<double>(
    const std::vector<double>& params, std::string* error)>;

/*
 * 返回 valid=false 时，所有区间与统计向量均为空，message 说明原因。
 * 返回 valid=true 时，parameter_intervals/parameter_stddev 长度为
 * point_estimate.size()，prediction_intervals/prediction_point 长度为
 * predict(point_estimate).size()；low <= high 且均为有限值。
 */
EuvUncertaintyResult euv_bootstrap_uncertainty(
    const std::vector<EuvMeasurementPoint>& points,
    const std::vector<double>& point_estimate,
    const EuvFitOnceFn& fit_once,
    const EuvPredictFn& predict,
    const EuvBootstrapOptions& options);
