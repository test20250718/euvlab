/*
 * PR0-07: euvcli skeleton.
 *
 * Build with MSVC (after running vcvars64.bat), from the repository root:
 *   cl /nologo /std:c++17 /EHsc /W3 /I core\include /I core\src\api /I 3rdparty /Feuvcli.exe ^
 *      core\src\api\Session.cpp core\src\api\Result.cpp core\cli\main.cpp
 *
 * Session.cpp and Result.cpp are compiled and linked directly into euvcli.exe.
 * The CLI reaches the kernel ONLY through the frozen C ABI in <euv/api.h>;
 * it never starts its own execution path (no duplicate dispatcher/parser).
 */

// The ABI is built into this executable, so declarations must not be dllimport.
#define EUV_API_EXPORTS
#include <euv/api.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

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
        "  euvcli --help\n"
        "\n"
        "Commands:\n"
        "  version              Print the kernel version (same as euv_version()).\n"
        "  simulate --config    Read a JSON config file, run the simulate command\n"
        "                       through the kernel and print its result JSON.\n"
        "  --help (or no args)  Show this help.\n"
        "\n"
        "Exit codes:\n"
        "  0 = success\n"
        "  2 = usage error (unknown command or bad arguments)\n"
        "  3 = input file error (config file missing or unreadable)\n"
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

bool read_whole_file(const std::string& path, std::string& out, std::string& reason) {
    std::ifstream stream(path.c_str(), std::ios::binary);
    if (!stream) {
        reason = "cannot open config file: " + path;
        return false;
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    if (stream.bad()) {
        reason = "cannot read config file: " + path;
        return false;
    }
    out = buffer.str();
    return true;
}

int report_kernel_error(const ExecReply& reply) {
    std::fprintf(stderr, "euvcli: kernel error: %s\n",
                 reply.error.empty() ? "unknown error" : reply.error.c_str());
    return kExitKernel;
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
        std::string config;
        std::string reason;
        if (!read_whole_file(argv[3], config, reason)) {
            std::fprintf(stderr, "euvcli: %s\n", reason.c_str());
            return kExitInput;
        }
        const std::string request =
            std::string("{\"cmd\":\"simulate\",\"config\":") + config + "}";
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
