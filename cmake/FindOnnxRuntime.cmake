# ─────────────────────────────────────────────────────────────────────────────
# FindOnnxRuntime.cmake
#
# Downloads pre-built ONNX Runtime binaries (CPU, Windows x64) via
# FetchContent and exposes an IMPORTED target: OnnxRuntime::OnnxRuntime
#
# Usage:
#   include(cmake/FindOnnxRuntime.cmake)
#   target_link_libraries(MyTarget PRIVATE OnnxRuntime::OnnxRuntime)
#
# Note 2026-11-17: github.com/microsoft/onnxruntime returns 404 for all
# release assets. Source switched to Microsoft.ML.OnnxRuntime NuGet
# (https://api.nuget.org/v3-flatcontainer/…) which contains the same
# binaries (runtimes/win-x64/native/onnxruntime.dll byte-identical).
# GitHub URL kept as fallback comment.
# ─────────────────────────────────────────────────────────────────────────────

include(FetchContent)

set(ORT_VERSION "1.24.4" CACHE STRING "ONNX Runtime version")

# NuGet is the primary source; GitHub releases are gone (404 since 2026-11-17)
# Original GitHub URL (now 404):
#   https://github.com/microsoft/onnxruntime/releases/download/v${ORT_VERSION}/onnxruntime-win-x64-${ORT_VERSION}.zip
FetchContent_Declare(
    onnxruntime_prebuilt
    URL "https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/${ORT_VERSION}/microsoft.ml.onnxruntime.${ORT_VERSION}.nupkg"
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

FetchContent_MakeAvailable(onnxruntime_prebuilt)

# Locate the extracted directory
set(ORT_ROOT "${onnxruntime_prebuilt_SOURCE_DIR}")

# Detect layout: NuGet nupkg vs old GitHub zip
# NuGet: runtimes/win-x64/native/onnxruntime.dll + build/native/include
# GitHub zip (legacy cache): lib/onnxruntime.dll + include/
if(EXISTS "${ORT_ROOT}/runtimes/win-x64/native/onnxruntime.dll")
    set(ORT_LIB_DIR "${ORT_ROOT}/runtimes/win-x64/native")
    set(ORT_INCLUDE_DIR "${ORT_ROOT}/build/native/include")
    # NuGet stores .lib alongside dll for Windows, otherwise in sibling
    if(NOT EXISTS "${ORT_LIB_DIR}/onnxruntime.lib")
        # Some nupkg versions put .lib in runtimes/win-x64/native as well, else fallback
        if(EXISTS "${ORT_ROOT}/runtimes/win-x64/lib/onnxruntime.lib")
            set(ORT_LIB_DIR "${ORT_ROOT}/runtimes/win-x64/lib")
        endif()
    endif()
else()
    set(ORT_LIB_DIR "${ORT_ROOT}/lib")
    set(ORT_INCLUDE_DIR "${ORT_ROOT}/include")
endif()

# Create IMPORTED target
if(NOT TARGET OnnxRuntime::OnnxRuntime)
    add_library(OnnxRuntime::OnnxRuntime SHARED IMPORTED GLOBAL)

    set_target_properties(OnnxRuntime::OnnxRuntime PROPERTIES
        IMPORTED_IMPLIB "${ORT_LIB_DIR}/onnxruntime.lib"
        IMPORTED_LOCATION "${ORT_LIB_DIR}/onnxruntime.dll"
        INTERFACE_INCLUDE_DIRECTORIES "${ORT_INCLUDE_DIR}"
    )
endif()

# Copy DLL next to executables at build time
function(ort_copy_dll target_name)
    add_custom_command(TARGET ${target_name} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${ORT_LIB_DIR}/onnxruntime.dll"
            "$<TARGET_FILE_DIR:${target_name}>"
        COMMENT "Copying onnxruntime.dll for ${target_name}"
    )
endfunction()
