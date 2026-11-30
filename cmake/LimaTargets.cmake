# SPDX-License-Identifier: MIT
# Native CMake target graph for the LiberNT Lima Gallium driver (Mali-450) over the m450kmt D3DKMT transport.

set(_mesa_lima "${PROJECT_SOURCE_DIR}/src/gallium/drivers/lima")
set(_mesa_lima_build "${PROJECT_BINARY_DIR}/src/gallium/drivers/lima")
set(_mesa_lima_ws "${PROJECT_SOURCE_DIR}/src/gallium/winsys/lima/d3dkmt")

function(mesa_lima_target_defaults target)
    mesa_target_defaults(${target})
    target_include_directories(${target} BEFORE PRIVATE
        "${PROJECT_SOURCE_DIR}/cmake/lima/compat"
        "${PROJECT_SOURCE_DIR}/cmake/panfrost/compat")
    target_compile_options(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:C,CXX>:SHELL:-include ${PROJECT_SOURCE_DIR}/cmake/panfrost/compat/panfrost_win32_compat.h>"
        "$<$<COMPILE_LANGUAGE:C>:-fvisibility=hidden>"
        "$<$<COMPILE_LANGUAGE:C>:-Wno-override-init>"
        "$<$<COMPILE_LANGUAGE:C>:-Wno-initializer-overrides>"
        "$<$<COMPILE_LANGUAGE:C>:-Wno-pointer-arith>")
    target_include_directories(${target} PRIVATE
        "${PROJECT_BINARY_DIR}/include"
        "${PROJECT_SOURCE_DIR}/include"
        "${PROJECT_BINARY_DIR}/src"
        "${PROJECT_SOURCE_DIR}/src"
        "${PROJECT_BINARY_DIR}/src/util"
        "${PROJECT_BINARY_DIR}/src/util/format"
        "${PROJECT_BINARY_DIR}/src/compiler"
        "${PROJECT_SOURCE_DIR}/src/compiler"
        "${PROJECT_BINARY_DIR}/src/compiler/nir"
        "${PROJECT_SOURCE_DIR}/src/compiler/nir"
        "${PROJECT_SOURCE_DIR}/src/panfrost"
        "${PROJECT_SOURCE_DIR}/src/panfrost/shared"
        "${PROJECT_SOURCE_DIR}/src/panfrost/model"
        "${PROJECT_SOURCE_DIR}/src/panfrost/lib"
        "${PROJECT_BINARY_DIR}/src/gallium/auxiliary"
        "${PROJECT_SOURCE_DIR}/src/gallium/auxiliary"
        "${PROJECT_SOURCE_DIR}/src/gallium"
        "${PROJECT_SOURCE_DIR}/src/gallium/include"
        "${_mesa_lima_build}"
        "${_mesa_lima_build}/genxml"
        "${_mesa_lima}"
        "${PROJECT_SOURCE_DIR}/src/gallium/drivers"
        "${MESA_LIBERNT_INCLUDE_DIR}"
        "${MESA_LIBERNT_INCLUDE_DIR}/libs/zlib")
    target_compile_definitions(${target} PRIVATE LIMA_D3DKMT)
endfunction()

add_library(lima_pan_shared STATIC EXCLUDE_FROM_ALL)
mesa_lima_target_defaults(lima_pan_shared)
target_sources(lima_pan_shared PRIVATE
    "${PROJECT_SOURCE_DIR}/src/panfrost/shared/pan_minmax_cache.c"
    "${PROJECT_SOURCE_DIR}/src/panfrost/shared/pan_tiling.c")

add_library(lima STATIC EXCLUDE_FROM_ALL)
mesa_lima_target_defaults(lima)
target_sources(lima PRIVATE
    "${_mesa_lima}/ir/gp/nir.c"
    "${_mesa_lima}/ir/gp/node.c"
    "${_mesa_lima}/ir/gp/lower.c"
    "${_mesa_lima}/ir/gp/scheduler.c"
    "${_mesa_lima}/ir/gp/instr.c"
    "${_mesa_lima}/ir/gp/codegen.c"
    "${_mesa_lima}/ir/gp/reduce_scheduler.c"
    "${_mesa_lima}/ir/gp/regalloc.c"
    "${_mesa_lima}/ir/gp/disasm.c"
    "${_mesa_lima}/ir/gp/optimize.c"
    "${_mesa_lima}/ir/pp/nir.c"
    "${_mesa_lima}/ir/pp/node.c"
    "${_mesa_lima}/ir/pp/lower.c"
    "${_mesa_lima}/ir/pp/scheduler.c"
    "${_mesa_lima}/ir/pp/instr.c"
    "${_mesa_lima}/ir/pp/regalloc.c"
    "${_mesa_lima}/ir/pp/liveness.c"
    "${_mesa_lima}/ir/pp/codegen.c"
    "${_mesa_lima}/ir/pp/node_to_instr.c"
    "${_mesa_lima}/ir/pp/disasm.c"
    "${_mesa_lima}/ir/pp/opt.c"
    "${_mesa_lima}/ir/pp/compact.c"
    "${_mesa_lima}/ir/lima_nir_duplicate.c"
    "${_mesa_lima}/ir/lima_nir_lower_uniform_to_scalar.c"
    "${_mesa_lima}/ir/lima_nir_split_load_input.c"
    "${_mesa_lima}/ir/lima_nir_split_loads.c"
    "${_mesa_lima}/ir/lima_nir_lower_txp.c"
    "${_mesa_lima}/ir/lima_nir_lower_framebuffer.c"
    "${_mesa_lima}/lima_screen.c"
    "${_mesa_lima}/lima_context.c"
    "${_mesa_lima}/lima_resource.c"
    "${_mesa_lima}/lima_state.c"
    "${_mesa_lima}/lima_disk_cache.c"
    "${_mesa_lima}/lima_draw.c"
    "${_mesa_lima}/lima_program.c"
    "${_mesa_lima}/lima_query.c"
    "${_mesa_lima}/lima_bo.c"
    "${_mesa_lima}/lima_job.c"
    "${_mesa_lima}/lima_parser.c"
    "${_mesa_lima}/lima_util.c"
    "${_mesa_lima}/lima_texture.c"
    "${_mesa_lima}/lima_fence.c"
    "${_mesa_lima}/lima_format.c"
    "${_mesa_lima}/lima_blit.c"
    "${_mesa_lima_build}/lima_nir_algebraic.c")
target_compile_definitions(lima PRIVATE GALLIUM_LIMA)

add_library(limawinsys STATIC EXCLUDE_FROM_ALL)
mesa_lima_target_defaults(limawinsys)
target_sources(limawinsys PRIVATE
    "${_mesa_lima_ws}/lima_d3dkmt_core.c"
    "${_mesa_lima_ws}/lima_d3dkmt_va.c"
    "${_mesa_lima_ws}/lima_d3dkmt_winsys.c")
target_include_directories(limawinsys PRIVATE
    "${_mesa_lima_ws}"
    "${MESA_LIBERNT_SOURCE_DIR}/drivers/directx/mali-450/umd")

target_link_libraries(lima PUBLIC lima_pan_shared limawinsys)
add_dependencies(lima mesa_generated)
target_compile_definitions(mesa_gallium PRIVATE GALLIUM_LIMA)
if(NOT MESA_PANFROST)
    # lima_resource.c calls two renderonly helpers that only Panfrost's build links; the D3DKMT screen has none.
    target_sources(mesa_gallium PRIVATE "${PROJECT_SOURCE_DIR}/cmake/lima/lima_renderonly_stubs.c")
endif()
target_link_libraries(mesa_gallium PRIVATE
    lima
    "${MESA_LIBERNT_BUILD_DIR}/sdk/lib/m450kmt/libm450kmt.a")

set(_mesa_d3d9umd "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d9umd")
add_library(m450d3d9 SHARED EXCLUDE_FROM_ALL
    "${MESA_LIBERNT_SOURCE_DIR}/dll/directx/softgpuum/softgpuum.c"
    "${_mesa_d3d9umd}/d3d9_backend.c"
    "${_mesa_d3d9umd}/d3d9_sm.c"
    "${_mesa_d3d9umd}/d3d9_convert.c"
    "${_mesa_d3d9umd}/d3d9_shaders.c"
    "${_mesa_d3d9umd}/d3d9_state.c"
    "${_mesa_d3d9umd}/d3d9_resource.c"
    "${_mesa_d3d9umd}/d3d9_caps.c"
    "${_mesa_d3d9umd}/d3d9_ff.c"
    "${_mesa_d3d9umd}/d3d9_ff_gen.c"
    "${_mesa_d3d9umd}/d3d9_query.c"
    "${_mesa_d3d9umd}/d3d9_tgsi.c"
    "${PROJECT_SOURCE_DIR}/cmake/lima/lima_renderonly_stubs.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/targets/d3d9umd/m450d3d9.def")
mesa_lima_target_defaults(m450d3d9)
target_include_directories(m450d3d9 BEFORE PRIVATE
    "${MESA_LIBERNT_SOURCE_DIR}/sdk/include/ddk")
target_include_directories(m450d3d9 PRIVATE
    "${MESA_LIBERNT_SOURCE_DIR}/dll/directx/softgpuum"
    "${MESA_LIBERNT_SOURCE_DIR}/sdk/include"
    "${PROJECT_SOURCE_DIR}/include/winddk"
    "${PROJECT_SOURCE_DIR}/src/gallium/winsys"
    "${_mesa_lima_ws}")
target_compile_definitions(m450d3d9 PRIVATE GALLIUM_LIMA D3D9UMD_LIMA)
set_source_files_properties("${MESA_LIBERNT_SOURCE_DIR}/dll/directx/softgpuum/softgpuum.c"
    PROPERTIES COMPILE_OPTIONS "-std=gnu11;-Wno-missing-prototypes")
target_compile_options(m450d3d9 PRIVATE
    "-idirafter${MESA_LIBERNT_SOURCE_DIR}/sdk/include/psdk")
target_link_libraries(m450d3d9 PRIVATE
    "-Wl,-O1"
    "-Wl,--gc-sections"
    "-Wl,--nxcompat"
    "-Wl,--dynamicbase"
    lima
    gallium
    nir
    compiler
    mesa_util
    mesa_util_simd
    blake3
    mesa_util_c11
    xmlconfig
    "${MESA_LIBERNT_BUILD_DIR}/sdk/lib/m450kmt/libm450kmt.a"
    "${MESA_LIBERNT_BUILD_DIR}/sdk/lib/3rdparty/zlib/libzlib.a"
    "-static-libgcc"
    "-static-libstdc++"
    ${MESA_LINK_LIBM}
    "-lkernel32"
    "-luser32"
    "-lgdi32"
    "-ladvapi32"
    ${MESA_LINK_SYNCHRONIZATION}
    "-lws2_32")
set_target_properties(m450d3d9 PROPERTIES
    PREFIX ""
    LINKER_LANGUAGE CXX
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/src/gallium/targets/d3d9umd")
