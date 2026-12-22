#pragma once
#include <Core/Common/Api.h>
#include <Core/Geospatial/Globe/GlobeTile.h>
#include <Core/Object/Object.h>

#include <string>

namespace hyp
{
    // 只存数据源的元数据, 瓦片本身不进资产
    class HYP_API GlobeTileSource : public Object
    {
        REFLECT_CLASS(GlobeTileSource)
    public:
        GlobeTileSource() = default;

        const std::string& getTemplate() const noexcept
        {
            return mTemplate;
        }

        GlobeLayerKind getKind() const noexcept
        {
            return mKind;
        }

        ImageryProjection getProjection() const noexcept
        {
            return mProjection;
        }

        // 源数据集自己的最大级别, 即模板里 {z} 能取到的最大值
        int getMaxLevel() const noexcept
        {
            return mMaxLevel;
        }

        ElevationEncoding getElevationEncoding() const noexcept
        {
            return mElevationEncoding;
        }

    private:
        std::string mTemplate;
        GlobeLayerKind mKind = GlobeLayerKind::Imagery;
        ImageryProjection mProjection = ImageryProjection::Geodetic;
        int mMaxLevel = 17;
        ElevationEncoding mElevationEncoding = ElevationEncoding::Terrarium;
    };

    template <> HYP_API Type* Reflection::createType<GlobeTileSource>();
}
