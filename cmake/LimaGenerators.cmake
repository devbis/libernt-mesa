# SPDX-License-Identifier: MIT
# Generator graph for the Lima Gallium driver (Mali-400/450 Utgard).

set(_mesa_lima "${PROJECT_SOURCE_DIR}/src/gallium/drivers/lima")
set(_mesa_lima_build "${PROJECT_BINARY_DIR}/src/gallium/drivers/lima")

mesa_generate(
    OUTPUT "${_mesa_lima_build}/genxml/lima_pack.h"
    COMMAND
        "${Python3_EXECUTABLE}" "${_mesa_lima}/genxml/gen_pack.py"
        "${_mesa_lima}/genxml/common.xml"
        "${_mesa_lima}/genxml/lima_pack_header.h"
    CAPTURE "${_mesa_lima_build}/genxml/lima_pack.h"
    DEPENDS
        "${_mesa_lima}/genxml/gen_pack.py"
        "${_mesa_lima}/genxml/common.xml"
        "${_mesa_lima}/genxml/lima_pack_header.h"
        "${Python3_EXECUTABLE}")

mesa_generate(
    OUTPUT "${_mesa_lima_build}/lima_nir_algebraic.c"
    COMMAND
        "${Python3_EXECUTABLE}" "${_mesa_lima}/ir/lima_nir_algebraic.py"
        "-p" "${PROJECT_SOURCE_DIR}/src/compiler/nir/"
    CAPTURE "${_mesa_lima_build}/lima_nir_algebraic.c"
    DEPENDS
        "${_mesa_lima}/ir/lima_nir_algebraic.py"
        "${PROJECT_SOURCE_DIR}/src/compiler/nir/nir_algebraic.py"
        "${PROJECT_SOURCE_DIR}/src/compiler/nir/nir_opcodes.py"
        "${Python3_EXECUTABLE}")
