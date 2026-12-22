#include <Renderer/RenderPass/Output/CopyToRenderTargetPass.h>
#include <Renderer/RenderPass/CopyTexturePass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>

#include <CopyTextureCS_RGBA8.generated.h>

namespace hyp
{
    namespace
    {
        struct ResolveSceneColorData
        {
            uint32_t viewId;
            uint2 extent;
            rg::TextureHandle sceneColor;
            rg::TextureHandle resolvedSceneColor;
        };

        using ResolveSceneColorStorage = RenderPassStage<2>;
    }

    void CopyToRenderTargetPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneView& view
    )
    {
        rg::ScopedDebugGroup debugGroup(renderGraph, "CopyToRenderTarget"_hs);
        const uint32_t viewId = view.getViewId();
        const float4 viewport = view.getViewport();
        const uint2 extent(
            static_cast<uint32_t>(viewport.z),
            static_cast<uint32_t>(viewport.w));
        const HString resolvedSceneColorName = "ResolvedSceneColor"_hs(viewId);

        renderGraph.addComputePass<ResolveSceneColorData>(
            "ResolveSceneColor"_hs,
            [&](rg::RenderGraph::Builder& builder, ResolveSceneColorData& data)
            {
                data.viewId = viewId;
                data.extent = extent;

                auto& blackboard = builder.getBlackboard();
                data.sceneColor = builder.sample(blackboard.get<rg::TextureHandle>("SceneColor"_hs(viewId)));

                rhi::TextureDesc resolvedDesc;
                resolvedDesc.type = rhi::TextureType::Texture_2D;
                resolvedDesc.format = rhi::TextureFormat::RGBA8_UNORM;
                resolvedDesc.extent = { extent.x, extent.y, 1 };
                resolvedDesc.mipCount = 1;
                resolvedDesc.layerCount = 1;
                resolvedDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;
                data.resolvedSceneColor = builder.storage(
                    builder.createTexture(resolvedSceneColorName, resolvedDesc),
                    rg::AccessType::Write_Only);
                blackboard.put(resolvedSceneColorName, data.resolvedSceneColor);
            },
            [&rendererContext](rg::ExecuteContext& context, ResolveSceneColorData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<
                    CopyToRenderTargetPass,
                    ResolveSceneColorStorage>();
                auto& backend = context.getRenderBackend();

                storage.ensureInitialized(
                    rendererContext,
                    "CopyTextureCS",
                    makeComputeBytecode(backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(CopyTextureCS_RGBA8, Compute)),
                    generated::kCopyTextureCS_RGBA8_Bindings,
                    [&](ShaderVariant shader, const rhi::BindGroupLayout& layout)
                    {
                        return createStandaloneComputePipeline(rendererContext, shader, layout);
                    });

                const rhi::TextureView* sceneColor = context.getTexture(data.sceneColor);
                rhi::TextureView* resolvedSceneColor = context.getTexture(data.resolvedSceneColor);
                auto* bindGroup = storage.getOrUpdateBindGroup(backend, data.viewId, [&](rhi::BindGroup& group)
                {
                    PassBindGroupWriter writer(generated::kCopyTextureCS_RGBA8_Bindings);
                    writer.setTexture("SourceTexture", sceneColor);
                    writer.setTexture("DestinationTexture", resolvedSceneColor);
                    writer.apply(group);
                }, sceneColor, resolvedSceneColor);

                auto& cmdList = context.getCommandList();
                ScopedGlobalBindGroupRestore restoreGlobal(context, rendererContext, rhi::PipelineBindPoint::Compute, data.viewId);
                cmdList.bindPipeline(storage.pipeline());
                cmdList.setBindGroup(0, rhi::PipelineBindPoint::Compute, &storage.pipeline()->getLayout(), bindGroup, {});
                const uint2 groupCount = dispatchGroupCountFor(data.extent);
                cmdList.dispatch(groupCount.x, groupCount.y, 1u);
            });

        auto& blackboard = renderGraph.getBlackboard();
        CopyTextureDesc copyDesc;
        copyDesc.src = blackboard.get<rg::TextureHandle>(resolvedSceneColorName);
        copyDesc.dst = blackboard.get<rg::TextureHandle>(view.getFinalRTName());
        copyDesc.view = &view;
        copyDesc.viewport = viewport;
        copyDesc.loadOp = rhi::AttachmentLoadOp::Clear;
        copyDesc.mode = CopyTextureMode::GraphicsColor;
        copyDesc.passName = "CopyToRenderTarget"_hs;

        const rg::TextureHandle written = CopyTexturePass::addToRenderGraph(renderGraph, rendererContext, copyDesc);
        blackboard.put(view.getFinalRTName(), written);
    }
}
