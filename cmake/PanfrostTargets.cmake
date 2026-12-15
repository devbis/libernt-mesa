# SPDX-License-Identifier: MIT
# Native CMake target graph for the LiberNT Panfrost Gallium driver (Bifrost G31, JM).

set(MESA_PANFROST_ARCHS 6 7)

function(mesa_pan_target_defaults target)
    mesa_target_defaults(${target})
    target_include_directories(${target} BEFORE PRIVATE
        "${PROJECT_SOURCE_DIR}/cmake/panfrost/compat")
    target_compile_options(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:C,CXX>:SHELL:-include ${PROJECT_SOURCE_DIR}/cmake/panfrost/compat/panfrost_win32_compat.h>")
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
        "${PROJECT_BINARY_DIR}/src/panfrost"
        "${PROJECT_SOURCE_DIR}/src/panfrost"
        "${PROJECT_BINARY_DIR}/src/panfrost/genxml"
        "${PROJECT_SOURCE_DIR}/src/panfrost/genxml"
        "${PROJECT_SOURCE_DIR}/src/panfrost/shared"
        "${PROJECT_SOURCE_DIR}/src/panfrost/compiler"
        "${PROJECT_SOURCE_DIR}/src/panfrost/lib"
        "${PROJECT_SOURCE_DIR}/src/panfrost/libpan"
        "${PROJECT_BINARY_DIR}/src/panfrost/libpan"
        "${PROJECT_SOURCE_DIR}/src/panfrost/model"
        "${PROJECT_BINARY_DIR}/src/panfrost/compiler/bifrost"
        "${PROJECT_SOURCE_DIR}/src/panfrost/compiler/bifrost"
        "${PROJECT_BINARY_DIR}/src/panfrost/compiler/bifrost/valhall"
        "${PROJECT_SOURCE_DIR}/src/panfrost/compiler/bifrost/valhall"
        "${PROJECT_BINARY_DIR}/src/gallium/auxiliary"
        "${PROJECT_SOURCE_DIR}/src/gallium/auxiliary"
        "${PROJECT_SOURCE_DIR}/src/gallium/include"
        "${PROJECT_BINARY_DIR}/src/gallium/drivers/panfrost"
        "${PROJECT_SOURCE_DIR}/src/gallium/drivers/panfrost"
        "${PROJECT_SOURCE_DIR}/src/gallium/drivers"
        "${MESA_LIBERNT_INCLUDE_DIR}"
        "${MESA_LIBERNT_INCLUDE_DIR}/libs/zlib")
    target_compile_options(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:C>:-fvisibility=hidden>"
        "$<$<COMPILE_LANGUAGE:C>:-DXXH_FORCE_ALIGN_CHECK=0>"
        "$<$<COMPILE_LANGUAGE:C>:-DXXH_FORCE_MEMORY_ACCESS=0>"
        "$<$<COMPILE_LANGUAGE:C>:-Wno-override-init>"
        "$<$<COMPILE_LANGUAGE:C>:-Wno-initializer-overrides>"
        "$<$<COMPILE_LANGUAGE:C>:-Wno-pointer-arith>")
endfunction()

set(_mesa_pan "${PROJECT_SOURCE_DIR}/src/panfrost")
set(_mesa_pan_build "${PROJECT_BINARY_DIR}/src/panfrost")
set(_mesa_gp "${PROJECT_SOURCE_DIR}/src/gallium/drivers/panfrost")

add_library(panfrost_model STATIC EXCLUDE_FROM_ALL)
mesa_pan_target_defaults(panfrost_model)
target_sources(panfrost_model PRIVATE "${_mesa_pan}/model/pan_model.c")

add_library(panfrost_shared STATIC EXCLUDE_FROM_ALL)
mesa_pan_target_defaults(panfrost_shared)
target_sources(panfrost_shared PRIVATE
    "${_mesa_pan}/shared/pan_minmax_cache.c"
    "${_mesa_pan}/shared/pan_tiling.c")

add_library(panfrost_bifrost_disasm STATIC EXCLUDE_FROM_ALL)
mesa_pan_target_defaults(panfrost_bifrost_disasm)
target_sources(panfrost_bifrost_disasm PRIVATE
    "${_mesa_pan}/compiler/bifrost/bifrost/disassemble.c"
    "${_mesa_pan}/compiler/bifrost/bi_print_common.c"
    "${_mesa_pan_build}/compiler/bifrost/bifrost_gen_disasm.c")

add_library(panfrost_valhall_disasm STATIC EXCLUDE_FROM_ALL)
mesa_pan_target_defaults(panfrost_valhall_disasm)
target_sources(panfrost_valhall_disasm PRIVATE
    "${_mesa_pan_build}/compiler/bifrost/valhall/valhall_disasm.c")

set(_mesa_pan_bi_sources)
foreach(_mesa_pan_bi
        bi_helper_invocations bi_layout bi_liveness bi_lower_divergent_indirects
        bi_lower_mkvec_swz bi_lower_spill bi_lower_swizzle bi_print
        bi_opt_control_flow bi_opt_constant_fold bi_opt_copy_prop bi_opt_dce
        bi_opt_cse bi_opt_push_ubo bi_opt_mod_props bi_opt_dual_tex
        bi_iterator_schedule bi_pressure_schedule bi_ra bi_ra_ssa bi_spill_ssa
        bi_reindex_ssa bi_repair_ssa bi_validate bi_dominance bi_debug bir
        bifrost_compile bifrost_nir
        bifrost/bi_opt_message_preload bifrost/bi_pack bifrost/bi_schedule
        bifrost/bi_scoreboard
        valhall/va_gather_hsr_info valhall/va_insert_flow valhall/va_lower_constants
        valhall/va_lower_isel valhall/va_lower_split_64bit valhall/va_optimize
        valhall/va_mark_last valhall/va_merge_flow valhall/va_pack valhall/va_perf
        valhall/va_validate)
    list(APPEND _mesa_pan_bi_sources "${_mesa_pan}/compiler/bifrost/${_mesa_pan_bi}.c")
endforeach()

add_library(panfrost_bifrost STATIC EXCLUDE_FROM_ALL)
mesa_pan_target_defaults(panfrost_bifrost)
target_sources(panfrost_bifrost PRIVATE
    ${_mesa_pan_bi_sources}
    "${_mesa_pan_build}/compiler/bifrost/bi_opcodes.c"
    "${_mesa_pan_build}/compiler/bifrost/bi_swizzles.c"
    "${_mesa_pan_build}/compiler/bifrost/bi_printer.c"
    "${_mesa_pan_build}/compiler/bifrost/bi_packer.c"
    "${_mesa_pan_build}/compiler/bifrost/bifrost_nir_algebraic.c"
    "${_mesa_pan_build}/compiler/bifrost/valhall/valhall.c")
target_link_libraries(panfrost_bifrost PUBLIC
    panfrost_bifrost_disasm panfrost_valhall_disasm panfrost_model)

set(_mesa_pan_mir_sources)
foreach(_mesa_pan_mir
        midgard_compile mir midgard_address midgard_print midgard_schedule
        midgard_derivatives midgard_emit midgard_helper_invocations midgard_ra
        midgard_ra_pipeline midgard_liveness midgard_ops mir_promote_uniforms
        mir_squeeze midgard_nir_lower_image_bitsize midgard_nir_lower_writeout
        midgard_nir_type_csel midgard_opt_copy_prop midgard_opt_dce
        midgard_opt_perspective midgard_opt_prop midgard_errata_lod nir_fuse_io_16
        disassemble midgard_print_constant)
    list(APPEND _mesa_pan_mir_sources "${_mesa_pan}/compiler/midgard/${_mesa_pan_mir}.c")
endforeach()

add_library(panfrost_midgard STATIC EXCLUDE_FROM_ALL)
mesa_pan_target_defaults(panfrost_midgard)
target_sources(panfrost_midgard PRIVATE
    ${_mesa_pan_mir_sources}
    "${_mesa_pan_build}/compiler/midgard/midgard_nir_algebraic.c")
target_include_directories(panfrost_midgard PRIVATE
    "${_mesa_pan}/compiler/midgard")

set(_mesa_pan_cc_sources)
foreach(_mesa_pan_cc
        pan_compiler pan_nir_collect_varyings pan_nir_fuse_io_cvt
        pan_nir_lower_bool_to_bitsize pan_nir_lower_var_special
        pan_nir_lower_framebuffer pan_nir_lower_fs_inputs pan_nir_lower_fs_outputs
        pan_nir_lower_helper_invocation pan_nir_lower_image pan_nir_lower_image_64bit
        pan_nir_lower_image_ms pan_nir_lower_mem_to_global pan_nir_lower_noperspective
        pan_nir_lower_sample_position pan_nir_lower_tex pan_nir_lower_vertex_id
        pan_nir_lower_vs_outputs pan_nir_lower_xfb pan_nir_resize_varying_io)
    list(APPEND _mesa_pan_cc_sources "${_mesa_pan}/compiler/${_mesa_pan_cc}.c")
endforeach()

add_library(panfrost_compiler STATIC EXCLUDE_FROM_ALL)
mesa_pan_target_defaults(panfrost_compiler)
target_sources(panfrost_compiler PRIVATE ${_mesa_pan_cc_sources})
target_link_libraries(panfrost_compiler PUBLIC panfrost_bifrost panfrost_midgard)

set(_mesa_pan_pack_deps)
foreach(_mesa_pan_pack common v6 v7)
    list(APPEND _mesa_pan_pack_deps "${_mesa_pan_build}/genxml/${_mesa_pan_pack}_pack.h")
endforeach()

foreach(_mesa_pan_ver IN LISTS MESA_PANFROST_ARCHS)
    add_library(pan-format-v${_mesa_pan_ver} STATIC EXCLUDE_FROM_ALL)
    mesa_pan_target_defaults(pan-format-v${_mesa_pan_ver})
    target_sources(pan-format-v${_mesa_pan_ver} PRIVATE "${_mesa_pan}/lib/pan_format.c")
    target_compile_definitions(pan-format-v${_mesa_pan_ver} PRIVATE PAN_ARCH=${_mesa_pan_ver})

    add_library(pan-arch-v${_mesa_pan_ver} STATIC EXCLUDE_FROM_ALL)
    mesa_pan_target_defaults(pan-arch-v${_mesa_pan_ver})
    target_sources(pan-arch-v${_mesa_pan_ver} PRIVATE
        "${_mesa_pan}/lib/pan_blend.c"
        "${_mesa_pan}/lib/pan_buffer.c"
        "${_mesa_pan}/lib/pan_desc.c"
        "${_mesa_pan}/lib/pan_fb.c"
        "${_mesa_pan}/lib/pan_fb_nir.c"
        "${_mesa_pan}/lib/pan_mod.c"
        "${_mesa_pan}/lib/pan_texture.c")
    target_compile_definitions(pan-arch-v${_mesa_pan_ver} PRIVATE PAN_ARCH=${_mesa_pan_ver})

    add_library(pandecode-arch-v${_mesa_pan_ver} STATIC EXCLUDE_FROM_ALL)
    mesa_pan_target_defaults(pandecode-arch-v${_mesa_pan_ver})
    target_sources(pandecode-arch-v${_mesa_pan_ver} PRIVATE
        "${_mesa_pan}/genxml/decode.c"
        "${_mesa_pan}/genxml/decode_jm.c"
        "${_mesa_pan}/genxml/decode_csf.c")
    target_compile_definitions(pandecode-arch-v${_mesa_pan_ver} PRIVATE PAN_ARCH=${_mesa_pan_ver})

    add_library(panfrost-v${_mesa_pan_ver} STATIC EXCLUDE_FROM_ALL)
    mesa_pan_target_defaults(panfrost-v${_mesa_pan_ver})
    target_sources(panfrost-v${_mesa_pan_ver} PRIVATE
        "${_mesa_gp}/pan_cmdstream.c"
        "${_mesa_gp}/pan_blend_cso.c"
        "${_mesa_gp}/pan_fb_preload.c"
        "${_mesa_gp}/pan_precomp.c"
        "${_mesa_gp}/pan_jm.c"
        "${_mesa_pan_build}/libpan/libpan_shaders_v${_mesa_pan_ver}.c")
    target_compile_definitions(panfrost-v${_mesa_pan_ver} PRIVATE
        PAN_ARCH=${_mesa_pan_ver} GALLIUM_PANFROST)
endforeach()

add_library(panfrost_lib STATIC EXCLUDE_FROM_ALL)
mesa_pan_target_defaults(panfrost_lib)
target_sources(panfrost_lib PRIVATE
    "${_mesa_pan}/lib/pan_afbc.c"
    "${_mesa_pan}/lib/pan_blend.c"
    "${_mesa_pan}/lib/pan_clear.c"
    "${_mesa_pan}/lib/pan_earlyzs.c"
    "${_mesa_pan}/lib/pan_layout.c"
    "${_mesa_pan}/lib/pan_props.c"
    "${_mesa_pan}/lib/pan_samples.c"
    "${_mesa_pan}/lib/pan_scratch.c"
    "${_mesa_pan}/lib/pan_tiler.c"
    "${_mesa_pan}/lib/pan_trace.c"
    "${_mesa_pan}/lib/pan_util.c"
    "${_mesa_pan}/lib/kmod/pan_kmod.c"
    "${_mesa_pan}/genxml/decode_common.c")

add_library(panfrost STATIC EXCLUDE_FROM_ALL)
mesa_pan_target_defaults(panfrost)
target_sources(panfrost PRIVATE
    "${_mesa_gp}/pan_mod_conv_cso.c"
    "${_mesa_gp}/pan_bo.c"
    "${_mesa_gp}/pan_device.c"
    "${_mesa_gp}/pan_disk_cache.c"
    "${_mesa_gp}/pan_fence.c"
    "${_mesa_gp}/pan_helpers.c"
    "${_mesa_gp}/pan_screen.c"
    "${_mesa_gp}/pan_resource.c"
    "${_mesa_gp}/pan_context.c"
    "${_mesa_gp}/pan_blend_cso.c"
    "${_mesa_gp}/pan_blit.c"
    "${_mesa_gp}/pan_job.c"
    "${_mesa_gp}/pan_shader.c"
    "${_mesa_gp}/pan_mempool.c"
    "${_mesa_gp}/pan_nir_remove_fragcolor_stores.c"
    "${_mesa_gp}/pan_nir_lower_pls.c"
    "${_mesa_gp}/pan_nir_lower_sysvals.c"
    "${_mesa_gp}/pan_nir_lower_res_indices.c"
    "${PROJECT_BINARY_DIR}/src/gallium/drivers/panfrost/panfrost_tracepoints.c")
target_compile_definitions(panfrost PRIVATE GALLIUM_PANFROST)

add_library(panfrostwinsys STATIC EXCLUDE_FROM_ALL)
mesa_pan_target_defaults(panfrostwinsys)
target_sources(panfrostwinsys PRIVATE
    "${PROJECT_SOURCE_DIR}/cmake/panfrost/pan_arch_stubs.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/winsys/panfrost/d3dkmt/panfrost_d3dkmt_winsys.c"
    "${PROJECT_SOURCE_DIR}/src/gallium/winsys/panfrost/d3dkmt/pan_d3dkmt_kmod.c")
target_include_directories(panfrostwinsys PRIVATE
    "${PROJECT_SOURCE_DIR}/src/gallium/winsys/panfrost/d3dkmt"
    "${MESA_LIBERNT_SOURCE_DIR}/drivers/directx/mali-g31/umd")

foreach(_mesa_pan_ver IN LISTS MESA_PANFROST_ARCHS)
    target_link_libraries(panfrost PUBLIC panfrost-v${_mesa_pan_ver})
    target_link_libraries(panfrost_lib PUBLIC
        pan-format-v${_mesa_pan_ver} pan-arch-v${_mesa_pan_ver}
        pandecode-arch-v${_mesa_pan_ver})
endforeach()
target_link_libraries(panfrost PUBLIC
    panfrost_lib panfrost_compiler panfrost_shared panfrost_model panfrostwinsys)

add_dependencies(panfrost mesa_generated)
target_compile_definitions(mesa_gallium PRIVATE GALLIUM_PANFROST)
target_link_libraries(mesa_gallium PRIVATE
    panfrost
    "${MESA_LIBERNT_BUILD_DIR}/sdk/lib/malikmt/libmalikmt.a")

if(DEFINED _mesa_d3d10umd_sources)
    add_library(malid3d SHARED EXCLUDE_FROM_ALL
        ${_mesa_d3d10umd_sources}
        "${PROJECT_SOURCE_DIR}/src/gallium/targets/d3d10umd/d3d10_panfrost.c"
        "${PROJECT_SOURCE_DIR}/src/gallium/targets/d3d10umd/malid3d.def")
    mesa_pan_target_defaults(malid3d)
    target_include_directories(malid3d BEFORE PRIVATE
        "${MESA_LIBERNT_SOURCE_DIR}/sdk/include/ddk")
    target_include_directories(malid3d PRIVATE
        "${PROJECT_SOURCE_DIR}/include/winddk"
        "${PROJECT_BINARY_DIR}/src/gallium/frontends/d3d10umd"
        "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d10umd"
        "${PROJECT_SOURCE_DIR}/src/gallium/winsys"
        "${PROJECT_SOURCE_DIR}/src/gallium/winsys/panfrost/d3dkmt")
    target_compile_definitions(malid3d PRIVATE GALLIUM_PANFROST)
    target_compile_options(malid3d PRIVATE
        "-idirafter${MESA_LIBERNT_SOURCE_DIR}/sdk/include/psdk")
    target_link_libraries(malid3d PRIVATE
        "-Wl,-O1"
        "-Wl,--gc-sections"
        "-Wl,--nxcompat"
        "-Wl,--dynamicbase"
        panfrost
        gallium
        nir
        compiler
        mesa_util
        mesa_util_simd
        blake3
        mesa_util_c11
        vtn
        xmlconfig
        "${MESA_LIBERNT_BUILD_DIR}/sdk/lib/malikmt/libmalikmt.a"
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
    set_target_properties(malid3d PROPERTIES
        PREFIX ""
        LINKER_LANGUAGE CXX
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/src/gallium/targets/d3d10umd")
    add_custom_target(mesa_d3d_mali ALL DEPENDS malid3d)

    # The D3D9 variant reuses the softgpuum runtime, which this tree does not carry.
    if(EXISTS "${MESA_LIBERNT_SOURCE_DIR}/dll/directx/softgpuum/softgpuum.c")
        add_library(malid3d9 SHARED EXCLUDE_FROM_ALL
            "${MESA_LIBERNT_SOURCE_DIR}/dll/directx/softgpuum/softgpuum.c"
            "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d9umd/d3d9_backend.c"
            "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d9umd/d3d9_sm.c"
            "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d9umd/d3d9_convert.c"
            "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d9umd/d3d9_shaders.c"
            "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d9umd/d3d9_state.c"
            "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d9umd/d3d9_resource.c"
            "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d9umd/d3d9_caps.c"
            "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d9umd/d3d9_ff.c"
            "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d9umd/d3d9_ff_gen.c"
            "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d9umd/d3d9_query.c"
            "${PROJECT_SOURCE_DIR}/src/gallium/frontends/d3d9umd/d3d9_tgsi.c"
            "${PROJECT_SOURCE_DIR}/src/gallium/targets/d3d9umd/malid3d9.def")
        mesa_pan_target_defaults(malid3d9)
        target_include_directories(malid3d9 BEFORE PRIVATE
            "${MESA_LIBERNT_SOURCE_DIR}/sdk/include/ddk")
        target_include_directories(malid3d9 PRIVATE
            "${MESA_LIBERNT_SOURCE_DIR}/dll/directx/softgpuum"
            "${MESA_LIBERNT_SOURCE_DIR}/sdk/include"
            "${PROJECT_SOURCE_DIR}/include/winddk"
            "${PROJECT_SOURCE_DIR}/src/gallium/winsys"
            "${PROJECT_SOURCE_DIR}/src/gallium/winsys/panfrost/d3dkmt")
        target_compile_definitions(malid3d9 PRIVATE GALLIUM_PANFROST)
        set_source_files_properties("${MESA_LIBERNT_SOURCE_DIR}/dll/directx/softgpuum/softgpuum.c"
            PROPERTIES COMPILE_OPTIONS "-std=gnu11;-Wno-missing-prototypes")
        target_compile_options(malid3d9 PRIVATE
            "-idirafter${MESA_LIBERNT_SOURCE_DIR}/sdk/include/psdk")
        target_link_libraries(malid3d9 PRIVATE
            "-Wl,-O1"
            "-Wl,--gc-sections"
            "-Wl,--nxcompat"
            "-Wl,--dynamicbase"
            panfrost
            gallium
            nir
            compiler
            mesa_util
            mesa_util_simd
            blake3
            mesa_util_c11
            vtn
            xmlconfig
            "${MESA_LIBERNT_BUILD_DIR}/sdk/lib/malikmt/libmalikmt.a"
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
        set_target_properties(malid3d9 PROPERTIES
            PREFIX ""
            LINKER_LANGUAGE CXX
            RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/src/gallium/targets/d3d9umd")
    endif()
else()
    message(STATUS "Mesa CMake: malid3d needs MESA_V3D for the shared D3D10 frontend sources; skipped")
endif()
