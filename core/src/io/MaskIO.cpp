/*
 * PR2-08 教学级 L0 掩模 I/O：PGM 位图与 1D GDSII 最小子集，非工程级；2D GDSII 未实现。
 *
 * 教学约定（与任务卡 PR2-08 一致）：
 *   - GDSII 坐标固定 DBU=0.001 um（1 nm）；UNITS(0x03) 的 REAL8 值不解析，按记录长度跳过。
 *   - 只读取 BOUNDARY 的轴对齐矩形；PATH(0x09) 明确跳过；未知记录直接报错。
 *   - write_gds_1d 只生成教学往返/示例用的最小合法文件，不是工业级 GDSII 写入器。
 *   - 字节序读写自行实现，不依赖第三方 GDSII 或图像库。
 *
 * 精度话术：所有对外 error 字符串只描述I/O与格式问题，不使用结果等级词汇。
 */

#include "MaskIO.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr std::size_t kMaxPixels = std::size_t{1} << 26;   /* 约 6700 万像素的教学上限 */
constexpr std::streamoff kMaxGdsBytes = std::streamoff{1} << 28; /* 256 MB 教学上限 */

void set_error(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
}

std::string hex_byte(unsigned int value) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%02X", value & 0xFFu);
    return std::string(buffer);
}

/* 解析纯十进制非负整数（不允许符号与尾随垃圾），并限制到 int 范围。 */
bool parse_decimal_int(const std::string& token, int& out) {
    if (token.empty()) {
        return false;
    }
    unsigned long long value = 0u;
    for (char ch : token) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        value = value * 10u + static_cast<unsigned long long>(ch - '0');
        if (value > static_cast<unsigned long long>(std::numeric_limits<int>::max())) {
            return false;
        }
    }
    out = static_cast<int>(value);
    return true;
}

/*
 * PNM 风格 token 读取：跳过空白与 '#' 注释行，返回下一个非空 token。
 * 注意：返回时已消耗 token 后紧跟的一个空白字节，P5 头之后正好接二进制数据。
 */
bool read_pnm_token(std::istream& in, std::string& token) {
    token.clear();
    int ch = 0;
    for (;;) {
        ch = in.get();
        if (ch == std::char_traits<char>::eof()) {
            return false;
        }
        if (ch == '#') {
            while (ch != '\n' && ch != std::char_traits<char>::eof()) {
                ch = in.get();
            }
            continue;
        }
        if (!std::isspace(static_cast<unsigned char>(ch))) {
            break;
        }
    }
    while (ch != std::char_traits<char>::eof() &&
           !std::isspace(static_cast<unsigned char>(ch))) {
        token.push_back(static_cast<char>(ch));
        ch = in.get();
    }
    return !token.empty();
}

unsigned char to_pgm_byte(double value) {
    if (!std::isfinite(value) || value <= 0.0) {
        return 0u;
    }
    if (value >= 1.0) {
        return 255u;
    }
    return static_cast<unsigned char>(std::lround(value * 255.0));
}

std::uint16_t read_be16(const unsigned char* p) {
    return static_cast<std::uint16_t>((static_cast<unsigned int>(p[0]) << 8) |
                                      static_cast<unsigned int>(p[1]));
}

std::int32_t read_be32(const unsigned char* p) {
    const std::uint32_t raw =
        (static_cast<std::uint32_t>(p[0]) << 24) |
        (static_cast<std::uint32_t>(p[1]) << 16) |
        (static_cast<std::uint32_t>(p[2]) << 8) |
        static_cast<std::uint32_t>(p[3]);
    std::int32_t signed_value = 0;
    std::memcpy(&signed_value, &raw, sizeof(signed_value));
    return signed_value;
}

void append_be16(std::vector<unsigned char>& out, std::uint16_t value) {
    out.push_back(static_cast<unsigned char>((value >> 8) & 0xFFu));
    out.push_back(static_cast<unsigned char>(value & 0xFFu));
}

void append_be32(std::vector<unsigned char>& out, std::int32_t value) {
    std::uint32_t raw = 0u;
    std::memcpy(&raw, &value, sizeof(raw));
    out.push_back(static_cast<unsigned char>((raw >> 24) & 0xFFu));
    out.push_back(static_cast<unsigned char>((raw >> 16) & 0xFFu));
    out.push_back(static_cast<unsigned char>((raw >> 8) & 0xFFu));
    out.push_back(static_cast<unsigned char>(raw & 0xFFu));
}

/* 记录 = 2 字节大端长度（含 4 字节头）+ 类型 + 数据类型 + 负载。 */
void append_record(std::vector<unsigned char>& out, unsigned char type,
                   unsigned char data_type,
                   const std::vector<unsigned char>& payload) {
    const std::size_t length = 4u + payload.size();
    append_be16(out, static_cast<std::uint16_t>(length));
    out.push_back(type);
    out.push_back(data_type);
    out.insert(out.end(), payload.begin(), payload.end());
}

std::string record_error(const char* prefix, std::size_t offset,
                         unsigned char type, const std::string& detail) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "type=%s at offset %zu",
                  hex_byte(type).c_str(), offset);
    return std::string(prefix) + ": " + detail + " (" + buffer + ")";
}

/* um -> int32 DBU；返回 false 时给出可读原因，不静默截断。 */
bool um_to_dbu(double value, std::int32_t& out, std::string* error,
               const char* field) {
    if (!std::isfinite(value)) {
        set_error(error, std::string("write_gds_1d: non-finite ") + field);
        return false;
    }
    const double scaled = value / EuvMaskIO::kGdsDbuUm;
    if (scaled < -2147483648.0 || scaled > 2147483647.0) {
        set_error(error, std::string("write_gds_1d: ") + field +
                             " outside int32 DBU range");
        return false;
    }
    const double rounded = std::round(scaled);
    if (std::fabs(value - rounded * EuvMaskIO::kGdsDbuUm) > 1e-9) {
        set_error(error, std::string("write_gds_1d: ") + field +
                             " is not aligned to the 0.001 um teaching grid");
        return false;
    }
    out = static_cast<std::int32_t>(rounded);
    return true;
}

}  // namespace

/* ---------------------------------------------------------------------- */
/* PGM                                                                     */
/* ---------------------------------------------------------------------- */

bool EuvMaskIO::write_pgm(const std::string& path,
                          const std::vector<double>& values, int width,
                          int height, std::string* error) {
    set_error(error, "");
    if (width <= 0 || height <= 0) {
        set_error(error, "write_pgm: width and height must be positive");
        return false;
    }
    const std::size_t w = static_cast<std::size_t>(width);
    const std::size_t h = static_cast<std::size_t>(height);
    if (w > kMaxPixels / h) {
        set_error(error, "write_pgm: dimensions exceed teaching pixel limit");
        return false;
    }
    const std::size_t count = w * h;
    if (values.size() != count) {
        set_error(error, "write_pgm: values size does not match width*height");
        return false;
    }

    std::vector<unsigned char> bytes(count);
    for (std::size_t i = 0u; i < count; ++i) {
        bytes[i] = to_pgm_byte(values[i]);
    }

    std::ofstream out(path, std::ios::binary);
    if (!out.is_open()) {
        set_error(error, "write_pgm: cannot open file for writing: " + path);
        return false;
    }
    out << "P5\n" << width << " " << height << "\n255\n";
    if (!out) {
        set_error(error, "write_pgm: failed to write header: " + path);
        return false;
    }
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (!out) {
        set_error(error, "write_pgm: failed to write pixel data: " + path);
        return false;
    }
    return true;
}

bool EuvMaskIO::read_pgm(const std::string& path, std::vector<double>& values,
                         int& width, int& height, std::string* error) {
    set_error(error, "");
    values.clear();
    width = 0;
    height = 0;

    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        set_error(error, "read_pgm: cannot open file: " + path);
        return false;
    }

    std::string magic;
    if (!read_pnm_token(in, magic) || (magic != "P5" && magic != "P2")) {
        set_error(error, "read_pgm: invalid or unsupported magic (expected P5 or P2)");
        return false;
    }
    const bool ascii = (magic == "P2");

    std::string width_token;
    std::string height_token;
    std::string maxval_token;
    if (!read_pnm_token(in, width_token) ||
        !read_pnm_token(in, height_token) ||
        !read_pnm_token(in, maxval_token)) {
        set_error(error, "read_pgm: truncated header");
        return false;
    }
    if (!parse_decimal_int(width_token, width) || width <= 0) {
        width = 0;
        set_error(error, "read_pgm: invalid header width");
        return false;
    }
    if (!parse_decimal_int(height_token, height) || height <= 0) {
        height = 0;
        set_error(error, "read_pgm: invalid header height");
        return false;
    }
    int maxval = 0;
    if (!parse_decimal_int(maxval_token, maxval) || maxval != 255) {
        width = 0;
        height = 0;
        set_error(error, "read_pgm: only maxval 255 is supported");
        return false;
    }
    const std::size_t w = static_cast<std::size_t>(width);
    const std::size_t h = static_cast<std::size_t>(height);
    if (w > kMaxPixels / h) {
        values.clear();
        width = 0;
        height = 0;
        set_error(error, "read_pgm: dimensions exceed teaching pixel limit");
        return false;
    }
    const std::size_t count = w * h;

    std::vector<double> result;
    result.resize(count, 0.0);
    if (ascii) {
        for (std::size_t i = 0u; i < count; ++i) {
            std::string token;
            int pixel = 0;
            if (!read_pnm_token(in, token) || !parse_decimal_int(token, pixel) ||
                pixel > 255) {
                set_error(error, "read_pgm: truncated or invalid ASCII pixel data");
                values.clear();
                width = 0;
                height = 0;
                return false;
            }
            result[i] = static_cast<double>(pixel) / 255.0;
        }
        std::string extra;
        if (read_pnm_token(in, extra)) {
            set_error(error, "read_pgm: extra ASCII pixel data after header dimensions");
            values.clear();
            width = 0;
            height = 0;
            return false;
        }
    } else {
        std::vector<unsigned char> bytes(count);
        in.read(reinterpret_cast<char*>(bytes.data()),
                static_cast<std::streamsize>(count));
        const std::streamsize got = in.gcount();
        if (got != static_cast<std::streamsize>(count)) {
            std::ostringstream detail;
            detail << "read_pgm: truncated pixel data, expected " << count
                   << " bytes, got " << got;
            set_error(error, detail.str());
            values.clear();
            width = 0;
            height = 0;
            return false;
        }
        const int trailing = in.get();
        if (trailing != std::char_traits<char>::eof() &&
            !std::isspace(static_cast<unsigned char>(trailing))) {
            set_error(error, "read_pgm: unexpected trailing data after pixel block");
            values.clear();
            width = 0;
            height = 0;
            return false;
        }
        for (std::size_t i = 0u; i < count; ++i) {
            result[i] = static_cast<double>(bytes[i]) / 255.0;
        }
    }

    values.swap(result);
    return true;
}

/* ---------------------------------------------------------------------- */
/* 1D GDSII                                                                */
/* ---------------------------------------------------------------------- */

bool EuvMaskIO::read_gds_1d(const std::string& path,
                            std::vector<EuvGdsRect>& rects,
                            std::string* error) {
    set_error(error, "");
    rects.clear();

    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        set_error(error, "read_gds_1d: cannot open file: " + path);
        return false;
    }
    in.seekg(0, std::ios::end);
    const std::streamoff length = in.tellg();
    if (length < 0 || length > kMaxGdsBytes) {
        set_error(error, "read_gds_1d: invalid or oversized file");
        return false;
    }
    in.seekg(0, std::ios::beg);
    std::vector<unsigned char> data(static_cast<std::size_t>(length));
    if (length > 0 &&
        !in.read(reinterpret_cast<char*>(data.data()), length)) {
        set_error(error, "read_gds_1d: failed to read file: " + path);
        return false;
    }

    std::size_t pos = 0u;
    int record_index = 0;
    bool in_boundary = false;
    bool endlib_seen = false;
    bool have_layer = false;
    int current_layer = 0;
    std::vector<std::pair<std::int32_t, std::int32_t> > points;

    while (pos < data.size()) {
        const std::size_t offset = pos;
        const std::size_t remaining = data.size() - pos;
        if (remaining < 4u) {
            set_error(error, "read_gds_1d: truncated record header at offset " +
                                 std::to_string(offset) + " (type=unknown)");
            return false;
        }
        const std::uint16_t record_length = read_be16(data.data() + pos);
        const unsigned char type = data[pos + 2u];
        const unsigned char data_type = data[pos + 3u];
        (void)data_type;  /* 教学子集按记录类型处理，不按数据类型分支 */
        if (record_length < 4u) {
            set_error(error, record_error("read_gds_1d", offset, type,
                                          "invalid record length (<4)"));
            return false;
        }
        if (static_cast<std::size_t>(record_length) > remaining) {
            std::ostringstream detail;
            detail << "truncated record, declared length " << record_length
                   << ", available " << remaining;
            set_error(error, record_error("read_gds_1d", offset, type, detail.str()));
            return false;
        }
        const unsigned char* payload = data.data() + pos + 4u;
        const std::size_t payload_length =
            static_cast<std::size_t>(record_length) - 4u;
        pos += static_cast<std::size_t>(record_length);

        if (record_index == 0 && type != 0x00u) {
            set_error(error, record_error("read_gds_1d", offset, type,
                                          "first record must be HEADER"));
            return false;
        }
        if (record_index == 1 && type != 0x01u) {
            set_error(error, record_error("read_gds_1d", offset, type,
                                          "second record must be BGNLIB"));
            return false;
        }
        ++record_index;

        switch (type) {
            case 0x00u: /* HEADER */
                if (payload_length < 2u) {
                    set_error(error, record_error("read_gds_1d", offset, type,
                                                  "short HEADER record"));
                    return false;
                }
                break;
            case 0x01u: /* BGNLIB: 12 个 int16 时间戳，教学读取只检查长度 */
                if (payload_length < 24u) {
                    set_error(error, record_error("read_gds_1d", offset, type,
                                                  "short BGNLIB record"));
                    return false;
                }
                break;
            case 0x02u: /* LIBNAME：教学读取忽略库名 */
            case 0x0Eu: /* DATATYPE：保留但不放入 EuvGdsRect */
                break;
            case 0x03u:
                /* UNITS 是 REAL8；教学约定固定 DBU=0.001 um，按长度跳过不解析。 */
                break;
            case 0x04u: /* ENDLIB */
                if (in_boundary) {
                    set_error(error, record_error("read_gds_1d", offset, type,
                                                  "ENDLIB before ENDEL"));
                    return false;
                }
                endlib_seen = true;
                break;
            case 0x08u: /* BOUNDARY */
                if (in_boundary) {
                    set_error(error, record_error("read_gds_1d", offset, type,
                                                  "nested BOUNDARY"));
                    return false;
                }
                in_boundary = true;
                have_layer = false;
                current_layer = 0;
                points.clear();
                break;
            case 0x09u:
                /* PATH 仅支持"明确跳过"：本教学读取器不把 PATH 转成几何。 */
                break;
            case 0x0Du: /* LAYER */
                if (payload_length < 2u) {
                    set_error(error, record_error("read_gds_1d", offset, type,
                                                  "short LAYER record"));
                    return false;
                }
                if (in_boundary) {
                    current_layer = static_cast<int>(read_be16(payload));
                    have_layer = true;
                }
                break;
            case 0x10u: /* XY */
                if (payload_length % 8u != 0u || payload_length == 0u) {
                    set_error(error, record_error("read_gds_1d", offset, type,
                                                  "XY length must be a positive multiple of 8"));
                    return false;
                }
                if (in_boundary) {
                    for (std::size_t i = 0u; i < payload_length; i += 8u) {
                        points.push_back(std::make_pair(
                            read_be32(payload + i), read_be32(payload + i + 4u)));
                    }
                }
                break;
            case 0x11u: { /* ENDEL：提交当前 BOUNDARY */
                if (!in_boundary) {
                    break;
                }
                if (!have_layer) {
                    set_error(error, record_error("read_gds_1d", offset, type,
                                                  "BOUNDARY without LAYER"));
                    return false;
                }
                if (points.size() >= 2u && points.front() == points.back()) {
                    points.pop_back(); /* GDSII 闭合点 */
                }
                for (std::size_t i = 0u; i < points.size(); ++i) {
                    const std::size_t next = (i + 1u) % points.size();
                    if (points[i].first != points[next].first &&
                        points[i].second != points[next].second) {
                        set_error(error, record_error(
                                             "read_gds_1d", offset, type,
                                             "non-axis-aligned polygon unsupported in 1D teaching reader"));
                        return false;
                    }
                }
                if (points.size() != 4u) {
                    set_error(error, record_error("read_gds_1d", offset, type,
                                                  "non-rectangular polygon unsupported in 1D teaching reader"));
                    return false;
                }
                std::int32_t x_min = points[0u].first;
                std::int32_t x_max = points[0u].first;
                std::int32_t y_min = points[0u].second;
                std::int32_t y_max = points[0u].second;
                for (const auto& point : points) {
                    x_min = std::min(x_min, point.first);
                    x_max = std::max(x_max, point.first);
                    y_min = std::min(y_min, point.second);
                    y_max = std::max(y_max, point.second);
                }
                if (x_min == x_max || y_min == y_max) {
                    set_error(error, record_error("read_gds_1d", offset, type,
                                                  "degenerate BOUNDARY rectangle"));
                    return false;
                }
                EuvGdsRect rect;
                rect.x_min_um = static_cast<double>(x_min) * kGdsDbuUm;
                rect.x_max_um = static_cast<double>(x_max) * kGdsDbuUm;
                rect.y_min_um = static_cast<double>(y_min) * kGdsDbuUm;
                rect.y_max_um = static_cast<double>(y_max) * kGdsDbuUm;
                rect.layer = current_layer;
                rects.push_back(rect);
                in_boundary = false;
                points.clear();
                break;
            }
            default:
                set_error(error, record_error("read_gds_1d", offset, type,
                                              "unsupported record type"));
                return false;
        }

        if (endlib_seen && pos < data.size()) {
            set_error(error, record_error("read_gds_1d", offset, type,
                                          "data after ENDLIB"));
            return false;
        }
    }

    if (!endlib_seen) {
        set_error(error, "read_gds_1d: missing ENDLIB record");
        return false;
    }
    return true;
}

bool EuvMaskIO::write_gds_1d(const std::string& path,
                             const std::vector<EuvGdsRect>& rects,
                             std::string* error) {
    set_error(error, "");
    std::vector<unsigned char> bytes;

    { /* HEADER: GDSII revision 600 */
        std::vector<unsigned char> payload;
        append_be16(payload, 600u);
        append_record(bytes, 0x00u, 0x02u, payload);
    }
    { /* BGNLIB: 固定教学时间戳（创建/修改各 6 个 int16） */
        std::vector<unsigned char> payload;
        const std::uint16_t stamp[12] = {2026u, 12u, 4u, 0u, 0u, 0u,
                                         2026u, 12u, 4u, 0u, 0u, 0u};
        for (std::uint16_t value : stamp) {
            append_be16(payload, value);
        }
        append_record(bytes, 0x01u, 0x02u, payload);
    }
    { /* LIBNAME: ASCII，奇数长度补 NUL */
        std::vector<unsigned char> payload;
        const char name[] = "EUVLAB_L0";
        for (std::size_t i = 0u; i + 1u < sizeof(name); ++i) {
            payload.push_back(static_cast<unsigned char>(name[i]));
        }
        if (payload.size() % 2u != 0u) {
            payload.push_back(0u);
        }
        append_record(bytes, 0x02u, 0x06u, payload);
    }
    { /*
       * UNITS: 教学写入器只放 16 字节占位；不生成 REAL8，读取端也按长度跳过。
       * 这只服务于教学往返，不代表真实的单位换算。
       */
        std::vector<unsigned char> payload(16u, 0u);
        append_record(bytes, 0x03u, 0x05u, payload);
    }

    for (std::size_t i = 0u; i < rects.size(); ++i) {
        const EuvGdsRect& rect = rects[i];
        if (rect.layer < 0 || rect.layer > 65535) {
            set_error(error, "write_gds_1d: layer outside int16 range");
            return false;
        }
        if (!(rect.x_max_um > rect.x_min_um) ||
            !(rect.y_max_um > rect.y_min_um)) {
            set_error(error, "write_gds_1d: rectangle must have positive width and height");
            return false;
        }
        std::int32_t x_min = 0;
        std::int32_t x_max = 0;
        std::int32_t y_min = 0;
        std::int32_t y_max = 0;
        if (!um_to_dbu(rect.x_min_um, x_min, error, "x_min_um") ||
            !um_to_dbu(rect.x_max_um, x_max, error, "x_max_um") ||
            !um_to_dbu(rect.y_min_um, y_min, error, "y_min_um") ||
            !um_to_dbu(rect.y_max_um, y_max, error, "y_max_um")) {
            return false;
        }
        append_record(bytes, 0x08u, 0x00u, std::vector<unsigned char>());
        {
            std::vector<unsigned char> payload;
            append_be16(payload, static_cast<std::uint16_t>(rect.layer));
            append_record(bytes, 0x0Du, 0x02u, payload);
        }
        {
            std::vector<unsigned char> payload;
            append_be16(payload, 0u);
            append_record(bytes, 0x0Eu, 0x02u, payload);
        }
        {
            std::vector<unsigned char> payload;
            const std::int32_t xs[5] = {x_min, x_max, x_max, x_min, x_min};
            const std::int32_t ys[5] = {y_min, y_min, y_max, y_max, y_min};
            for (int k = 0; k < 5; ++k) {
                append_be32(payload, xs[k]);
                append_be32(payload, ys[k]);
            }
            append_record(bytes, 0x10u, 0x03u, payload);
        }
        append_record(bytes, 0x11u, 0x00u, std::vector<unsigned char>());
    }
    append_record(bytes, 0x04u, 0x00u, std::vector<unsigned char>());

    std::ofstream out(path, std::ios::binary);
    if (!out.is_open()) {
        set_error(error, "write_gds_1d: cannot open file for writing: " + path);
        return false;
    }
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (!out) {
        set_error(error, "write_gds_1d: failed to write file: " + path);
        return false;
    }
    return true;
}

bool EuvMaskIO::rasterize_1d(const std::vector<EuvGdsRect>& rects,
                             double x_min_um, double x_max_um, int width,
                             std::vector<double>& row, std::string* error) {
    set_error(error, "");
    row.clear();
    if (width <= 0) {
        set_error(error, "rasterize_1d: width must be positive");
        return false;
    }
    if (!std::isfinite(x_min_um) || !std::isfinite(x_max_um) ||
        !(x_max_um > x_min_um)) {
        set_error(error, "rasterize_1d: x_max_um must be finite and greater than x_min_um");
        return false;
    }
    for (const EuvGdsRect& rect : rects) {
        if (!std::isfinite(rect.x_min_um) || !std::isfinite(rect.x_max_um) ||
            !std::isfinite(rect.y_min_um) || !std::isfinite(rect.y_max_um)) {
            set_error(error, "rasterize_1d: non-finite rectangle coordinate");
            return false;
        }
    }

    row.assign(static_cast<std::size_t>(width), 1.0);
    const double step = (x_max_um - x_min_um) / static_cast<double>(width);
    for (int i = 0; i < width; ++i) {
        const double x = x_min_um + (static_cast<double>(i) + 0.5) * step;
        for (const EuvGdsRect& rect : rects) {
            if (x >= rect.x_min_um && x <= rect.x_max_um) {
                row[static_cast<std::size_t>(i)] = 0.0;
                break;
            }
        }
    }
    return true;
}

bool EuvMaskIO::read_gds_2d(const std::string& path,
                            std::vector<double>& field, int width, int height,
                            std::string* error) {
    /* 2D GDSII 不在本轮范围：桩函数不读取输入，也不填写任何部分结果。 */
    (void)path;
    (void)field;
    (void)width;
    (void)height;
    set_error(error,
              "read_gds_2d: 2D GDSII rasterization not implemented (teaching L0 only)");
    return false;
}
