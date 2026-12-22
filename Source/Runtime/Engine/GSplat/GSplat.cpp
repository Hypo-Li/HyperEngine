#include "GSplat.h"
#include <Core/Math/Quaternion.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace hyp
{
    REGISTER_CLASS(GSplat)

    GSplat::GSplat()
    {

    }

    GSplat::~GSplat() noexcept
    {

    }

    void GSplat::postLoad()
    {
        updateDerivedData();
    }

    void GSplat::setSplatData(std::vector<SplatData>&& data)
    {
        mSplatData = std::move(data);
        updateDerivedData();
    }

    void GSplat::updateDerivedData() noexcept
    {
        mSplatCount = static_cast<uint32_t>(mSplatData.size());
        Boxf box;
        // The shader clips the projected Gaussian to an ellipse. Use a generous
        // geometric radius; its additional screen-space filter is view-dependent.
        auto radius = [](const SplatData& splat)
        {
            constexpr float support = 2.828428f;
            glm::quat rotation;
            rotation.w = (splat.rotation[0] / 255.0f) * 2.0f - 1.0f;
            rotation.x = (splat.rotation[1] / 255.0f) * 2.0f - 1.0f;
            rotation.y = (splat.rotation[2] / 255.0f) * 2.0f - 1.0f;
            rotation.z = (splat.rotation[3] / 255.0f) * 2.0f - 1.0f;
            const float3x3 matrix = glm::mat3_cast(rotation);
            float squared = 0.0f;
            for (int i = 0; i < 3; ++i)
            {
                const float3 axis = matrix[i] * splat.scale[i];
                squared += glm::dot(axis, axis);
            }
            return std::nextafter(support * std::sqrt(squared), std::numeric_limits<float>::infinity());
        };
        for (const SplatData& splat : mSplatData)
        {
            const float3 extent(radius(splat));
            float3 min = splat.position - extent;
            float3 max = splat.position + extent;
            for (int i = 0; i < 3; ++i)
            {
                min[i] = std::nextafter(min[i], -std::numeric_limits<float>::infinity());
                max[i] = std::nextafter(max[i], std::numeric_limits<float>::infinity());
            }
            box += min;
            box += max;
        }
        if (mSplatData.empty())
        {
            mBounds = {};
            return;
        }
        const BoxSphereBoundsf boxBounds(box);
        float sphereRadius = 0.0f;
        for (const SplatData& splat : mSplatData)
            sphereRadius = std::max(sphereRadius, glm::length(splat.position - boxBounds.getCenter()) + radius(splat));
        sphereRadius = std::nextafter(sphereRadius, std::numeric_limits<float>::infinity());
        mBounds = BoxSphereBoundsf(boxBounds.getCenter(), boxBounds.getBoxExtent(),
            std::min(sphereRadius, boxBounds.getSphereRadius()));
    }

    template <> Type* Reflection::createType<SplatData>()
    {
        auto s = new TStructure<SplatData>("SplatData");
        s->addProperty("Position", &SplatData::position);
        s->addProperty("Scale", &SplatData::scale);
        s->addProperty("Color", &SplatData::color);
        s->addProperty("Rotation", &SplatData::rotation);
        return s;
    }

    template <> Type* Reflection::createType<GSplat>()
    {
        auto c = new TClass<GSplat>("GSplat");
        c->addProperty("SplatData", &GSplat::mSplatData);
        return c;
    }
}
