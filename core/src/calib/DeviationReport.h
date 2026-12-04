#pragma once

#include <string>
#include <vector>

/*
 * PR4-06 偏差报告：把拟合参数、量测来源、不确定带与预测/实测对比
 * 汇总为确定性的 JSON / CSV 文本。教学级 L0 / 非工程级；
 * 不改 C ABI、不改 CLI/UI。
 *
 * 本头文件给出的类型与函数签名是后续任务卡的依赖契约，不得随意改动。
 */

struct EuvReportFittedParam {
    std::string key;
    double value = 0.0;
    double low = 0.0;
    double high = 0.0;
    std::string unit;
    std::string source;
    std::string fidelity_level;
    std::string note;
};

struct EuvReportComparisonPoint {
    double dose_mJ_cm2 = 0.0;
    double defocus_nm = 0.0;
    double measured_cd_nm = 0.0;
    double predicted_cd_nm = 0.0;
    double sigma_nm = 0.0;
    int sample_count = 0;
    std::string source;
};

struct EuvDeviationReportInput {
    std::string report_id;
    std::string fidelity_level;
    std::vector<EuvReportFittedParam> fitted_params;
    std::vector<EuvReportComparisonPoint> comparisons;
    std::vector<std::string> notes;
};

struct EuvDeviationReport {
    std::string json;
    std::string csv;
};

/*
 * 成功返回 true，output.json / output.csv 均非空；
 * 失败返回 false，写入明确 error（error 可为空指针），output 保持不变。
 * 输入非法或输出包含禁用话术时失败；相同输入产生逐字节相同的输出。
 */
bool euv_build_deviation_report(const EuvDeviationReportInput& input,
                                EuvDeviationReport& output,
                                std::string* error);
