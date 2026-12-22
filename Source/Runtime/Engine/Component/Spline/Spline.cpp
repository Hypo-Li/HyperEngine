#include "Spline.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace hyp
{
    REGISTER_CLASS(Spline)

    namespace
    {
        constexpr float kMinDirectionLengthSquared = 1.0e-8f;

        int32_t getSegmentCount(const InterpCurveFloat3& position)
        {
            const int32_t pointCount = position.getPointCount();
            return position.isLooped ? pointCount : std::max(0, pointCount - 1);
        }

        // 埃尔米特段 |dP/dt| 的数值积分(5 点 Legendre-Gauss), 线性段和常量段走特例
        float computeSegmentLength(const InterpCurveFloat3& position, int32_t index, float param)
        {
            struct LegendreGaussCoefficient
            {
                float abscissa;
                float weight;
            };
            static constexpr LegendreGaussCoefficient kCoefficients[] = {
                { 0.0f, 0.5688889f },
                { -0.5384693f, 0.47862867f },
                { 0.5384693f, 0.47862867f },
                { -0.90617985f, 0.23692688f },
                { 0.90617985f, 0.23692688f },
            };

            const int32_t lastPoint = position.getPointCount() - 1;
            assert(index >= 0 && ((position.isLooped && index <= lastPoint) || (!position.isLooped && index < lastPoint)));
            assert(param >= 0.0f && param <= 1.0f);

            const InterpCurvePoint<float3>& startPoint = position.points[index];
            const InterpCurvePoint<float3>& endPoint = position.points[index == lastPoint ? 0 : index + 1];

            const float3& p0 = startPoint.outVal;
            const float3& t0 = startPoint.leaveTangent;
            const float3& p1 = endPoint.outVal;
            const float3& t1 = endPoint.arriveTangent;

            if (startPoint.interpMode == InterpCurveMode::Linear)
                return glm::length(p1 - p0) * param;

            if (startPoint.interpMode == InterpCurveMode::Constant)
                return param == 1.0f ? glm::length(p1 - p0) : 0.0f;

            const float3 coeff1 = ((p0 - p1) * 2.0f + t0 + t1) * 3.0f;
            const float3 coeff2 = (p1 - p0) * 6.0f - t0 * 4.0f - t1 * 2.0f;
            const float3 coeff3 = t0;

            const float halfParam = param * 0.5f;

            float length = 0.0f;
            for (const LegendreGaussCoefficient& coefficient : kCoefficients)
            {
                const float alpha = halfParam * (1.0f + coefficient.abscissa);
                const float3 derivative = (coeff1 * alpha + coeff2) * alpha + coeff3;
                length += glm::length(derivative) * coefficient.weight;
            }
            length *= halfParam;

            return length;
        }

        // 输入是累计弧长, 输出是输入键; 每段按 stepsPerSegment 等分参数采样
        InterpCurveFloat buildReparamTable(const InterpCurveFloat3& position, int32_t stepsPerSegment)
        {
            const int32_t segmentCount = getSegmentCount(position);

            InterpCurveFloat table;
            table.points.reserve(static_cast<size_t>(segmentCount) * stepsPerSegment + 1);

            float accumulatedLength = 0.0f;
            for (int32_t segmentIndex = 0; segmentIndex < segmentCount; ++segmentIndex)
            {
                for (int32_t step = 0; step < stepsPerSegment; ++step)
                {
                    const float param = static_cast<float>(step) / stepsPerSegment;
                    const float segmentLength = step == 0 ? 0.0f : computeSegmentLength(position, segmentIndex, param);
                    table.points.emplace_back(segmentLength + accumulatedLength, segmentIndex + param, 0.0f, 0.0f, InterpCurveMode::Linear);
                }
                accumulatedLength += computeSegmentLength(position, segmentIndex, 1.0f);
            }
            table.points.emplace_back(accumulatedLength, static_cast<float>(segmentCount), 0.0f, 0.0f, InterpCurveMode::Linear);

            return table;
        }

        float getTotalLength(const InterpCurveFloat& reparamTable)
        {
            return reparamTable.points.empty() ? 0.0f : reparamTable.points.back().inVal;
        }

        float computeDistanceAtKey(const InterpCurveFloat3& position, const InterpCurveFloat& reparamTable, int32_t stepsPerSegment, float key)
        {
            const int32_t segmentCount = getSegmentCount(position);

            if (key >= 0.0f && key < static_cast<float>(segmentCount))
            {
                const int32_t pointIndex = static_cast<int32_t>(std::floor(key));
                const float fraction = key - static_cast<float>(pointIndex);
                return reparamTable.points[static_cast<size_t>(pointIndex) * stepsPerSegment].inVal + computeSegmentLength(position, pointIndex, fraction);
            }

            return key >= static_cast<float>(segmentCount) ? getTotalLength(reparamTable) : 0.0f;
        }

        float computeKeyAtDistance(const InterpCurveFloat& reparamTable, int32_t pointCount, float distance)
        {
            if (pointCount < 2)
                return 0.0f;
            return reparamTable.evaluate(distance, 0.0f);
        }

        float3 computeDirection(const InterpCurveFloat3& position, float key)
        {
            const float3 direction = position.evaluateDerivative(key, float3(0.0f));
            const float lengthSquared = glm::dot(direction, direction);
            return lengthSquared >= kMinDirectionLengthSquared ? direction / std::sqrt(lengthSquared) : float3(0.0f, 1.0f, 0.0f);
        }

        // 列向量依次是右向、前向(+Y)、上向, 前向与 up 平行时换一个参考轴
        Quaternion makeFrame(const float3& forward, const float3& up)
        {
            float3 right = glm::cross(forward, up);
            if (glm::dot(right, right) < kMinDirectionLengthSquared)
            {
                const float3 fallbackUp = std::abs(forward.z) < 0.9f ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
                right = glm::cross(forward, fallbackUp);
            }
            right = glm::normalize(right);
            const float3 trueUp = glm::cross(right, forward);
            return glm::normalize(glm::quat_cast(glm::mat3(right, forward, trueUp)));
        }

        Quaternion computeRotation(const InterpCurveFloat3& position, const InterpCurveQuaternion& rotation, const float3& defaultUp, float key)
        {
            const Quaternion rolled = glm::normalize(rotation.evaluate(key, Quaternion(1.0f, 0.0f, 0.0f, 0.0f)));
            return makeFrame(computeDirection(position, key), rolled * defaultUp);
        }

        SplineBakedData bakeSpline(
            const InterpCurveFloat3& position,
            const InterpCurveQuaternion& rotation,
            const InterpCurveFloat3& scale,
            const float3& defaultUp,
            const InterpCurveFloat& reparamTable,
            int32_t stepsPerSegment,
            int32_t samplesPerSegment)
        {
            SplineBakedData baked;
            baked.totalLength = getTotalLength(reparamTable);

            const int32_t segmentCount = getSegmentCount(position);
            const int32_t sampleCount = std::max(2, samplesPerSegment);

            baked.segments.reserve(segmentCount);
            baked.samples.reserve(static_cast<size_t>(segmentCount) * sampleCount);

            for (int32_t segmentIndex = 0; segmentIndex < segmentCount; ++segmentIndex)
            {
                const float startDistance = reparamTable.points[static_cast<size_t>(segmentIndex) * stepsPerSegment].inVal;
                const float endDistance = reparamTable.points[static_cast<size_t>(segmentIndex + 1) * stepsPerSegment].inVal;
                const float length = endDistance - startDistance;

                baked.segments.push_back({ startDistance, length, static_cast<uint32_t>(baked.samples.size()), static_cast<uint32_t>(sampleCount) });

                for (int32_t sampleIndex = 0; sampleIndex < sampleCount; ++sampleIndex)
                {
                    const float distance = startDistance + length * static_cast<float>(sampleIndex) / static_cast<float>(sampleCount - 1);
                    float key;
                    if (sampleIndex == 0)
                        key = static_cast<float>(segmentIndex);
                    else if (sampleIndex == sampleCount - 1)
                        key = static_cast<float>(segmentIndex + 1);
                    else
                        key = reparamTable.evaluate(distance, 0.0f);

                    const float3 sectionScale = scale.evaluate(key, float3(1.0f));

                    SplineBakedSample sample;
                    sample.position = position.evaluate(key);
                    sample.distance = distance;
                    sample.rotation = computeRotation(position, rotation, defaultUp, key);
                    sample.sectionScale = float2(sectionScale.x, sectionScale.z);
                    baked.samples.push_back(sample);
                }
            }

            return baked;
        }
    }

    Spline::~Spline() noexcept
    {
    }

    void Spline::onRegister()
    {
        updateSpline();
        notifyChanged();
    }

    int32_t Spline::addPoint(const float3& position)
    {
        const int32_t index = getPointCount();
        insertPoint(index, position);
        return index;
    }

    void Spline::insertPoint(int32_t index, const float3& position)
    {
        assert(index >= 0 && index <= getPointCount());

        InterpCurvePoint<float3> positionPoint(static_cast<float>(index), position);
        positionPoint.interpMode = InterpCurveMode::Curve_Auto;
        mPositionCurve.points.insert(mPositionCurve.points.begin() + index, positionPoint);

        InterpCurvePoint<Quaternion> rotationPoint(static_cast<float>(index), Quaternion(1.0f, 0.0f, 0.0f, 0.0f));
        rotationPoint.interpMode = InterpCurveMode::Curve_Auto;
        mRotationCurve.points.insert(mRotationCurve.points.begin() + index, rotationPoint);

        InterpCurvePoint<float3> scalePoint(static_cast<float>(index), float3(1.0f));
        scalePoint.interpMode = InterpCurveMode::Curve_Auto;
        mScaleCurve.points.insert(mScaleCurve.points.begin() + index, scalePoint);

        for (int32_t i = index + 1; i < getPointCount(); ++i)
        {
            mPositionCurve.points[i].inVal = static_cast<float>(i);
            mRotationCurve.points[i].inVal = static_cast<float>(i);
            mScaleCurve.points[i].inVal = static_cast<float>(i);
        }

        updateSpline();
        notifyChanged();
    }

    void Spline::removePoint(int32_t index)
    {
        assert(index >= 0 && index < getPointCount());

        mPositionCurve.points.erase(mPositionCurve.points.begin() + index);
        mRotationCurve.points.erase(mRotationCurve.points.begin() + index);
        mScaleCurve.points.erase(mScaleCurve.points.begin() + index);

        for (int32_t i = index; i < getPointCount(); ++i)
        {
            mPositionCurve.points[i].inVal = static_cast<float>(i);
            mRotationCurve.points[i].inVal = static_cast<float>(i);
            mScaleCurve.points[i].inVal = static_cast<float>(i);
        }

        updateSpline();
        notifyChanged();
    }

    void Spline::clearPoints()
    {
        mPositionCurve.reset();
        mRotationCurve.reset();
        mScaleCurve.reset();

        updateSpline();
        notifyChanged();
    }

    const float3& Spline::getPointPosition(int32_t index) const
    {
        assert(index >= 0 && index < getPointCount());
        return mPositionCurve.points[index].outVal;
    }

    void Spline::setPointPosition(int32_t index, const float3& position)
    {
        assert(index >= 0 && index < getPointCount());
        mPositionCurve.points[index].outVal = position;

        updateSpline();
        notifyChanged();
    }

    const Quaternion& Spline::getPointRotation(int32_t index) const
    {
        assert(index >= 0 && index < getPointCount());
        return mRotationCurve.points[index].outVal;
    }

    void Spline::setPointRotation(int32_t index, const Quaternion& rotation)
    {
        assert(index >= 0 && index < getPointCount());
        mRotationCurve.points[index].outVal = glm::normalize(rotation);

        updateSpline();
        notifyChanged();
    }

    const float3& Spline::getPointScale(int32_t index) const
    {
        assert(index >= 0 && index < getPointCount());
        return mScaleCurve.points[index].outVal;
    }

    void Spline::setPointScale(int32_t index, const float3& scale)
    {
        assert(index >= 0 && index < getPointCount());
        mScaleCurve.points[index].outVal = scale;

        updateSpline();
        notifyChanged();
    }

    InterpCurveMode Spline::getPointMode(int32_t index) const
    {
        assert(index >= 0 && index < getPointCount());
        return mPositionCurve.points[index].interpMode;
    }

    void Spline::setPointMode(int32_t index, InterpCurveMode mode)
    {
        assert(index >= 0 && index < getPointCount());
        mPositionCurve.points[index].interpMode = mode;

        updateSpline();
        notifyChanged();
    }

    const float3& Spline::getPointArriveTangent(int32_t index) const
    {
        assert(index >= 0 && index < getPointCount());
        return mPositionCurve.points[index].arriveTangent;
    }

    const float3& Spline::getPointLeaveTangent(int32_t index) const
    {
        assert(index >= 0 && index < getPointCount());
        return mPositionCurve.points[index].leaveTangent;
    }

    void Spline::setPointTangents(int32_t index, const float3& arriveTangent, const float3& leaveTangent)
    {
        assert(index >= 0 && index < getPointCount());
        InterpCurvePoint<float3>& point = mPositionCurve.points[index];
        point.arriveTangent = arriveTangent;
        point.leaveTangent = leaveTangent;
        point.interpMode = arriveTangent == leaveTangent ? InterpCurveMode::Curve_User : InterpCurveMode::Curve_Break;

        updateSpline();
        notifyChanged();
    }

    void Spline::setClosed(bool closed)
    {
        if (mClosed == closed)
            return;
        mClosed = closed;

        updateSpline();
        notifyChanged();
    }

    void Spline::setDefaultUpVector(const float3& upVector)
    {
        if (mDefaultUpVector == upVector)
            return;
        mDefaultUpVector = upVector;

        updateSpline();
        notifyChanged();
    }

    void Spline::setReparamStepsPerSegment(int32_t steps)
    {
        steps = std::max(1, steps);
        if (mReparamStepsPerSegment == steps)
            return;
        mReparamStepsPerSegment = steps;

        updateSpline();
        notifyChanged();
    }

    void Spline::setBakeSamplesPerSegment(int32_t samples)
    {
        samples = std::max(2, samples);
        if (mBakeSamplesPerSegment == samples)
            return;
        mBakeSamplesPerSegment = samples;

        updateSpline();
        notifyChanged();
    }

    float Spline::getLength() const noexcept
    {
        return getTotalLength(mReparamTable);
    }

    float Spline::getKeyAtDistance(float distance) const
    {
        return computeKeyAtDistance(mReparamTable, getPointCount(), distance);
    }

    float Spline::getDistanceAtKey(float key) const
    {
        return computeDistanceAtKey(mPositionCurve, mReparamTable, mReparamStepsPerSegment, key);
    }

    float3 Spline::getPositionAtKey(float key) const
    {
        return mPositionCurve.evaluate(key, float3(0.0f));
    }

    float3 Spline::getPositionAtDistance(float distance) const
    {
        return getPositionAtKey(getKeyAtDistance(distance));
    }

    float3 Spline::getDirectionAtKey(float key) const
    {
        return computeDirection(mPositionCurve, key);
    }

    float3 Spline::getDirectionAtDistance(float distance) const
    {
        return getDirectionAtKey(getKeyAtDistance(distance));
    }

    Quaternion Spline::getRotationAtKey(float key) const
    {
        return computeRotation(mPositionCurve, mRotationCurve, mDefaultUpVector, key);
    }

    Quaternion Spline::getRotationAtDistance(float distance) const
    {
        return getRotationAtKey(getKeyAtDistance(distance));
    }

    float3 Spline::getScaleAtKey(float key) const
    {
        return mScaleCurve.evaluate(key, float3(1.0f));
    }

    float3 Spline::getScaleAtDistance(float distance) const
    {
        return getScaleAtKey(getKeyAtDistance(distance));
    }

    void Spline::addListener(ISplineListener* listener)
    {
        mListeners.push_back(listener);
    }

    void Spline::removeListener(ISplineListener* listener)
    {
        std::erase(mListeners, listener);
    }

    void Spline::updateSpline()
    {
        assert(mRotationCurve.getPointCount() == getPointCount() && mScaleCurve.getPointCount() == getPointCount());

        mReparamStepsPerSegment = std::max(1, mReparamStepsPerSegment);
        mBakeSamplesPerSegment = std::max(2, mBakeSamplesPerSegment);

        if (mClosed && getPointCount() > 0)
        {
            const float loopKey = mPositionCurve.points.back().inVal + 1.0f;
            mPositionCurve.setLoopKey(loopKey);
            mRotationCurve.setLoopKey(loopKey);
            mScaleCurve.setLoopKey(loopKey);
        }
        else
        {
            mPositionCurve.clearLoopKey();
            mRotationCurve.clearLoopKey();
            mScaleCurve.clearLoopKey();
        }

        mPositionCurve.recalcTangents();
        mRotationCurve.recalcTangents();
        mScaleCurve.recalcTangents();

        mReparamTable = buildReparamTable(mPositionCurve, mReparamStepsPerSegment);
        mBakedData = bakeSpline(mPositionCurve, mRotationCurve, mScaleCurve, mDefaultUpVector, mReparamTable, mReparamStepsPerSegment, mBakeSamplesPerSegment);
    }

    void Spline::notifyChanged()
    {
        for (ISplineListener* listener : mListeners)
            listener->onSplineChanged();
    }

    template <> Type* Reflection::createType<Spline>()
    {
        auto c = new TClass<Spline, Component>("Spline");
        c->setDisplayName("Spline");
        c->addProperty("Position Curve", &Spline::mPositionCurve);
        c->addProperty("Rotation Curve", &Spline::mRotationCurve);
        c->addProperty("Scale Curve", &Spline::mScaleCurve);
        c->addProperty("Closed", &Spline::mClosed);
        c->addProperty("Default Up Vector", &Spline::mDefaultUpVector);
        c->addProperty("Reparam Steps Per Segment", &Spline::mReparamStepsPerSegment);
        c->addProperty("Bake Samples Per Segment", &Spline::mBakeSamplesPerSegment);
        return c;
    }
}
