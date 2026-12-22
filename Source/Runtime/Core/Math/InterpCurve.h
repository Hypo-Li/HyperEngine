#pragma once
#include <Core/Common/Api.h>
#include "Quaternion.h"
#include "Vector.h"
#include "../Reflection/Reflection.h"

#include <cstdint>
#include <vector>

namespace hyp
{
    enum class InterpCurveMode : uint8_t
    {
        Linear,
        Curve_Auto,
        Constant,
        Curve_User,
        Curve_Break,
        Curve_Auto_Clamped,
    };
    template <> HYP_API Type* Reflection::createType<InterpCurveMode>();

    template <typename T>
    T zeroValue()
    {
        return T(0);
    }

    template <>
    inline Quaternion zeroValue<Quaternion>()
    {
        return Quaternion(0.0f, 0.0f, 0.0f, 0.0f);
    }

    template <typename T>
    struct InterpCurvePoint
    {
        float inVal = 0.0f;
        T outVal{};
        T arriveTangent{};
        T leaveTangent{};
        // 决定从这个点到下一个点这一段的插值方式
        InterpCurveMode interpMode = InterpCurveMode::Linear;

        InterpCurvePoint() = default;

        InterpCurvePoint(float inVal, const T& outVal) :
            inVal(inVal),
            outVal(outVal),
            arriveTangent(zeroValue<T>()),
            leaveTangent(zeroValue<T>())
        {
        }

        InterpCurvePoint(float inVal, const T& outVal, const T& arriveTangent, const T& leaveTangent, InterpCurveMode interpMode) :
            inVal(inVal),
            outVal(outVal),
            arriveTangent(arriveTangent),
            leaveTangent(leaveTangent),
            interpMode(interpMode)
        {
        }

        bool isCurveKey() const noexcept
        {
            return interpMode == InterpCurveMode::Curve_Auto
                || interpMode == InterpCurveMode::Curve_Auto_Clamped
                || interpMode == InterpCurveMode::Curve_User
                || interpMode == InterpCurveMode::Curve_Break;
        }

        friend bool operator==(const InterpCurvePoint& a, const InterpCurvePoint& b)
        {
            return a.inVal == b.inVal && a.outVal == b.outVal
                && a.arriveTangent == b.arriveTangent && a.leaveTangent == b.leaveTangent
                && a.interpMode == b.interpMode;
        }

        friend bool operator!=(const InterpCurvePoint& a, const InterpCurvePoint& b)
        {
            return !(a == b);
        }
    };

    // 成员实现在 InterpCurve.cpp 里, 只对下面显式实例化的四种 T 可用
    template <typename T>
    struct HYP_TYPE_API InterpCurve
    {
        std::vector<InterpCurvePoint<T>> points;
        bool isLooped = false;
        // 循环段的终点相对最后一个点的 inVal 偏移
        float loopKeyOffset = 0.0f;

        int32_t addPoint(float inVal, const T& outVal);

        // 位置变化后下标可能改变, 返回新下标
        int32_t movePoint(int32_t pointIndex, float newInVal);

        void reset()
        {
            points.clear();
        }

        void setLoopKey(float loopKey);

        void clearLoopKey() noexcept
        {
            isLooped = false;
        }

        int32_t getPointCount() const noexcept
        {
            return static_cast<int32_t>(points.size());
        }

        // 返回包住 inVal 的两个点里下标较小的那个, 小于第一个点返回 -1
        int32_t getPointIndexForInputValue(float inVal) const;

        T evaluate(float inVal, const T& defaultValue = zeroValue<T>()) const;

        T evaluateDerivative(float inVal, const T& defaultValue = zeroValue<T>()) const;

        T evaluateSecondDerivative(float inVal, const T& defaultValue = zeroValue<T>()) const;

        // 按相邻点重算所有 Curve_Auto/Curve_Auto_Clamped/Linear/Constant 点的切线, Curve_User/Curve_Break 点保持不变
        void recalcTangents(float tension = 0.0f);

        void calcBounds(T& outMin, T& outMax, const T& defaultValue = zeroValue<T>()) const;

        // x 为最小 inVal, y 为最大 inVal, 没有点时返回 (0, 0)
        float2 getKeyInterval() const
        {
            if (points.empty())
                return float2(0.0f);
            return float2(points.front().inVal, points.back().inVal);
        }

        friend bool operator==(const InterpCurve& a, const InterpCurve& b)
        {
            return a.points == b.points && a.isLooped == b.isLooped && (!a.isLooped || a.loopKeyOffset == b.loopKeyOffset);
        }

        friend bool operator!=(const InterpCurve& a, const InterpCurve& b)
        {
            return !(a == b);
        }
    };

    extern template struct InterpCurve<float>;
    extern template struct InterpCurve<float3>;
    extern template struct InterpCurve<Quaternion>;

    using InterpCurveFloat = InterpCurve<float>;
    using InterpCurveFloat3 = InterpCurve<float3>;
    using InterpCurveQuaternion = InterpCurve<Quaternion>;

    template <> HYP_API Type* Reflection::createType<InterpCurvePoint<float>>();
    template <> HYP_API Type* Reflection::createType<InterpCurvePoint<float3>>();
    template <> HYP_API Type* Reflection::createType<InterpCurvePoint<Quaternion>>();

    template <> HYP_API Type* Reflection::createType<InterpCurveFloat>();
    template <> HYP_API Type* Reflection::createType<InterpCurveFloat3>();
    template <> HYP_API Type* Reflection::createType<InterpCurveQuaternion>();
}
