/*
 * euvcli - PR0-07 skeleton, extended by PR2-10 with sweep/process-window.
 *
 * Build with MSVC (x64 Native Tools prompt), from the repository root. The
 * manual path compiles every .cpp under core/src plus this file, with /utf-8
 * for the Chinese comments in the physics sources:
 *
 *   cl /nologo /std:c++17 /EHsc /W4 /WX /utf-8 ^
 *      /I core\include /I core\src\api /I core\src\api\Commands ^
 *      /I core\src\math /I core\src\physics /I core\src\io /I 3rdparty ^
 *      /Feuvcli.exe core\src\api\*.cpp core\src\api\Commands\*.cpp ^
 *      core\src\math\*.cpp core\src\physics\*.cpp core\src\io\*.cpp core\cli\main.cpp
 *
 * NOTE: cl.exe does not expand wildcards on every shell; scripts/build_msvc.ps1
 * (or CMake) is the supported list-expansion path. Link the same core objects
 * with core\tests\test_cli_fullchain.cpp to build the full-chain test.
 *
 * The CLI reaches the kernel ONLY through the frozen C ABI in <euv/api.h>;
 * it never starts its own execution path (no duplicate dispatcher/parser).
 */

// The ABI is built into this executable, so declarations must not be dllimport.
#define EUV_API_EXPORTS
#include <euv/api.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "Json.h"

namespace {

const int kExitOk = 0;
const int kExitUsage = 2;
const int kExitInput = 3;
const int kExitKernel = 4;

void print_usage(FILE* stream) {
    std::fputs(
        "Usage:\n"
        "  euvcli version\n"
        "  euvcli simulate --config <path>\n"
        "  euvcli sweep --config <path> --axis <dose|focus> --from <v> --to <v> --steps <n>\n"
        "  euvcli process-window --config <path>\n"
        "  euvcli calibration-status [--measurements <path>]\n"
        "  euvcli --help\n"
        "\n"
        "Commands:\n"
        "  version              Print the kernel version (same as euv_version()).\n"
        "  simulate --config    Run aerial image -> resist -> CD/EPE/LER and print\n"
        "                       the full-chain result JSON (teaching-scale).\n"
        "  sweep                Scan dose or focus; steps must be in [1,11].\n"
        "  process-window       Fixed 5x5 Bossung grid; JSON includes the CSV.\n"
        "  calibration-status   Check calibration data availability; without\n"
        "                       --measurements: trend-only, no absolute CD prediction.\n"
        "  --help (or no args)  Show this help.\n"
        "\n"
        "Exit codes:\n"
        "  0 = success\n"
        "  2 = usage error (unknown command or bad arguments)\n"
        "  3 = input file error (config/measurements file missing or unreadable)\n"
        "  4 = kernel execution error (euv_exec did not return EUV_OK)\n",
        stream);
}

struct ExecReply {
    int32_t status;
    std::string json;
    std::string error;
};

ExecReply exec_command(int32_t handle, const std::string& request) {
    ExecReply reply = {EUV_ERR_INTERNAL, std::string(), std::string()};
    const char* raw_result = nullptr;
    reply.status = euv_exec(handle, request.c_str(), &raw_result);
    // The result pointer is owned by the session. Copy it immediately, before
    // any further ABI call and before any output, as the ABI contract requires.
    reply.json = raw_result != nullptr ? std::string(raw_result) : std::string();
    const char* raw_error = euv_last_error(handle);
    reply.error = raw_error != nullptr ? std::string(raw_error) : std::string();
    return reply;
}

bool read_whole_file(const std::string& path, std::string& out,
                     std::string& reason,
                     const char* description = "config file") {
    std::ifstream stream(path.c_str(), std::ios::binary);
    if (!stream) {
        reason = std::string("cannot open ") + description + ": " + path;
        return false;
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    if (stream.bad()) {
        reason = std::string("cannot read ") + description + ": " + path;
        return false;
    }
    out = buffer.str();
    return true;
}

// JSON string escaping only. The CLI never parses CSV or runs physics.
std::string json_string(const std::string& value) {
    return EuvJson(nlohmann::json(value)).dump();
}

int report_kernel_error(const ExecReply& reply) {
    std::fprintf(stderr, "euvcli: kernel error: %s\n",
                 reply.error.empty() ? "unknown error" : reply.error.c_str());
    return kExitKernel;
}

bool parse_double_arg(const char* text, double& out) {
    if (text == nullptr || text[0] == '\0') {
        return false;
    }
    char* end = nullptr;
    const double value = std::strtod(text, &end);
    if (end == text || end == nullptr || *end != '\0' ||
        !std::isfinite(value)) {
        return false;
    }
    out = value;
    return true;
}

bool parse_int_arg(const char* text, int& out) {
    if (text == nullptr || text[0] == '\0') {
        return false;
    }
    char* end = nullptr;
    const long value = std::strtol(text, &end, 10);
    if (end == text || end == nullptr || *end != '\0' || value < 1 ||
        value > 11) {
        return false;
    }
    out = static_cast<int>(value);
    return true;
}

int run_config_command(const std::string& command, const std::string& path,
                       const std::string& extra_fields) {
    std::string config;
    std::string reason;
    if (!read_whole_file(path, config, reason)) {
        std::fprintf(stderr, "euvcli: %s\n", reason.c_str());
        return kExitInput;
    }
    const std::string request =
        std::string("{\"cmd\":\"") + command + "\",\"config\":" + config +
        extra_fields + "}";
    const int32_t handle = euv_create();
    if (handle < 0) {
        std::fprintf(stderr, "euvcli: cannot create kernel session\n");
        return kExitKernel;
    }
    const ExecReply reply = exec_command(handle, request);
    euv_destroy(handle);
    if (reply.status != EUV_OK) {
        return report_kernel_error(reply);
    }
    std::fwrite(reply.json.data(), 1, reply.json.size(), stdout);
    std::fputc('\n', stdout);
    return kExitOk;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage(stdout);
        return kExitOk;
    }

    const std::string command(argv[1]);
    if (command == "--help" || command == "-h") {
        print_usage(stdout);
        return kExitOk;
    }

    if (command == "version") {
        if (argc != 2) {
            std::fprintf(stderr, "euvcli: version takes no arguments\n");
            print_usage(stderr);
            return kExitUsage;
        }
        const int32_t handle = euv_create();
        if (handle < 0) {
            std::fprintf(stderr, "euvcli: cannot create kernel session\n");
            return kExitKernel;
        }
        const ExecReply reply = exec_command(handle, "{\"cmd\":\"version\"}");
        euv_destroy(handle);
        if (reply.status != EUV_OK) {
            return report_kernel_error(reply);
        }
        const char* version = euv_version();
        std::printf("%s\n", version != nullptr ? version : "");
        return kExitOk;
    }

    if (command == "simulate") {
        if (argc != 4 || std::string(argv[2]) != "--config" || argv[3][0] == '\0') {
            std::fprintf(stderr, "euvcli: usage: euvcli simulate --config <path>\n");
            print_usage(stderr);
            return kExitUsage;
        }
        return run_config_command("simulate", argv[3], std::string());
    }

    if (command == "sweep") {
        std::string config_path;
        std::string axis;
        double from = 0.0;
        double to = 0.0;
        int steps = 0;
        bool have_config = false;
        bool have_axis = false;
        bool have_from = false;
        bool have_to = false;
        bool have_steps = false;
        for (int i = 2; i < argc; ++i) {
            const std::string flag(argv[i]);
            if (i + 1 >= argc) {
                break;
            }
            const char* value = argv[++i];
            if (flag == "--config" && !have_config && value[0] != '\0') {
                config_path = value;
                have_config = true;
            } else if (flag == "--axis" && !have_axis) {
                axis = value;
                have_axis = true;
            } else if (flag == "--from" && !have_from) {
                have_from = parse_double_arg(value, from);
            } else if (flag == "--to" && !have_to) {
                have_to = parse_double_arg(value, to);
            } else if (flag == "--steps" && !have_steps) {
                have_steps = parse_int_arg(value, steps);
            } else {
                break;
            }
        }
        if (!have_config || !have_axis || !have_from || !have_to ||
            !have_steps || (axis != "dose" && axis != "focus") ||
            !(to > from)) {
            std::fprintf(stderr, "euvcli: usage: euvcli sweep --config <path> "
                                 "--axis <dose|focus> --from <v> --to <v> "
                                 "--steps <n>\n");
            print_usage(stderr);
            return kExitUsage;
        }
        std::ostringstream extra;
        extra << ",\"axis\":\"" << axis << "\",\"from\":" << from
              << ",\"to\":" << to << ",\"steps\":" << steps;
        return run_config_command("sweep", config_path, extra.str());
    }

    if (command == "process-window") {
        if (argc != 4 || std::string(argv[2]) != "--config" || argv[3][0] == '\0') {
            std::fprintf(stderr,
                         "euvcli: usage: euvcli process-window --config <path>\n");
            print_usage(stderr);
            return kExitUsage;
        }
        return run_config_command("process_window", argv[3], std::string());
    }

    if (command == "calibration-status") {
        std::string request("{\"cmd\":\"calibration_status\"}");
        if (argc == 4 && std::string(argv[2]) == "--measurements" &&
            argv[3][0] != '\0') {
            std::string measurements;
            std::string reason;
            if (!read_whole_file(argv[3], measurements, reason,
                                 "measurements file")) {
                std::fprintf(stderr, "euvcli: %s\n", reason.c_str());
                return kExitInput;
            }
            request = std::string("{\"cmd\":\"calibration_status\","
                                  "\"measurements\":") +
                      json_string(measurements) + "}";
        } else if (argc != 2) {
            std::fprintf(stderr,
                         "euvcli: usage: euvcli calibration-status "
                         "[--measurements <path>]\n");
            print_usage(stderr);
            return kExitUsage;
        }

        const int32_t handle = euv_create();
        if (handle < 0) {
            std::fprintf(stderr, "euvcli: cannot create kernel session\n");
            return kExitKernel;
        }
        const ExecReply reply = exec_command(handle, request);
        euv_destroy(handle);
        if (reply.status != EUV_OK) {
            return report_kernel_error(reply);
        }
        std::fwrite(reply.json.data(), 1, reply.json.size(), stdout);
        std::fputc('\n', stdout);
        return kExitOk;
    }

    std::fprintf(stderr, "euvcli: unknown command: %s\n", command.c_str());
    print_usage(stderr);
    return kExitUsage;
}
