# EUVLab - CMake build (PR0-09).
#
# Two build tracks are intentionally kept (ADR-09 / risk table in 实现规划-v0.1.md):
#   1. CMake (this file) - primary track; used by CI with a Visual Studio generator.
#      On the local sandbox, use scripts/build_cmake.ps1, which clears the
#      lower-case proxy variables that otherwise make MSBuild fail CL.exe with
#      MSB6001 (CMake then misreports "no CMAKE_CXX_COMPILER").
#   2. scripts/build_msvc.ps1 - standalone manual MSVC track (sets INCLUDE/LIB
#      by hand); kept as an independent fallback, not because MSVC is missing.
#
# Usage (from repository root):
#   cmake -S . -B build
#   cmake --build build --config Release
#   ctest --test-dir build -C Release --output-on-failure
#
# Rust UI is OFF by default so CI does not require cargo for the C++ track.
# To build the UI as part of CMake, configure with -DEUVLAB_BUILD_UI=ON. In that
# mode cargo is invoked from this directory with CARGO_TARGET_DIR pointing into
# the CMake binary directory, and ui/Cargo.toml is used as the manifest path.

cmake_minimum_required(VERSION 3.20)
project(EUVLab VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Some source files carry Chinese comments (precision-contract wording required
# by the task cards). MSVC must read them as UTF-8 or /WX turns C4819 into an
# error. GCC/Clang already default to UTF-8.
if(MSVC)
    add_compile_options(/utf-8)
endif()

option(EUVLAB_BUILD_UI "Build the Rust/egui UI via outer cargo (default OFF)" OFF)

# Core translation units are shared by the static library and the shared DLL.
set(EUVLAB_CORE_SOURCES
    core/src/api/Session.cpp
    core/src/api/Result.cpp
    core/src/api/ParamRegistry.cpp
    core/src/math/Grid.cpp
    core/src/math/Fft.cpp
    core/src/physics/Source.cpp
    core/src/physics/Illumination.cpp
    core/src/physics/Mask.cpp
    core/src/physics/Pupil.cpp
    core/src/physics/Imaging.cpp
    core/src/api/FieldStore.cpp
    core/src/physics/Resist.cpp
    core/src/physics/Stochastics.cpp
    core/src/physics/Peb.cpp
    core/src/physics/Develop.cpp
    core/src/physics/Metrology.cpp
    core/src/physics/Metrics.cpp
    core/src/api/Commands/Sweep.cpp
    core/src/api/Commands/ProcessWindow.cpp
    core/src/io/MaskIO.cpp
    core/src/io/MeasurementCsv.cpp
    core/src/calib/LmFit.cpp
    core/src/calib/Uncertainty.cpp
    core/src/calib/DeviationReport.cpp
    core/src/dynamics/Timeline.cpp
    core/src/dynamics/StageSync.cpp
    core/src/dynamics/DoseLoop.cpp
    core/src/dynamics/Drift.cpp
    core/src/dynamics/Faults.cpp
    core/src/device/DeviceSchema.cpp
    core/src/device/DeviceGeometry.cpp
    core/src/device/DeviceLayout.cpp
    core/src/device/DeviceRayTrace.cpp
    core/src/device/DeviceTimeline.cpp
)

set(EUVLAB_INCLUDE_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/core/include
    ${CMAKE_CURRENT_SOURCE_DIR}/core/src/api
    ${CMAKE_CURRENT_SOURCE_DIR}/core/src/math
    ${CMAKE_CURRENT_SOURCE_DIR}/core/src/physics
    ${CMAKE_CURRENT_SOURCE_DIR}/core/src/io
    ${CMAKE_CURRENT_SOURCE_DIR}/core/src/calib
    ${CMAKE_CURRENT_SOURCE_DIR}/core/src/dynamics
    ${CMAKE_CURRENT_SOURCE_DIR}/core/src/device
    ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty
)

# Target 1: static core library, linked by euvcli and every C++ test.
add_library(euv_core STATIC ${EUVLAB_CORE_SOURCES})
target_include_directories(euv_core PUBLIC ${EUVLAB_INCLUDE_DIRS})
# Session.cpp/Result.cpp implement the frozen C ABI; the other translation units
# that include <euv/api.h> must see the same (non-dllimport) declarations.
target_compile_definitions(euv_core PUBLIC EUV_API_EXPORTS=)

# Target 2: shared library / Windows DLL implementing the frozen C ABI.
add_library(euv SHARED ${EUVLAB_CORE_SOURCES})
target_include_directories(euv PUBLIC ${EUVLAB_INCLUDE_DIRS})
target_compile_definitions(euv PRIVATE EUV_API_EXPORTS=)
set_target_properties(euv PROPERTIES OUTPUT_NAME euv)

# Target 3: headless CLI. All commands go through the same C ABI as the DLL.
add_executable(euvcli core/cli/main.cpp)
target_link_libraries(euvcli PRIVATE euv_core)

# Tests: each is a standalone executable linked against euv_core.
enable_testing()
set(EUVLAB_TESTS
    test_session
    test_result
    test_json
    test_param_registry
    test_cli
    test_math_grid
    test_fft
    test_constants
    test_source
    test_illumination
    test_mask
    test_pupil
    test_imaging
    test_field
    test_dill
    test_stochastics
    test_peb
    test_develop
    test_metrology
    test_metrics
    test_process_window
    test_mask_io
    test_measurement_csv
    test_fit_compare
    test_lm_fit
    test_uncertainty
    test_deviation_report
    test_no_data_mode
    test_timeline
    test_stage_sync
    test_dose_loop
    test_drift
    test_faults
    test_scenario_command
    test_device_contract
    test_device_geometry
    test_device_layout
    test_device_ray_trace
    test_device_timeline
    test_device_view_command
    test_cli_fullchain
)

# PR2-09: the seven mechanism red lines are a single self-contained exe.
# It compiles all physics/commands TUs directly (not linked to euv_core) so the
# red-line suite is independent of API-layer changes.
add_executable(test_redlines core/tests/redlines/test_redlines.cpp
    core/src/physics/Source.cpp core/src/physics/Illumination.cpp
    core/src/physics/Mask.cpp core/src/physics/Pupil.cpp
    core/src/physics/Imaging.cpp core/src/physics/Resist.cpp
    core/src/physics/Stochastics.cpp core/src/physics/Peb.cpp
    core/src/physics/Develop.cpp core/src/physics/Metrology.cpp
    core/src/physics/Metrics.cpp core/src/math/Fft.cpp
    core/src/api/Commands/Sweep.cpp)
target_include_directories(test_redlines PRIVATE ${EUVLAB_INCLUDE_DIRS})
add_test(NAME test_redlines COMMAND test_redlines
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
foreach(test_name IN LISTS EUVLAB_TESTS)
    add_executable(${test_name} core/tests/${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE euv_core)
    # Some tests read data/examples/*.json relative to the repository root.
    add_test(
        NAME ${test_name}
        COMMAND ${test_name}
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )
endforeach()

# PR4-08: synthetic regression sits in core/tests/calib/, not the flat test dir.
add_executable(test_synthetic_regression
    core/tests/calib/test_synthetic_regression.cpp)
target_link_libraries(test_synthetic_regression PRIVATE euv_core)
add_test(
    NAME test_synthetic_regression
    COMMAND test_synthetic_regression
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
)

# Optional Rust UI track (opt-in; OFF keeps CI free of a cargo dependency).
if(EUVLAB_BUILD_UI)
    find_program(CARGO_EXECUTABLE cargo)
    if(NOT CARGO_EXECUTABLE)
        message(FATAL_ERROR "EUVLAB_BUILD_UI=ON but cargo was not found in PATH")
    endif()
    add_custom_target(euv_ui ALL
        COMMAND ${CMAKE_COMMAND} -E env
                "CARGO_TARGET_DIR=${CMAKE_BINARY_DIR}/rust-target"
                "${CARGO_EXECUTABLE}" build
                --manifest-path "${CMAKE_CURRENT_SOURCE_DIR}/ui/Cargo.toml"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Building Rust UI via cargo (ui/Cargo.toml)"
        VERBATIM
    )
else()
    message(STATUS "EUVLAB_BUILD_UI is OFF: skipping Rust UI. Use -DEUVLAB_BUILD_UI=ON to build it.")
endif()
