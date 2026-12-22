#include <Renderer/RenderPass/PostProcess/TAAPass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>

#include <TAA.generated.h>

namespace hyp
{
    struct TAAData
    {
        uint32_t viewId;
        float4 viewport;
        uint32_t historyValid;
        rg::TextureHandle sceneColor;
        rg::TextureHandle velocity;
        rg::TextureHandle sceneDepth;
        rg::TextureHandle sceneStencil;
        rg::TextureHandle historyRead;
        rg::TextureHandle historyWrite;
    };

    struct TAAConstants
    {
        uint32_t historyValid;
    };

    using TAAStorage = RenderPassStage<6>;

    void TAAPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneView& view,
        SceneHistory& sceneHistory
    )
    {
        renderGraph.addGraphicsPass<TAAData>(
            "TAA"_hs,
            [&](rg::RenderGraph::Builder& builder, TAAData& data)
            {
                const uint32_t viewId = view.getViewId();
                const float4 viewport = view.getViewport();
                sceneHistory.ensureSceneColorHistory(uint2(static_cast<uint32_t>(viewport.z), static_cast<uint32_t>(viewport.w)));

                data.viewId = viewId;
                data.viewport = viewport;
                data.historyValid = sceneHistory.isSceneColorHistoryValid() ? 1u : 0u;

                rg::Blackboard& blackboard = builder.getBlackboard();
                data.sceneColor = builder.sample(blackboard.get<rg::TextureHandle>("SceneColor"_hs(viewId)));
                data.velocity = builder.sample(blackboard.get<rg::TextureHandle>("Velocity"_hs(viewId)));
                data.sceneDepth = builder.sample(blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(viewId)));
                data.sceneStencil = builder.sample(blackboard.get<rg::TextureHandle>("SceneStencil"_hs(viewId)));
                data.historyRead = builder.sample(getOrImportTexture(
                    builder, "SceneColorHistoryRead"_hs(viewId), &sceneHistory.getSceneColorHistoryReadView()));

                const rg::TextureHandle historyWriteHandle = getOrImportTexture(
                    builder, "SceneColorHistoryWrite"_hs(viewId), &sceneHistory.getSceneColorHistoryWriteView());
                // 直接写入 historyWrite 并覆盖 SceneColor，避免额外拷贝。
                data.historyWrite = builder.addColorAttachment(historyWriteHandle, rhi::AttachmentLoadOp::Dont_Care);
                blackboard.put("SceneColorHistoryWrite"_hs(viewId), data.historyWrite);
                blackboard.put("SceneColor"_hs(viewId), data.historyWrite);
            },
            [&rendererContext, &sceneHistory](rg::ExecuteContext& context, TAAData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<TAAPass, TAAStorage>();
                auto& renderBackend = context.getRenderBackend();

                storage.ensureInitialized(rendererContext, "TAA",
                    makeVertexFragmentBytecode(renderBackend.getRHIBackend(),
                        GET_PASS_SHADER_BYTECODE(TAA, Vertex), GET_PASS_SHADER_BYTECODE(TAA, Fragment)),
                    generated::kTAA_Bindings,
                    [&](ShaderVariant shader, const rhi::BindGroupLayout& layout)
                    {
                        return createPipeline(rendererContext, shader, layout);
                    });

                rhi::Sampler* linearClampNoMipSampler = renderBackend.getSamplerCache().getLinearClampNoMip();
                rhi::TextureView* sceneColor = context.getTexture(data.sceneColor);
                rhi::TextureView* velocity = context.getTexture(data.velocity);
                rhi::TextureView* sceneDepth = context.getTexture(data.sceneDepth);
                rhi::TextureView* sceneStencil = context.getTexture(data.sceneStencil);
                rhi::TextureView* history = context.getTexture(data.historyRead);
                auto* bindGroup = storage.getOrUpdateBindGroup(renderBackend, data.viewId, [&](rhi::BindGroup& group)
                {
                    PassBindGroupWriter writer(generated::kTAA_Bindings);
                    writer.setSampler("LinearClampSampler", linearClampNoMipSampler);
                    writer.setTexture("SceneColor", sceneColor);
                    writer.setTexture("Velocity", velocity);
                    writer.setTexture("SceneDepth", sceneDepth);
                    writer.setTexture("SceneStencil", sceneStencil);
                    writer.setTexture("History", history);
                    writer.apply(group);
                }, linearClampNoMipSampler, sceneColor, velocity, sceneDepth, sceneStencil, history);

                TAAConstants constants{ data.historyValid };

                auto& cmdList = context.getCommandList();
                setViewportAndScissor(cmdList, data.viewport);
                cmdList.bindPipeline(storage.pipeline());
                cmdList.setBindGroup(
                    2,
                    rhi::PipelineBindPoint::Graphics,
                    &storage.pipeline()->getLayout(),
                    bindGroup,
                    {}
                );
                cmdList.setImmediateData(
                    &storage.pipeline()->getLayout(),
                    0,
                    std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&constants), sizeof(constants))
                );
                cmdList.draw(3, 1, 0, 0);
                sceneHistory.swapSceneColorHistory();

            }
        );

    }

    rhi::Pipeline* TAAPass::createPipeline(
        RendererContext& rendererContext,
        ShaderVariant shaderVariant,
        const rhi::BindGroupLayout& bindGroupLayout
    )
    {
        auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, &bindGroupLayout);
        auto& pipelineCache = rendererContext.getRenderBackend().getPipelineCache();

        PipelineCache::GraphicsKey pipelineKey;
        pipelineKey.pipelineState = createFullscreenPipelineState();
        pipelineKey.pipelineState.shader = shaderVariant;
        pipelineKey.pipelineState.attachmentFormats = AttachmentFormats::get<
            rhi::TextureFormat::Undefined,
            rhi::TextureFormat::RGBA16_SFLOAT
        >();
        pipelineKey.pipelineLayout = pipelineLayout;
        return pipelineCache.getOrCreateGraphicsPipeline(pipelineKey);
    }
}
