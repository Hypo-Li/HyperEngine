#pragma once
#include <Renderer/RendererContext.h>
#include <Renderer/SceneView.h>
#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    enum class CopyTextureMode : uint8_t
    {
        Transfer,
        ComputeColor,
        GraphicsColor,
        GraphicsDepth,
    };

    struct CopyTextureDesc
    {
        rg::TextureHandle src;
        rg::TextureHandle dst;
        const SceneView* view = nullptr;
        float4 viewport = float4(0.0f);
        rhi::AttachmentLoadOp loadOp = rhi::AttachmentLoadOp::Dont_Care;
        CopyTextureMode mode = CopyTextureMode::GraphicsColor;
        HString passName = "CopyTexture"_hs;
    };

    class CopyTexturePass
    {
    public:
        static rg::TextureHandle addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const CopyTextureDesc& desc
        );

        static void addPresentToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            rg::TextureHandle src,
            const SceneView& view
        );
    };
}
