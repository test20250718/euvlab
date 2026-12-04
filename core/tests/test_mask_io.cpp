/*
 * PR2-08 unit tests: PGM round-trip/invalid handling, 1D GDSII round-trip,
 * rasterization duty cycle, malformed GDSII diagnostics, and the 2D stub.
 * No test framework: CHECK prints the source line and increments a failure
 * counter; main() returns 1 if anything failed. Thresholds are fixed in
 * advance and are not relaxed to make tests pass.
 *
 * 精度话术：教学级 L0 掩模 I/O 自测，非工程级。
 */

#include "MaskIO.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
            ++g_failures;                                                       \
        }                                                                       \
    } while (false)

bool has(const std::string& text, const char* needle) {
    return text.find(needle) != std::string::npos;
}

/* 临时文件放系统临时目录，析构即清理；不向仓库写入测试产物。 */
struct TempFile {
    std::string path;

    explicit TempFile(const std::string& suffix) {
        static unsigned long long counter = 0u;
        const long long stamp = static_cast<long long>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        const std::string name = "euvlab_maskio_" + std::to_string(stamp) + "_" +
                                 std::to_string(counter++) + suffix;
        path = (std::filesystem::temp_directory_path() / name).string();
    }

    ~TempFile() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }

    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
};

void write_raw(const std::string& path, const std::vector<unsigned char>& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
}

void write_text(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

void append_be16(std::vector<unsigned char>& out, std::uint16_t value) {
    out.push_back(static_cast<unsigned char>((value >> 8) & 0xFFu));
    out.push_back(static_cast<unsigned char>(value & 0xFFu));
}

void append_be32(std::vector<unsigned char>& out, std::int32_t value) {
    const std::uint32_t raw = static_cast<std::uint32_t>(value);
    out.push_back(static_cast<unsigned char>((raw >> 24) & 0xFFu));
    out.push_back(static_cast<unsigned char>((raw >> 16) & 0xFFu));
    out.push_back(static_cast<unsigned char>((raw >> 8) & 0xFFu));
    out.push_back(static_cast<unsigned char>(raw & 0xFFu));
}

void append_record(std::vector<unsigned char>& out, unsigned char type,
                   unsigned char data_type,
                   const std::vector<unsigned char>& payload) {
    append_be16(out, static_cast<std::uint16_t>(4u + payload.size()));
    out.push_back(type);
    out.push_back(data_type);
    out.insert(out.end(), payload.begin(), payload.end());
}

void test_pgm_roundtrip() {
    TempFile file(".pgm");
    const int width = 16;
    const int height = 8;
    std::vector<double> source(static_cast<std::size_t>(width * height), 0.0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            source[static_cast<std::size_t>(y * width + x)] =
                0.5 * static_cast<double>(x + 1) / static_cast<double>(width) +
                0.5 * static_cast<double>(y + 1) / static_cast<double>(height);
        }
    }

    std::string error;
    const bool written = EuvMaskIO::write_pgm(file.path, source, width, height, &error);
    CHECK(written);
    CHECK(error.empty());

    std::vector<double> loaded;
    int loaded_width = 0;
    int loaded_height = 0;
    error.clear();
    const bool read = EuvMaskIO::read_pgm(file.path, loaded, loaded_width,
                                          loaded_height, &error);
    CHECK(read);
    CHECK(error.empty());
    CHECK(loaded_width == width);
    CHECK(loaded_height == height);
    CHECK(loaded.size() == source.size());

    double max_error = 0.0;
    if (read && loaded.size() == source.size()) {
        for (std::size_t i = 0u; i < source.size(); ++i) {
            max_error = std::max(max_error, std::fabs(loaded[i] - source[i]));
        }
    }
    const double tolerance = 1.0 / 255.0 + 1e-9;
    CHECK(max_error <= tolerance);
    std::printf("PGM round-trip: %dx%d, max error %.9f (limit %.9f)\n", width,
                height, max_error, tolerance);
}

void test_pgm_invalid() {
    {
        TempFile missing(".pgm"); /* 只生成路径，不创建文件 */
        std::vector<double> values;
        int width = 0;
        int height = 0;
        std::string error;
        CHECK(!EuvMaskIO::read_pgm(missing.path, values, width, height, &error));
        CHECK(!error.empty());
    }
    {
        TempFile file(".pgm");
        write_text(file.path, "P9\n2 2\n255\n\0\0\0\0");
        std::vector<double> values;
        int width = 0;
        int height = 0;
        std::string error;
        CHECK(!EuvMaskIO::read_pgm(file.path, values, width, height, &error));
        CHECK(!error.empty());
    }
    {
        TempFile file(".pgm");
        write_text(file.path, "P5\n0 2\n255\n");
        std::vector<double> values;
        int width = 0;
        int height = 0;
        std::string error;
        CHECK(!EuvMaskIO::read_pgm(file.path, values, width, height, &error));
        CHECK(!error.empty());
        CHECK(has(error, "width"));
    }
    {
        TempFile file(".pgm");
        write_text(file.path, "P5\n4 4\n255\n");
        std::vector<unsigned char> partial(3u, 128u);
        std::ofstream out(file.path, std::ios::binary | std::ios::app);
        out.write(reinterpret_cast<const char*>(partial.data()),
                  static_cast<std::streamsize>(partial.size()));
        out.close();
        std::vector<double> values;
        int width = 0;
        int height = 0;
        std::string error;
        CHECK(!EuvMaskIO::read_pgm(file.path, values, width, height, &error));
        CHECK(!error.empty());
        CHECK(has(error, "truncated"));
    }
    {
        std::string error;
        CHECK(!EuvMaskIO::write_pgm("unused.pgm", std::vector<double>(3u, 0.5),
                                    2, 2, &error));
        CHECK(!error.empty());
    }
    std::printf("PGM invalid: missing/bad magic/zero size/truncation all rejected\n");
}

std::vector<EuvGdsRect> line_space_rects() {
    std::vector<EuvGdsRect> rects;
    const double pitch = 0.1;
    const double cd = 0.05;
    for (int period = 0; period < 3; ++period) {
        EuvGdsRect rect;
        rect.x_min_um = static_cast<double>(period) * pitch;
        rect.x_max_um = rect.x_min_um + cd;
        rect.y_min_um = 0.0;
        rect.y_max_um = 1.0;
        rect.layer = 7;
        rects.push_back(rect);
    }
    return rects;
}

void test_gds_roundtrip() {
    TempFile file(".gds");
    const std::vector<EuvGdsRect> source = line_space_rects();
    std::string error;
    CHECK(EuvMaskIO::write_gds_1d(file.path, source, &error));
    CHECK(error.empty());

    std::vector<EuvGdsRect> loaded;
    error.clear();
    CHECK(EuvMaskIO::read_gds_1d(file.path, loaded, &error));
    CHECK(error.empty());
    CHECK(loaded.size() == source.size());
    double max_bound_error = 0.0;
    if (loaded.size() == source.size()) {
        for (std::size_t i = 0u; i < source.size(); ++i) {
            CHECK(loaded[i].layer == source[i].layer);
            max_bound_error = std::max(
                max_bound_error,
                std::fabs(loaded[i].x_min_um - source[i].x_min_um));
            max_bound_error = std::max(
                max_bound_error,
                std::fabs(loaded[i].x_max_um - source[i].x_max_um));
            max_bound_error = std::max(
                max_bound_error,
                std::fabs(loaded[i].y_min_um - source[i].y_min_um));
            max_bound_error = std::max(
                max_bound_error,
                std::fabs(loaded[i].y_max_um - source[i].y_max_um));
        }
    }
    const double bound_tolerance = 1e-9; /* um */
    CHECK(max_bound_error <= bound_tolerance);
    std::printf("GDSII round-trip: rects=%zu (source=%zu), max boundary error %.3e um\n",
                loaded.size(), source.size(), max_bound_error);
}

void test_rasterize() {
    TempFile file(".gds");
    std::string error;
    std::vector<EuvGdsRect> rects;
    CHECK(EuvMaskIO::write_gds_1d(file.path, line_space_rects(), &error));
    error.clear();
    CHECK(EuvMaskIO::read_gds_1d(file.path, rects, &error));

    const int width = 128;
    std::vector<double> row;
    error.clear();
    CHECK(EuvMaskIO::rasterize_1d(rects, 0.0, 0.3, width, row, &error));
    CHECK(error.empty());
    CHECK(row.size() == static_cast<std::size_t>(width));
    int absorbing = 0;
    for (double value : row) {
        CHECK(std::isfinite(value));
        CHECK(value == 0.0 || value == 1.0);
        if (value == 0.0) {
            ++absorbing;
        }
    }
    const double fraction = static_cast<double>(absorbing) /
                            static_cast<double>(width);
    CHECK(std::fabs(fraction - 0.5) <= 0.05);
    std::printf("rasterize_1d: width=%d absorbing=%d fraction=%.6f (target 0.5 +/- 0.05)\n",
                width, absorbing, fraction);

    error.clear();
    CHECK(!EuvMaskIO::rasterize_1d(rects, 0.0, 0.3, 0, row, &error));
    CHECK(!error.empty());
    error.clear();
    CHECK(!EuvMaskIO::rasterize_1d(rects, 0.3, 0.0, width, row, &error));
    CHECK(!error.empty());
}

void test_gds_invalid() {
    { /* 声明长度越过文件尾 */
        TempFile file(".gds");
        const std::vector<unsigned char> bytes = {
            0x00u, 0x0Au, 0x00u, 0x02u, 0x02u, 0x58u};
        write_raw(file.path, bytes);
        std::vector<EuvGdsRect> rects;
        std::string error;
        CHECK(!EuvMaskIO::read_gds_1d(file.path, rects, &error));
        CHECK(!error.empty());
        CHECK(has(error, "0x00"));
        CHECK(has(error, "offset"));
    }
    { /* 未知记录类型：必须带类型与偏移 */
        TempFile file(".gds");
        const std::vector<unsigned char> bytes = {
            0x00u, 0x04u, 0x7Fu, 0x00u};
        write_raw(file.path, bytes);
        std::vector<EuvGdsRect> rects;
        std::string error;
        CHECK(!EuvMaskIO::read_gds_1d(file.path, rects, &error));
        CHECK(!error.empty());
        CHECK(has(error, "0x7F"));
        CHECK(has(error, "offset"));
    }
    { /* 斜边 BOUNDARY：三角顶点中的对角线 */
        TempFile file(".gds");
        std::vector<unsigned char> bytes;
        append_record(bytes, 0x00u, 0x02u, std::vector<unsigned char>{0x02u, 0x58u});
        append_record(bytes, 0x01u, 0x02u, std::vector<unsigned char>(24u, 0u));
        append_record(bytes, 0x02u, 0x06u, std::vector<unsigned char>());
        append_record(bytes, 0x03u, 0x05u, std::vector<unsigned char>(16u, 0u));
        append_record(bytes, 0x08u, 0x00u, std::vector<unsigned char>());
        append_record(bytes, 0x0Du, 0x02u, std::vector<unsigned char>{0x00u, 0x07u});
        std::vector<unsigned char> xy;
        const std::int32_t xs[4] = {0, 1000, 0, 0};
        const std::int32_t ys[4] = {0, 0, 1000, 0};
        for (int i = 0; i < 4; ++i) {
            append_be32(xy, xs[i]);
            append_be32(xy, ys[i]);
        }
        append_record(bytes, 0x10u, 0x03u, xy);
        append_record(bytes, 0x11u, 0x00u, std::vector<unsigned char>());
        append_record(bytes, 0x04u, 0x00u, std::vector<unsigned char>());
        write_raw(file.path, bytes);

        std::vector<EuvGdsRect> rects;
        std::string error;
        CHECK(!EuvMaskIO::read_gds_1d(file.path, rects, &error));
        CHECK(!error.empty());
        CHECK(has(error, "non-axis-aligned"));
        CHECK(has(error, "offset"));
        CHECK(rects.empty());
    }
    std::printf("GDSII invalid: truncation/unknown record/non-axis polygon all rejected\n");
}

void test_2d_stub() {
    std::vector<double> field;
    std::string error;
    CHECK(!EuvMaskIO::read_gds_2d("unused.gds", field, 8, 8, &error));
    CHECK(!error.empty());
    CHECK(has(error, "not implemented"));
    CHECK(field.empty());
    std::printf("2D stub: %s\n", error.c_str());
}

}  // namespace

int main() {
    test_pgm_roundtrip();
    test_pgm_invalid();
    test_gds_roundtrip();
    test_rasterize();
    test_gds_invalid();
    test_2d_stub();

    if (g_failures != 0) {
        std::printf("test_mask_io: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_mask_io: all checks passed "
                "(teaching-scale L0 / non-engineering-grade)\n");
    return 0;
}
