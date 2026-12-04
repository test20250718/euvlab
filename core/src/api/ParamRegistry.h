#pragma once

/*
 * PR0-05 / PR4-03: 参数元数据注册表。
 *
 * 每个参数携带冻结的五字段元数据契约
 * （value / unit / source / fidelity_level / ref）以及一个用于标记
 * 无来源假设项的 warning 标志。PR4-03 仅增加 C++ 内部的可拟合标记与边界，
 * 不触碰冻结的 C ABI。
 */

#include <string>
#include <vector>

struct EuvParamMeta {
    std::string key;
    std::string value;
    std::string unit;
    std::string source;
    std::string fidelity_level;
    std::string ref;
    bool warning_missing_ref = false;

    // PR4-03：仅 fit_flag=true 的参数允许进入拟合。
    // bounds 仅作为闭区间 [bound_min, bound_max] 使用；has_bounds=false 时
    // bound_min/bound_max 无意义，validate_fit_value 会直接拒绝。
    bool fit_flag = false;
    double bound_min = 0.0;
    double bound_max = 0.0;
    bool has_bounds = false;
};

class EuvParamRegistry {
public:
    static EuvParamRegistry& instance();

    // 加载参数对象数组。失败返回 false、error 写入原因，且注册表内容不变。
    bool load(const std::string& json_path, std::string* error);

    bool get(const std::string& key, EuvParamMeta& out) const;
    std::vector<EuvParamMeta> all() const;

    // 按表中顺序返回所有 fit_flag==true 的 key。
    std::vector<std::string> fittable_keys() const;

    // 校验 key 是否可作为拟合参数且 value 是否落在闭区间内。
    // error 可为 nullptr；失败时写入明确原因，成功时置空。
    bool validate_fit_value(const std::string& key, double value,
                            std::string* error) const;

    // 紧凑 JSON 数组；原有七个字段之外始终输出 fit_flag 与 bounds。
    // bounds 有界时为 {"min":..., "max":...} 数值对象，否则为 null。
    std::string to_json() const;

    EuvParamRegistry(const EuvParamRegistry&) = delete;
    EuvParamRegistry& operator=(const EuvParamRegistry&) = delete;

private:
    EuvParamRegistry() = default;

    std::vector<EuvParamMeta> params_;
};
