#include "SelectionOutlinePass.h"

#include <Renderer/RenderPass/RenderPassUtils.h>
#include <Renderer/Proxy/Drawable/DrawableProxy.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/RenderData.h>
#include <Renderer/SceneView.h>
#include <RenderBase/RenderBackend.h>
#include <RenderBase/Shader/PipelineCache.h>
#include <RenderBase/Shader/PipelineState.h>
#include <RenderBase/Shader/RenderTagRegistry.h>
#include <SelectionOutline.generated.h>

namespace hyp::ed
{
    namespace
    {
        struct MaskData
        {
            std::vector<DrawItem> items;
            const SceneProxy* scene;
            uint32_t viewId;
            float4 viewport;
            rg::TextureHandle id;
            rg::TextureHandle depth;
        };

        struct OutlineConstants
        {
            float2 jitterPixels;
        };

        struct OutlineData
        {
            uint32_t viewId;
            float4 viewport;
            OutlineConstants constants;
            rg::TextureHandle id;
            rg::TextureHandle depth;
            rg::TextureHandle sceneDepth;
            rg::TextureHandle color;
        };

        struct OutlineStorage
        {
            std::shared_ptr<PassShader> shader;
            TRefCountPtr<rhi::BindGroupLayout> layout;
            TRefCountPtr<rhi::Pipeline> pipeline;
            std::vector<BindGroupCache<3>> caches;
        };

        rhi::Pipeline* makeMaskPipeline(RendererContext& renderer, MaterialProxy& material, VertexLayout vertexLayout)
        {
            const auto variant = material.getOrCreateShaderVariant(BuiltinRenderTags::HitTest, vertexLayout);
            const bool shared = material.usesSharedGeometryShader(BuiltinRenderTags::HitTest);
            const rhi::BindGroup* parameters = shared ? nullptr : material.getParametersBindGroup();
            auto* layout = createRenderPassPipelineLayout(renderer,
                parameters ? &parameters->getLayout() : nullptr,
                &renderer.getVertexLayoutBindGroupLayout(vertexLayout.getType()));
            PipelineCache::GraphicsKey key;
            key.pipelineState = createOpaqueMeshPipelineState(material.getAttributes().doubleSided, rhi::CompareOp::Greater_Equal);
            key.pipelineState.shader = variant;
            key.pipelineState.vertexLayout = vertexLayout;
            key.pipelineState.attachmentFormats = AttachmentFormats::get<rhi::TextureFormat::D32_SFLOAT, rhi::TextureFormat::R32_UINT>();
            key.pipelineLayout = layout;
            return renderer.getRenderBackend().getPipelineCache().getOrCreateGraphicsPipeline(key);
        }
    }

    void SelectionOutlinePass::addToRenderGraph(rg::RenderGraph& graph, RendererContext& renderer,
        const SceneProxy& scene, const SceneView& view, const RenderData& renderData,
        const std::unordered_set<Guid>& owners)
    {
        if (owners.empty())
            return;
        rg::ScopedDebugGroup debugGroup(graph, "SelectionOutline"_hs);

        std::vector<DrawItem> items;
        auto collect = [&](const DrawItemBucket& bucket)
        {
            for (const DrawItemEntry& entry : bucket)
            {
                const DrawItem& item = (*renderData.drawItems)[entry.itemIndex];
                if (item.source && owners.contains(item.source->getOwner()))
                    items.push_back(item);
            }
        };
        collect(*renderData.opaqueBucket);
        collect(*renderData.translucentBucket);
        if (items.empty())
            return;

        const uint32_t viewId = view.getViewId();
        const float4 viewport = view.getViewport();
        auto& blackboard = graph.getBlackboard();
        const auto sceneDepth = blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(viewId));
        const auto color = blackboard.get<rg::TextureHandle>("VisualizationColor"_hs(viewId));
        if (!sceneDepth.isValid() || !color.isValid())
            return;

        rg::TextureHandle idResult;
        rg::TextureHandle depthResult;
        graph.addGraphicsPass<MaskData>(
            "SelectionMask"_hs,
            [&](rg::RenderGraph::Builder& builder, MaskData& data)
            {
                data.items = std::move(items);
                data.scene = &scene;
                data.viewId = viewId;
                data.viewport = viewport;
                rhi::TextureDesc desc;
                desc.type = rhi::TextureType::Texture_2D;
                desc.extent = { uint32_t(viewport.z), uint32_t(viewport.w), 1 };
                desc.mipCount = 1;
                desc.layerCount = 1;
                desc.format = rhi::TextureFormat::R32_UINT;
                desc.usage = rhi::TextureUsage::Color_Attachment | rhi::TextureUsage::Sampled;
                auto id = builder.createTexture("SelectionMaskID"_hs(viewId), desc);
                desc.format = rhi::TextureFormat::D32_SFLOAT;
                desc.usage = rhi::TextureUsage::Depth_Stencil_Attachment | rhi::TextureUsage::Sampled;
                auto depth = builder.createTexture("SelectionMaskDepth"_hs(viewId), desc);
                rhi::ClearColorValue clearId{};
                clearId.uint32 = uint4(0u);
                data.id = builder.addColorAttachment(id, rhi::AttachmentLoadOp::Clear, clearId);
                data.depth = builder.addDepthStencilAttachment(depth, rhi::AttachmentLoadOp::Clear, true, rhi::AttachmentLoadOp::Dont_Care, false);
                idResult = data.id;
                depthResult = data.depth;
            },
            [&renderer](rg::ExecuteContext& context, MaskData& data)
            {
                auto& cmd = context.getCommandList();
                std::vector<uint32_t> indices;
                std::vector<uint32_t> firstInstances;
                for (const DrawItem& item : data.items)
                {
                    firstInstances.push_back(static_cast<uint32_t>(indices.size() / 2));
                    item.appendInstanceWords(indices);
                }
                if (!renderer.getIndicesBuffer().upload(cmd, indices))
                {
                    context.beginPass();
                    return;
                }
                context.beginPass();
                setViewportAndScissor(cmd, data.viewport);
                const uint32_t offset = renderer.getViewDataManager().getViewDataDynamicOffset(data.viewId);
                cmd.setBindGroup(1, rhi::PipelineBindPoint::Graphics, &renderer.getGlobalPipelineLayout(),
                    &renderer.getViewDataManager().getBindGroup(), { &offset, 1 });
                for (size_t i = 0; i < data.items.size(); ++i)
                {
                    const DrawItem& item = data.items[i];
                    const VertexLayout vertexLayout = item.getVertexLayout();
                    rhi::Pipeline* pipeline = makeMaskPipeline(renderer, *item.material, vertexLayout);
                    cmd.bindPipeline(pipeline);
                    const rhi::BindGroup* parameters = item.material->usesSharedGeometryShader(BuiltinRenderTags::HitTest)
                        ? nullptr : item.material->getParametersBindGroup();
                    if (parameters)
                        cmd.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &pipeline->getLayout(), parameters, {});
                    const rhi::BindGroup& instances = data.scene->getVertexLayoutBindGroup(vertexLayout.getType());
                    cmd.setBindGroup(3, rhi::PipelineBindPoint::Graphics, &pipeline->getLayout(), &instances, {});
                    item.bind(cmd);
                    const uint32_t pickId = 1;
                    cmd.setImmediateData(&pipeline->getLayout(), 0, std::span(reinterpret_cast<const uint8_t*>(&pickId), sizeof(pickId)));
                    item.draw(cmd, item.getInstanceCount(), firstInstances[i]);
                }
            },
            rg::PassFlags::Skip_Begin_Pass);

        const float2 jitter = view.getJitterOffset();
        graph.addGraphicsPass<OutlineData>(
            "SelectionOutline"_hs,
            [&](rg::RenderGraph::Builder& builder, OutlineData& data)
            {
                data.viewId = viewId;
                data.viewport = viewport;
                data.constants = { float2(jitter.x * viewport.z * 0.5f, -jitter.y * viewport.w * 0.5f) };
                data.id = builder.sample(idResult);
                data.depth = builder.sample(depthResult);
                data.sceneDepth = builder.sample(sceneDepth);
                data.color = builder.addColorAttachment(color, rhi::AttachmentLoadOp::Load);
                builder.getBlackboard().put("VisualizationColor"_hs(viewId), data.color);
            },
            [&renderer](rg::ExecuteContext& context, OutlineData& data)
            {
                auto& storage = renderer.getPassStorage().getOrCreate<SelectionOutlinePass, OutlineStorage>();
                auto& backend = context.getRenderBackend();
                if (!storage.shader)
                {
                    storage.shader = std::make_shared<PassShader>(backend.getDevice(), "SelectionOutline",
                        makeVertexFragmentBytecode(backend.getRHIBackend(),
                            GET_PASS_SHADER_BYTECODE(SelectionOutline, Vertex),
                            GET_PASS_SHADER_BYTECODE(SelectionOutline, Fragment)));
                    storage.layout = createPassBindGroupLayout(backend, generated::kSelectionOutline_Bindings);
                    auto* layout = createRenderPassPipelineLayout(renderer, storage.layout.get());
                    GraphicsPipelineState state = createFullscreenPipelineState();
                    state.samples = 2;
                    state.shader = storage.shader->getVariant();
                    state.colorBlendState = ColorBlendState::get<
                        rhi::ColorBlendAttachmentState{ true, rhi::BlendFactor::One, rhi::BlendFactor::One_Minus_Src_Alpha, rhi::BlendOp::Add, rhi::BlendFactor::One, rhi::BlendFactor::One_Minus_Src_Alpha, rhi::BlendOp::Add, 0xF }>();
                    state.attachmentFormats = AttachmentFormats::get<rhi::TextureFormat::Undefined, rhi::TextureFormat::RGBA8_UNORM>();
                    PipelineCache::GraphicsKey key;
                    key.pipelineState = state;
                    key.pipelineLayout = layout;
                    storage.pipeline = backend.getPipelineCache().getOrCreateGraphicsPipeline(key);
                }
                if (storage.caches.size() <= data.viewId)
                    storage.caches.resize(data.viewId + 1);
                auto& cache = storage.caches[data.viewId];
                const rhi::TextureView* id = context.getTexture(data.id);
                const rhi::TextureView* depth = context.getTexture(data.depth);
                const rhi::TextureView* sceneDepthView = context.getTexture(data.sceneDepth);
                if (cache.needUpdate(id, depth, sceneDepthView))
                    cache.update(backend, *storage.layout, [&](rhi::BindGroup& group)
                    {
                        PassBindGroupWriter writer(generated::kSelectionOutline_Bindings);
                        writer.setTexture("SelectionMaskID", id);
                        writer.setTexture("SelectionMaskDepth", depth);
                        writer.setTexture("SceneDepth", sceneDepthView);
                        writer.apply(group);
                    });
                auto& cmd = context.getCommandList();
                setViewportAndScissor(cmd, data.viewport);
                cmd.bindPipeline(storage.pipeline.get());
                cmd.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &storage.pipeline->getLayout(), cache.getBindGroup(), {});
                cmd.setImmediateData(&storage.pipeline->getLayout(), 0, std::span(reinterpret_cast<const uint8_t*>(&data.constants), sizeof(data.constants)));
                cmd.draw(3, 1, 0, 0);
            });
    }
}
