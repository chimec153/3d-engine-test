#pragma once

#ifdef __EMSCRIPTEN__
#include "RhiWebGpu.h"
#else
#include "RhiD3D11.h"
#endif
