#pragma once

#ifdef __EMSCRIPTEN__
#include "RhiWebGpu.h"
#else
#include "RhiApi.h" // whoever makes the device adds RhiD3D11.h or RhiD3D12.h
#endif
