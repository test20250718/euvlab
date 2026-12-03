/*
 * PR0-04 unit tests for the EuvJson wrapper and the v0.1 example config.
 * No test framework is used; CHECK increments a failure counter.
 *
 * Build (MSVC):
 *   cl /nologo /std:c++17 /EHsc /W3 /Icore\include /Icore\src\api /I3rdparty ...
 *
 * The example config path is derived from __FILE__ when available, otherwise
 * from the working directory; no absolute path is hardcoded in this source.
 */

#include <cmath>
#include <cstdio>
#include <string>

#include "Json.h"

namespace {

int g_failures = 0;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
            ++g_failures;                                                       \
        }                                                                       \
    } while (false)

std::string default_config_path() {
    std::string source(__FILE__);
    for (char& ch : source) {
        if (ch == '/') {
            ch = '\\';
        }
    }
    const std::string marker("\\core\\tests\\test_json.cpp");
    const size_t pos = source.find(marker);
    if (pos != std::string::npos) {
        return source.substr(0, pos) + "\\data\\examples\\config_minimal.json";
    }
    return "data/examples/config_minimal.json";
}

bool near(double actual, double expected) {
    return std::fabs(actual - expected) < 1e-9;
}

void test_example_config(const std::string& path) {
    EuvJson config;
    CHECK(EuvJson::try_parse_file(path, config));
    CHECK(config.is_object());

    const EuvJson source = config.at("source");
    const EuvJson mask = config.at("mask");
    const EuvJson optics = config.at("optics");

    const std::string mode = config.get_string("mode");
    const double wavelength = source.get_double("wavelength", -1.0);
    const double pitch = mask.get_double("pitch", -1.0);
    const double cd = mask.get_double("cd", -1.0);
    const double na = optics.get_double("na", -1.0);
    const double dose = source.get_double("dose", -1.0);

    std::printf("config: mode=%s wavelength=%.1f pitch=%.1f cd=%.1f na=%.2f dose=%.1f\n",
                mode.c_str(), wavelength, pitch, cd, na, dose);

    CHECK(mode == "teaching");
    CHECK(near(wavelength, 13.5));
    CHECK(near(pitch, 100.0));
    CHECK(near(cd, 50.0));
    CHECK(near(na, 0.33));
    CHECK(near(dose, 30.0));

    CHECK(config.has("mode"));
    CHECK(!config.has("missing_key"));
    CHECK(source.get_string("shape") == "circle");
    CHECK(mask.get_string("type") == "1d_line_space");
}

void test_defaults() {
    EuvJson config;
    CHECK(EuvJson::try_parse("{\"mode\":\"teaching\"}", config));

    CHECK(config.get_string("missing_key", "fallback") == "fallback");
    CHECK(near(config.get_double("missing_key", 1.25), 1.25));
    CHECK(config.get_int("missing_key", -7) == -7);
    CHECK(config.get_bool("missing_key", true));
    CHECK(config.get_string("mode", "fallback") == "teaching");

    // Type mismatch must also fall back instead of throwing.
    CHECK(near(config.get_double("mode", 9.0), 9.0));

    CHECK(config.at("missing").get_string("nested", "fallback") == "fallback");
    CHECK(near(config.at("missing").get_double("nested", 2.5), 2.5));
}

void test_invalid_input() {
    const char* invalid = "{\"source\": {\"dose\": 30,";

    EuvJson result;
    CHECK(!EuvJson::try_parse(invalid, result));
    CHECK(!EuvJson::try_parse("", result));
    CHECK(!EuvJson::try_parse_file("__no_such_file_pr0_04__.json", result));

    bool threw = false;
    try {
        (void)EuvJson::parse(invalid);
    } catch (const EuvJsonError&) {
        threw = true;
    }
    CHECK(threw);

    // The failing input must not have produced a usable object.
    CHECK(result.is_null());
}

void test_dump_roundtrip() {
    EuvJson first;
    CHECK(EuvJson::try_parse(
        "{\"mode\":\"teaching\",\"source\":{\"wavelength\":13.5,\"dose\":30.0},"
        "\"mask\":{\"pitch\":100.0,\"cd\":50.0}}", first));

    const std::string text = first.dump();
    CHECK(!text.empty());

    EuvJson second;
    CHECK(EuvJson::try_parse(text, second));
    CHECK(second.get_string("mode") == "teaching");
    CHECK(near(second.at("source").get_double("wavelength", -1.0), 13.5));
    CHECK(near(second.at("mask").get_double("cd", -1.0), 50.0));
}

}  // namespace

int main(int argc, char** argv) {
    const std::string path = (argc > 1) ? std::string(argv[1]) : default_config_path();
    std::printf("config path: %s\n", path.c_str());

    test_example_config(path);
    test_defaults();
    test_invalid_input();
    test_dump_roundtrip();

    if (g_failures != 0) {
        std::printf("test_json: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_json: all checks passed\n");
    return 0;
}
