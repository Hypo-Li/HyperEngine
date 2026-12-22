#pragma once
#include <Renderer/RendererContext.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

#include <Core/Math/Matrix.h>
#include <Core/Math/Vector.h>

#include <span>

namespace hyp::ed
{
    enum class GizmoSolidShape : uint32_t
    {
        Cylinder,
        Cone,
        Quad,
        Cube,
        ArcBand,
        ArcFill,
        Sphere,
        Count
    };

    struct GizmoSolid
    {
        GizmoSolidShape shape = GizmoSolidShape::Cylinder;
        float4x4 objectToClip{ 1.0f };
        float4x4 objectToView{ 1.0f };
        float4 color{ 1.0f };
        // 叠在不透明部件之上: alpha 混合、不写深度、按深度从远到近排序、不参与遮挡点阵
        bool overlay = false;
        float sortDepth = 0.0f;
        // 只有 ArcBand 和 ArcFill 用: arcRange 是起止角度(弧度, 从局部 +X 转向 +Y), arcRadius 是 ArcBand 的内外半径(相对外半径)
        float2 arcRange{ 0.0f, 1.57079632679f };
        float2 arcRadius{ 48.0f / 56.0f, 1.0f };
    };

    class GizmoPass
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            uint32_t viewId,
            float4 viewport,
            std::span<const GizmoSolid> solids
        );
    };
}
