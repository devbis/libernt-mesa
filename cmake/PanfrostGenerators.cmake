# SPDX-License-Identifier: MIT
# Generator graph for the Panfrost Gallium driver (Midgard/Bifrost, JM GPUs).

set(_mesa_pan "${PROJECT_SOURCE_DIR}/src/panfrost")
set(_mesa_pan_build "${PROJECT_BINARY_DIR}/src/panfrost")

foreach(_mesa_pan_pack common v6 v7)
    mesa_generate(
        OUTPUT "${_mesa_pan_build}/genxml/${_mesa_pan_pack}_pack.h"
        COMMAND
            "${Python3_EXECUTABLE}" "${_mesa_pan}/genxml/gen_pack.py"
            "${_mesa_pan}/genxml/${_mesa_pan_pack}.xml"
        CAPTURE "${_mesa_pan_build}/genxml/${_mesa_pan_pack}_pack.h"
        DEPENDS
            "${_mesa_pan}/genxml/gen_pack.py"
            "${_mesa_pan}/genxml/${_mesa_pan_pack}.xml"
            "${Python3_EXECUTABLE}")
endforeach()

set(_mesa_bi "${_mesa_pan}/compiler/bifrost")
set(_mesa_bi_build "${_mesa_pan_build}/compiler/bifrost")
set(_mesa_bi_isa_deps
    "${_mesa_bi}/bifrost_isa.py"
    "${_mesa_bi}/IR_pseudo.xml"
    "${_mesa_bi}/bifrost/ISA.xml"
    "${_mesa_bi}/valhall/ISA.xml"
    "${_mesa_bi}/valhall/valhall.py")

foreach(_mesa_bi_out
        bi_opcodes.c bi_opcodes.h bi_printer.c bi_packer.c bi_builder.h)
    mesa_generate(
        OUTPUT "${_mesa_bi_build}/${_mesa_bi_out}"
        COMMAND
            "${Python3_EXECUTABLE}" "${_mesa_bi}/${_mesa_bi_out}.py"
            "${_mesa_bi}/IR_pseudo.xml" "${_mesa_bi}/bifrost/ISA.xml"
            "${_mesa_bi}/valhall/ISA.xml"
        CAPTURE "${_mesa_bi_build}/${_mesa_bi_out}"
        DEPENDS "${_mesa_bi}/${_mesa_bi_out}.py" ${_mesa_bi_isa_deps} "${Python3_EXECUTABLE}")
endforeach()

mesa_generate(
    OUTPUT "${_mesa_bi_build}/bi_swizzles.c"
    COMMAND
        "${Python3_EXECUTABLE}" "${_mesa_bi}/bi_swizzles.c.py"
        "${_mesa_bi}/IR_pseudo.xml" "${_mesa_bi}/bifrost/ISA.xml"
    CAPTURE "${_mesa_bi_build}/bi_swizzles.c"
    DEPENDS "${_mesa_bi}/bi_swizzles.c.py" ${_mesa_bi_isa_deps} "${Python3_EXECUTABLE}")

mesa_generate(
    OUTPUT "${_mesa_bi_build}/bifrost_gen_disasm.c"
    COMMAND
        "${Python3_EXECUTABLE}" "${_mesa_bi}/gen_disasm.py"
        "${_mesa_bi}/bifrost/ISA.xml"
    CAPTURE "${_mesa_bi_build}/bifrost_gen_disasm.c"
    DEPENDS "${_mesa_bi}/gen_disasm.py" "${_mesa_bi}/bifrost_isa.py"
        "${_mesa_bi}/bifrost/ISA.xml" "${Python3_EXECUTABLE}")

foreach(_mesa_va_out valhall.c valhall_enums.h)
    mesa_generate(
        OUTPUT "${_mesa_bi_build}/valhall/${_mesa_va_out}"
        COMMAND
            "${Python3_EXECUTABLE}" "${_mesa_bi}/valhall/${_mesa_va_out}.py"
            --xml "${_mesa_bi}/valhall/ISA.xml"
        CAPTURE "${_mesa_bi_build}/valhall/${_mesa_va_out}"
        DEPENDS "${_mesa_bi}/valhall/${_mesa_va_out}.py"
            "${_mesa_bi}/valhall/valhall.py" "${_mesa_bi}/valhall/ISA.xml"
            "${Python3_EXECUTABLE}")
endforeach()

mesa_generate(
    OUTPUT "${_mesa_bi_build}/valhall/valhall_disasm.c"
    COMMAND
        "${Python3_EXECUTABLE}" "${_mesa_bi}/valhall/disasm.py"
        --xml "${_mesa_bi}/valhall/ISA.xml"
    CAPTURE "${_mesa_bi_build}/valhall/valhall_disasm.c"
    DEPENDS "${_mesa_bi}/valhall/disasm.py" "${_mesa_bi}/valhall/valhall.py"
        "${_mesa_bi}/valhall/ISA.xml" "${Python3_EXECUTABLE}")

mesa_generate(
    OUTPUT "${_mesa_bi_build}/bifrost_nir_algebraic.c"
    COMMAND
        "${Python3_EXECUTABLE}" "${_mesa_bi}/bifrost_nir_algebraic.py"
        -p "${PROJECT_SOURCE_DIR}/src/compiler/nir"
    CAPTURE "${_mesa_bi_build}/bifrost_nir_algebraic.c"
    DEPENDS "${_mesa_bi}/bifrost_nir_algebraic.py"
        "${PROJECT_SOURCE_DIR}/src/compiler/nir/nir_algebraic.py"
        "${PROJECT_SOURCE_DIR}/src/compiler/nir/nir_opcodes.py"
        "${Python3_EXECUTABLE}")

mesa_generate(
    OUTPUT "${_mesa_pan_build}/compiler/midgard/midgard_nir_algebraic.c"
    COMMAND
        "${Python3_EXECUTABLE}" "${_mesa_pan}/compiler/midgard/midgard_nir_algebraic.py"
        -p "${PROJECT_SOURCE_DIR}/src/compiler/nir"
    CAPTURE "${_mesa_pan_build}/compiler/midgard/midgard_nir_algebraic.c"
    DEPENDS "${_mesa_pan}/compiler/midgard/midgard_nir_algebraic.py"
        "${PROJECT_SOURCE_DIR}/src/compiler/nir/nir_algebraic.py"
        "${PROJECT_SOURCE_DIR}/src/compiler/nir/nir_opcodes.py"
        "${Python3_EXECUTABLE}")

set(_mesa_gp "${PROJECT_SOURCE_DIR}/src/gallium/drivers/panfrost")
mesa_generate(
    OUTPUT
        "${PROJECT_BINARY_DIR}/src/gallium/drivers/panfrost/panfrost_tracepoints.c"
        "${PROJECT_BINARY_DIR}/src/gallium/drivers/panfrost/panfrost_tracepoints.h"
        "${PROJECT_BINARY_DIR}/src/gallium/drivers/panfrost/panfrost_tracepoints_perfetto.h"
    COMMAND
        "${Python3_EXECUTABLE}" "${_mesa_gp}/panfrost_tracepoints.py"
        -p "${PROJECT_SOURCE_DIR}/src/util/perf/"
        -C "${PROJECT_BINARY_DIR}/src/gallium/drivers/panfrost/panfrost_tracepoints.c"
        -H "${PROJECT_BINARY_DIR}/src/gallium/drivers/panfrost/panfrost_tracepoints.h"
        -P "${PROJECT_BINARY_DIR}/src/gallium/drivers/panfrost/panfrost_tracepoints_perfetto.h"
    DEPENDS "${_mesa_gp}/panfrost_tracepoints.py"
        "${PROJECT_SOURCE_DIR}/src/util/perf/u_trace.py" "${Python3_EXECUTABLE}")

foreach(_mesa_pan_ver 6 7)
    foreach(_mesa_pan_pre libpan_shaders_v${_mesa_pan_ver}.c libpan_shaders_v${_mesa_pan_ver}.h
            libpan_v${_mesa_pan_ver}.cpp libpan_v${_mesa_pan_ver}.h)
        configure_file("${PROJECT_SOURCE_DIR}/cmake/panfrost/precomp/${_mesa_pan_pre}"
            "${_mesa_pan_build}/libpan/${_mesa_pan_pre}" COPYONLY)
    endforeach()
endforeach()
