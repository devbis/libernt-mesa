/*
 * PROJECT:     LiberNT Mali-G31 user-mode support
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 9 shader entry points for the Gallium backend
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

#ifndef D3D9_SHADERS_H
#define D3D9_SHADERS_H

#include <windows.h>
#include <d3dumddi.h>

#include "d3d9_device.h"

void d3d9_shaders_install(D3DDDI_DEVICEFUNCS *functions);
void d3d9_shaders_flush_constants(struct d3d9_device *dev);

#endif
