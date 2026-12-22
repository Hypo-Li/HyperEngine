#pragma once
#include <Core/Common/Api.h>
#include <Core/Math/Matrix.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector.h>

#include <cmath>

namespace hyp
{
    struct Ellipsoid
    {
        double semiMajorAxis;
        double flattening;

        constexpr double getSemiMinorAxis() const noexcept
        {
            return semiMajorAxis * (1.0 - flattening);
        }

        constexpr double getEccentricitySquared() const noexcept
        {
            return flattening * (2.0 - flattening);
        }

        constexpr double getSecondEccentricitySquared() const noexcept
        {
            const double eccentricitySquared = getEccentricitySquared();
            return eccentricitySquared / (1.0 - eccentricitySquared);
        }

        static constexpr Ellipsoid wgs84() noexcept
        {
            return Ellipsoid{ 6378137.0, 1.0 / 298.257223563 };
        }
    };

    template <> HYP_API Type* Reflection::createType<Ellipsoid>();

    // longitude 和 latitude 单位是度, height 单位是米
    struct GeoCoord
    {
        double longitude = 0.0;
        double latitude = 0.0;
        double height = 0.0;

        bool isValid() const noexcept
        {
            return std::isfinite(longitude) && std::isfinite(latitude) && std::isfinite(height)
                && longitude >= -180.0 && longitude <= 180.0
                && latitude >= -90.0 && latitude <= 90.0;
        }
    };

    template <> HYP_API Type* Reflection::createType<GeoCoord>();

    // 地心地固(ECEF)坐标系在世界里的摆放, 加上它所用的椭球。默认是 WGS84、原点为零、不旋转、不缩放, 即世界坐标就是 ECEF(米)
    struct HYP_API GeoCoordSystem
    {
        Ellipsoid ellipsoid = Ellipsoid::wgs84();
        // ECEF 原点在世界里的位置
        double3 origin = double3(0.0);
        // ECEF 轴相对世界轴的旋转
        Quaternion rotation = Quaternion(1.0f, 0.0f, 0.0f, 0.0f);
        // 一米对应多少世界单位, 统一缩放: 椭球是旋转体, 分轴缩放会让经纬度换算不再成立
        float scale = 1.0f;

        // ECEF 到世界的变换矩阵
        double4x4 makeEcefToWorld() const;

        // 世界空间位置 worldPosition 处的东北天坐标系在世界里的朝向: X 东, Y 北, Z 大地测量向上
        Quaternion makeEnuRotation(const double3& worldPosition) const;

        // 从 worldPosition 出发, 沿当地东、北、上方向移动 enuOffset(东, 北, 上, 世界单位): 东北分量沿地表走(高度不变),
        // 上分量加在高度上。返回新的世界位置
        double3 moveAlongSurface(const double3& worldPosition, const double3& enuOffset) const;

        bool isValid() const noexcept;
    };

    template <> HYP_API Type* Reflection::createType<GeoCoordSystem>();

    HYP_API double3 geoToEcef(const Ellipsoid& ellipsoid, const GeoCoord& coord);

    HYP_API GeoCoord ecefToGeo(const Ellipsoid& ellipsoid, const double3& ecef);

    // 卯酉圈曲率半径: 椭球面在该纬度处垂直于子午线(东西)方向的曲率半径
    double calculatePrimeVerticalRadius(const Ellipsoid& ellipsoid, double latitude);

    // 子午圈曲率半径: 椭球面在该纬度处沿子午线(南北)方向的曲率半径
    double calculateMeridionalRadius(const Ellipsoid& ellipsoid, double latitude);

    void calculateEnuAxes(double longitude, double latitude, float3& east, float3& north, float3& up);

    struct EnuCoordSystem
    {
        double3 origin;
        float3 east;
        float3 north;
        float3 up;
    };

    EnuCoordSystem makeEnuCoordSystem(const Ellipsoid& ellipsoid, const GeoCoord& origin);

    double3 ecefToEnu(const EnuCoordSystem& system, const double3& ecefPoint);

    double3 enuToEcef(const EnuCoordSystem& system, const double3& enuPoint);

    // 射线起点在膨胀后的椭球内部、背向椭球或未命中时返回 false, distance 以 direction 的长度为单位
    HYP_API bool intersectRayEllipsoid(
        const Ellipsoid& ellipsoid,
        const double3& origin,
        const double3& direction,
        double height,
        double& distance
    );

    // 结果范围是 [-180, 180]
    HYP_API double normalizeLongitude(double longitude);

    // 结果范围是 [-90, 90]
    double clampLatitude(double latitude);
}
