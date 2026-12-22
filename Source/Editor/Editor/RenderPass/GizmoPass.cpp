#include "GizmoPass.h"

#include <Renderer/RenderPass/RenderPassUtils.h>

#include <RenderBase/RenderBackend.h>
#include <RenderBase/GpuResource/StagingAllocator.h>

#include <GizmoSolid.generated.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace hyp::ed
{
    namespace
    {
        constexpr uint32_t kMSAASampleLog2 = 2;
        constexpr size_t kShapeCount = static_cast<size_t>(GizmoSolidShape::Count);
        constexpr std::array<uint32_t, kShapeCount> kShapeVertexCounts{ 192, 96, 30, 36, 576, 288, 300 };

        struct GizmoSolidInstance
        {
            float4x4 objectToClip;
            float4x4 objectToView;
            float4 color;
            float4 arcParams;
        };
        static_assert(sizeof(GizmoSolidInstance) == 160);

        struct DrawCall
        {
            uint32_t instanceOffset;
            uint32_t instanceCount;
            uint32_t shape;
        };

        struct GizmoSolidPushConstants
        {
            uint32_t instanceOffset;
            uint32_t shape;
            uint32_t depthReset;
            uint32_t overlay;
        };

        struct GizmoPassData
        {
            uint32_t viewId;
            float4 viewport;
            rg::TextureHandle color;
            rg::TextureHandle depth;
            rg::TextureHandle sceneDepth;
            rg::BufferHandle instances;
            std::shared_ptr<std::vector<uint8_t>> bytes;
            std::vector<DrawCall> opaqueDraws;
            std::vector<DrawCall> overlayDraws;
        };

        struct GizmoPassStorage
        {
            std::shared_ptr<PassShader> shader;
            TRefCountPtr<rhi::BindGroupLayout> bindGroupLayout;
            rhi::Pipeline* depthResetPipeline = nullptr;
            rhi::Pipeline* opaquePipeline = nullptr;
            rhi::Pipeline* overlayPipeline = nullptr;
            std::vector<BindGroupCache<2>> perViewCaches;
        };

        rhi::Pipeline* createGizmoPipeline(RendererContext& rendererContext, ShaderVariant shaderVariant, const rhi::BindGroupLayout& bindGroupLayout, bool depthReset, bool overlay)
        {
            auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, &bindGroupLayout);
            auto& pipelineCache = rendererContext.getRenderBackend().getPipelineCache();

            GraphicsPipelineState pipelineState;
            pipelineState.topology = static_cast<uint32_t>(rhi::PrimitiveTopology::Triangle_List);
            pipelineState.samples = kMSAASampleLog2;
            pipelineState.cullMode = static_cast<uint32_t>(rhi::CullMode::None);
            pipelineState.frontFace = static_cast<uint32_t>(rhi::FrontFace::Counter_Clockwise);
            pipelineState.depthTestEnable = 1;
            pipelineState.depthWriteEnable = overlay ? 0 : 1;
            pipelineState.depthCompareOp = static_cast<uint32_t>(depthReset ? rhi::CompareOp::Always : rhi::CompareOp::Greater_Equal);
            pipelineState.stencilTestEnable = 0;
            pipelineState.stencilState = StencilState::get();
            if (depthReset)
            {
                pipelineState.colorBlendState = ColorBlendState::get<
                    rhi::ColorBlendAttachmentState{ false, rhi::BlendFactor::One, rhi::BlendFactor::Zero, rhi::BlendOp::Add, rhi::BlendFactor::One, rhi::BlendFactor::Zero, rhi::BlendOp::Add, 0x0 }
                >();
            }
            else if (overlay)
            {
                pipelineState.colorBlendState = ColorBlendState::get<
                    rhi::ColorBlendAttachmentState{ true, rhi::BlendFactor::Src_Alpha, rhi::BlendFactor::One_Minus_Src_Alpha, rhi::BlendOp::Add, rhi::BlendFactor::One, rhi::BlendFactor::One_Minus_Src_Alpha, rhi::BlendOp::Add, 0xF }
                >();
            }
            else
            {
                pipelineState.colorBlendState = ColorBlendState::get<
                    rhi::ColorBlendAttachmentState{ true, rhi::BlendFactor::Src_Alpha, rhi::BlendFactor::One_Minus_Src_Alpha, rhi::BlendOp::Add, rhi::BlendFactor::One, rhi::BlendFactor::Zero, rhi::BlendOp::Add, 0xF }
                >();
            }
            pipelineState.shader = shaderVariant;
            pipelineState.attachmentFormats = AttachmentFormats::get<
                rhi::TextureFormat::D32_SFLOAT,
                rhi::TextureFormat::RGBA8_UNORM
            >();

            PipelineCache::GraphicsKey pipelineKey;
            pipelineKey.pipelineState = pipelineState;
            pipelineKey.pipelineLayout = pipelineLayout;
            return pipelineCache.getOrCreateGraphicsPipeline(pipelineKey);
        }
    }

    void GizmoPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        uint32_t viewId,
        float4 viewport,
        std::span<const GizmoSolid> solids
    )
    {
        if (solids.empty())
            return;

        auto& blackboard = renderGraph.getBlackboard();
        rg::TextureHandle color = blackboard.get<rg::TextureHandle>("VisualizationColor"_hs(viewId));
        rg::TextureHandle depth = blackboard.get<rg::TextureHandle>("VisualizationDepth"_hs(viewId));
        rg::TextureHandle sceneDepth = blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(viewId));
        if (!color.isValid() || !depth.isValid() || !sceneDepth.isValid())
            return;

        std::vector<DrawCall> opaqueDraws;
        std::vector<DrawCall> overlayDraws;
        auto bytes = std::make_shared<std::vector<uint8_t>>(solids.size() * sizeof(GizmoSolidInstance));
        auto* instances = reinterpret_cast<GizmoSolidInstance*>(bytes->data());
        uint32_t cursor = 0;
        for (size_t shapeIndex = 0; shapeIndex < kShapeCount; ++shapeIndex)
        {
            uint32_t firstInstance = cursor;
            for (const GizmoSolid& solid : solids)
            {
                if (solid.overlay || static_cast<size_t>(solid.shape) != shapeIndex)
                    continue;
                instances[cursor++] = GizmoSolidInstance{ solid.objectToClip, solid.objectToView, solid.color, float4(solid.arcRange.x, solid.arcRange.y, solid.arcRadius.x, solid.arcRadius.y) };
            }
            if (cursor > firstInstance)
                opaqueDraws.push_back(DrawCall{ firstInstance, cursor - firstInstance, static_cast<uint32_t>(shapeIndex) });
        }

        std::vector<const GizmoSolid*> overlaySolids;
        for (const GizmoSolid& solid : solids)
        {
            if (solid.overlay)
                overlaySolids.push_back(&solid);
        }
        std::stable_sort(overlaySolids.begin(), overlaySolids.end(), [](const GizmoSolid* a, const GizmoSolid* b)
        {
            return a->sortDepth > b->sortDepth;
        });
        for (const GizmoSolid* solid : overlaySolids)
        {
            instances[cursor] = GizmoSolidInstance{ solid->objectToClip, solid->objectToView, solid->color, float4(solid->arcRange.x, solid->arcRange.y, solid->arcRadius.x, solid->arcRadius.y) };
            overlayDraws.push_back(DrawCall{ cursor, 1, static_cast<uint32_t>(solid->shape) });
            ++cursor;
        }

        rhi::BufferDesc bufferDesc;
        bufferDesc.size = bytes->size();
        bufferDesc.usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst;

        renderGraph.addGraphicsPass<GizmoPassData>(
            "Gizmo"_hs,
            [&](rg::RenderGraph::Builder& builder, GizmoPassData& data)
            {
                data.viewId = viewId;
                data.viewport = viewport;
                data.opaqueDraws = opaqueDraws;
                data.overlayDraws = overlayDraws;
                data.bytes = bytes;
                data.sceneDepth = builder.sample(sceneDepth);
                data.color = builder.addColorAttachment(color, rhi::AttachmentLoadOp::Load);
                data.depth = builder.addDepthStencilAttachment(depth, rhi::AttachmentLoadOp::Load, true, rhi::AttachmentLoadOp::Dont_Care, false);

                rg::BufferHandle instanceBuffer = builder.createBuffer("GizmoInstanceBuffer"_hs(viewId), bufferDesc);
                data.instances = builder.accessBuffer(instanceBuffer, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);

                builder.getBlackboard().put("VisualizationColor"_hs(viewId), data.color);
                builder.getBlackboard().put("VisualizationDepth"_hs(viewId), data.depth);
            },
            [&rendererContext](rg::ExecuteContext& context, GizmoPassData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<GizmoPass, GizmoPassStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& cmdList = context.getCommandList();

                rhi::Buffer* instanceBufferResource = context.getBuffer(data.instances);
                auto allocation = renderBackend.getStagingAllocator().forceAllocate(data.bytes->size());
                std::memcpy(allocation.mappedData, data.bytes->data(), data.bytes->size());

                rhi::BufferBarrier preBarrier;
                preBarrier.buffer = instanceBufferResource;
                preBarrier.offset = 0;
                preBarrier.size = rhi::kWholeBuffer;
                preBarrier.oldState = rhi::ResourceState::None;
                preBarrier.newState = rhi::ResourceState::Transfer_Dst;
                cmdList.insertBarriers({ &preBarrier, 1 });

                rhi::BufferCopyRegion region;
                region.srcOffset = allocation.offset;
                region.dstOffset = 0;
                region.size = data.bytes->size();
                cmdList.copyBuffer(allocation.buffer, instanceBufferResource, { &region, 1 });

                rhi::BufferBarrier postBarrier;
                postBarrier.buffer = instanceBufferResource;
                postBarrier.offset = 0;
                postBarrier.size = rhi::kWholeBuffer;
                postBarrier.oldState = rhi::ResourceState::Transfer_Dst;
                postBarrier.newState = rhi::ResourceState::Shader_Storage_Read;
                cmdList.insertBarriers({ &postBarrier, 1 });

                context.beginPass();

                if (!storage.shader)
                {
                    storage.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(), "GizmoSolid",
                        makeVertexFragmentBytecode(
                            renderBackend.getRHIBackend(),
                            GET_PASS_SHADER_BYTECODE(GizmoSolid, Vertex),
                            GET_PASS_SHADER_BYTECODE(GizmoSolid, Fragment)
                        )
                    );
                    storage.bindGroupLayout = createPassBindGroupLayout(renderBackend, generated::kGizmoSolid_Bindings);
                    storage.depthResetPipeline = createGizmoPipeline(rendererContext, storage.shader->getVariant(), *storage.bindGroupLayout, true, false);
                    storage.opaquePipeline = createGizmoPipeline(rendererContext, storage.shader->getVariant(), *storage.bindGroupLayout, false, false);
                    storage.overlayPipeline = createGizmoPipeline(rendererContext, storage.shader->getVariant(), *storage.bindGroupLayout, false, true);
                }

                if (storage.perViewCaches.size() <= data.viewId)
                {
                    storage.perViewCaches.resize(data.viewId + 1);
                }
                auto& bindGroupCache = storage.perViewCaches[data.viewId];
                const rhi::TextureView* sceneDepthView = context.getTexture(data.sceneDepth);
                if (bindGroupCache.needUpdate(instanceBufferResource, sceneDepthView))
                {
                    bindGroupCache.update(
                        renderBackend, *storage.bindGroupLayout,
                        [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kGizmoSolid_Bindings);
                            writer.setBuffer("gInstances", instanceBufferResource);
                            writer.setTexture("SceneDepthImage", sceneDepthView);
                            writer.apply(bindGroup);
                        }
                    );
                }

                setViewportAndScissor(cmdList, data.viewport);
                auto drawBatch = [&](rhi::Pipeline* pipeline, const std::vector<DrawCall>& draws, bool depthReset, bool overlay)
                {
                    cmdList.bindPipeline(pipeline);
                    cmdList.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &pipeline->getLayout(), bindGroupCache.getBindGroup(), {});

                    for (const DrawCall& draw : draws)
                    {
                        GizmoSolidPushConstants pushConstants{ draw.instanceOffset, draw.shape, depthReset ? 1u : 0u, overlay ? 1u : 0u };
                        cmdList.setImmediateData(&pipeline->getLayout(), 0, std::span(reinterpret_cast<const uint8_t*>(&pushConstants), sizeof(pushConstants)));
                        cmdList.draw(kShapeVertexCounts[draw.shape], draw.instanceCount, 0, 0);
                    }
                };

                drawBatch(storage.depthResetPipeline, data.opaqueDraws, true, false);
                drawBatch(storage.depthResetPipeline, data.overlayDraws, true, true);
                drawBatch(storage.opaquePipeline, data.opaqueDraws, false, false);
                drawBatch(storage.overlayPipeline, data.overlayDraws, false, true);
            },
            rg::PassFlags::Skip_Begin_Pass
        );
    }
}
