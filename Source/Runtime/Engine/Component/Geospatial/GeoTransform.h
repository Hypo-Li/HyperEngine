#pragma once
#include <Core/Common/Api.h>
#include "../../Framework/Component.h"
#include "../../Framework/Transform.h"

#include <Core/Geospatial/GeoMath.h>

namespace hyp
{
    class GeoTransform : public Component, public ITransformListener
    {
        REFLECT_CLASS(GeoTransform)
    public:
        GeoTransform() = default;

        void onRegister() override;

        void onUnregister() override;

        void onTransformUpdate(const Transform& transform) override;

        const GeoCoordSystem& getCoordSystem() const noexcept
        {
            return mCoordSystem;
        }

        // 换坐标系不移动实体: 变换仍是唯一真值, 经纬高和东北天旋转按新坐标系重新算
        void setCoordSystem(const GeoCoordSystem& coordSystem);

        GeoCoord getGeoCoord() const;

        void setGeoCoord(const GeoCoord& geoCoord);

        Quaternion getEnuRotation() const;

        void setEnuRotation(Quaternion enuRotation);

        float3 getEnuRotationEuler() const;

        void setEnuRotationEuler(float3 eulerAngles);

    private:
        void refreshFromTransform();

        void applyToTransform(const GeoCoord& geoCoord, Quaternion enuRotation);

    private:
        GeoCoordSystem mCoordSystem;
        GeoCoord mGeoCoord;
        float3 mEnuRotationEuler{ 0.0f, 0.0f, 0.0f };

        // 自己写 Transform 之后的版本号, onTransformUpdate 靠它认出自己的写入
        uint32_t mChangeVersion = 0;
    };

    template <> HYP_API Type* Reflection::createType<GeoTransform>();
}
