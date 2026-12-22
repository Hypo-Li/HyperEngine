#pragma once
#include <Common/Defines.slang>

#if MATERIAL_PIPELINE == MATERIAL_PIPELINE_RESOLVE
    #include "MaterialBuiltinsResolve.slang"
#elif MATERIAL_PIPELINE != MATERIAL_PIPELINE_RASTER
    #error "MATERIAL_PIPELINE has no MaterialBuiltins implementation"
#endif

#include "MaterialBuiltinsCommon.slang"
