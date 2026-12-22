#include <Renderer/RenderPass/Lumen/GlobalDistanceFieldVisualizerPass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>
#include <Renderer/RenderPass/Lumen/LumenSceneUpdatePass.h>

#include <RenderBase/GpuResource/DistanceFieldBrickAtlas.h>
#include <Renderer/Proxy/CameraProxy.h>
#include <Renderer/Lumen/SurfaceCacheAtlas.h>
#include <Renderer/Lumen/GlobalDistanceField.h>
#include <Renderer/Lumen/LumenScene.h>

#include <GlobalDistanceFieldVisualizer.generated.h>

namespace hyp
{
    namespace
    {
        // 跟 Shader/GlobalDistanceField/GlobalDistanceFieldVisualizer.slang 里的
        // GlobalDistanceFieldVisualizerPushConstants 逐字段对应
        struct GlobalDistanceFieldVisualizerPushConstants
        {
            int32_t gdfAtlasBrickGridExtent;
            int32_t mdfAtlasBrickGridExtent;
            uint32_t visualizeMode;
            uint32_t useMeshDistanceField;
        };
        static_assert(sizeof(GlobalDistanceFieldVisualizerPushConstants) == 16);
    }

    struct GlobalDistanceFieldVisualizerData
    {
        uint32_t viewId;
        float4 viewport;
        const rhi::BindGroup* instanceDataBindGroup;
        GlobalDistanceFieldVisualizerPushConstants constants;
        rg::TextureHandle sceneColor;
        rg::BufferHandle gdfIndirection;
        rg::BufferHandle gdfObjectGrid;
        rg::TextureHandle gdfAtlas;
        rg::BufferHandle objectTable;
        rg::BufferHandle meshInstanceData;
        rg::BufferHandle cardPages;
        rg::TextureHandle cardFinalLightingAtlas;
        rg::TextureHandle cardIndirectLightingAtlas;
        rg::TextureHandle cardDirectLightingAtlas;
        rg::TextureHandle cardAlbedoAtlas;
        rg::TextureHandle cardNormalAtlas;
        rg::TextureHandle cardEmissiveAtlas;
        rg::TextureHandle cardDepthAtlas;
        // per-mesh MDF 源数据(RenderBackend::getMeshDistanceFieldBrickAtlas())——只有
        // scene.getUseMeshDistanceField() 为真时精确求交才会用到, 但不管开关状态如何都无
        // 条件绑定(跟其它图集一致的简化, 见 addToRenderGraph 里的导入/守卫), shader 端
        // 自己按 PC.useMeshDistanceField 决定采不采样
        rg::TextureHandle mdfBrickAtlas;
    };

    struct GlobalDistanceFieldVisualizerStorage
    {
        std::shared_ptr<PassShader> shader;
        TRefCountPtr<rhi::BindGroupLayout> bindGroupLayout;
        TRefCountPtr<rhi::Pipeline> pipeline;
        std::vector<BindGroupCache<15>> perViewCaches;
    };

    namespace
    {
        // 没有可画的数据时公用的兜底: 只 clear SceneColor, 理由跟 MeshSDFPass::addClearOnlyPass
        // 一致——不能让下游 Pass 读到一张从没被写过的未初始化纹理
        void addClearOnlyPass(rg::RenderGraph& renderGraph, const SceneView& view)
        {
            const uint32_t viewId = view.getViewId();
            renderGraph.addGraphicsPass<GlobalDistanceFieldVisualizerData>(
                "GlobalDistanceFieldVisualizerClearOnly"_hs,
                [&](rg::RenderGraph::Builder& builder, GlobalDistanceFieldVisualizerData& data)
                {
                    data.viewport = view.getViewport();

                    rhi::TextureDesc sceneColorDesc;
                    sceneColorDesc.type = rhi::TextureType::Texture_2D;
                    sceneColorDesc.format = rhi::TextureFormat::RGBA16_SFLOAT;
                    sceneColorDesc.extent = { uint32_t(data.viewport.z), uint32_t(data.viewport.w), 1 };
                    sceneColorDesc.mipCount = 1;
                    sceneColorDesc.layerCount = 1;
                    sceneColorDesc.usage = rhi::TextureUsage::Color_Attachment | rhi::TextureUsage::Sampled;
                    auto sceneColor = builder.createTexture("SceneColor"_hs(viewId), sceneColorDesc);
                    data.sceneColor = builder.addColorAttachment(sceneColor, rhi::AttachmentLoadOp::Clear);
                    builder.getBlackboard().put("SceneColor"_hs(viewId), data.sceneColor);
                },
                [](rg::ExecuteContext&, GlobalDistanceFieldVisualizerData&) {}
            );
        }

        rhi::Pipeline* createGlobalDistanceFieldVisualizerPipeline(
            RendererContext& rendererContext,
            ShaderVariant shaderVariant,
            const rhi::BindGroupLayout& bindGroupLayout
        )
        {
            auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, &bindGroupLayout, &rendererContext.getInstanceDataBindGroupLayout());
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

    void GlobalDistanceFieldVisualizerPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        const SceneView& view,
        const CameraProxy& camera)
    {
        const uint32_t viewId = view.getViewId();

        LumenScene* lumenScene = scene.getLumenScene();
        if (!lumenScene)
        {
            addClearOnlyPass(renderGraph, view);
            return;
        }

        RenderBackend& renderBackend = rendererContext.getRenderBackend();
        GlobalDistanceField& gdf = camera.getGlobalDistanceField();

        DistanceFieldBrickAtlas& gdfAtlasPool = lumenScene->getGlobalDistanceFieldBrickAtlas();
        // per-mesh MDF 源数据——只有 scene.getUseMeshDistanceField() 为真时精确求交才需要它
        // 就绪, 见下面的守卫和 GlobalDistanceFieldVisualizer.slang 里的 resolveMdfHit()
        DistanceFieldBrickAtlas& mdfAtlasPool = renderBackend.getMeshDistanceFieldBrickAtlas();
        MeshShapeDataTable& objectTable = renderBackend.getMeshShapeDataTable();

        // 数据没就绪时退化成只 clear——不能读一张/一份还没真正传完数据的纹理/buffer
        const LumenSceneUpdateResult lumenUpdate = LumenSceneUpdatePass::addToRenderGraph(
            renderGraph, rendererContext, scene, camera, scene.getUseMeshDistanceField());
        if (!lumenUpdate.ready)
        {
            addClearOnlyPass(renderGraph, view);
            return;
        }

        rhi::Buffer* gdfIndirectionBuffer = gdf.getIndirectionBuffer();
        rhi::Buffer* gdfObjectGridBuffer = gdf.getObjectGridBuffer();
        rg::TextureHandle cardFinalLightingAtlasHandle = lumenUpdate.cardFinalLightingAtlas;
        rg::TextureHandle cardIndirectLightingAtlasHandle = lumenUpdate.cardIndirectLightingAtlas;
        rg::TextureHandle cardDirectLightingAtlasHandle = lumenUpdate.cardDirectLightingAtlas;
        rg::TextureHandle cardAlbedoAtlasHandle = lumenUpdate.cardAlbedoAtlas;
        rg::TextureHandle cardNormalAtlasHandle = lumenUpdate.cardNormalAtlas;
        rg::TextureHandle cardEmissiveAtlasHandle = lumenUpdate.cardEmissiveAtlas;
        rg::TextureHandle cardDepthAtlasHandle = lumenUpdate.cardDepthAtlas;
        rg::BufferHandle cardPagesHandle = lumenUpdate.cardPages;

        renderGraph.addGraphicsPass<GlobalDistanceFieldVisualizerData>(
            "GlobalDistanceFieldVisualizer"_hs,
            [&](rg::RenderGraph::Builder& builder, GlobalDistanceFieldVisualizerData& data)
            {
                data.viewId = viewId;
                data.viewport = view.getViewport();
                data.instanceDataBindGroup = &scene.getInstanceDataBindGroup();

                const int3 gdfBrickGridExtent = gdfAtlasPool.getBrickGridExtent();
                data.constants.gdfAtlasBrickGridExtent = gdfBrickGridExtent.x;
                data.constants.mdfAtlasBrickGridExtent = mdfAtlasPool.getBrickGridExtent().x;
                data.constants.visualizeMode = static_cast<uint32_t>(scene.getSceneVisualizeMode());
                data.constants.useMeshDistanceField = scene.getUseMeshDistanceField() ? 1u : 0u;

                rhi::TextureDesc sceneColorDesc;
                sceneColorDesc.type = rhi::TextureType::Texture_2D;
                sceneColorDesc.format = rhi::TextureFormat::RGBA16_SFLOAT;
                sceneColorDesc.extent = { uint32_t(data.viewport.z), uint32_t(data.viewport.w), 1 };
                sceneColorDesc.mipCount = 1;
                sceneColorDesc.layerCount = 1;
                sceneColorDesc.usage = rhi::TextureUsage::Color_Attachment | rhi::TextureUsage::Sampled;
                auto sceneColor = builder.createTexture("SceneColor"_hs(viewId), sceneColorDesc);
                data.sceneColor = builder.addColorAttachment(sceneColor, rhi::AttachmentLoadOp::Clear);
                builder.getBlackboard().put("SceneColor"_hs(viewId), data.sceneColor);

                data.gdfIndirection = builder.accessBuffer(
                    getOrImportBuffer(builder, "GlobalDistanceFieldIndirection"_hs(camera.getViewId()), gdfIndirectionBuffer),
                    rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.gdfObjectGrid = builder.accessBuffer(
                    getOrImportBuffer(builder, "GlobalDistanceFieldObjectGrid"_hs(camera.getViewId()), gdfObjectGridBuffer),
                    rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.gdfAtlas = builder.sample(
                    getOrImportTexture(builder, "GlobalDistanceFieldAtlas"_hs(camera.getViewId()), &gdfAtlasPool.getAtlasTextureView()));
                data.objectTable = builder.accessBuffer(
                    getOrImportBuffer(builder, "MeshShapeDataTable"_hs, objectTable.getBuffer()),
                    rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.meshInstanceData = builder.accessBuffer(
                    getOrImportBuffer(builder, "SceneMeshInstanceData"_hs(scene.getSceneId()), &scene.getMeshInstanceDataBuffer()),
                    rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.cardPages = builder.accessBuffer(cardPagesHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.cardFinalLightingAtlas = builder.sample(cardFinalLightingAtlasHandle);
                data.cardIndirectLightingAtlas = builder.sample(cardIndirectLightingAtlasHandle);
                data.cardDirectLightingAtlas = builder.sample(cardDirectLightingAtlasHandle);
                data.cardAlbedoAtlas = builder.sample(cardAlbedoAtlasHandle);
                data.cardNormalAtlas = builder.sample(cardNormalAtlasHandle);
                data.cardEmissiveAtlas = builder.sample(cardEmissiveAtlasHandle);
                data.cardDepthAtlas = builder.sample(cardDepthAtlasHandle);
                rhi::TextureView& mdfBrickAtlasView = mdfAtlasPool.isInitialized()
                    ? mdfAtlasPool.getAtlasTextureView()
                    : renderBackend.getDefaultResources().getBlackTexture3DView();
                data.mdfBrickAtlas = builder.sample(getOrImportTexture(builder, "SparseBrickAtlas"_hs, &mdfBrickAtlasView));
            },
            [&rendererContext](rg::ExecuteContext& context, GlobalDistanceFieldVisualizerData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<GlobalDistanceFieldVisualizerPass, GlobalDistanceFieldVisualizerStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& cmdList = context.getCommandList();

                if (!storage.shader)
                {
                    storage.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(),
                        "GlobalDistanceFieldVisualizer",
                        makeVertexFragmentBytecode(
                            renderBackend.getRHIBackend(),
                            GET_PASS_SHADER_BYTECODE(GlobalDistanceFieldVisualizer, Vertex),
                            GET_PASS_SHADER_BYTECODE(GlobalDistanceFieldVisualizer, Fragment)
                        )
                    );
                }

                if (!storage.bindGroupLayout)
                {
                    storage.bindGroupLayout = createPassBindGroupLayout(renderBackend, generated::kGlobalDistanceFieldVisualizer_Bindings);
                }

                if (storage.perViewCaches.size() <= data.viewId)
                {
                    storage.perViewCaches.resize(data.viewId + 1);
                }
                auto& bindGroupCache = storage.perViewCaches[data.viewId];

                rhi::Buffer* gdfIndirection = context.getBuffer(data.gdfIndirection);
                rhi::Buffer* gdfObjectGrid = context.getBuffer(data.gdfObjectGrid);
                const rhi::TextureView* gdfAtlas = context.getTexture(data.gdfAtlas);
                rhi::Buffer* objectTable = context.getBuffer(data.objectTable);
                rhi::Buffer* meshInstanceData = context.getBuffer(data.meshInstanceData);
                rhi::Buffer* cardPages = context.getBuffer(data.cardPages);
                const rhi::TextureView* cardFinalLightingAtlas = context.getTexture(data.cardFinalLightingAtlas);
                const rhi::TextureView* cardIndirectLightingAtlas = context.getTexture(data.cardIndirectLightingAtlas);
                const rhi::TextureView* cardDirectLightingAtlas = context.getTexture(data.cardDirectLightingAtlas);
                const rhi::TextureView* cardAlbedoAtlas = context.getTexture(data.cardAlbedoAtlas);
                const rhi::TextureView* cardNormalAtlas = context.getTexture(data.cardNormalAtlas);
                const rhi::TextureView* cardEmissiveAtlas = context.getTexture(data.cardEmissiveAtlas);
                const rhi::TextureView* cardDepthAtlas = context.getTexture(data.cardDepthAtlas);
                const rhi::TextureView* mdfBrickAtlas = context.getTexture(data.mdfBrickAtlas);
                rhi::Sampler* linearSampler = renderBackend.getSamplerCache().getLinearClampNoMip();

                if (bindGroupCache.needUpdate(gdfIndirection, gdfAtlas, linearSampler, objectTable, gdfObjectGrid, meshInstanceData, cardPages, cardFinalLightingAtlas, cardIndirectLightingAtlas, cardDirectLightingAtlas, cardAlbedoAtlas, cardNormalAtlas, cardEmissiveAtlas, cardDepthAtlas, mdfBrickAtlas))
                {
                    bindGroupCache.update(
                        renderBackend,
                        *storage.bindGroupLayout,
                        [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kGlobalDistanceFieldVisualizer_Bindings);
                            writer.setBuffer("GdfIndirection", gdfIndirection);
                            writer.setTexture("GdfAtlas", gdfAtlas);
                            writer.setSampler("LinearSampler", linearSampler);
                            writer.setBuffer("MeshShapeData", objectTable);
                            writer.setBuffer("ObjectGrid", gdfObjectGrid);
                            writer.setBuffer("MeshInstanceDataBuffer", meshInstanceData);
                            writer.setBuffer("CardPages", cardPages);
                            writer.setTexture("CardFinalLightingAtlas", cardFinalLightingAtlas);
                            writer.setTexture("CardIndirectLightingAtlas", cardIndirectLightingAtlas);
                            writer.setTexture("CardDirectLightingAtlas", cardDirectLightingAtlas);
                            writer.setTexture("CardAlbedoAtlas", cardAlbedoAtlas);
                            writer.setTexture("CardNormalAtlas", cardNormalAtlas);
                            writer.setTexture("CardEmissiveAtlas", cardEmissiveAtlas);
                            writer.setTexture("CardDepthAtlas", cardDepthAtlas);
                            writer.setTexture("MeshDistanceFieldBrickAtlas", mdfBrickAtlas);
                            writer.apply(bindGroup);
                        }
                    );
                }

                if (!storage.pipeline)
                {
                    storage.pipeline = createGlobalDistanceFieldVisualizerPipeline(
                        rendererContext,
                        storage.shader->getVariant(),
                        bindGroupCache.getBindGroup()->getLayout()
                    );
                }

                setViewportAndScissor(cmdList, data.viewport);

                auto& viewDataManager = rendererContext.getViewDataManager();
                const uint32_t viewDataDynamicOffset = viewDataManager.getViewDataDynamicOffset(data.viewId);
                cmdList.setBindGroup(
                    1,
                    rhi::PipelineBindPoint::Graphics,
                    &storage.pipeline->getLayout(),
                    &viewDataManager.getBindGroup(),
                    { &viewDataDynamicOffset, 1 }
                );

                cmdList.bindPipeline(storage.pipeline.get());
                cmdList.setBindGroup(
                    2,
                    rhi::PipelineBindPoint::Graphics,
                    &storage.pipeline->getLayout(),
                    bindGroupCache.getBindGroup(),
                    {}
                );
                cmdList.setBindGroup(3, rhi::PipelineBindPoint::Graphics, &storage.pipeline->getLayout(), data.instanceDataBindGroup, {});
                cmdList.setImmediateData(
                    &storage.pipeline->getLayout(),
                    0,
                    std::span<const uint8_t>(
                        reinterpret_cast<const uint8_t*>(&data.constants),
                        sizeof(data.constants))
                );

                cmdList.draw(3, 1, 0, 0);
            }
        );
    }
}
