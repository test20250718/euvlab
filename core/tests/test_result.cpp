/*
 * PR0-06 unit tests: error code messages, result JSON envelope, escaping,
 * and euv_last_error() / JSON error consistency through the frozen C ABI.
 * No test framework is used; CHECK increments a failure counter.
 */

#define EUV_API_EXPORTS
#include <euv/api.h>

#include "Json.h"
#include "Result.h"

#include <cstdio>
#include <string>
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

void test_error_messages() {
    CHECK(EuvResult::error_message(EUV_OK).empty());
    CHECK(EuvResult::error_message(EUV_ERR_INVALID_ARG) == "invalid argument");
    CHECK(EuvResult::error_message(EUV_ERR_NOT_IMPLEMENTED) == "not implemented");
    CHECK(EuvResult::error_message(EUV_ERR_IO) == "io error");
    CHECK(EuvResult::error_message(EUV_ERR_DIVERGENCE) == "numerical divergence");
    CHECK(EuvResult::error_message(EUV_ERR_CANCELLED) == "cancelled");
    CHECK(EuvResult::error_message(EUV_ERR_INTERNAL) == "internal error");
    CHECK(EuvResult::error_message(12345) == "unknown error");
    CHECK(EuvResult::error_message(-4242) == "unknown error");
}

void test_failure_json() {
    struct Case {
        int32_t code;
        const char* message;
    };
    const Case cases[] = {
        {EUV_ERR_INVALID_ARG, "invalid argument"},
        {EUV_ERR_NOT_IMPLEMENTED, "not implemented"},
        {EUV_ERR_IO, "io error"},
        {EUV_ERR_DIVERGENCE, "numerical divergence"},
        {EUV_ERR_CANCELLED, "cancelled"},
        {EUV_ERR_INTERNAL, "internal error"},
        {7777, "unknown error"}
    };

    const std::string detail = "unit-test detail";
    for (const Case& item : cases) {
        const std::string json = EuvResult::failure(item.code, detail);
        EuvJson document;
        CHECK(EuvJson::try_parse(json, document));
        CHECK(document.is_object());
        CHECK(!document.get_bool("ok", true));
        CHECK(document.has("notes"));
        CHECK(document.at("notes").raw().is_array());
        CHECK(document.at("notes").raw().empty());
        const std::string expected = std::string(item.message) + ": " + detail;
        CHECK(document.get_string("error") == expected);

        std::string extracted;
        CHECK(EuvResult::error_of(json, extracted));
        CHECK(extracted == expected);
        CHECK(extracted == EuvResult::error_message(item.code) + ": " + detail);
    }

    const std::string no_detail = EuvResult::failure(EUV_ERR_IO, "");
    EuvJson plain;
    CHECK(EuvJson::try_parse(no_detail, plain));
    CHECK(plain.get_string("error") == "io error");

    std::string untouched("sentinel");
    CHECK(!EuvResult::error_of(EuvResult::success("{}"), untouched));
    CHECK(untouched == "sentinel");
    CHECK(!EuvResult::error_of("not a json document", untouched));
    CHECK(!EuvResult::error_of("{\"error\":123}", untouched));
    CHECK(untouched == "sentinel");
}

void test_success_json() {
    const std::vector<std::string> notes = {
        "first note", "second \"quoted\" note\nwith newline"};
    const std::string json = EuvResult::success("{\"cd_nm\":12.5}", notes);

    EuvJson document;
    CHECK(EuvJson::try_parse(json, document));
    CHECK(document.get_bool("ok", false));
    CHECK(!document.has("error"));
    const EuvJson result = document.at("result");
    CHECK(result.is_object());
    CHECK(result.get_double("cd_nm") == 12.5);

    const EuvJson parsed_notes = document.at("notes");
    CHECK(parsed_notes.raw().is_array());
    CHECK(parsed_notes.raw().size() == notes.size());
    if (parsed_notes.raw().size() == notes.size()) {
        CHECK(parsed_notes.raw()[0].get<std::string>() == notes[0]);
        CHECK(parsed_notes.raw()[1].get<std::string>() == notes[1]);
    }

    const std::string empty_notes = EuvResult::success("{\"v\":1}");
    EuvJson empty_doc;
    CHECK(EuvJson::try_parse(empty_notes, empty_doc));
    CHECK(empty_doc.at("notes").raw().is_array());
    CHECK(empty_doc.at("notes").raw().empty());
}

void test_escaping() {
    const std::string tricky =
        "quote \" backslash \\ newline \n tab \t carriage \r";
    const std::string json =
        EuvResult::failure(EUV_ERR_INTERNAL, tricky, {"note \"x\"\n"});

    EuvJson document;
    CHECK(EuvJson::try_parse(json, document));
    CHECK(document.get_string("error") == std::string("internal error: ") + tricky);
    CHECK(document.at("notes").raw().size() == 1);
    CHECK(document.at("notes").raw()[0].get<std::string>() == "note \"x\"\n");

    const std::string body = "{\"msg\":\"a \\\"quoted\\\" value\\nnext\"}";
    const std::string ok = EuvResult::success(body, {"n\n"});
    EuvJson ok_document;
    CHECK(EuvJson::try_parse(ok, ok_document));
    CHECK(ok_document.at("result").get_string("msg") == "a \"quoted\" value\nnext");
    CHECK(ok_document.at("notes").raw()[0].get<std::string>() == "n\n");
}

void test_abi_error_consistency() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);

    const char* result = nullptr;

    CHECK(euv_exec(handle, nullptr, &result) == EUV_ERR_INVALID_ARG);
    std::string json_error;
    CHECK(EuvResult::error_of(result == nullptr ? std::string() : result, json_error));
    CHECK(json_error == "invalid argument: null command request");
    CHECK(std::string(euv_last_error(handle)) == json_error);

    CHECK(euv_exec(handle, "{\"cmd\":\"no_such_command\"}", &result) ==
          EUV_ERR_NOT_IMPLEMENTED);
    json_error.clear();
    CHECK(EuvResult::error_of(result == nullptr ? std::string() : result, json_error));
    CHECK(json_error == "not implemented: unknown command: no_such_command");
    CHECK(std::string(euv_last_error(handle)) == json_error);

    CHECK(euv_exec(handle, "{\"other\":1}", &result) == EUV_ERR_INVALID_ARG);
    json_error.clear();
    CHECK(EuvResult::error_of(result == nullptr ? std::string() : result, json_error));
    CHECK(!json_error.empty());
    CHECK(std::string(euv_last_error(handle)) == json_error);

    euv_destroy(handle);
}

void test_cancel_does_not_affect_exec() {
    const int32_t handle = euv_create();
    CHECK(handle >= 0);
    CHECK(euv_cancel(handle) == EUV_OK);

    const char* result = nullptr;
    CHECK(euv_exec(handle, "{\"cmd\":\"version\"}", &result) == EUV_OK);
    EuvJson document;
    CHECK(EuvJson::try_parse(result == nullptr ? std::string() : result, document));
    CHECK(document.get_bool("ok", false));
    CHECK(document.at("result").get_string("version") == euv_version());
    CHECK(std::string(euv_last_error(handle)).empty());

    CHECK(euv_exec(handle, "{\"cmd\":\"no_such_command\"}", &result) ==
          EUV_ERR_NOT_IMPLEMENTED);
    std::string json_error;
    CHECK(EuvResult::error_of(result == nullptr ? std::string() : result, json_error));
    CHECK(std::string(euv_last_error(handle)) == json_error);

    euv_destroy(handle);
}

}  // namespace

int main() {
    test_error_messages();
    test_failure_json();
    test_success_json();
    test_escaping();
    test_abi_error_consistency();
    test_cancel_does_not_affect_exec();

    if (g_failures != 0) {
        std::printf("test_result: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_result: all checks passed\n");
    return 0;
}
