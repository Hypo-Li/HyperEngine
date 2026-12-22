#pragma once
#include <Core/Common/Api.h>
#define GLM_FORCE_QUAT_DATA_WXYZ
#include <glm/gtc/quaternion.hpp>
#include "../Reflection/Reflection.h"

namespace hyp
{
    using Quaternion = glm::tquat<float>;

    template <> HYP_API Type* Reflection::createType<Quaternion>();
}
