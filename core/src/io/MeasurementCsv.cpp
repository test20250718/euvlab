/*
 * PR4-01 教学级 L0 量测数据 CSV schema 与解析，非工程级。
 *
 * 教学约定（与任务卡 PR4-01 一致）：
 *   - 表头第一行为 dose_mJ_cm2,defocus_nm,cd_nm,cd_sigma_nm,sample_count,source；
 *     source 可省略（尾部缺列按空串），前五列必须齐全且列名不得漂移。
 *   - 整行 '#' 注释与空行跳过；错误一律带物理行号（第N行）和相关列名。
 *   - 未知额外列、列数不符、非有限数值、非法取值域均明确拒绝，不返回部分数据。
 *
 * 精度话术：教学级 L0、非工程级；数据来自客户实测，不承诺绝对精度。
 * 客户实测数据只在本机/本地工作区使用，未经许可不上传。
 * 本模块为自研实现，不依赖第三方 CSV 库。
 */

#include "MeasurementCsv.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

const char* const kHeaderWithSource =
    "dose_mJ_cm2,defocus_nm,cd_nm,cd_sigma_nm,sample_count,source";
const char* const kHeaderWithoutSource =
    "dose_mJ_cm2,defocus_nm,cd_nm,cd_sigma_nm,sample_count";
const char* const kCommentFidelity =
    "# euvlab measurement schema v0.1; fidelity_level=teaching_v0.1; "
    "non-engineering-grade";
const char* const kCommentPrecision =
    "# 教学级 L0、非工程级；数据来自客户实测，不承诺绝对精度。"
    "客户实测数据只在本机/本地工作区使用，未经许可不上传。";

void set_error(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
}

std::string at_line(int line_no) {
    return "第" + std::to_string(line_no) + "行";
}

std::string trim(const std::string& value) {
    std::size_t begin = 0u;
    while (begin < value.size() &&
           std::isspace(static_cast<unsigned char>(value[begin]))) {
        ++begin;
    }
    std::size_t end = value.size();
    while (end > begin &&
           std::isspace(static_cast<unsigned char>(value[end - 1u]))) {
        --end;
    }
    return value.substr(begin, end - begin);
}

void strip_cr(std::string& line) {
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
}

/*
 * 逗号切分；反斜杠用于转义 source 中的分隔符与 CR/LF。
 * 返回原始字段（不 trim），数值/表头字段由调用方 trim，source 保持原样解码。
 */
bool split_fields(const std::string& line, std::vector<std::string>& fields,
                  int line_no, std::string* error) {
    fields.clear();
    std::string current;
    for (std::size_t i = 0u; i < line.size(); ++i) {
        const char ch = line[i];
        if (ch == '\\') {
            if (i + 1u >= line.size()) {
                set_error(error, at_line(line_no) + ": 反斜杠转义不完整");
                return false;
            }
            current.push_back(ch);
            current.push_back(line[i + 1u]);
            ++i;
            continue;
        }
        if (ch == ',') {
            fields.push_back(current);
            current.clear();
            continue;
        }
        current.push_back(ch);
    }
    fields.push_back(current);
    return true;
}

std::string encode_source(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (char ch : value) {
        switch (ch) {
            case '\\': out += "\\\\"; break;
            case ',':  out += "\\,";  break;
            case '"':  out += "\\\""; break;
            case '\r': out += "\\r";  break;
            case '\n': out += "\\n";  break;
            default:   out.push_back(ch); break;
        }
    }
    return out;
}

bool decode_source(const std::string& token, std::string& out) {
    out.clear();
    out.reserve(token.size());
    for (std::size_t i = 0u; i < token.size(); ++i) {
        const char ch = token[i];
        if (ch != '\\') {
            out.push_back(ch);
            continue;
        }
        if (i + 1u >= token.size()) {
            return false;
        }
        const char next = token[++i];
        switch (next) {
            case '\\': out.push_back('\\'); break;
            case ',':  out.push_back(',');  break;
            case '"':  out.push_back('"');  break;
            case 'r':  out.push_back('\r'); break;
            case 'n':  out.push_back('\n'); break;
            default: return false;
        }
    }
    return true;
}

bool parse_finite_double(const std::string& token, double& out) {
    const std::string value = trim(token);
    if (value.empty()) {
        return false;
    }
    char* end = nullptr;
    const double parsed = std::strtod(value.c_str(), &end);
    if (end == nullptr || end == value.c_str()) {
        return false;
    }
    if (end != value.c_str() + value.size()) {
        return false;
    }
    if (!std::isfinite(parsed)) {
        return false;
    }
    out = parsed;
    return true;
}

/* 仅解析十进制整数（可含 0，范围限制到 int）；"12.5" 直接拒绝。 */
bool parse_sample_count_int(const std::string& token, int& out) {
    const std::string value = trim(token);
    if (value.empty()) {
        return false;
    }
    unsigned long long parsed = 0u;
    const unsigned long long limit =
        static_cast<unsigned long long>(std::numeric_limits<int>::max());
    for (char ch : value) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        parsed = parsed * 10u + static_cast<unsigned long long>(ch - '0');
        if (parsed > limit) {
            return false;
        }
    }
    out = static_cast<int>(parsed);
    return true;
}

bool validate_header(const std::vector<std::string>& raw_fields, int line_no,
                     bool& has_source, std::string* error) {
    std::vector<std::string> columns;
    columns.reserve(raw_fields.size());
    for (const std::string& field : raw_fields) {
        columns.push_back(trim(field));
    }
    if (columns.empty() || (columns.size() == 1u && columns[0].empty())) {
        set_error(error, at_line(line_no) + ": 空表头，缺少必需列");
        return false;
    }
    if (columns.size() < 5u) {
        set_error(error, at_line(line_no) +
                             ": 缺少必需列（前五列 dose_mJ_cm2,defocus_nm,"
                             "cd_nm,cd_sigma_nm,sample_count 必须齐全）");
        return false;
    }
    const char* const expected[5] = {
        "dose_mJ_cm2", "defocus_nm", "cd_nm", "cd_sigma_nm", "sample_count"};
    for (std::size_t i = 0u; i < 5u; ++i) {
        if (columns[i] != expected[i]) {
            set_error(error, at_line(line_no) + ": 第" +
                                 std::to_string(i + 1u) + "列列名错误，应为 " +
                                 expected[i] + "（实际 " + columns[i] + "）");
            return false;
        }
    }
    if (columns.size() == 5u) {
        has_source = false;
        return true;
    }
    if (columns.size() == 6u) {
        if (columns[5] != "source") {
            set_error(error, at_line(line_no) + ": 额外未知列 " + columns[5] +
                                 "（期望 source，不允许列名漂移）");
            return false;
        }
        has_source = true;
        return true;
    }
    set_error(error, at_line(line_no) + ": 额外未知列（第7列 " + columns[6] +
                                 "），表头最多允许 6 列");
    return false;
}

bool valid_point_for_write(const EuvMeasurementPoint& point, std::size_t index,
                           std::string* error) {
    const std::string label = "第" + std::to_string(index + 1u) + "个点";
    if (!std::isfinite(point.dose_mJ_cm2) || point.dose_mJ_cm2 <= 0.0) {
        set_error(error, label + ": dose_mJ_cm2 必须为大于 0 的有限数值");
        return false;
    }
    if (!std::isfinite(point.defocus_nm)) {
        set_error(error, label + ": defocus_nm 必须为有限数值");
        return false;
    }
    if (!std::isfinite(point.cd_nm) || point.cd_nm <= 0.0) {
        set_error(error, label + ": cd_nm 必须为大于 0 的有限数值");
        return false;
    }
    if (!std::isfinite(point.cd_sigma_nm) || point.cd_sigma_nm < 0.0) {
        set_error(error, label + ": cd_sigma_nm 必须为大于等于 0 的有限数值");
        return false;
    }
    if (point.sample_count < 1) {
        set_error(error, label + ": sample_count 必须为 >=1 的整数");
        return false;
    }
    return true;
}

}  // namespace

bool EuvMeasurementCsv::parse(const std::string& text, EuvMeasurementSet& out,
                              std::string* error) {
    out.points.clear();
    set_error(error, "");

    // Excel 等工具导出的 UTF-8 CSV 常带 BOM；它属于编码标记而非表头字段。
    // 只剥离文本开头的一个 BOM，正文中的 0xEF 0xBB 0xBF 仍按普通字段校验。
    std::string body = text;
    if (body.size() >= 3u &&
        static_cast<unsigned char>(body[0]) == 0xEFu &&
        static_cast<unsigned char>(body[1]) == 0xBBu &&
        static_cast<unsigned char>(body[2]) == 0xBFu) {
        body.erase(0, 3u);
    }

    std::istringstream in(body);
    std::string line;
    int line_no = 0;
    bool header_seen = false;
    bool has_source = false;
    std::vector<EuvMeasurementPoint> parsed;

    while (std::getline(in, line)) {
        ++line_no;
        strip_cr(line);
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '#') {
            continue;
        }

        std::vector<std::string> fields;
        if (!split_fields(line, fields, line_no, error)) {
            out.points.clear();
            return false;
        }

        if (!header_seen) {
            if (!validate_header(fields, line_no, has_source, error)) {
                out.points.clear();
                return false;
            }
            header_seen = true;
            continue;
        }

        if (fields.size() < 5u) {
            set_error(error, at_line(line_no) +
                                 ": 列数不足，至少需要前五列");
            out.points.clear();
            return false;
        }
        if (fields.size() > 6u) {
            set_error(error, at_line(line_no) + ": 额外未知列（第7列 " +
                                 trim(fields[6]) + "）");
            out.points.clear();
            return false;
        }
        if (!has_source && fields.size() != 5u) {
            set_error(error, at_line(line_no) +
                                 ": 列数不符，表头无 source 列时应为 5 列");
            out.points.clear();
            return false;
        }

        EuvMeasurementPoint point;
        if (!parse_finite_double(fields[0], point.dose_mJ_cm2)) {
            set_error(error, at_line(line_no) +
                                 ": dose_mJ_cm2 必须是有限数值");
            out.points.clear();
            return false;
        }
        if (point.dose_mJ_cm2 <= 0.0) {
            set_error(error, at_line(line_no) + ": dose_mJ_cm2 必须 > 0");
            out.points.clear();
            return false;
        }
        if (!parse_finite_double(fields[1], point.defocus_nm)) {
            set_error(error, at_line(line_no) +
                                 ": defocus_nm 必须是有限数值");
            out.points.clear();
            return false;
        }
        if (!parse_finite_double(fields[2], point.cd_nm)) {
            set_error(error, at_line(line_no) + ": cd_nm 必须是有限数值");
            out.points.clear();
            return false;
        }
        if (point.cd_nm <= 0.0) {
            set_error(error, at_line(line_no) + ": cd_nm 必须 > 0");
            out.points.clear();
            return false;
        }
        if (!parse_finite_double(fields[3], point.cd_sigma_nm)) {
            set_error(error, at_line(line_no) +
                                 ": cd_sigma_nm 必须是有限数值");
            out.points.clear();
            return false;
        }
        if (point.cd_sigma_nm < 0.0) {
            set_error(error, at_line(line_no) + ": cd_sigma_nm 必须 >= 0");
            out.points.clear();
            return false;
        }
        if (!parse_sample_count_int(fields[4], point.sample_count)) {
            set_error(error, at_line(line_no) +
                                 ": sample_count 必须为 >=1 的整数（不允许小数）");
            out.points.clear();
            return false;
        }
        if (point.sample_count < 1) {
            set_error(error, at_line(line_no) + ": sample_count 必须 >=1");
            out.points.clear();
            return false;
        }
        if (fields.size() == 6u &&
            !decode_source(fields[5], point.source)) {
            set_error(error, at_line(line_no) + ": source 反斜杠转义非法");
            out.points.clear();
            return false;
        }

        parsed.push_back(point);
    }

    if (!header_seen) {
        set_error(error, at_line(std::max(line_no, 1)) +
                             ": 空文件或只有注释/空行，缺少表头");
        out.points.clear();
        return false;
    }

    out.points = std::move(parsed);
    return true;
}

std::string EuvMeasurementCsv::to_csv(const EuvMeasurementSet& set) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kCommentFidelity << '\n';
    out << kCommentPrecision << '\n';
    out << kHeaderWithSource << '\n';
    out << std::setprecision(17);
    for (const EuvMeasurementPoint& point : set.points) {
        out << point.dose_mJ_cm2 << ',' << point.defocus_nm << ','
            << point.cd_nm << ',' << point.cd_sigma_nm << ','
            << point.sample_count << ',' << encode_source(point.source)
            << '\n';
    }
    return out.str();
}

bool EuvMeasurementCsv::read_file(const std::string& path,
                                  EuvMeasurementSet& out,
                                  std::string* error) {
    out.points.clear();
    set_error(error, "");

    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        set_error(error, "read_file: 无法打开输入文件: " + path);
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    if (in.bad()) {
        set_error(error, "read_file: 读取文件失败: " + path);
        return false;
    }
    return parse(text, out, error);
}

bool EuvMeasurementCsv::write_file(const std::string& path,
                                   const EuvMeasurementSet& set,
                                   std::string* error) {
    set_error(error, "");
    for (std::size_t i = 0u; i < set.points.size(); ++i) {
        if (!valid_point_for_write(set.points[i], i, error)) {
            return false;
        }
    }

    const std::string text = to_csv(set);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        set_error(error, "write_file: 无法创建输出文件: " + path);
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.flush();
    if (!out) {
        set_error(error, "write_file: 写入文件失败: " + path);
        return false;
    }
    return true;
}
