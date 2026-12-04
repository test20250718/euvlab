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

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>

#include "Json.h"

namespace {

const int kExitOk = 0;
const int kExitUsage = 2;
const int kExitInput = 3;
const int kExitKernel = 4;

// 与内核 scenario 命令的 UI 回放上限一致；拒绝超大样本数，避免误输入造成巨量结果。
const std::uint64_t kMaxScenarioSamples = 4096u;

void print_usage(FILE* stream) {
    std::fputs(
        "Usage:\n"
        "  euvcli version\n"
        "  euvcli simulate --config <path>\n"
        "  euvcli sweep --config <path> --axis <dose|focus> --from <v> --to <v> --steps <n>\n"
        "  euvcli process-window --config <path>\n"
        "  euvcli calibration-status [--measurements <path>]\n"
        "  euvcli scenario --fault <none|source_power_drop|stage_desync|contamination_spike|combined>\n"
        "                  [--script <path>] [--seed <uint32>] [--sample-count <n>] [--period <tu>]\n"
        "  euvcli device-view [--config <path>] [--time <tu>] [--rays <n>]\n"
        "                     [--seed <uint32>] [--fault <kind>]\n"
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
        "  scenario             Teaching-scale fault injection + timeline replay;\n"
        "                       --script embeds a JSON object as scenario.config;\n"
        "                       --seed/--sample-count/--period override config fields.\n"
        "  device-view          XZ front-view device data through euv_exec;\n"
        "                       --config embeds a JSON object as device_view.config;\n"
        "                       --time/--rays/--seed/--fault map to kernel request.\n"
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

bool parse_uint_arg(const char* text, std::uint64_t& out) {
    if (text == nullptr || text[0] == '\0') {
        return false;
    }
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        if (*cursor < '0' || *cursor > '9') {
            return false;
        }
    }
    char* end = nullptr;
    errno = 0;
    const unsigned long long value = std::strtoull(text, &end, 10);
    if (end == text || end == nullptr || *end != '\0' || errno == ERANGE) {
        return false;
    }
    out = static_cast<std::uint64_t>(value);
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

    if (command == "scenario") {
        std::string fault;
        std::string script_path;
        bool have_fault = false;
        bool have_script = false;
        bool have_seed = false;
        bool have_count = false;
        bool have_period = false;
        std::uint64_t seed = 0u;
        std::uint64_t sample_count = 0u;
        double period = 0.0;
        bool usage_ok = true;
        for (int i = 2; i < argc; ++i) {
            const std::string flag(argv[i]);
            if (i + 1 >= argc) {
                usage_ok = false;
                break;
            }
            const char* value = argv[++i];
            if (flag == "--fault" && !have_fault && value[0] != '\0') {
                fault = value;
                have_fault = true;
            } else if (flag == "--script" && !have_script &&
                       value[0] != '\0') {
                script_path = value;
                have_script = true;
            } else if (flag == "--seed" && !have_seed) {
                have_seed = parse_uint_arg(value, seed);
                usage_ok = have_seed;
            } else if (flag == "--sample-count" && !have_count) {
                have_count = parse_uint_arg(value, sample_count);
                usage_ok = have_count;
            } else if (flag == "--period" && !have_period) {
                have_period = parse_double_arg(value, period);
                usage_ok = have_period;
            } else {
                usage_ok = false;
            }
            if (!usage_ok) {
                break;
            }
        }
        const bool fault_ok = fault == "none" ||
                              fault == "source_power_drop" ||
                              fault == "stage_desync" ||
                              fault == "contamination_spike" ||
                              fault == "combined";
        if (!usage_ok || !have_fault || !fault_ok ||
            (have_seed && seed > static_cast<std::uint64_t>(
                                    std::numeric_limits<std::uint32_t>::max())) ||
            (have_count &&
             (sample_count < 2u || sample_count > kMaxScenarioSamples)) ||
            (have_period && (!std::isfinite(period) || !(period > 0.0)))) {
            std::fprintf(stderr,
                         "euvcli: usage: euvcli scenario --fault "
                         "<none|source_power_drop|stage_desync|"
                         "contamination_spike|combined> [--script <path>] "
                         "[--seed <uint32>] [--sample-count <n>] "
                         "[--period <tu>]\n");
            print_usage(stderr);
            return kExitUsage;
        }

        nlohmann::json config = nlohmann::json::object();
        bool have_config = false;
        if (have_script) {
            std::string script;
            std::string reason;
            if (!read_whole_file(script_path, script, reason,
                                 "scenario script file")) {
                std::fprintf(stderr, "euvcli: %s\n", reason.c_str());
                return kExitInput;
            }
            EuvJson parsed;
            if (!EuvJson::try_parse(script, parsed) ||
                !parsed.raw().is_object()) {
                std::fprintf(stderr,
                             "euvcli: scenario script file must contain a "
                             "JSON object: %s\n",
                             script_path.c_str());
                return kExitInput;
            }
            config = parsed.raw();
            have_config = true;
        }
        // CLI 顶层参数覆盖脚本中的同名字段。
        if (have_seed) {
            config["seed"] = seed;
            have_config = true;
        }
        if (have_count) {
            config["sample_count"] = sample_count;
            have_config = true;
        }
        if (have_period) {
            config["sample_period_tu"] = period;
            have_config = true;
        }

        std::ostringstream request;
        request << "{\"cmd\":\"scenario\",\"fault\":" << json_string(fault);
        if (have_config) {
            request << ",\"config\":" << config.dump();
        }
        request << '}';
        const int32_t handle = euv_create();
        if (handle < 0) {
            std::fprintf(stderr, "euvcli: cannot create kernel session\n");
            return kExitKernel;
        }
        const ExecReply reply = exec_command(handle, request.str());
        euv_destroy(handle);
        if (reply.status != EUV_OK) {
            return report_kernel_error(reply);
        }
        std::fwrite(reply.json.data(), 1, reply.json.size(), stdout);
        std::fputc('\n', stdout);
        return kExitOk;
    }

    if (command == "device-view") {
        std::string config_path;
        std::string config_text;
        std::string fault;
        double time_tu = 0.0;
        std::uint64_t rays = 0u;
        std::uint64_t seed = 0u;
        bool have_config = false;
        bool have_time = false;
        bool have_rays = false;
        bool have_seed = false;
        bool have_fault = false;
        bool usage_ok = true;

        for (int i = 2; i < argc; ++i) {
            const std::string flag(argv[i]);
            if (i + 1 >= argc) {
                usage_ok = false;
                break;
            }
            const char* value = argv[++i];
            const bool value_present = value[0] != '\0' &&
                                       !(value[0] == '-' && value[1] == '-');
            if (flag == "--config" && !have_config) {
                have_config = value_present;
                config_path = value_present ? value : std::string();
                usage_ok = have_config;
            } else if (flag == "--time" && !have_time) {
                have_time = parse_double_arg(value, time_tu) && time_tu >= 0.0;
                usage_ok = have_time;
            } else if (flag == "--rays" && !have_rays) {
                have_rays = parse_uint_arg(value, rays) && rays >= 5u &&
                            rays <= 201u;
                usage_ok = have_rays;
            } else if (flag == "--seed" && !have_seed) {
                have_seed = parse_uint_arg(value, seed) &&
                            seed <= static_cast<std::uint64_t>(
                                        std::numeric_limits<std::uint32_t>::max());
                usage_ok = have_seed;
            } else if (flag == "--fault" && !have_fault) {
                fault = value_present ? value : std::string();
                have_fault = value_present &&
                             (fault == "none" ||
                              fault == "source_power_drop" ||
                              fault == "stage_desync" ||
                              fault == "contamination_spike" ||
                              fault == "combined");
                usage_ok = have_fault;
            } else {
                usage_ok = false;
            }
            if (!usage_ok) {
                break;
            }
        }
        if (!usage_ok) {
            std::fprintf(stderr,
                         "euvcli: usage: euvcli device-view [--config <path>] "
                         "[--time <tu>] [--rays <n>] [--seed <uint32>] "
                         "[--fault <none|source_power_drop|stage_desync|"
                         "contamination_spike|combined>]\n");
            print_usage(stderr);
            return kExitUsage;
        }

        if (have_config) {
            std::string reason;
            if (!read_whole_file(config_path, config_text, reason)) {
                std::fprintf(stderr, "euvcli: %s\n", reason.c_str());
                return kExitInput;
            }
        }

        std::ostringstream request;
        request << "{\"cmd\":\"device_view\"";
        if (have_config) {
            request << ",\"config\":" << config_text;
        }
        if (have_time) {
            request << ",\"time_tu\":" << std::setprecision(17) << time_tu;
        }
        if (have_rays) {
            request << ",\"ray_count\":" << rays;
        }
        if (have_seed) {
            request << ",\"seed\":" << seed;
        }
        if (have_fault) {
            request << ",\"fault\":" << json_string(fault);
        }
        request << '}';

        const int32_t handle = euv_create();
        if (handle < 0) {
            std::fprintf(stderr, "euvcli: cannot create kernel session\n");
            return kExitKernel;
        }
        const ExecReply reply = exec_command(handle, request.str());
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
