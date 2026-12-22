#include <Renderer/RenderPass/HitTestPass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>
#include <Renderer/Proxy/Drawable/DrawableProxy.h>
#include <Renderer/Proxy/Drawable/GSplatRenderProxy.h>
#include <Renderer/Proxy/Drawable/StaticMeshRenderProxy.h>
#include <Renderer/GSplatScene.h>
#include <Renderer/Visualization/VisualizationRenderData.h>

#include <RenderBase/DeferredTaskQueue.h>
#include <RenderBase/Proxy/GeometryProxy.h>
#include <RenderBase/Shader/PipelineCache.h>
#include <RenderBase/Shader/PipelineState.h>
#include <RenderBase/RenderBackend.h>
#include <RenderBase/Shader/RenderTagRegistry.h>
#include <RenderBase/GpuResource/VertexLayout.h>

#include <GSplatPick.generated.h>
#include <VirtualGeometryPick.generated.h>
#include <VisualizationIconPick.generated.h>
#include <VisualizationPointPick.generated.h>
#include <VisualizationLinePick.generated.h>
#include <VisualizationWireframeBoxPick.generated.h>
#include <VisualizationWireframeSpherePick.generated.h>
#include <VisualizationWireframeCapsulePick.generated.h>
#include <VisualizationWireframeCylinderPick.generated.h>
#include <VisualizationWireframeSphericalConePick.generated.h>
#include <VisualizationWireframeGeometryPick.generated.h>

#include <algorithm>
#include <cstring>
#include <limits>

namespace hyp
{
    namespace
    {
        struct HitTestCandidate
        {
            DrawItem drawItem;
            uint32_t pickId;
        };

        struct HitTestOwner
        {
            Guid owner;
            uint32_t subIndex;
        };

        struct HitTestDrawData
        {
            std::vector<HitTestCandidate> candidates;
            const SceneProxy* scene;
            uint32_t viewId;
            float4 viewport;
            int2 targetExtent;
            rg::TextureHandle idTarget;
            rg::TextureHandle depth;
            VisualizationRenderData visualization;
            // 为空表示这一帧没有可画的 GSplat
            const GSplatScene* gsplatScene = nullptr;
            rg::BufferHandle gsplatSplatIndices;
            rg::BufferHandle gsplatDrawIndirect;
            rg::BufferHandle gsplatPickIds;
            std::vector<uint32_t> gsplatPickIdTable;
            bool hasVirtualGeometry = false;
            int2 regionOrigin;
            rg::TextureHandle vgVBuffer;
            rg::TextureHandle vgSceneDepth;
            rg::BufferHandle vgVisibleMeshlets;
            rg::BufferHandle vgPickIds;
            std::vector<uint32_t> vgPickIdTable;
        };

        struct HitTestGSplatStorage
        {
            std::shared_ptr<PassShader> shader;
            TRefCountPtr<rhi::BindGroupLayout> bindGroupLayout;
            BindGroupCache<3> bindGroupCache;
            TRefCountPtr<rhi::Pipeline> pipeline;
        };

        struct HitTestVirtualGeometryStorage
        {
            std::shared_ptr<PassShader> shader;
            TRefCountPtr<rhi::BindGroupLayout> bindGroupLayout;
            BindGroupCache<4> bindGroupCache;
            TRefCountPtr<rhi::Pipeline> pipeline;
        };

        struct PickShape
        {
            std::shared_ptr<PassShader> shader;
            TRefCountPtr<rhi::BindGroupLayout> layout;
        };

        struct HitTestVisualizationStorage
        {
            PickShape icon;
            PickShape point;
            PickShape line;
            PickShape wireframeBox;
            PickShape wireframeSphere;
            PickShape wireframeCapsule;
            PickShape wireframeCylinder;
            PickShape wireframeSphericalCone;
            PickShape wireframeGeometry;
            VisualizationShapePipelines pipelines;
            VisualizationShapeBindGroupCaches bindGroupCaches;
        };

        struct HitTestReadbackData
        {
            rg::BufferHandle readback;
            rg::TextureHandle idSource;
            rg::TextureHandle depthSource;
            int32_t regionOriginX;
            int32_t regionOriginY;
            int32_t regionWidth;
            int32_t regionHeight;
            int32_t clickLocalX;
            int32_t clickLocalY;
            TRefCountPtr<rhi::Buffer> readbackBuffer;
            std::shared_ptr<std::promise<HitTestResult>> promise;
            std::vector<HitTestOwner> owners;
        };

        // WebGPU 要求 copyTextureToBuffer 的 bytesPerRow 是 256 的倍数
        uint32_t getReadbackRowPitch(int32_t regionWidth)
        {
            constexpr uint32_t kTextureRowAlignment = 256;
            return (uint32_t(regionWidth) * sizeof(uint32_t) + kTextureRowAlignment - 1) / kTextureRowAlignment * kTextureRowAlignment;
        }

        bool writesDepth(const MaterialProxy& material)
        {
            const BlendMode blendMode = material.getAttributes().blendMode;
            return blendMode == BlendMode::Opaque || blendMode == BlendMode::Masked;
        }

        rhi::Pipeline* createVisualizationPickPipeline(
            RendererContext& rendererContext,
            ShaderVariant shaderVariant,
            const rhi::BindGroupLayout& bindGroupLayout,
            rhi::PrimitiveTopology topology,
            bool hasVertexInput)
        {
            auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, &bindGroupLayout);

            GraphicsPipelineState pipelineState = createBillboardPipelineState();
            pipelineState.topology = static_cast<uint32_t>(topology);
            pipelineState.cullMode = static_cast<uint32_t>(rhi::CullMode::None);
            pipelineState.depthWriteEnable = 1;
            pipelineState.shader = shaderVariant;
            if (hasVertexInput)
                pipelineState.vertexLayout = VertexLayout(VertexLayoutType::Static_Mesh, VertexAttributeMask::Position);
            pipelineState.attachmentFormats = AttachmentFormats::get<rhi::TextureFormat::D32_SFLOAT, rhi::TextureFormat::R32_UINT>();

            PipelineCache::GraphicsKey pipelineKey;
            pipelineKey.pipelineState = pipelineState;
            pipelineKey.pipelineLayout = pipelineLayout;
            return rendererContext.getRenderBackend().getPipelineCache().getOrCreateGraphicsPipeline(pipelineKey);
        }

        rhi::Pipeline* createGSplatPickPipeline(
            RendererContext& rendererContext,
            ShaderVariant shaderVariant,
            const rhi::BindGroupLayout& bindGroupLayout)
        {
            auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, &bindGroupLayout, &rendererContext.getInstanceDataBindGroupLayout());

            GraphicsPipelineState pipelineState = createBillboardPipelineState();
            pipelineState.topology = static_cast<uint32_t>(rhi::PrimitiveTopology::Triangle_Strip);
            pipelineState.cullMode = static_cast<uint32_t>(rhi::CullMode::None);
            pipelineState.depthWriteEnable = 1;
            pipelineState.shader = shaderVariant;
            pipelineState.attachmentFormats = AttachmentFormats::get<rhi::TextureFormat::D32_SFLOAT, rhi::TextureFormat::R32_UINT>();

            PipelineCache::GraphicsKey pipelineKey;
            pipelineKey.pipelineState = pipelineState;
            pipelineKey.pipelineLayout = pipelineLayout;
            return rendererContext.getRenderBackend().getPipelineCache().getOrCreateGraphicsPipeline(pipelineKey);
        }

        rhi::Pipeline* createVirtualGeometryPickPipeline(
            RendererContext& rendererContext,
            ShaderVariant shaderVariant,
            const rhi::BindGroupLayout& bindGroupLayout)
        {
            auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, &bindGroupLayout);

            GraphicsPipelineState pipelineState = createFullscreenPipelineState();
            pipelineState.cullMode = static_cast<uint32_t>(rhi::CullMode::None);
            pipelineState.depthTestEnable = 1;
            pipelineState.depthWriteEnable = 1;
            pipelineState.depthCompareOp = static_cast<uint32_t>(rhi::CompareOp::Greater_Equal);
            pipelineState.shader = shaderVariant;
            pipelineState.attachmentFormats = AttachmentFormats::get<rhi::TextureFormat::D32_SFLOAT, rhi::TextureFormat::R32_UINT>();

            PipelineCache::GraphicsKey pipelineKey;
            pipelineKey.pipelineState = pipelineState;
            pipelineKey.pipelineLayout = pipelineLayout;
            return rendererContext.getRenderBackend().getPipelineCache().getOrCreateGraphicsPipeline(pipelineKey);
        }

        void uploadPickIdBuffer(rg::ExecuteContext& context, rg::BufferHandle targetBuffer, std::span<const uint32_t> pickIdTable)
        {
            if (pickIdTable.empty())
                return;

            auto& cmdList = context.getCommandList();
            rhi::Buffer* buffer = context.getBuffer(targetBuffer);
            const size_t byteSize = pickIdTable.size() * sizeof(uint32_t);
            auto allocation = context.getRenderBackend().getStagingAllocator().forceAllocate(byteSize);
            std::memcpy(allocation.mappedData, pickIdTable.data(), byteSize);

            rhi::BufferBarrier preBarrier;
            preBarrier.buffer = buffer;
            preBarrier.offset = 0;
            preBarrier.size = rhi::kWholeBuffer;
            preBarrier.oldState = rhi::ResourceState::None;
            preBarrier.newState = rhi::ResourceState::Transfer_Dst;
            cmdList.insertBarriers({ &preBarrier, 1 });

            rhi::BufferCopyRegion region;
            region.srcOffset = allocation.offset;
            region.dstOffset = 0;
            region.size = byteSize;
            cmdList.copyBuffer(allocation.buffer, buffer, { &region, 1 });

            rhi::BufferBarrier postBarrier;
            postBarrier.buffer = buffer;
            postBarrier.offset = 0;
            postBarrier.size = rhi::kWholeBuffer;
            postBarrier.oldState = rhi::ResourceState::Transfer_Dst;
            postBarrier.newState = rhi::ResourceState::Shader_Storage_Read;
            cmdList.insertBarriers({ &postBarrier, 1 });
        }

        void drawVirtualGeometryPick(rg::ExecuteContext& context, RendererContext& rendererContext, const HitTestDrawData& data)
        {
            if (!data.hasVirtualGeometry)
                return;

            auto& storage = rendererContext.getPassStorage().getOrCreate<HitTestPass, HitTestVirtualGeometryStorage>();
            auto& renderBackend = context.getRenderBackend();

            if (!storage.shader)
            {
                storage.shader = std::make_shared<PassShader>(
                    renderBackend.getDevice(),
                    "VirtualGeometryPick",
                    makeVertexFragmentBytecode(
                        renderBackend.getRHIBackend(),
                        GET_PASS_SHADER_BYTECODE(VirtualGeometryPick, Vertex),
                        GET_PASS_SHADER_BYTECODE(VirtualGeometryPick, Fragment)
                    )
                );
                storage.bindGroupLayout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryPick_Bindings);
                storage.pipeline = createVirtualGeometryPickPipeline(rendererContext, storage.shader->getVariant(), *storage.bindGroupLayout);
            }

            const rhi::TextureView* vbuffer = context.getTexture(data.vgVBuffer);
            const rhi::TextureView* sceneDepth = context.getTexture(data.vgSceneDepth);
            const rhi::Buffer* visibleMeshlets = context.getBuffer(data.vgVisibleMeshlets);
            const rhi::Buffer* pickIds = context.getBuffer(data.vgPickIds);
            if (storage.bindGroupCache.needUpdate(vbuffer, sceneDepth, visibleMeshlets, pickIds))
            {
                storage.bindGroupCache.update(
                    renderBackend,
                    *storage.bindGroupLayout,
                    [&](rhi::BindGroup& bindGroup)
                    {
                        PassBindGroupWriter writer(generated::kVirtualGeometryPick_Bindings);
                        writer.setTexture("VBuffer", vbuffer);
                        writer.setTexture("SceneDepth", sceneDepth);
                        writer.setBuffer("VisibleMeshlets", visibleMeshlets);
                        writer.setBuffer("PickIdByInstance", pickIds);
                        writer.apply(bindGroup);
                    }
                );
            }

            auto& cmdList = context.getCommandList();
            cmdList.bindPipeline(storage.pipeline.get());
            cmdList.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &storage.pipeline->getLayout(), storage.bindGroupCache.getBindGroup(), {});
            cmdList.setImmediateData(
                &storage.pipeline->getLayout(),
                0,
                std::span(reinterpret_cast<const uint8_t*>(&data.regionOrigin), sizeof(data.regionOrigin))
            );
            cmdList.draw(3, 1, 0, 0);
        }

        void drawGSplatPick(rg::ExecuteContext& context, RendererContext& rendererContext, const HitTestDrawData& data)
        {
            if (!data.gsplatScene)
                return;

            auto& storage = rendererContext.getPassStorage().getOrCreate<HitTestPass, HitTestGSplatStorage>();
            auto& renderBackend = context.getRenderBackend();

            if (!storage.shader)
            {
                storage.shader = std::make_shared<PassShader>(
                    renderBackend.getDevice(),
                    "GSplatPick",
                    makeVertexFragmentBytecode(
                        renderBackend.getRHIBackend(),
                        GET_PASS_SHADER_BYTECODE(GSplatPick, Vertex),
                        GET_PASS_SHADER_BYTECODE(GSplatPick, Fragment)
                    )
                );
                storage.bindGroupLayout = createPassBindGroupLayout(renderBackend, generated::kGSplatPick_Bindings);
            }

            const rhi::Buffer* splatData = &data.gsplatScene->getSplatDataBuffer();
            const rhi::Buffer* splatIndices = context.getBuffer(data.gsplatSplatIndices);
            const rhi::Buffer* pickIds = context.getBuffer(data.gsplatPickIds);
            if (storage.bindGroupCache.needUpdate(splatData, splatIndices, pickIds))
            {
                storage.bindGroupCache.update(
                    renderBackend,
                    *storage.bindGroupLayout,
                    [&](rhi::BindGroup& bindGroup)
                    {
                        PassBindGroupWriter writer(generated::kGSplatPick_Bindings);
                        writer.setBuffer("sGPUSplatDataBuffer", splatData);
                        writer.setBuffer("VisibleSplatIndexBuffer", splatIndices);
                        writer.setBuffer("sPickIdByInstance", pickIds);
                        writer.apply(bindGroup);
                    }
                );
            }

            if (!storage.pipeline)
            {
                storage.pipeline = createGSplatPickPipeline(
                    rendererContext,
                    storage.shader->getVariant(),
                    storage.bindGroupCache.getBindGroup()->getLayout()
                );
            }

            auto& cmdList = context.getCommandList();
            cmdList.bindPipeline(storage.pipeline.get());
            cmdList.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &storage.pipeline->getLayout(), storage.bindGroupCache.getBindGroup(), {});
            cmdList.setBindGroup(3, rhi::PipelineBindPoint::Graphics, &storage.pipeline->getLayout(), &data.scene->getInstanceDataBindGroup(), {});

            constexpr uint32_t kDrawIndirectCommandSize = 4 * sizeof(uint32_t);
            cmdList.drawIndirect(context.getBuffer(data.gsplatDrawIndirect), 0, 1, kDrawIndirectCommandSize);
        }

        rhi::Pipeline* createPipeline(
            RendererContext& rendererContext,
            MaterialProxy& material,
            VertexLayout vertexLayout)
        {
            auto shaderVariant = material.getOrCreateShaderVariant(BuiltinRenderTags::HitTest, vertexLayout);
            auto& pipelineCache = rendererContext.getRenderBackend().getPipelineCache();

            const rhi::BindGroupLayout* instanceLayout = &rendererContext.getVertexLayoutBindGroupLayout(vertexLayout.getType());

            const bool usesSharedGeometryShader = material.usesSharedGeometryShader(BuiltinRenderTags::HitTest);
            const rhi::BindGroup* materialParameterBindGroup = usesSharedGeometryShader ? nullptr : material.getParametersBindGroup();
            auto* pipelineLayout = createRenderPassPipelineLayout(
                rendererContext,
                materialParameterBindGroup ? &materialParameterBindGroup->getLayout() : nullptr,
                instanceLayout
            );

            PipelineCache::GraphicsKey pipelineKey;
            pipelineKey.pipelineState = createOpaqueMeshPipelineState(material.getAttributes().doubleSided, rhi::CompareOp::Greater_Equal);
            pipelineKey.pipelineState.depthWriteEnable = writesDepth(material) ? 1 : 0;
            pipelineKey.pipelineState.shader = shaderVariant;
            pipelineKey.pipelineState.vertexLayout = vertexLayout;
            pipelineKey.pipelineState.attachmentFormats = AttachmentFormats::get<rhi::TextureFormat::D32_SFLOAT, rhi::TextureFormat::R32_UINT>();
            pipelineKey.pipelineLayout = pipelineLayout;
            return pipelineCache.getOrCreateGraphicsPipeline(pipelineKey);
        }
    }

    void HitTestPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        const SceneView& view,
        const RenderData& renderData,
        HitTestRequest&& request)
    {
        std::vector<HitTestCandidate> candidates;
        std::vector<HitTestOwner> owners;

        auto collect = [&](const DrawItemBucket& bucket)
        {
            for (const DrawItemEntry& entry : bucket)
            {
                const DrawItem& drawItem = (*renderData.drawItems)[entry.itemIndex];
                if (!drawItem.source || !drawItem.source->getOwner().isValid())
                    continue;

                owners.push_back(HitTestOwner{ drawItem.source->getOwner(), packMeshSubIndex(drawItem.lodLevel, drawItem.sectionIndex) });
                candidates.push_back(HitTestCandidate{ drawItem, static_cast<uint32_t>(owners.size()) });
            }
        };
        collect(*renderData.opaqueBucket);
        collect(*renderData.translucentBucket);

        VisualizationItems& visualizationItems = *renderData.visualizationItems;

        // GSplatPass 只在完整管线分支里添加, 其它分支下 blackboard 里取不到这两个 buffer
        auto& blackboard = renderGraph.getBlackboard();
        const rg::BufferHandle gsplatSplatIndices = blackboard.get<rg::BufferHandle>("SplatIndices"_hs(view.getViewId()));
        const rg::BufferHandle gsplatDrawIndirect = blackboard.get<rg::BufferHandle>("GSplatDrawIndirect"_hs(view.getViewId()));
        std::vector<uint32_t> gsplatPickIdTable;
        if (scene.getGSplatScene() && gsplatSplatIndices.isValid() && gsplatDrawIndirect.isValid())
        {
            for (const GSplatRenderProxy* proxy : scene.getGSplatRenderProxies())
            {
                if (!proxy->isVisible() || !proxy->getOwner().isValid())
                    continue;

                owners.push_back(HitTestOwner{ proxy->getOwner(), 0 });
                const uint32_t instanceIndex = proxy->getInstanceIndex();
                if (gsplatPickIdTable.size() <= instanceIndex)
                    gsplatPickIdTable.resize(instanceIndex + 1, 0u);
                gsplatPickIdTable[instanceIndex] = static_cast<uint32_t>(owners.size());
            }
        }
        const bool hasGSplat = !gsplatPickIdTable.empty();

        const rg::TextureHandle vgVBuffer = blackboard.get<rg::TextureHandle>("VGVBuffer"_hs(view.getViewId()));
        const rg::TextureHandle vgSceneDepth = blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(view.getViewId()));
        const rg::BufferHandle vgVisibleMeshlets = blackboard.get<rg::BufferHandle>("VGVisibleMeshlets"_hs(view.getViewId()));
        std::vector<uint32_t> vgPickIdTable;
        bool hasVirtualGeometry = false;
        if (const VirtualGeometryManager* vgManager = scene.getVirtualGeometryManager();
            vgManager && vgManager->getInstanceSlotCount() > 0 && vgVBuffer.isValid() && vgSceneDepth.isValid() && vgVisibleMeshlets.isValid())
        {
            vgPickIdTable.resize(vgManager->getInstanceSlotCount(), 0u);
            for (const StaticMeshRenderProxy* proxy : scene.getStaticMeshRenderProxies())
            {
                if (!proxy->isVisible() || !proxy->isVirtualGeometry() || !proxy->getOwner().isValid())
                    continue;

                owners.push_back(HitTestOwner{ proxy->getOwner(), 0 });
                const uint32_t vgSlot = proxy->getVirtualGeometryInstanceId();
                if (vgSlot < vgPickIdTable.size())
                {
                    vgPickIdTable[vgSlot] = static_cast<uint32_t>(owners.size());
                    hasVirtualGeometry = true;
                }
            }
        }

        if (candidates.empty() && visualizationItems.empty() && !hasGSplat && !hasVirtualGeometry)
        {
            request.promise->set_value(HitTestResult{});
            return;
        }

        auto assignPickIds = [&owners](auto& items)
        {
            for (auto& item : items)
            {
                owners.push_back(HitTestOwner{ item.owner, item.subIndex });
                item.pickId = static_cast<uint32_t>(owners.size());
            }
        };
        assignPickIds(visualizationItems.icons);
        assignPickIds(visualizationItems.points);
        assignPickIds(visualizationItems.lines);
        assignPickIds(visualizationItems.wireframeBoxes);
        assignPickIds(visualizationItems.wireframeSpheres);
        assignPickIds(visualizationItems.wireframeCapsules);
        assignPickIds(visualizationItems.wireframeCylinders);
        assignPickIds(visualizationItems.wireframeSphericalCones);
        assignPickIds(visualizationItems.wireframeGeometries);

        const uint32_t viewId = view.getViewId();
        const float4 sceneViewport = view.getViewport();
        const uint32_t width = uint32_t(sceneViewport.z);
        const uint32_t height = uint32_t(sceneViewport.w);

        const int2 clampedClickPos = {
            std::clamp(request.pixel.x, 0, int32_t(width) - 1),
            std::clamp(request.pixel.y, 0, int32_t(height) - 1)
        };

        // 细线/小物体可能一个像素都不精确落在点击点上, 所以回读点击点周围一块区域
        const int32_t regionSize = request.radius * 2 + 1;
        const int32_t regionWidth = std::min<int32_t>(regionSize, int32_t(width));
        const int32_t regionHeight = std::min<int32_t>(regionSize, int32_t(height));
        const int32_t regionOriginX = std::clamp(clampedClickPos.x - request.radius, 0, int32_t(width) - regionWidth);
        const int32_t regionOriginY = std::clamp(clampedClickPos.y - request.radius, 0, int32_t(height) - regionHeight);
        const int32_t clickLocalX = clampedClickPos.x - regionOriginX;
        const int32_t clickLocalY = clampedClickPos.y - regionOriginY;

        rg::TextureHandle idTexture;
        rg::TextureHandle depthTexture;

        renderGraph.addGraphicsPass<HitTestDrawData>(
            "HitTest"_hs,
            [&](rg::RenderGraph::Builder& builder, HitTestDrawData& data)
            {
                data.candidates = std::move(candidates);
                data.scene = &scene;
                data.viewId = viewId;
                data.viewport = float4(float(-regionOriginX), float(-regionOriginY), float(width), float(height));
                data.targetExtent = int2(regionWidth, regionHeight);
                data.visualization = VisualizationRenderData::build(rendererContext, visualizationItems, view.getCameraOrigin());
                if (!data.visualization.empty())
                    data.visualization.declareBuffer(builder, "HitTestVisualizationInstanceBuffer"_hs(viewId));

                if (hasGSplat)
                {
                    data.gsplatScene = scene.getGSplatScene();
                    data.gsplatPickIdTable = std::move(gsplatPickIdTable);
                    data.gsplatSplatIndices = builder.accessBuffer(gsplatSplatIndices, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.gsplatDrawIndirect = builder.accessBuffer(gsplatDrawIndirect, rhi::BufferUsage::Indirect, rg::AccessType::Read_Only);

                    rhi::BufferDesc pickIdsDesc;
                    pickIdsDesc.size = data.gsplatPickIdTable.size() * sizeof(uint32_t);
                    pickIdsDesc.usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst;
                    rg::BufferHandle pickIds = builder.createBuffer("HitTestGSplatPickIds"_hs(viewId), pickIdsDesc);
                    data.gsplatPickIds = builder.accessBuffer(pickIds, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                }

                if (hasVirtualGeometry)
                {
                    data.hasVirtualGeometry = true;
                    data.regionOrigin = int2(regionOriginX, regionOriginY);
                    data.vgPickIdTable = std::move(vgPickIdTable);
                    data.vgVBuffer = builder.sample(vgVBuffer);
                    data.vgSceneDepth = builder.sample(vgSceneDepth);
                    data.vgVisibleMeshlets = builder.accessBuffer(vgVisibleMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);

                    rhi::BufferDesc pickIdsDesc;
                    pickIdsDesc.size = data.vgPickIdTable.size() * sizeof(uint32_t);
                    pickIdsDesc.usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst;
                    rg::BufferHandle pickIds = builder.createBuffer("HitTestVGPickIds"_hs(viewId), pickIdsDesc);
                    data.vgPickIds = builder.accessBuffer(pickIds, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                }

                rhi::TextureDesc idDesc;
                idDesc.type = rhi::TextureType::Texture_2D;
                idDesc.format = rhi::TextureFormat::R32_UINT;
                idDesc.extent = { uint32_t(regionWidth), uint32_t(regionHeight), 1 };
                idDesc.mipCount = 1;
                idDesc.layerCount = 1;
                idDesc.usage = rhi::TextureUsage::Color_Attachment | rhi::TextureUsage::Transfer_Src;
                idTexture = builder.createTexture("HitTestId"_hs(viewId), idDesc);

                rhi::TextureDesc depthDesc;
                depthDesc.type = rhi::TextureType::Texture_2D;
                depthDesc.format = rhi::TextureFormat::D32_SFLOAT;
                depthDesc.extent = { uint32_t(regionWidth), uint32_t(regionHeight), 1 };
                depthDesc.mipCount = 1;
                depthDesc.layerCount = 1;
                depthDesc.usage = rhi::TextureUsage::Depth_Stencil_Attachment | rhi::TextureUsage::Transfer_Src;
                depthTexture = builder.createTexture("HitTestDepth"_hs(viewId), depthDesc);

                data.idTarget = builder.addColorAttachment(idTexture, rhi::AttachmentLoadOp::Clear);
                data.depth = builder.addDepthStencilAttachment(depthTexture, rhi::AttachmentLoadOp::Clear, true, rhi::AttachmentLoadOp::Dont_Care, false);

                // 回读 pass 要读的是写入之后的那份句柄, 不是 createTexture() 刚建出来的原始句柄
                idTexture = data.idTarget;
                depthTexture = data.depth;
            },
            [&rendererContext](rg::ExecuteContext& context, HitTestDrawData& data)
            {
                auto& cmdList = context.getCommandList();

                // prepare() 会插 barrier, 必须在 beginPass() 之前
                for (const VisualizationGeometryGroup& group : data.visualization.getGeometryGroups())
                    group.geometry->prepare(cmdList);

                data.visualization.upload(context);
                if (data.gsplatScene)
                    uploadPickIdBuffer(context, data.gsplatPickIds, data.gsplatPickIdTable);
                if (data.hasVirtualGeometry)
                    uploadPickIdBuffer(context, data.vgPickIds, data.vgPickIdTable);

                std::vector<uint32_t> instanceIndices;
                std::vector<uint32_t> firstInstances;
                instanceIndices.reserve(data.candidates.size());
                firstInstances.reserve(data.candidates.size());
                for (const HitTestCandidate& candidate : data.candidates)
                {
                    firstInstances.push_back(static_cast<uint32_t>(instanceIndices.size() / 2));
                    candidate.drawItem.appendInstanceWords(instanceIndices);
                }

                if (!data.candidates.empty() && !rendererContext.getIndicesBuffer().upload(cmdList, instanceIndices))
                {
                    context.beginPass();
                    return;
                }

                context.beginPass();

                // 视口覆盖整个屏幕但原点是负的, 回读区域恰好落在这张小贴图的左上角
                cmdList.setViewport(data.viewport.x, data.viewport.y, data.viewport.z, data.viewport.w, 0.0f, 1.0f);
                cmdList.setScissor(0, 0, uint32_t(data.targetExtent.x), uint32_t(data.targetExtent.y));

                uint32_t dynamicOffset = rendererContext.getViewDataManager().getViewDataDynamicOffset(data.viewId);
                cmdList.setBindGroup(
                    1,
                    rhi::PipelineBindPoint::Graphics,
                    &rendererContext.getGlobalPipelineLayout(),
                    &rendererContext.getViewDataManager().getBindGroup(),
                    { &dynamicOffset, 1 }
                );

                rhi::Pipeline* currentPipeline = nullptr;
                const rhi::PipelineLayout* instanceBindLayout = nullptr;
                const rhi::BindGroup* boundInstanceBindGroup = nullptr;
                MaterialProxy* prevMaterial = nullptr;
                GeometryProxy* prevGeometry = nullptr;

                for (uint32_t i = 0; i < data.candidates.size(); ++i)
                {
                    const HitTestCandidate& candidate = data.candidates[i];
                    const DrawItem& drawItem = candidate.drawItem;
                    VertexLayout vertexLayout = drawItem.getVertexLayout();

                    rhi::Pipeline* pipeline = drawItem.material->getCachedPipeline(BuiltinRenderTags::HitTest, vertexLayout);
                    if (!pipeline)
                    {
                        pipeline = createPipeline(rendererContext, *drawItem.material, vertexLayout);
                        drawItem.material->cachePipeline(BuiltinRenderTags::HitTest, vertexLayout, pipeline);
                    }
                    if (pipeline != currentPipeline)
                    {
                        cmdList.bindPipeline(pipeline);
                        currentPipeline = pipeline;
                    }

                    if (drawItem.material != prevMaterial)
                    {
                        const rhi::BindGroup* parametersBindGroup = drawItem.material->usesSharedGeometryShader(BuiltinRenderTags::HitTest)
                            ? nullptr
                            : drawItem.material->getParametersBindGroup();
                        if (parametersBindGroup)
                        {
                            cmdList.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &currentPipeline->getLayout(), parametersBindGroup, {});
                        }
                        prevMaterial = drawItem.material;
                    }

                    // set3 必须排在 set2 之后绑, 否则 set2 换了布局会让它失效
                    const rhi::BindGroup& instanceBindGroup = data.scene->getVertexLayoutBindGroup(vertexLayout.getType());
                    if (&currentPipeline->getLayout() != instanceBindLayout || &instanceBindGroup != boundInstanceBindGroup)
                    {
                        cmdList.setBindGroup(3, rhi::PipelineBindPoint::Graphics, &currentPipeline->getLayout(), &instanceBindGroup, {});
                        instanceBindLayout = &currentPipeline->getLayout();
                        boundInstanceBindGroup = &instanceBindGroup;
                    }

                    if (drawItem.geometry != prevGeometry)
                    {
                        drawItem.bind(cmdList);
                        prevGeometry = drawItem.geometry;
                    }

                    struct HitTestPushConstants
                    {
                        uint32_t pickId;
                    };
                    HitTestPushConstants pushConstants{ candidate.pickId };
                    cmdList.setImmediateData(&currentPipeline->getLayout(), 0, std::span(reinterpret_cast<const uint8_t*>(&pushConstants), sizeof(pushConstants)));

                    drawItem.draw(cmdList, drawItem.getInstanceCount(), firstInstances[i]);
                }

                drawGSplatPick(context, rendererContext, data);
                drawVirtualGeometryPick(context, rendererContext, data);

                if (data.visualization.empty())
                    return;

                auto& storage = rendererContext.getPassStorage().getOrCreate<HitTestPass, HitTestVisualizationStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto initPickShape = [&](PickShape& shape, VisualizationShapePipelines::Entry& entry, const char* name,
                    auto&& vertexSpirv, auto&& vertexWgsl, auto&& fragmentSpirv, auto&& fragmentWgsl,
                    const auto& bindings, rhi::PrimitiveTopology topology, bool hasVertexInput)
                {
                    if (shape.shader)
                        return;

                    shape.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(), name,
                        makeVertexFragmentBytecode(renderBackend.getRHIBackend(), vertexSpirv, vertexWgsl, fragmentSpirv, fragmentWgsl)
                    );
                    shape.layout = createPassBindGroupLayout(renderBackend, bindings);
                    entry.layout = shape.layout.get();
                    entry.pipeline = createVisualizationPickPipeline(rendererContext, shape.shader->getVariant(), *shape.layout, topology, hasVertexInput);
                };

                initPickShape(storage.icon, storage.pipelines.icon, "VisualizationIconPick",
                    GET_PASS_SHADER_BYTECODE(VisualizationIconPick, Vertex), GET_PASS_SHADER_BYTECODE(VisualizationIconPick, Fragment),
                    generated::kVisualizationIconPick_Bindings, rhi::PrimitiveTopology::Triangle_Strip, false);
                initPickShape(storage.point, storage.pipelines.point, "VisualizationPointPick",
                    GET_PASS_SHADER_BYTECODE(VisualizationPointPick, Vertex), GET_PASS_SHADER_BYTECODE(VisualizationPointPick, Fragment),
                    generated::kVisualizationPointPick_Bindings, rhi::PrimitiveTopology::Triangle_Strip, false);
                initPickShape(storage.line, storage.pipelines.line, "VisualizationLinePick",
                    GET_PASS_SHADER_BYTECODE(VisualizationLinePick, Vertex), GET_PASS_SHADER_BYTECODE(VisualizationLinePick, Fragment),
                    generated::kVisualizationLinePick_Bindings, rhi::PrimitiveTopology::Line_List, false);
                initPickShape(storage.wireframeBox, storage.pipelines.wireframeBox, "VisualizationWireframeBoxPick",
                    GET_PASS_SHADER_BYTECODE(VisualizationWireframeBoxPick, Vertex), GET_PASS_SHADER_BYTECODE(VisualizationWireframeBoxPick, Fragment),
                    generated::kVisualizationWireframeBoxPick_Bindings, rhi::PrimitiveTopology::Line_List, true);
                initPickShape(storage.wireframeSphere, storage.pipelines.wireframeSphere, "VisualizationWireframeSpherePick",
                    GET_PASS_SHADER_BYTECODE(VisualizationWireframeSpherePick, Vertex), GET_PASS_SHADER_BYTECODE(VisualizationWireframeSpherePick, Fragment),
                    generated::kVisualizationWireframeSpherePick_Bindings, rhi::PrimitiveTopology::Line_List, true);
                initPickShape(storage.wireframeCapsule, storage.pipelines.wireframeCapsule, "VisualizationWireframeCapsulePick",
                    GET_PASS_SHADER_BYTECODE(VisualizationWireframeCapsulePick, Vertex), GET_PASS_SHADER_BYTECODE(VisualizationWireframeCapsulePick, Fragment),
                    generated::kVisualizationWireframeCapsulePick_Bindings, rhi::PrimitiveTopology::Line_List, true);
                initPickShape(storage.wireframeCylinder, storage.pipelines.wireframeCylinder, "VisualizationWireframeCylinderPick",
                    GET_PASS_SHADER_BYTECODE(VisualizationWireframeCylinderPick, Vertex), GET_PASS_SHADER_BYTECODE(VisualizationWireframeCylinderPick, Fragment),
                    generated::kVisualizationWireframeCylinderPick_Bindings, rhi::PrimitiveTopology::Line_List, true);
                initPickShape(storage.wireframeSphericalCone, storage.pipelines.wireframeSphericalCone, "VisualizationWireframeSphericalConePick",
                    GET_PASS_SHADER_BYTECODE(VisualizationWireframeSphericalConePick, Vertex), GET_PASS_SHADER_BYTECODE(VisualizationWireframeSphericalConePick, Fragment),
                    generated::kVisualizationWireframeSphericalConePick_Bindings, rhi::PrimitiveTopology::Line_List, true);
                initPickShape(storage.wireframeGeometry, storage.pipelines.wireframeGeometry, "VisualizationWireframeGeometryPick",
                    GET_PASS_SHADER_BYTECODE(VisualizationWireframeGeometryPick, Vertex), GET_PASS_SHADER_BYTECODE(VisualizationWireframeGeometryPick, Fragment),
                    generated::kVisualizationWireframeGeometryPick_Bindings, rhi::PrimitiveTopology::Line_List, false);

                data.visualization.draw(context, rendererContext, storage.bindGroupCaches, storage.pipelines);
            },
            rg::PassFlags::Skip_Begin_Pass
        );

        // 前半是 ID, 后半是深度
        const size_t readbackPlaneSize = size_t(getReadbackRowPitch(regionWidth)) * size_t(regionHeight);
        rhi::BufferDesc readbackDesc;
        readbackDesc.size = readbackPlaneSize * 2;
        readbackDesc.usage = rhi::BufferUsage::Transfer_Dst;
        TRefCountPtr<rhi::Buffer> readbackBuffer = rendererContext.getRenderBackend().getDevice().createBuffer(readbackDesc, rhi::MemoryType::Gpu_To_Cpu);

        renderGraph.addTransferPass<HitTestReadbackData>(
            "HitTestReadback"_hs,
            [&, readbackBuffer, regionOriginX, regionOriginY, regionWidth, regionHeight, clickLocalX, clickLocalY,
            promise = std::move(request.promise), owners = std::move(owners)](rg::RenderGraph::Builder& builder, HitTestReadbackData& data) mutable
            {
                data.regionOriginX = regionOriginX;
                data.regionOriginY = regionOriginY;
                data.regionWidth = regionWidth;
                data.regionHeight = regionHeight;
                data.clickLocalX = clickLocalX;
                data.clickLocalY = clickLocalY;
                data.readbackBuffer = readbackBuffer;
                data.promise = std::move(promise);
                data.owners = std::move(owners);

                data.idSource = builder.transfer(idTexture, rg::AccessType::Read_Only);
                data.depthSource = builder.transfer(depthTexture, rg::AccessType::Read_Only);

                auto readback = builder.importBuffer("HitTestReadbackBuffer"_hs(viewId), readbackBuffer.get());
                data.readback = builder.accessBuffer(readback, rhi::BufferUsage::Transfer_Dst, rg::AccessType::Write_Only);
            },
            [&rendererContext](rg::ExecuteContext& context, HitTestReadbackData& data) mutable
            {
                auto& cmdList = context.getCommandList();
                rhi::TextureView* idView = context.getTexture(data.idSource);
                rhi::Buffer* readback = context.getBuffer(data.readback);

                rhi::BufferTextureCopyRegion region;
                region.bufferOffset = 0;
                region.bytesPerRow = getReadbackRowPitch(data.regionWidth);
                region.rowsPerTexture = uint32_t(data.regionHeight);
                region.slice = { rhi::TextureAspect::Color, 0, 0, 1 };
                region.textureOffset = { 0, 0, 0 };
                region.textureExtent = { uint32_t(data.regionWidth), uint32_t(data.regionHeight), 1 };
                cmdList.copyTextureToBuffer(&idView->getTexture(), readback, { &region, 1 });

                const size_t depthPlaneOffset = size_t(region.bytesPerRow) * size_t(data.regionHeight);
                rhi::TextureView* depthView = context.getTexture(data.depthSource);
                region.bufferOffset = depthPlaneOffset;
                region.slice = { rhi::TextureAspect::Depth, 0, 0, 1 };
                cmdList.copyTextureToBuffer(&depthView->getTexture(), readback, { &region, 1 });

                rendererContext.getRenderBackend().getDeferredTaskQueue().push(
                    [readback = std::move(data.readbackBuffer), promise = std::move(data.promise), owners = std::move(data.owners),
                    regionOriginX = data.regionOriginX, regionOriginY = data.regionOriginY,
                    regionWidth = data.regionWidth, regionHeight = data.regionHeight,
                    clickLocalX = data.clickLocalX, clickLocalY = data.clickLocalY, depthPlaneOffset]() mutable
                    {
                        uint32_t pickId = 0;
                        int32_t pickX = 0;
                        int32_t pickY = 0;
                        float pickDepth = 0.0f;
                        const uint8_t* mapped = static_cast<const uint8_t*>(readback->map());
                        if (mapped)
                        {
                            const uint32_t rowPitch = getReadbackRowPitch(regionWidth);
                            int64_t bestDistSq = std::numeric_limits<int64_t>::max();
                            for (int32_t y = 0; y < regionHeight; ++y)
                            {
                                const uint32_t* row = reinterpret_cast<const uint32_t*>(mapped + size_t(y) * rowPitch);
                                for (int32_t x = 0; x < regionWidth; ++x)
                                {
                                    uint32_t candidatePickId = row[x];
                                    if (candidatePickId == 0)
                                        continue;
                                    int64_t dx = x - clickLocalX;
                                    int64_t dy = y - clickLocalY;
                                    int64_t distSq = dx * dx + dy * dy;
                                    if (distSq < bestDistSq)
                                    {
                                        bestDistSq = distSq;
                                        pickId = candidatePickId;
                                        pickX = x;
                                        pickY = y;
                                    }
                                }
                            }
                            if (pickId != 0)
                            {
                                const float* depthRow = reinterpret_cast<const float*>(mapped + depthPlaneOffset + size_t(pickY) * rowPitch);
                                pickDepth = depthRow[pickX];
                            }
                            readback->unmap();
                        }

                        HitTestResult result;
                        if (pickId != 0 && pickId <= owners.size())
                        {
                            result.owner = owners[pickId - 1].owner;
                            result.subIndex = owners[pickId - 1].subIndex;
                            result.pixel = int2(regionOriginX + pickX, regionOriginY + pickY);
                            result.depth = pickDepth;
                        }
                        promise->set_value(result);
                    },
                    kMaxFramesInFlight
                );
            }
        );
    }
}
