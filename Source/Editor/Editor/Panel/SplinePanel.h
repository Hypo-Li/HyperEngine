#pragma once

#include "ComponentPanel.h"

#include <Engine/Component/Spline/Spline.h>

namespace hyp::ed
{
    struct ComponentRef;

    class SplinePanel final : public IComponentPanel
    {
    public:
        explicit SplinePanel(Spline& spline) noexcept;

    protected:
        void onDraw() override;

    private:
        void drawSettings(const ComponentRef& splineRef);

        void drawPoints(const ComponentRef& splineRef);

        void drawPointDetails(const ComponentRef& splineRef, int32_t index);

        void insertPointWithUndo(const ComponentRef& splineRef, int32_t index);

        void removePointWithUndo(const ComponentRef& splineRef, int32_t index);

    private:
        Spline& mSpline;
        int32_t mSelectedIndex = -1;
        // 欧拉角和四元数不是一一对应, 每帧都从四元数重算会让拖拽中的数值来回跳
        float3 mRotationEulerCache = float3(0.0f);
    };
}
