#pragma once
#include <Core/Common/Api.h>
#include <Core/Object/Object.h>
#include <Core/Math/Vector.h>
#include <Core/Math/BoxSphereBounds.h>

namespace hyp
{
    struct SplatData
    {
        float3 position;
        float3 scale;
        // rgba
        std::array<uint8_t, 4> color;
        // wxyz
        std::array<uint8_t, 4> rotation;
    };

    class HYP_API GSplat : public Object
    {
        REFLECT_CLASS(GSplat)
    public:
        GSplat();

        ~GSplat() noexcept;

        void postLoad() override;

        void setSplatData(std::vector<SplatData>&& data);

        std::span<const SplatData> getSplatData() const noexcept
        {
            return mSplatData;
        }

        const BoxSphereBoundsf& getBounds() const noexcept
        {
            return mBounds;
        }

    private:
        void updateDerivedData() noexcept;

    private:
        std::vector<SplatData> mSplatData;
        uint32_t mSplatCount = 0;
        BoxSphereBoundsf mBounds;
    };

    template <> HYP_API Type* Reflection::createType<SplatData>();

    template <> HYP_API Type* Reflection::createType<GSplat>();
}
