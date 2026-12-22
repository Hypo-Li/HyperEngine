#pragma once
#include <Renderer/SceneView.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/RendererContext.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    enum class VirtualGeometryOutputMode : uint8_t
    {
        VisibilityBuffer,
        DepthOnly
    };

    struct VirtualGeometryViewDesc
    {
        const SceneView* view = nullptr;
        float4 viewport = float4(0.0f);
        float maxPixelError = 1.0f;
        bool enableOcclusionCulling = false;
        VirtualGeometryOutputMode outputMode = VirtualGeometryOutputMode::VisibilityBuffer;
        rg::TextureHandle depthTarget{};
        rhi::TextureFormat depthFormat = rhi::TextureFormat::D32_SFLOAT_S8_UINT;
        rhi::CompareOp depthCompareOp = rhi::CompareOp::Greater_Equal;
        bool depthClampEnable = false;
        float2 depthBias = float2(0.0f);
        uint32_t requiredInstanceFlags = 0u;
    };

    class VirtualGeometryRasterPass
    {
    public:
        static rg::TextureHandle addSinglePassToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const VirtualGeometryViewDesc& desc
        );

        static void addMainToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const SceneView& view
        );

        static void addPostToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const SceneView& view
        );

        static void addDebugVisualizeToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const SceneView& view
        );

        static void addStreamingReadbackToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene
        );
    };
}
