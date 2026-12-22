#pragma once
#include <Core/Common/Api.h>
#include "MeshRenderer.h"
#include "../Spline/Spline.h"
#include "../../Mesh/StaticMesh.h"

#include <Core/Common/ObjSoftRef.h>

namespace hyp
{
    enum class SplineMeshMode : uint8_t
    {
        // 每段样条对应一个网格
        Per_Segment,
        // 按总长度均分成 count 个网格
        Fixed_Count,
    };

    template <> HYP_API Type* Reflection::createType<SplineMeshMode>();

    // 网格上沿样条延伸的那根轴, 另外两根轴分别对应样条标架的右向和上向
    enum class SplineMeshForwardAxis : uint8_t
    {
        X,
        Y,
        Z,
    };

    template <> HYP_API Type* Reflection::createType<SplineMeshForwardAxis>();

    class HYP_API SplineMeshRenderer : public MeshRenderer, public ISplineListener
    {
        REFLECT_CLASS(SplineMeshRenderer)
    public:
        SplineMeshRenderer() = default;

        ~SplineMeshRenderer() = default;

        void onRegister() override;

        void onUnregister() override;

        void onSplineChanged() override;

        void setMesh(StaticMesh* newMesh);

        StaticMesh* getMesh() const noexcept override
        {
            return mMesh;
        }

        void setSpline(Spline* spline);

        Spline* getSpline() const
        {
            return mSpline.resolve();
        }

        void setMode(SplineMeshMode mode);

        SplineMeshMode getMode() const noexcept
        {
            return mMode;
        }

        void setCount(int32_t count);

        int32_t getCount() const noexcept
        {
            return mCount;
        }

        void setForwardAxis(SplineMeshForwardAxis forwardAxis);

        SplineMeshForwardAxis getForwardAxis() const noexcept
        {
            return mForwardAxis;
        }

        BoxSphereBoundsd computeBounds() override;

    private:
        // 把样条的烘焙数据、区间和网格的前进轴范围推给渲染代理, 并刷新包围盒
        void updateSplineProxy();

        void subscribeToSpline();

        void unsubscribeFromSpline();

    private:
        StaticMesh* mMesh = nullptr;
        TObjSoftRef<Spline> mSpline;
        SplineMeshMode mMode = SplineMeshMode::Per_Segment;
        int32_t mCount = 1;
        SplineMeshForwardAxis mForwardAxis = SplineMeshForwardAxis::Y;

        Spline* mSubscribedSpline = nullptr;
    };

    template <> HYP_API Type* Reflection::createType<SplineMeshRenderer>();
}
