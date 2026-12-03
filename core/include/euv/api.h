#pragma once

/*
 * EUV virtual system - stable C ABI (frozen in PR0-02).
 *
 * Boundary rules:
 *   - Only POD types cross the ABI. No STL types and no exceptions may cross it.
 *   - A session handle is an integer index into an internal container; no raw
 *     pointer lifetime is exposed to the caller.
 *   - Pointers returned by euv_field stay valid only until the next euv_exec
 *     call. The caller must copy the field data immediately.
 */

#include <stdint.h>

#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(EUV_API_EXPORTS)
#    define EUV_API __declspec(dllexport)
#  else
#    define EUV_API __declspec(dllimport)
#  endif
#else
#  define EUV_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct EuvField {
    const float* data;  /* row-major */
    int32_t width;
    int32_t height;
    float dx_nm;
    float dy_nm;
} EuvField;

typedef enum EuvStatus {
    EUV_OK = 0,
    EUV_ERR_INVALID_ARG = -1,
    EUV_ERR_NOT_IMPLEMENTED = -2,
    EUV_ERR_IO = -3,
    EUV_ERR_DIVERGENCE = -4,
    EUV_ERR_CANCELLED = -5,
    EUV_ERR_INTERNAL = -99
} EuvStatus;

EUV_API int32_t euv_create(void);
EUV_API void euv_destroy(int32_t handle);
EUV_API int32_t euv_exec(int32_t handle, const char* json, const char** result);
EUV_API int32_t euv_field(int32_t handle, const char* name, EuvField* out);
EUV_API int32_t euv_cancel(int32_t handle);
EUV_API const char* euv_last_error(int32_t handle);
EUV_API const char* euv_version(void);

#ifdef __cplusplus
} /* extern "C" */
#endif
