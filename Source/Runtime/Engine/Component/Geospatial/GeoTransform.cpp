#include "GeoTransform.h"
#include "../../Framework/Entity.h"
#include "../../Framework/Scene.h"

#include <Core/Common/LogSystem.h>

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

#include <cmath>

namespace hyp
{
    REGISTER_CLASS(GeoTransform)

    namespace
    {
        Quaternion makeEnuRotation(const GeoCoord& geoCoord)
        {
            float3 east;
            float3 north;
            float3 up;
            calculateEnuAxes(geoCoord.longitude, geoCoord.latitude, east, north, up);
            return glm::quat_cast(float3x3(east, north, up));
        }
    }

    void GeoTransform::onRegister()
    {
        Transform& transform = getEntity()->getTransform();
        getScene()->registerTransformListener(&transform, this);
        mChangeVersion = transform.getChangeVersion();
        refreshFromTransform();
    }

    void GeoTransform::onUnregister()
    {
        getScene()->unregisterTransformListener(&getEntity()->getTransform(), this);
    }

    void GeoTransform::onTransformUpdate(const Transform& transform)
    {
        if (transform.getChangeVersion() != mChangeVersion)
            refreshFromTransform();
    }

    void GeoTransform::setCoordSystem(const GeoCoordSystem& coordSystem)
    {
        if (!coordSystem.isValid())
        {
            LOG_WARN("GeoTransform: ignoring an invalid coordinate system");
            return;
        }

        mCoordSystem = coordSystem;
        mCoordSystem.rotation = glm::normalize(mCoordSystem.rotation);
        if (getState() == State::Registered)
            refreshFromTransform();
    }

    GeoCoord GeoTransform::getGeoCoord() const
    {
        return mGeoCoord;
    }

    void GeoTransform::setGeoCoord(const GeoCoord& geoCoord)
    {
        if (!std::isfinite(geoCoord.longitude) || !std::isfinite(geoCoord.latitude) || !std::isfinite(geoCoord.height))
        {
            LOG_WARN("GeoTransform: ignoring a non-finite geographic coordinate");
            return;
        }

        const GeoCoord normalized{ normalizeLongitude(geoCoord.longitude), clampLatitude(geoCoord.latitude), geoCoord.height };

        if (getState() != State::Registered)
        {
            mGeoCoord = normalized;
            return;
        }
        applyToTransform(normalized, getEnuRotation());
    }

    Quaternion GeoTransform::getEnuRotation() const
    {
        return Transform::eulerAnglesZXYToQuaternion(mEnuRotationEuler);
    }

    void GeoTransform::setEnuRotation(Quaternion enuRotation)
    {
        enuRotation = glm::normalize(enuRotation);

        if (getState() != State::Registered)
        {
            mEnuRotationEuler = Transform::quaternionToEulerAnglesZXY(enuRotation);
            return;
        }
        applyToTransform(mGeoCoord, enuRotation);
    }

    float3 GeoTransform::getEnuRotationEuler() const
    {
        return mEnuRotationEuler;
    }

    void GeoTransform::setEnuRotationEuler(float3 eulerAngles)
    {
        setEnuRotation(Transform::eulerAnglesZXYToQuaternion(eulerAngles));
        mEnuRotationEuler = eulerAngles;
    }

    void GeoTransform::refreshFromTransform()
    {
        const double4x4 ecefToWorld = mCoordSystem.makeEcefToWorld();
        const Transform& transform = getEntity()->getTransform();

        const double3 ecef = double3(glm::inverse(ecefToWorld) * double4(transform.getWorldPosition(), 1.0));
        mGeoCoord = ecefToGeo(mCoordSystem.ellipsoid, ecef);

        const Quaternion enuFrame = mCoordSystem.rotation * makeEnuRotation(mGeoCoord);
        const Quaternion enuRotation = glm::normalize(glm::inverse(enuFrame) * transform.getWorldRotation());
        mEnuRotationEuler = Transform::quaternionToEulerAnglesZXY(enuRotation);
    }

    void GeoTransform::applyToTransform(const GeoCoord& geoCoord, Quaternion enuRotation)
    {
        const double3 ecef = geoToEcef(mCoordSystem.ellipsoid, geoCoord);
        const double3 worldPosition = double3(mCoordSystem.makeEcefToWorld() * double4(ecef, 1.0));
        const Quaternion worldRotation = glm::normalize(mCoordSystem.rotation * makeEnuRotation(geoCoord) * enuRotation);

        Transform& transform = getEntity()->getTransform();
        transform.setWorldTransform(worldPosition, worldRotation, transform.getWorldScale());
        mChangeVersion = transform.getChangeVersion();

        mGeoCoord = geoCoord;
        mEnuRotationEuler = Transform::quaternionToEulerAnglesZXY(enuRotation);
    }

    template <> Type* Reflection::createType<GeoTransform>()
    {
        auto c = new TClass<GeoTransform, Component>("GeoTransform");
        c->setDisplayName("Geo Transform");
        c->addProperty("Coord System", &GeoTransform::mCoordSystem)
            ->setCustomSetter(&GeoTransform::setCoordSystem)
            ->addAttribute(attr::Tooltip("The geographic coordinate system: ellipsoid and where its ECEF frame sits in the world. Defaults to WGS84 with world space equal to ECEF"));
        c->addProperty("Geo Coord", &GeoTransform::mGeoCoord)
            ->setCustomSetter(&GeoTransform::setGeoCoord)
            ->addAttribute(attr::Tooltip("Longitude and latitude in degrees, height above the ellipsoid in meters"));
        c->addProperty("Enu Rotation", &GeoTransform::mEnuRotationEuler)
            ->setCustomSetter(&GeoTransform::setEnuRotationEuler)
            ->addAttribute(attr::Range(-1.0e9f, 1.0e9f, 0.1f))
            ->addAttribute(attr::Tooltip("Rotation relative to the local East-North-Up frame, in degrees"));
        return c;
    }
}
