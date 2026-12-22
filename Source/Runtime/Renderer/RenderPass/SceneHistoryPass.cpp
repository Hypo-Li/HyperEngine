#include <Renderer/RenderPass/SceneHistoryPass.h>
#include <Renderer/RenderPass/CopyTexturePass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>
#include <SceneDepthHistoryCopy.generated.h>

namespace hyp
{
    struct SceneDepthHistoryCopyData
    {
        uint32_t viewId;
        uint2 extent;
        rg::TextureHandle sceneDepth;
        rg::TextureHandle sceneDepthHistory;
    };

    using SceneDepthHistoryCopyStorage = RenderPassStage<2>;

    void SceneHistoryPass::addDepthCopyToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneView& view,
        SceneHistory& sceneHistory
    )
    {
        renderGraph.addComputePass<SceneDepthHistoryCopyData>(
            "SceneDepthHistoryCopy"_hs,
            [&](rg::RenderGraph::Builder& builder, SceneDepthHistoryCopyData& data)
            {
                const uint32_t viewId = view.getViewId();
                const float4 viewport = view.getViewport();
                const uint2 viewExtent(static_cast<uint32_t>(viewport.z), static_cast<uint32_t>(viewport.w));
                sceneHistory.ensureSceneDepthHistory(viewExtent);

                data.viewId = viewId;
                data.extent = viewExtent;
                data.sceneDepth = builder.sample(builder.getBlackboard().get<rg::TextureHandle>("SceneDepthD"_hs(viewId)));
                const rg::TextureHandle sceneDepthHistoryHandle = getOrImportTexture(
                    builder, "SceneDepthHistory"_hs(viewId), &sceneHistory.getSceneDepthHistoryView());
                data.sceneDepthHistory = builder.storage(sceneDepthHistoryHandle, rg::AccessType::Write_Only);
                builder.getBlackboard().put("SceneDepthHistory"_hs(viewId), data.sceneDepthHistory);
            },
            [&rendererContext, &sceneHistory](rg::ExecuteContext& context, SceneDepthHistoryCopyData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<SceneHistoryPass, SceneDepthHistoryCopyStorage>();
                auto& renderBackend = context.getRenderBackend();

                storage.ensureInitialized(rendererContext, "SceneDepthHistoryCopy",
                    makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(SceneDepthHistoryCopy, Compute)),
                    generated::kSceneDepthHistoryCopy_Bindings,
                    [&](ShaderVariant shader, const rhi::BindGroupLayout& layout)
                    {
                        return createComputePipeline(rendererContext, shader, layout);
                    });
                const rhi::TextureView* sceneDepth = context.getTexture(data.sceneDepth);
                rhi::TextureView* sceneDepthHistory = context.getTexture(data.sceneDepthHistory);
                auto* bindGroup = storage.getOrUpdateBindGroup(renderBackend, data.viewId, [&](rhi::BindGroup& group)
                {
                    PassBindGroupWriter writer(generated::kSceneDepthHistoryCopy_Bindings);
                    writer.setTexture("SceneDepth", sceneDepth);
                    writer.setTexture("SceneDepthHistory", sceneDepthHistory);
                    writer.apply(group);
                }, sceneDepth, sceneDepthHistory);

                auto& cmdList = context.getCommandList();
                cmdList.bindPipeline(storage.pipeline());
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &storage.pipeline()->getLayout(), bindGroup, {});
                const uint2 groupCount = dispatchGroupCountFor(data.extent);
                cmdList.dispatch(groupCount.x, groupCount.y, 1u);
                sceneHistory.markSceneDepthHistoryWritten();
            });
    }

    void SceneHistoryPass::addColorCopyToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneView& view,
        SceneHistory& sceneHistory)
    {
        const uint32_t viewId = view.getViewId();
        const float4 viewport = view.getViewport();
        const uint2 extent(static_cast<uint32_t>(viewport.z), static_cast<uint32_t>(viewport.w));
        sceneHistory.ensureSceneColorHistory(extent);
        auto& blackboard = renderGraph.getBlackboard();
        const HString historyWriteKey = "SceneColorHistoryWrite"_hs(viewId);
        rg::TextureHandle historyWrite = blackboard.get<rg::TextureHandle>(historyWriteKey);
        if (!historyWrite.isValid())
        {
            historyWrite = renderGraph.importTexture(
                historyWriteKey, &sceneHistory.getSceneColorHistoryWriteView(), rhi::ResourceState::Shader_Sampled);
            blackboard.put(historyWriteKey, historyWrite);
        }
        CopyTextureDesc desc;
        desc.src = blackboard.get<rg::TextureHandle>("SceneColor"_hs(viewId));
        desc.dst = historyWrite;
        desc.view = &view;
        desc.mode = CopyTextureMode::Transfer;
        desc.passName = "SceneColorHistoryCopy"_hs;

        const rg::TextureHandle written = CopyTexturePass::addToRenderGraph(renderGraph, rendererContext, desc);
        blackboard.put("SceneColorHistoryWrite"_hs(viewId), written);
        sceneHistory.swapSceneColorHistory();
    }
}
