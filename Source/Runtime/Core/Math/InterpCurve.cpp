#include "InterpCurve.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace hyp
{
    namespace
    {
        constexpr float kInterpKindaSmallNumber = 1.0e-4f;
        constexpr float kInterpSmallNumber = 1.0e-8f;

        template <typename T>
        struct ScalarOf
        {
            using Type = T;
        };

        template <glm::length_t L, typename S, glm::qualifier Q>
        struct ScalarOf<glm::vec<L, S, Q>>
        {
            using Type = S;
        };

        template <typename S, glm::qualifier Q>
        struct ScalarOf<glm::qua<S, Q>>
        {
            using Type = S;
        };

        float quatDot(const Quaternion& a, const Quaternion& b)
        {
            return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
        }

        Quaternion normalizedQuat(const Quaternion& q)
        {
            const float squareSum = quatDot(q, q);
            if (squareSum >= kInterpSmallNumber)
                return q * (1.0f / std::sqrt(squareSum));
            return Quaternion(1.0f, 0.0f, 0.0f, 0.0f);
        }

        Quaternion slerpNotNormalized(const Quaternion& q1, const Quaternion& q2, float alpha)
        {
            float rawCosom = quatDot(q1, q2);

            const float sign = rawCosom >= 0.0f ? 1.0f : -1.0f;
            rawCosom *= sign;

            float scale0 = 1.0f - alpha;
            float scale1 = alpha * sign;

            if (rawCosom < 0.9999f)
            {
                const float omega = std::acos(rawCosom);
                const float invSin = 1.0f / std::sin(omega);
                scale0 = std::sin(scale0 * omega) * invSin;
                scale1 = std::sin(scale1 * omega) * invSin;
            }

            return Quaternion(
                scale0 * q1.w + scale1 * q2.w,
                scale0 * q1.x + scale1 * q2.x,
                scale0 * q1.y + scale1 * q2.y,
                scale0 * q1.z + scale1 * q2.z);
        }

        Quaternion slerpFullPathNotNormalized(const Quaternion& q1, const Quaternion& q2, float alpha)
        {
            const float cosAngle = std::clamp(quatDot(q1, q2), -1.0f, 1.0f);
            const float angle = std::acos(cosAngle);

            if (std::abs(angle) < kInterpKindaSmallNumber)
                return q1;

            const float invSinAngle = 1.0f / std::sin(angle);
            const float scale0 = std::sin((1.0f - alpha) * angle) * invSinAngle;
            const float scale1 = std::sin(alpha * angle) * invSinAngle;

            return q1 * scale0 + q2 * scale1;
        }

        Quaternion slerp(const Quaternion& q1, const Quaternion& q2, float alpha)
        {
            return normalizedQuat(slerpNotNormalized(q1, q2, alpha));
        }

        Quaternion slerpFullPath(const Quaternion& q1, const Quaternion& q2, float alpha)
        {
            return normalizedQuat(slerpFullPathNotNormalized(q1, q2, alpha));
        }

        Quaternion squad(const Quaternion& q1, const Quaternion& tangent1, const Quaternion& q2, const Quaternion& tangent2, float alpha)
        {
            const Quaternion a = slerpNotNormalized(q1, q2, alpha);
            const Quaternion b = slerpFullPathNotNormalized(tangent1, tangent2, alpha);
            return slerpFullPath(a, b, 2.0f * alpha * (1.0f - alpha));
        }

        Quaternion quatLog(const Quaternion& q)
        {
            Quaternion result(0.0f, q.x, q.y, q.z);

            if (std::abs(q.w) < 1.0f)
            {
                const float angle = std::acos(q.w);
                const float sinAngle = std::sin(angle);

                if (std::abs(sinAngle) >= kInterpSmallNumber)
                {
                    const float scale = angle / sinAngle;
                    result.x = scale * q.x;
                    result.y = scale * q.y;
                    result.z = scale * q.z;
                }
            }

            return result;
        }

        Quaternion quatExp(const Quaternion& q)
        {
            const float angle = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
            const float sinAngle = std::sin(angle);

            Quaternion result(std::cos(angle), q.x, q.y, q.z);

            if (std::abs(sinAngle) >= kInterpSmallNumber)
            {
                const float scale = sinAngle / angle;
                result.x = scale * q.x;
                result.y = scale * q.y;
                result.z = scale * q.z;
            }

            return result;
        }

        void calcTangents(const Quaternion& prev, const Quaternion& cur, const Quaternion& next, Quaternion& outTangent)
        {
            const Quaternion invCur = glm::conjugate(cur);
            const Quaternion part1 = quatLog(invCur * prev);
            const Quaternion part2 = quatLog(invCur * next);

            const Quaternion preExp = (part1 + part2) * -0.5f;

            outTangent = cur * quatExp(preExp);
        }

        template <typename T>
        T lerp(const T& a, const T& b, float alpha)
        {
            using S = typename ScalarOf<T>::Type;
            return a + (b - a) * static_cast<S>(alpha);
        }

        Quaternion lerp(const Quaternion& a, const Quaternion& b, float alpha)
        {
            return slerp(a, b, alpha);
        }

        template <typename T, typename U>
        T cubicInterp(const T& p0, const T& t0, const T& p1, const T& t1, U alpha)
        {
            using S = typename ScalarOf<T>::Type;
            const S a = static_cast<S>(alpha);
            const S a2 = a * a;
            const S a3 = a2 * a;
            return p0 * (2 * a3 - 3 * a2 + 1) + t0 * (a3 - 2 * a2 + a) + t1 * (a3 - a2) + p1 * (-2 * a3 + 3 * a2);
        }

        Quaternion cubicInterp(const Quaternion& p0, const Quaternion& t0, const Quaternion& p1, const Quaternion& t1, float alpha)
        {
            return squad(p0, t0, p1, t1, alpha);
        }

        template <typename T, typename U>
        T cubicInterpDerivative(const T& p0, const T& t0, const T& p1, const T& t1, U alpha)
        {
            using S = typename ScalarOf<T>::Type;
            const S a = static_cast<S>(alpha);
            const T coeffA = p0 * S(6) + t0 * S(3) + t1 * S(3) - p1 * S(6);
            const T coeffB = p0 * S(-6) - t0 * S(4) - t1 * S(2) + p1 * S(6);
            const T coeffC = t0;
            return coeffA * (a * a) + coeffB * a + coeffC;
        }

        template <typename T, typename U>
        T cubicInterpSecondDerivative(const T& p0, const T& t0, const T& p1, const T& t1, U alpha)
        {
            using S = typename ScalarOf<T>::Type;
            const S a = static_cast<S>(alpha);
            const T coeffA = p0 * S(12) + t0 * S(6) + t1 * S(6) - p1 * S(12);
            const T coeffB = p0 * S(-6) - t0 * S(4) - t1 * S(2) + p1 * S(6);
            return coeffA * a + coeffB;
        }

        template <typename T>
        void autoCalcTangent(const T& prev, const T& cur, const T& next, float tension, T& outTangent)
        {
            using S = typename ScalarOf<T>::Type;
            outTangent = ((cur - prev) + (next - cur)) * static_cast<S>(1.0f - tension);
        }

        // 返回的是 Squad 需要的控制四元数, 不是切线
        void autoCalcTangent(const Quaternion& prev, const Quaternion& cur, const Quaternion& next, float, Quaternion& outTangent)
        {
            calcTangents(prev, cur, next, outTangent);
        }

        template <typename S>
        S clampTangent(S prevVal, float prevTime, S curVal, float curTime, S nextVal, float nextTime)
        {
            const S prevToNextTimeDiff = std::max(kInterpKindaSmallNumber, nextTime - prevTime);
            const S prevToCurTimeDiff = std::max(kInterpKindaSmallNumber, curTime - prevTime);
            const S curToNextTimeDiff = std::max(kInterpKindaSmallNumber, nextTime - curTime);

            const S prevToNextHeightDiff = nextVal - prevVal;
            const S prevToCurHeightDiff = curVal - prevVal;
            const S curToNextHeightDiff = nextVal - curVal;

            if ((prevToCurHeightDiff >= 0 && curToNextHeightDiff <= 0) || (prevToCurHeightDiff <= 0 && curToNextHeightDiff >= 0))
                return 0;

            constexpr S clampThreshold = S(0.333);

            const S curToNextTangent = curToNextHeightDiff / curToNextTimeDiff;
            const S prevToCurTangent = prevToCurHeightDiff / prevToCurTimeDiff;
            const S prevToNextTangent = prevToNextHeightDiff / prevToNextTimeDiff;

            S clampedTangent = prevToNextTangent;

            const S lowerClampThreshold = clampThreshold;
            const S upperClampThreshold = S(1) - clampThreshold;
            const S curHeightAlpha = prevToCurHeightDiff / prevToNextHeightDiff;

            const bool positiveSlope = prevToNextHeightDiff > 0;

            if (curHeightAlpha < lowerClampThreshold)
            {
                const S clampAlpha = S(1) - curHeightAlpha / clampThreshold;
                const S lowerClamp = prevToNextTangent + (prevToCurTangent - prevToNextTangent) * clampAlpha;
                clampedTangent = positiveSlope ? std::min(clampedTangent, lowerClamp) : std::max(clampedTangent, lowerClamp);
            }

            if (curHeightAlpha > upperClampThreshold)
            {
                const S clampAlpha = (curHeightAlpha - upperClampThreshold) / clampThreshold;
                const S upperClamp = prevToNextTangent + (curToNextTangent - prevToNextTangent) * clampAlpha;
                clampedTangent = positiveSlope ? std::min(clampedTangent, upperClamp) : std::max(clampedTangent, upperClamp);
            }

            return clampedTangent;
        }

        template <typename S>
        S computeClampableScalarTangent(float prevTime, S prev, float curTime, S cur, float nextTime, S next, float tension, bool wantClamping)
        {
            if (wantClamping)
                return static_cast<S>(1.0f - tension) * clampTangent<S>(prev, prevTime, cur, curTime, next, nextTime);

            const S tangent = static_cast<S>(1.0f - tension) * ((cur - prev) + (next - cur));
            return tangent / static_cast<S>(std::max(kInterpKindaSmallNumber, nextTime - prevTime));
        }

        // 夹紧只对标量和向量分量生效, 其它类型忽略 wantClamping
        template <typename T>
        void computeCurveTangent(float prevTime, const T& prev, float, const T& cur, float nextTime, const T& next, float tension, bool, T& outTangent)
        {
            using S = typename ScalarOf<T>::Type;
            autoCalcTangent(prev, cur, next, tension, outTangent);
            outTangent = outTangent / static_cast<S>(std::max(kInterpKindaSmallNumber, nextTime - prevTime));
        }

        void computeCurveTangent(float prevTime, const float& prev, float curTime, const float& cur, float nextTime, const float& next, float tension, bool wantClamping, float& outTangent)
        {
            outTangent = computeClampableScalarTangent<float>(prevTime, prev, curTime, cur, nextTime, next, tension, wantClamping);
        }

        template <glm::length_t L, typename S, glm::qualifier Q>
        void computeCurveTangent(float prevTime, const glm::vec<L, S, Q>& prev, float curTime, const glm::vec<L, S, Q>& cur, float nextTime, const glm::vec<L, S, Q>& next, float tension, bool wantClamping, glm::vec<L, S, Q>& outTangent)
        {
            for (glm::length_t i = 0; i < L; ++i)
                outTangent[i] = computeClampableScalarTangent<S>(prevTime, prev[i], curTime, cur[i], nextTime, next[i], tension, wantClamping);
        }

        template <typename S>
        void findBounds(S& outMin, S& outMax, S start, S startLeaveTangent, float startTime, S end, S endArriveTangent, float endTime, bool isCurve)
        {
            outMin = std::min(start, end);
            outMax = std::max(start, end);

            if (!isCurve)
                return;

            const S diff = static_cast<S>(endTime - startTime);
            startLeaveTangent *= diff;
            endArriveTangent *= diff;

            const S a = S(6) * start + S(3) * startLeaveTangent + S(3) * endArriveTangent - S(6) * end;
            const S b = S(-6) * start - S(4) * startLeaveTangent - S(2) * endArriveTangent + S(6) * end;
            const S c = startLeaveTangent;

            auto includeRoot = [&](S x)
            {
                const S t = static_cast<S>(startTime) + x * static_cast<S>(endTime - startTime);
                if (t > startTime && t < endTime)
                {
                    const S value = cubicInterp(start, startLeaveTangent, end, endArriveTangent, x);
                    outMin = std::min(outMin, value);
                    outMax = std::max(outMax, value);
                }
            };

            if (std::abs(a) <= kInterpSmallNumber)
            {
                if (std::abs(b) > kInterpSmallNumber)
                    includeRoot(-c / b);
            }
            else
            {
                const S discriminant = b * b - S(4) * a * c;
                if (discriminant >= 0)
                {
                    const S sqrtDiscriminant = std::sqrt(discriminant);
                    includeRoot((-b + sqrtDiscriminant) / (S(2) * a));
                    includeRoot((-b - sqrtDiscriminant) / (S(2) * a));
                }
            }
        }

        template <typename T>
        void findIntervalBounds(const InterpCurvePoint<T>&, const InterpCurvePoint<T>&, T&, T&)
        {
        }

        void findIntervalBounds(const InterpCurvePoint<float>& start, const InterpCurvePoint<float>& end, float& currentMin, float& currentMax)
        {
            float outMin, outMax;
            findBounds<float>(outMin, outMax, start.outVal, start.leaveTangent, start.inVal, end.outVal, end.arriveTangent, end.inVal, start.isCurveKey());
            currentMin = std::min(currentMin, outMin);
            currentMax = std::max(currentMax, outMax);
        }

        template <glm::length_t L, typename S, glm::qualifier Q>
        void findIntervalBounds(const InterpCurvePoint<glm::vec<L, S, Q>>& start, const InterpCurvePoint<glm::vec<L, S, Q>>& end, glm::vec<L, S, Q>& currentMin, glm::vec<L, S, Q>& currentMax)
        {
            for (glm::length_t i = 0; i < L; ++i)
            {
                S outMin, outMax;
                findBounds<S>(outMin, outMax, start.outVal[i], start.leaveTangent[i], start.inVal, end.outVal[i], end.arriveTangent[i], end.inVal, start.isCurveKey());
                currentMin[i] = std::min(currentMin[i], outMin);
                currentMax[i] = std::max(currentMax[i], outMax);
            }
        }
    }

    template <typename T>
    int32_t InterpCurve<T>::addPoint(float inVal, const T& outVal)
    {
        int32_t index = 0;
        while (index < getPointCount() && points[index].inVal < inVal)
            ++index;
        points.insert(points.begin() + index, InterpCurvePoint<T>(inVal, outVal));
        return index;
    }

    template <typename T>
    int32_t InterpCurve<T>::movePoint(int32_t pointIndex, float newInVal)
    {
        if (pointIndex < 0 || pointIndex >= getPointCount())
            return pointIndex;

        const InterpCurvePoint<T> oldPoint = points[pointIndex];
        points.erase(points.begin() + pointIndex);

        const int32_t newIndex = addPoint(newInVal, oldPoint.outVal);
        points[newIndex].interpMode = oldPoint.interpMode;
        points[newIndex].arriveTangent = oldPoint.arriveTangent;
        points[newIndex].leaveTangent = oldPoint.leaveTangent;
        return newIndex;
    }

    template <typename T>
    void InterpCurve<T>::setLoopKey(float loopKey)
    {
        if (points.empty())
        {
            isLooped = false;
            return;
        }

        const float lastInKey = points.back().inVal;
        if (loopKey > lastInKey)
        {
            isLooped = true;
            loopKeyOffset = loopKey - lastInKey;
        }
        else
        {
            isLooped = false;
        }
    }

    template <typename T>
    int32_t InterpCurve<T>::getPointIndexForInputValue(float inVal) const
    {
        const int32_t pointCount = getPointCount();
        assert(pointCount > 0);

        if (inVal < points[0].inVal)
            return -1;

        if (inVal >= points[pointCount - 1].inVal)
            return pointCount - 1;

        int32_t minIndex = 0;
        int32_t maxIndex = pointCount;

        while (maxIndex - minIndex > 1)
        {
            const int32_t midIndex = (minIndex + maxIndex) / 2;
            if (points[midIndex].inVal <= inVal)
                minIndex = midIndex;
            else
                maxIndex = midIndex;
        }

        return minIndex;
    }

    template <typename T>
    T InterpCurve<T>::evaluate(float inVal, const T& defaultValue) const
    {
        const int32_t pointCount = getPointCount();
        const int32_t lastPoint = pointCount - 1;

        if (pointCount == 0 || std::isnan(inVal))
            return defaultValue;

        const int32_t index = getPointIndexForInputValue(inVal);

        if (index == -1)
            return points[0].outVal;

        if (index == lastPoint)
        {
            if (!isLooped)
                return points[lastPoint].outVal;
            if (inVal >= points[lastPoint].inVal + loopKeyOffset)
                return points[0].outVal;
        }

        assert(index >= 0 && ((isLooped && index < pointCount) || (!isLooped && index < lastPoint)));
        const bool isLoopSegment = isLooped && index == lastPoint;
        const int32_t nextIndex = isLoopSegment ? 0 : index + 1;

        const InterpCurvePoint<T>& prevPoint = points[index];
        const InterpCurvePoint<T>& nextPoint = points[nextIndex];

        const float diff = isLoopSegment ? loopKeyOffset : nextPoint.inVal - prevPoint.inVal;

        if (diff > 0.0f && prevPoint.interpMode != InterpCurveMode::Constant)
        {
            const float alpha = (inVal - prevPoint.inVal) / diff;
            assert(alpha >= 0.0f && alpha <= 1.0f);

            if (prevPoint.interpMode == InterpCurveMode::Linear)
                return lerp(prevPoint.outVal, nextPoint.outVal, alpha);

            using S = typename ScalarOf<T>::Type;
            return cubicInterp(prevPoint.outVal, prevPoint.leaveTangent * static_cast<S>(diff), nextPoint.outVal, nextPoint.arriveTangent * static_cast<S>(diff), alpha);
        }

        return points[index].outVal;
    }

    template <typename T>
    T InterpCurve<T>::evaluateDerivative(float inVal, const T& defaultValue) const
    {
        const int32_t pointCount = getPointCount();
        const int32_t lastPoint = pointCount - 1;

        if (pointCount == 0 || std::isnan(inVal))
            return defaultValue;

        const int32_t index = getPointIndexForInputValue(inVal);

        if (index == -1)
            return points[0].leaveTangent;

        if (index == lastPoint)
        {
            if (!isLooped)
                return points[lastPoint].arriveTangent;
            if (inVal >= points[lastPoint].inVal + loopKeyOffset)
                return points[0].arriveTangent;
        }

        assert(index >= 0 && ((isLooped && index < pointCount) || (!isLooped && index < lastPoint)));
        const bool isLoopSegment = isLooped && index == lastPoint;
        const int32_t nextIndex = isLoopSegment ? 0 : index + 1;

        const InterpCurvePoint<T>& prevPoint = points[index];
        const InterpCurvePoint<T>& nextPoint = points[nextIndex];

        const float diff = isLoopSegment ? loopKeyOffset : nextPoint.inVal - prevPoint.inVal;
        using S = typename ScalarOf<T>::Type;

        if (diff > 0.0f && prevPoint.interpMode != InterpCurveMode::Constant)
        {
            if (prevPoint.interpMode == InterpCurveMode::Linear)
                return (nextPoint.outVal - prevPoint.outVal) / static_cast<S>(diff);

            const float alpha = (inVal - prevPoint.inVal) / diff;
            assert(alpha >= 0.0f && alpha <= 1.0f);

            return cubicInterpDerivative(prevPoint.outVal, prevPoint.leaveTangent * static_cast<S>(diff), nextPoint.outVal, nextPoint.arriveTangent * static_cast<S>(diff), alpha) / static_cast<S>(diff);
        }

        return zeroValue<T>();
    }

    template <typename T>
    T InterpCurve<T>::evaluateSecondDerivative(float inVal, const T& defaultValue) const
    {
        const int32_t pointCount = getPointCount();
        const int32_t lastPoint = pointCount - 1;

        if (pointCount == 0 || std::isnan(inVal))
            return defaultValue;

        const int32_t index = getPointIndexForInputValue(inVal);

        if (index == -1)
            return zeroValue<T>();

        if (index == lastPoint && (!isLooped || inVal >= points[lastPoint].inVal + loopKeyOffset))
            return zeroValue<T>();

        assert(index >= 0 && ((isLooped && index < pointCount) || (!isLooped && index < lastPoint)));
        const bool isLoopSegment = isLooped && index == lastPoint;
        const int32_t nextIndex = isLoopSegment ? 0 : index + 1;

        const InterpCurvePoint<T>& prevPoint = points[index];
        const InterpCurvePoint<T>& nextPoint = points[nextIndex];

        const float diff = isLoopSegment ? loopKeyOffset : nextPoint.inVal - prevPoint.inVal;
        using S = typename ScalarOf<T>::Type;

        if (diff > 0.0f && prevPoint.interpMode != InterpCurveMode::Constant && prevPoint.interpMode != InterpCurveMode::Linear)
        {
            const float alpha = (inVal - prevPoint.inVal) / diff;
            assert(alpha >= 0.0f && alpha <= 1.0f);

            return cubicInterpSecondDerivative(prevPoint.outVal, prevPoint.leaveTangent * static_cast<S>(diff), nextPoint.outVal, nextPoint.arriveTangent * static_cast<S>(diff), alpha) / static_cast<S>(diff * diff);
        }

        return zeroValue<T>();
    }

    template <typename T>
    void InterpCurve<T>::recalcTangents(float tension)
    {
        const int32_t pointCount = getPointCount();
        const int32_t lastPoint = pointCount - 1;

        for (int32_t pointIndex = 0; pointIndex < pointCount; ++pointIndex)
        {
            const int32_t prevIndex = pointIndex == 0 ? (isLooped ? lastPoint : 0) : pointIndex - 1;
            const int32_t nextIndex = pointIndex == lastPoint ? (isLooped ? 0 : lastPoint) : pointIndex + 1;

            InterpCurvePoint<T>& thisPoint = points[pointIndex];
            const InterpCurvePoint<T>& prevPoint = points[prevIndex];
            const InterpCurvePoint<T>& nextPoint = points[nextIndex];

            if (thisPoint.interpMode == InterpCurveMode::Curve_Auto || thisPoint.interpMode == InterpCurveMode::Curve_Auto_Clamped)
            {
                if (prevPoint.isCurveKey())
                {
                    const bool wantClamping = thisPoint.interpMode == InterpCurveMode::Curve_Auto_Clamped;

                    const float prevTime = (isLooped && pointIndex == 0) ? thisPoint.inVal - loopKeyOffset : prevPoint.inVal;
                    const float nextTime = (isLooped && pointIndex == lastPoint) ? thisPoint.inVal + loopKeyOffset : nextPoint.inVal;

                    T tangent{};
                    computeCurveTangent(prevTime, prevPoint.outVal, thisPoint.inVal, thisPoint.outVal, nextTime, nextPoint.outVal, tension, wantClamping, tangent);

                    thisPoint.arriveTangent = tangent;
                    thisPoint.leaveTangent = tangent;
                }
                else
                {
                    thisPoint.arriveTangent = prevPoint.arriveTangent;
                    thisPoint.leaveTangent = prevPoint.leaveTangent;
                }
            }
            else if (thisPoint.interpMode == InterpCurveMode::Linear)
            {
                thisPoint.leaveTangent = nextPoint.outVal - thisPoint.outVal;
                thisPoint.arriveTangent = prevPoint.isCurveKey() ? thisPoint.leaveTangent : thisPoint.outVal - prevPoint.outVal;
            }
            else if (thisPoint.interpMode == InterpCurveMode::Constant)
            {
                thisPoint.arriveTangent = zeroValue<T>();
                thisPoint.leaveTangent = zeroValue<T>();
            }
        }
    }

    template <typename T>
    void InterpCurve<T>::calcBounds(T& outMin, T& outMax, const T& defaultValue) const
    {
        const int32_t pointCount = getPointCount();

        if (pointCount == 0)
        {
            outMin = defaultValue;
            outMax = defaultValue;
            return;
        }

        outMin = points[0].outVal;
        outMax = points[0].outVal;

        if (pointCount == 1)
            return;

        const int32_t segmentCount = isLooped ? pointCount : pointCount - 1;
        for (int32_t index = 0; index < segmentCount; ++index)
        {
            const int32_t nextIndex = index == pointCount - 1 ? 0 : index + 1;
            findIntervalBounds(points[index], points[nextIndex], outMin, outMax);
        }
    }

    template struct HYP_API InterpCurve<float>;
    template struct HYP_API InterpCurve<float3>;
    template struct HYP_API InterpCurve<Quaternion>;
    template <> Type* Reflection::createType<InterpCurveMode>()
    {
        auto e = new TEnumeration<InterpCurveMode>("InterpCurveMode");
        e->addValue("Linear", InterpCurveMode::Linear);
        e->addValue("Curve Auto", InterpCurveMode::Curve_Auto);
        e->addValue("Constant", InterpCurveMode::Constant);
        e->addValue("Curve User", InterpCurveMode::Curve_User);
        e->addValue("Curve Break", InterpCurveMode::Curve_Break);
        e->addValue("Curve Auto Clamped", InterpCurveMode::Curve_Auto_Clamped);
        return e;
    }

#define DEFINE_INTERP_CURVE_REFLECTION(Suffix, ElementType) \
    template <> Type* Reflection::createType<InterpCurvePoint<ElementType>>() \
    { \
        using Point = InterpCurvePoint<ElementType>; \
        auto s = new TStructure<Point>("InterpCurvePoint" #Suffix); \
        s->addProperty("In Val", &Point::inVal); \
        s->addProperty("Out Val", &Point::outVal); \
        s->addProperty("Arrive Tangent", &Point::arriveTangent); \
        s->addProperty("Leave Tangent", &Point::leaveTangent); \
        s->addProperty("Interp Mode", &Point::interpMode); \
        return s; \
    } \
    template <> Type* Reflection::createType<InterpCurve<ElementType>>() \
    { \
        using Curve = InterpCurve<ElementType>; \
        auto s = new TStructure<Curve>("InterpCurve" #Suffix); \
        s->addProperty("Points", &Curve::points); \
        s->addProperty("Is Looped", &Curve::isLooped); \
        s->addProperty("Loop Key Offset", &Curve::loopKeyOffset); \
        return s; \
    }

    DEFINE_INTERP_CURVE_REFLECTION(Float, float)
    DEFINE_INTERP_CURVE_REFLECTION(Float3, float3)
    DEFINE_INTERP_CURVE_REFLECTION(Quaternion, Quaternion)

#undef DEFINE_INTERP_CURVE_REFLECTION
}
