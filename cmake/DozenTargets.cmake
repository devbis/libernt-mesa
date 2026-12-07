# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 LiberNT Team
# Native CMake target graph for the Mesa Dozen Vulkan-on-D3D12 ICD.

set(_mesa_dzn "${PROJECT_SOURCE_DIR}/src/microsoft/vulkan")
set(_mesa_dzn_build "${PROJECT_BINARY_DIR}/src/microsoft/vulkan")
set(_mesa_spirv_to_dxil "${PROJECT_SOURCE_DIR}/src/microsoft/spirv_to_dxil")
set(_mesa_dxil "${PROJECT_SOURCE_DIR}/src/microsoft/compiler")

function(mesa_dozen_target_defaults target)
    mesa_vulkan_target_defaults(${target})
    target_include_directories(${target} PRIVATE
        "${_mesa_dzn}"
        "${_mesa_dzn_build}"
        "${_mesa_spirv_to_dxil}"
        "${_mesa_dxil}"
        "${PROJECT_BINARY_DIR}/src/microsoft/compiler"
        "${PROJECT_SOURCE_DIR}/cmake/wrl-compat")
    target_compile_options(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:C>:-fvisibility=hidden>")
endfunction()

add_library(spirv_to_dxil STATIC EXCLUDE_FROM_ALL)
mesa_dozen_target_defaults(spirv_to_dxil)
target_sources(spirv_to_dxil PRIVATE
    "${_mesa_spirv_to_dxil}/dxil_spirv_nir.c"
    "${_mesa_spirv_to_dxil}/dxil_spirv_nir_lower_bindless.c"
    "${_mesa_spirv_to_dxil}/spirv_to_dxil.c")

add_library(dozen_st STATIC EXCLUDE_FROM_ALL)
mesa_dozen_target_defaults(dozen_st)
target_sources(dozen_st PRIVATE
    "${_mesa_dzn}/dzn_cmd_buffer.c"
    "${_mesa_dzn}/dzn_descriptor_set.c"
    "${_mesa_dzn}/dzn_device.c"
    "${_mesa_dzn}/dzn_dxcore.cpp"
    "${_mesa_dzn}/dzn_dxgi.c"
    "${_mesa_dzn}/dzn_image.c"
    "${_mesa_dzn}/dzn_meta.c"
    "${_mesa_dzn}/dzn_nir.c"
    "${_mesa_dzn}/dzn_pipeline.c"
    "${_mesa_dzn}/dzn_query.c"
    "${_mesa_dzn}/dzn_sync.c"
    "${_mesa_dzn}/dzn_util.c"
    "${_mesa_dzn}/dzn_wsi.c"
    "${_mesa_dzn_build}/dzn_entrypoints.c"
    "${_mesa_dzn_build}/dzn_drirc.c"
    "${PROJECT_SOURCE_DIR}/cmake/wrl-compat/d3d12_guids.cpp")

add_library(vulkan_dzn SHARED EXCLUDE_FROM_ALL)
mesa_dozen_target_defaults(vulkan_dzn)
target_sources(vulkan_dzn PRIVATE
    "${MESA_VULKAN_DEF}")
target_link_libraries(vulkan_dzn PRIVATE
    "-Wl,-O1"
    "-Wl,--whole-archive"
    vulkan_runtime_wsi
    dozen_st
    "-Wl,--no-whole-archive"
    "-Wl,--nxcompat"
    "-Wl,--dynamicbase"
    "-Wl,--gc-sections"
    "-Wl,--start-group"
    spirv_to_dxil
    dxil_compiler
    vulkan_util
    xmlconfig
    mesa_util
    mesa_util_simd
    blake3
    mesa_util_c11
    nir
    compiler
    vtn
    "-Wl,--end-group")
if(MESA_V3D)
    target_link_libraries(vulkan_dzn PRIVATE
        "${MESA_LIBERNT_BUILD_DIR}/sdk/lib/3rdparty/zlib/libzlib.a")
endif()
if(MESA_PROFILE STREQUAL "i386" OR MESA_PROFILE STREQUAL "amd64" OR MESA_PROFILE STREQUAL "llvm-amd64")
    target_link_libraries(vulkan_dzn PRIVATE
        mesa_util_clflush
        mesa_util_clflushopt
        mesa_sse41)
endif()
target_link_libraries(vulkan_dzn PRIVATE
    "-static-libgcc"
    "-static-libstdc++"
    "-pthread"
    ${MESA_LINK_LIBM}
    "-lversion"
    "-ladvapi32"
    ${MESA_NTDLL_LIBS}
    "-lole32"
    "-lpsapi"
    "-lshell32"
    "-luuid"
    "-lws2_32"
    ${MESA_LINK_SYNCHRONIZATION}
    "-lkernel32"
    "-luser32"
    "-lgdi32"
    "-lwinspool"
    "-loleaut32"
    "-lcomdlg32"
    "-Wl,--subsystem,console")
set_target_properties(vulkan_dzn PROPERTIES
    PREFIX ""
    LINKER_LANGUAGE CXX
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/src/microsoft/vulkan")

add_custom_target(dzn_icd DEPENDS "${MESA_DOZEN_MANIFEST}")
