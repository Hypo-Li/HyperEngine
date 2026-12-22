#pragma once
#include "Gizmo.h"
#include "../ComponentRef.h"

#include <Core/Geospatial/GeoMath.h>
#include <Core/Math/Matrix.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector.h>

#include <optional>
#include <vector>

namespace hyp
{
    class Scene;
}

namespace hyp::ed
{
    class SceneSelection;
    class UndoStack;

    class EntityGizmoTarget
    {
    public:
        // 对选中集合里祖先不在集合内的实体拍快照, 枢轴取最后选中的实体; 没有可操作的实体时返回 false。
        // globe 非空时是 Globe 空间: 平移按枢轴处的东北天分解, 每个实体沿自己的地表走(高度不变), 并保持相对东北天的旋转不变
        bool begin(Scene& scene, const SceneSelection& selection, GizmoMode mode, const GeoCoordSystem* globe = nullptr);

        void apply(const GizmoDelta& delta);

        // 变换相对快照没有变化时不产生撤销记录
        void end(UndoStack& undoStack);

        void cancel();

    private:
        struct Root
        {
            EntityRef ref;
            double3 position;
            Quaternion rotation;
            float3 scale;
            float3 localScale;
        };

        static void write(const std::vector<Root>& roots);

        std::vector<Root> mRoots;
        double3 mPivot{ 0.0 };
        GizmoMode mMode = GizmoMode::Translate;
        std::optional<GeoCoordSystem> mGlobe;
        // 枢轴处东北天三根轴(世界空间), 用来分解 Gizmo 给出的位移
        double3x3 mPivotEnu{ 1.0 };
    };
}
