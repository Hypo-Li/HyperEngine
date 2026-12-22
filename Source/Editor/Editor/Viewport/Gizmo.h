#pragma once
#include "../RenderPass/GizmoPass.h"

#include <Core/Geospatial/GeoMath.h>
#include <Core/Math/Matrix.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector.h>

#include <glm/glm.hpp>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace hyp::ed
{
    enum class GizmoMode : uint32_t
    {
        Translate,
        Rotate,
        Scale
    };

    enum class GizmoSpace : uint32_t
    {
        World,
        Local,
        // X 东, Y 北, Z 大地测量向上, 坐标系由 Gizmo::setGeoCoordSystem 给出; 缩放不受空间影响, 一律沿本地轴
        Globe
    };

    // 位掩码: XY/XZ/YZ 是两根轴的并集, XYZ 是三根轴的并集(缩放的中心立方体), Screen 是平移的屏幕空间手柄
    enum class GizmoHandle : uint32_t
    {
        None = 0,
        X = 1,
        Y = 2,
        XY = 3,
        Z = 4,
        XZ = 5,
        YZ = 6,
        XYZ = 7,
        Screen = 8
    };

    struct GizmoContext
    {
        double3 origin;
        Quaternion orientation;
        double4x4 viewMatrix;
        float4x4 projectionMatrix;
        uint2 viewportExtent;
    };

    struct GizmoDelta
    {
        double3 translation{ 0.0 };
        double3 rotationAxis{ 0.0, 0.0, 1.0 };
        double rotationAngle = 0.0;
        // 缩放拖拽的累计增量, 照 UE 的做法直接加在每个实体本地缩放的对应分量上, 与实体和 gizmo 的朝向无关
        double3 scale{ 0.0 };
        // 乘在 scale 增量之后的倍数, 只有 modal 变换会改它, 拖拽路径保持 1
        double3 scaleFactor{ 1.0 };
    };

    // 视口像素坐标下的 2D 叠加线段
    struct GizmoOverlayLine
    {
        float2 start;
        float2 end;
        float4 color;
        bool dashed;
    };

    class Gizmo
    {
    public:
        void setMode(GizmoMode mode) noexcept
        {
            mMode = mode;
        }

        GizmoMode getMode() const noexcept
        {
            return mMode;
        }

        void setSpace(GizmoSpace space) noexcept
        {
            mSpace = space;
        }

        GizmoSpace getSpace() const noexcept
        {
            return mSpace;
        }

        void setGeoCoordSystem(const GeoCoordSystem& geoCoordSystem) noexcept
        {
            mGeoCoordSystem = geoCoordSystem;
        }

        const GeoCoordSystem& getGeoCoordSystem() const noexcept
        {
            return mGeoCoordSystem;
        }

        void setHighlightedHandle(GizmoHandle handle) noexcept
        {
            mHighlightedHandle = handle;
        }

        GizmoHandle getHighlightedHandle() const noexcept
        {
            return mHighlightedHandle;
        }

        // pixel 是视口内部坐标系下的像素位置(左上角为原点)
        GizmoHandle hitTest(const GizmoContext& context, float2 pixel) const;

        std::vector<GizmoSolid> build(const GizmoContext& context) const;

        // 当前模式下这个手柄不能拖、或者鼠标射线和约束平行时返回 false
        bool beginDrag(const GizmoContext& context, GizmoHandle handle, float2 pixel);

        // 返回自 beginDrag 以来累计的增量; 约束无法求解时返回空, 调用方保持上一次的结果
        std::optional<GizmoDelta> updateDrag(const GizmoContext& context, float2 pixel);

        void endDrag() noexcept
        {
            mDragging = false;
        }

        bool isDragging() const noexcept
        {
            return mDragging;
        }

        // Blender 式的 modal 变换: 按当前模式开始, 鼠标和键盘输入的数值二选一驱动, 没有手柄
        bool beginModal(const GizmoContext& context, float2 pixel);

        // plane 为真时约束在垂直于该轴的平面内, 旋转不受影响; 再选一次同样的约束取消
        void toggleModalAxis(int axisIndex, bool plane) noexcept;

        // 接受数字、'.' 和 '-'(切换符号)
        void typeModalChar(char c);

        void eraseModalChar();

        // 键入过数值之后鼠标不再起作用
        std::optional<GizmoDelta> updateModal(const GizmoContext& context, float2 pixel);

        void endModal() noexcept
        {
            mModal.active = false;
        }

        bool isModalActive() const noexcept
        {
            return mModal.active;
        }

        std::string getModalDescription() const;

        std::vector<GizmoOverlayLine> buildModalOverlay(const GizmoContext& context, float2 mousePixel) const;

    private:
        struct ModalState
        {
            bool active = false;
            GizmoMode mode = GizmoMode::Translate;
            int axis = -1;
            bool plane = false;
            double3 origin{ 0.0 };
            std::array<double3, 3> axes;
            double3 viewDirection{ 0.0 };
            double3 cameraRight{ 0.0 };
            glm::dvec2 pivotPixel{ 0.0 };
            glm::dvec2 startPixel{ 0.0 };
            std::string text;
            double value = 0.0;
            bool hasStartAngle = false;
            glm::dvec2 baselinePixel{ 0.0 };
            double lastAngle = 0.0;
            double angle = 0.0;
        };

        struct DragConstraint
        {
            bool isLine = false;
            double3 origin{ 0.0 };
            double3 direction{ 0.0 };
        };

        GizmoMode mMode = GizmoMode::Translate;
        GizmoSpace mSpace = GizmoSpace::World;
        GeoCoordSystem mGeoCoordSystem;
        GizmoHandle mHighlightedHandle = GizmoHandle::None;
        bool mDragging = false;
        GizmoMode mDragMode = GizmoMode::Translate;
        GizmoHandle mDragHandle = GizmoHandle::None;
        DragConstraint mDragConstraint;
        double3 mDragStartPoint{ 0.0 };
        std::array<double3, 3> mDragAxes;
        glm::dvec2 mDragStartPixel{ 0.0 };
        glm::dvec2 mDragScreenAxis{ 0.0 };
        double mDragAngle = 0.0;
        double mDragLastAngle = 0.0;
        ModalState mModal;
    };
}
