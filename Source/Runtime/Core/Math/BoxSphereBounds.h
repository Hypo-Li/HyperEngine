#pragma once
#include <Core/Common/Api.h>

#include "Box.h"
#include "Sphere.h"

#include <cmath>
#include <limits>

namespace hyp
{
    // The box and sphere share a center and bound the same geometry; neither
    // necessarily contains the other.
    template <typename T>
    class TBoxSphereBounds
    {
        friend class Reflection;
    public:
        using Vector3 = TVector3<T>;

        // A negative radius denotes empty bounds; zero denotes a point.
        TBoxSphereBounds() noexcept :
            mCenter(static_cast<T>(0)),
            mBoxExtent(static_cast<T>(0)),
            mSphereRadius(static_cast<T>(-1))
        {
        }

        TBoxSphereBounds(const Vector3& center, const Vector3& boxExtent, T sphereRadius) noexcept :
            mCenter(center),
            mBoxExtent(boxExtent),
            mSphereRadius(sphereRadius)
        {
        }

        explicit TBoxSphereBounds(const TBox<T>& box) noexcept : TBoxSphereBounds()
        {
            if (box.getMin().x > box.getMax().x ||
                box.getMin().y > box.getMax().y ||
                box.getMin().z > box.getMax().z)
                return;

            mCenter = box.getCenter();
            mBoxExtent = glm::max(mCenter - box.getMin(), box.getMax() - mCenter);
            for (int i = 0; i < 3; ++i)
                mBoxExtent[i] = std::nextafter(mBoxExtent[i], std::numeric_limits<T>::infinity());
            mSphereRadius = std::nextafter(Math::length(mBoxExtent), std::numeric_limits<T>::infinity());
        }

        template <typename U>
        explicit TBoxSphereBounds(const TBoxSphereBounds<U>& other) noexcept :
            mCenter(other.getCenter()),
            mBoxExtent(other.getBoxExtent()),
            mSphereRadius(static_cast<T>(other.getSphereRadius()))
        {
        }

        const Vector3& getCenter() const noexcept
        {
            return mCenter;
        }

        const Vector3& getBoxExtent() const noexcept
        {
            return mBoxExtent;
        }

        T getSphereRadius() const noexcept
        {
            return mSphereRadius;
        }

        TBox<T> getBox() const noexcept
        {
            if (mSphereRadius < static_cast<T>(0))
                return TBox<T>();
            return TBox<T>(mCenter - mBoxExtent, mCenter + mBoxExtent);
        }

        TSphere<T> getSphere() const noexcept
        {
            return TSphere<T>(mCenter, mSphereRadius);
        }

        bool operator==(const TBoxSphereBounds& other) const noexcept
        {
            return mCenter == other.mCenter && mBoxExtent == other.mBoxExtent && mSphereRadius == other.mSphereRadius;
        }

        TBoxSphereBounds transformBy(const TMatrix4<T>& matrix) const noexcept
        {
            if (mSphereRadius < static_cast<T>(0))
                return {};

            Vector3 center = Vector3(matrix * TVector4<T>(mCenter, static_cast<T>(1)));
            Vector3 extent(static_cast<T>(0));
            T maxRowSum = 0;
            T maxColumnSum = 0;
            for (int i = 0; i < 3; ++i)
            {
                T rowSum = 0;
                T columnSum = 0;
                for (int j = 0; j < 3; ++j)
                {
                    extent[j] += std::abs(matrix[i][j]) * mBoxExtent[i];
                    columnSum += std::abs(matrix[i][j]);
                    rowSum += std::abs(matrix[j][i]);
                }
                maxColumnSum = std::max(maxColumnSum, columnSum);
                maxRowSum = std::max(maxRowSum, rowSum);
            }
            // sqrt(||A||_1 * ||A||_inf) bounds the maximum stretch even under shear.
            T radius = mSphereRadius * std::sqrt(maxRowSum * maxColumnSum);
            return TBoxSphereBounds(center, extent, std::min(radius, Math::length(extent)));
        }

    private:
        Vector3 mCenter;
        Vector3 mBoxExtent;
        T mSphereRadius;
    };

    using BoxSphereBoundsf = TBoxSphereBounds<float>;
    using BoxSphereBoundsd = TBoxSphereBounds<double>;
    template <> HYP_API Type* Reflection::createType<BoxSphereBoundsf>();
    template <> HYP_API Type* Reflection::createType<BoxSphereBoundsd>();
}
