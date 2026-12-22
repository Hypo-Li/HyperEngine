#pragma once
#include <Core/Common/Api.h>
#include <cstdint>

namespace hyp
{
    using float16 = uint16_t;

    HYP_API float16 float32ToFloat16(float f);

    HYP_API float float16ToFloat32(float16 h);
}
