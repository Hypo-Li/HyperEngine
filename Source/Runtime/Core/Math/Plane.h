#pragma once
#include "Vector.h"

namespace hyp
{
    template <typename T>
    class TPlane
    {
    public:
        TPlane() = default;
        TPlane(const TVector3<T>& normal, T distance) : mNormal(normal), mDistance(distance)
        {
        }

        const TVector3<T>& getNormal() const noexcept
        {
            return mNormal;
        }

        T getDistance() const noexcept
        {
            return mDistance;
        }

    private:
        TVector3<T> mNormal;
        T mDistance;
    };

    using Planef = TPlane<float>;
    using Planed = TPlane<double>;
}
