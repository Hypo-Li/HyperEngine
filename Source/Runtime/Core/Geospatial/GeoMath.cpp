#include "GeoMath.h"

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace hyp
{
    namespace
    {
        constexpr double kDegToRad = std::numbers::pi / 180.0;
        constexpr double kRadToDeg = 180.0 / std::numbers::pi;
        constexpr int kMaxEcefToGeoIterations = 8;
        constexpr double kEcefToGeoToleranceRad = 1.0e-14;
    }

    template <> Type* Reflection::createType<GeoCoord>()
    {
        auto s = new TStructure<GeoCoord>("GeoCoord");
        s->addProperty("longitude", &GeoCoord::longitude)
            ->addAttribute(attr::Range(-180.0f, 180.0f, 1.0e-7f))
            ->addAttribute(attr::Format("%.7f"));
        s->addProperty("latitude", &GeoCoord::latitude)
            ->addAttribute(attr::Range(-90.0f, 90.0f, 1.0e-7f))
            ->addAttribute(attr::Format("%.7f"));
        s->addProperty("height", &GeoCoord::height)
            ->addAttribute(attr::Range(-1.0e9f, 1.0e9f, 0.01f))
            ->addAttribute(attr::Format("%.3f"));
        return s;
    }

    template <> Type* Reflection::createType<Ellipsoid>()
    {
        auto s = new TStructure<Ellipsoid>("Ellipsoid");
        s->addProperty("semiMajorAxis", &Ellipsoid::semiMajorAxis)
            ->addAttribute(attr::Range(1.0f, 1.0e9f, 1.0f))
            ->addAttribute(attr::Format("%.3f"))
            ->addAttribute(attr::Tooltip("Equatorial radius in meters"));
        s->addProperty("flattening", &Ellipsoid::flattening)
            ->addAttribute(attr::Range(0.0f, 0.99f, 1.0e-9f))
            ->addAttribute(attr::Format("%.12f"))
            ->addAttribute(attr::Tooltip("(a - b) / a, 0 is a sphere"));
        return s;
    }

    double4x4 GeoCoordSystem::makeEcefToWorld() const
    {
        const glm::dquat unitRotation = glm::normalize(glm::dquat(rotation.w, rotation.x, rotation.y, rotation.z));
        double4x4 matrix(glm::mat3_cast(unitRotation) * static_cast<double>(scale));
        matrix[3] = double4(origin, 1.0);
        return matrix;
    }

    Quaternion GeoCoordSystem::makeEnuRotation(const double3& worldPosition) const
    {
        const double3 ecef = double3(glm::inverse(makeEcefToWorld()) * double4(worldPosition, 1.0));
        const GeoCoord geo = ecefToGeo(ellipsoid, ecef);

        float3 east;
        float3 north;
        float3 up;
        calculateEnuAxes(geo.longitude, geo.latitude, east, north, up);
        return glm::normalize(glm::normalize(rotation) * glm::quat_cast(float3x3(east, north, up)));
    }

    double3 GeoCoordSystem::moveAlongSurface(const double3& worldPosition, const double3& enuOffset) const
    {
        const double4x4 ecefToWorld = makeEcefToWorld();
        const double3 ecef = double3(glm::inverse(ecefToWorld) * double4(worldPosition, 1.0));
        const GeoCoord geo = ecefToGeo(ellipsoid, ecef);

        float3 east;
        float3 north;
        float3 up;
        calculateEnuAxes(geo.longitude, geo.latitude, east, north, up);

        const double metersPerWorldUnit = 1.0 / scale;
        const double3 tangentPoint = ecef + double3(east) * (enuOffset.x * metersPerWorldUnit) + double3(north) * (enuOffset.y * metersPerWorldUnit);
        GeoCoord moved = ecefToGeo(ellipsoid, tangentPoint);
        moved.height = geo.height + enuOffset.z * metersPerWorldUnit;
        return double3(ecefToWorld * double4(geoToEcef(ellipsoid, moved), 1.0));
    }

    bool GeoCoordSystem::isValid() const noexcept
    {
        const double rotationLength = std::sqrt(
            static_cast<double>(rotation.w) * rotation.w + static_cast<double>(rotation.x) * rotation.x
            + static_cast<double>(rotation.y) * rotation.y + static_cast<double>(rotation.z) * rotation.z);
        return std::isfinite(ellipsoid.semiMajorAxis) && ellipsoid.semiMajorAxis > 0.0
            && std::isfinite(ellipsoid.flattening) && ellipsoid.flattening >= 0.0 && ellipsoid.flattening < 1.0
            && std::isfinite(origin.x) && std::isfinite(origin.y) && std::isfinite(origin.z)
            && std::isfinite(rotationLength) && rotationLength > 0.0
            && std::isfinite(scale) && scale > 0.0f;
    }

    template <> Type* Reflection::createType<GeoCoordSystem>()
    {
        auto s = new TStructure<GeoCoordSystem>("GeoCoordSystem");
        s->addProperty("ellipsoid", &GeoCoordSystem::ellipsoid);
        s->addProperty("origin", &GeoCoordSystem::origin)
            ->addAttribute(attr::Range(-1.0e12f, 1.0e12f, 1.0f))
            ->addAttribute(attr::Tooltip("Position of the ECEF origin in world space"));
        s->addProperty("rotation", &GeoCoordSystem::rotation)
            ->addAttribute(attr::Tooltip("Rotation of the ECEF axes relative to the world axes"));
        s->addProperty("scale", &GeoCoordSystem::scale)
            ->addAttribute(attr::Range(1.0e-6f, 1.0e6f, 0.001f))
            ->addAttribute(attr::Tooltip("World units per meter, uniform"));
        return s;
    }

    double3 geoToEcef(const Ellipsoid& ellipsoid, const GeoCoord& coord)
    {
        const double lon = coord.longitude * kDegToRad;
        const double lat = coord.latitude * kDegToRad;
        const double sinLat = std::sin(lat);
        const double cosLat = std::cos(lat);
        const double eccentricitySquared = ellipsoid.getEccentricitySquared();

        const double n = ellipsoid.semiMajorAxis / std::sqrt(1.0 - eccentricitySquared * sinLat * sinLat);

        return double3(
            (n + coord.height) * cosLat * std::cos(lon),
            (n + coord.height) * cosLat * std::sin(lon),
            (n * (1.0 - eccentricitySquared) + coord.height) * sinLat
        );
    }

    GeoCoord ecefToGeo(const Ellipsoid& ellipsoid, const double3& ecef)
    {
        const double a = ellipsoid.semiMajorAxis;
        const double b = ellipsoid.getSemiMinorAxis();
        const double eccentricitySquared = ellipsoid.getEccentricitySquared();
        const double secondEccentricitySquared = ellipsoid.getSecondEccentricitySquared();
        const double p = std::hypot(ecef.x, ecef.y);

        double beta = std::atan2(ecef.z * a, p * b);
        double lat = 0.0;
        for (int i = 0; i < kMaxEcefToGeoIterations; ++i)
        {
            const double sinBeta = std::sin(beta);
            const double cosBeta = std::cos(beta);
            const double nextLat = std::atan2(
                ecef.z + secondEccentricitySquared * b * sinBeta * sinBeta * sinBeta,
                p - eccentricitySquared * a * cosBeta * cosBeta * cosBeta
            );
            const double delta = std::abs(nextLat - lat);
            lat = nextLat;
            beta = std::atan2((1.0 - ellipsoid.flattening) * std::sin(lat), std::cos(lat));
            if (delta < kEcefToGeoToleranceRad)
                break;
        }

        const double sinLat = std::sin(lat);
        const double cosLat = std::cos(lat);
        const double height = p * cosLat + ecef.z * sinLat - a * std::sqrt(1.0 - eccentricitySquared * sinLat * sinLat);

        return GeoCoord{ std::atan2(ecef.y, ecef.x) * kRadToDeg, lat * kRadToDeg, height };
    }

    double calculatePrimeVerticalRadius(const Ellipsoid& ellipsoid, double latitude)
    {
        const double sinLat = std::sin(latitude * kDegToRad);
        return ellipsoid.semiMajorAxis / std::sqrt(1.0 - ellipsoid.getEccentricitySquared() * sinLat * sinLat);
    }

    double calculateMeridionalRadius(const Ellipsoid& ellipsoid, double latitude)
    {
        const double eccentricitySquared = ellipsoid.getEccentricitySquared();
        const double sinLat = std::sin(latitude * kDegToRad);
        const double w = 1.0 - eccentricitySquared * sinLat * sinLat;
        return ellipsoid.semiMajorAxis * (1.0 - eccentricitySquared) / (w * std::sqrt(w));
    }

    void calculateEnuAxes(double longitude, double latitude, float3& east, float3& north, float3& up)
    {
        const double lon = longitude * kDegToRad;
        const double lat = latitude * kDegToRad;
        const double sinLon = std::sin(lon);
        const double cosLon = std::cos(lon);
        const double sinLat = std::sin(lat);
        const double cosLat = std::cos(lat);

        east = float3(double3(-sinLon, cosLon, 0.0));
        north = float3(double3(-sinLat * cosLon, -sinLat * sinLon, cosLat));
        up = float3(double3(cosLat * cosLon, cosLat * sinLon, sinLat));
    }

    EnuCoordSystem makeEnuCoordSystem(const Ellipsoid& ellipsoid, const GeoCoord& origin)
    {
        EnuCoordSystem system;
        system.origin = geoToEcef(ellipsoid, origin);
        calculateEnuAxes(origin.longitude, origin.latitude, system.east, system.north, system.up);
        return system;
    }

    double3 ecefToEnu(const EnuCoordSystem& system, const double3& ecefPoint)
    {
        const double3 offset = ecefPoint - system.origin;
        return double3(
            glm::dot(double3(system.east), offset),
            glm::dot(double3(system.north), offset),
            glm::dot(double3(system.up), offset)
        );
    }

    double3 enuToEcef(const EnuCoordSystem& system, const double3& enuPoint)
    {
        return system.origin + double3(system.east) * enuPoint.x + double3(system.north) * enuPoint.y + double3(system.up) * enuPoint.z;
    }

    bool intersectRayEllipsoid(
        const Ellipsoid& ellipsoid,
        const double3& origin,
        const double3& direction,
        double height,
        double& distance)
    {
        // 两个半轴各加 height 只是等高面的近似
        const double a = ellipsoid.semiMajorAxis + height;
        const double b = ellipsoid.getSemiMinorAxis() + height;
        const double3 scaledOrigin(origin.x / a, origin.y / a, origin.z / b);
        const double3 scaledDirection(direction.x / a, direction.y / a, direction.z / b);

        const double qa = glm::dot(scaledDirection, scaledDirection);
        const double qb = glm::dot(scaledOrigin, scaledDirection);
        const double qc = glm::dot(scaledOrigin, scaledOrigin) - 1.0;
        const double discriminant = qb * qb - qa * qc;
        if (qc <= 0.0 || qb >= 0.0 || discriminant < 0.0)
            return false;

        distance = (-qb - std::sqrt(discriminant)) / qa;
        return true;
    }

    double normalizeLongitude(double longitude)
    {
        return std::remainder(longitude, 360.0);
    }

    double clampLatitude(double latitude)
    {
        return std::clamp(latitude, -90.0, 90.0);
    }
}
