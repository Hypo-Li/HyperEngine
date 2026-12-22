#pragma once
#include <Core/Common/Api.h>
#include "../../Framework/Component.h"

#include <Core/Math/InterpCurve.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector.h>
#include <Renderer/SplineManager.h>

#include <cstdint>
#include <vector>

namespace hyp
{
    class ISplineListener
    {
    public:
        virtual void onSplineChanged() = 0;

    protected:
        ~ISplineListener() = default;
    };

    // 控制点的输入键恒等于它的下标; 所有查询都在组件局部空间, 长度也是局部空间的长度。
    // 标架: 局部 +Y 对齐样条切线, +Z 尽量对齐旋转曲线给出的 up, +X 为右向。
    class HYP_API Spline : public Component
    {
        REFLECT_CLASS(Spline)
    public:
        Spline() = default;

        ~Spline() noexcept;

        void onRegister() override;

        int32_t getPointCount() const noexcept
        {
            return mPositionCurve.getPointCount();
        }

        // 追加在末尾, 返回新点的下标
        int32_t addPoint(const float3& position);

        void insertPoint(int32_t index, const float3& position);

        void removePoint(int32_t index);

        void clearPoints();

        const float3& getPointPosition(int32_t index) const;

        void setPointPosition(int32_t index, const float3& position);

        const Quaternion& getPointRotation(int32_t index) const;

        void setPointRotation(int32_t index, const Quaternion& rotation);

        const float3& getPointScale(int32_t index) const;

        void setPointScale(int32_t index, const float3& scale);

        InterpCurveMode getPointMode(int32_t index) const;

        void setPointMode(int32_t index, InterpCurveMode mode);

        const float3& getPointArriveTangent(int32_t index) const;

        const float3& getPointLeaveTangent(int32_t index) const;

        // 进出切线相同时模式变成 Curve_User, 不同时变成 Curve_Break
        void setPointTangents(int32_t index, const float3& arriveTangent, const float3& leaveTangent);

        bool isClosed() const noexcept
        {
            return mClosed;
        }

        void setClosed(bool closed);

        const float3& getDefaultUpVector() const noexcept
        {
            return mDefaultUpVector;
        }

        void setDefaultUpVector(const float3& upVector);

        int32_t getReparamStepsPerSegment() const noexcept
        {
            return mReparamStepsPerSegment;
        }

        void setReparamStepsPerSegment(int32_t steps);

        int32_t getBakeSamplesPerSegment() const noexcept
        {
            return mBakeSamplesPerSegment;
        }

        void setBakeSamplesPerSegment(int32_t samples);

        float getLength() const noexcept;

        float getKeyAtDistance(float distance) const;

        float getDistanceAtKey(float key) const;

        float3 getPositionAtKey(float key) const;

        float3 getPositionAtDistance(float distance) const;

        // 归一化的切线方向, 切线为零向量时返回 +Y
        float3 getDirectionAtKey(float key) const;

        float3 getDirectionAtDistance(float distance) const;

        Quaternion getRotationAtKey(float key) const;

        Quaternion getRotationAtDistance(float distance) const;

        float3 getScaleAtKey(float key) const;

        float3 getScaleAtDistance(float distance) const;

        const SplineBakedData& getBakedData() const noexcept
        {
            return mBakedData;
        }

        void addListener(ISplineListener* listener);

        void removeListener(ISplineListener* listener);

    private:
        void updateSpline();

        void notifyChanged();

    private:
        InterpCurveFloat3 mPositionCurve;
        InterpCurveQuaternion mRotationCurve;
        InterpCurveFloat3 mScaleCurve;
        bool mClosed = false;
        float3 mDefaultUpVector = float3(0.0f, 0.0f, 1.0f);
        int32_t mReparamStepsPerSegment = 10;
        int32_t mBakeSamplesPerSegment = 16;

        InterpCurveFloat mReparamTable;
        SplineBakedData mBakedData;
        std::vector<ISplineListener*> mListeners;
    };

    template <> HYP_API Type* Reflection::createType<Spline>();
}
