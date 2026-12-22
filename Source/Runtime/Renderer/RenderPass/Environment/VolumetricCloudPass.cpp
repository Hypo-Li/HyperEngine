#include <Renderer/RenderPass/Environment/VolumetricCloudPass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>
#include <Renderer/ViewState/CloudHistory.h>

#include <RenderBase/Proxy/MaterialProxy.h>
#include <RenderBase/Shader/RenderTagRegistry.h>
#include <VolumetricCloudComposite.generated.h>
#include <VolumetricCloudTemporal.generated.h>

#include <cmath>

namespace hyp
{
    namespace
    {
        struct CloudPushConstants
        {
            float3 lightDirection;
            uint32_t hasAtmosphere;
            float3 lightIntensity;
            float padding1;
        };
        static_assert(sizeof(CloudPushConstants) == 32);

        struct CloudData
        {
            uint32_t viewId;
            float4 viewport;
            const SceneProxy* scene;
            const VolumetricCloudProxy* cloud;
            const AtmosphereProxy* atmosphere;
            rg::TextureHandle sceneDepth;
            rg::TextureHandle aerialPerspectiveLut;
            rg::TextureHandle transmittanceLut;
            rg::BufferHandle skyLightData;
            rg::TextureHandle blueNoise;
            rg::TextureHandle sceneColor;
            rg::TextureHandle cloudDepth;
            rg::TextureHandle cloudNearColor;
        };

        struct CloudStorage
        {
            TRefCountPtr<rhi::BindGroupLayout> layout;
            std::vector<BindGroupCache<8>> perViewCaches;
        };

        struct CloudCompositeData
        {
            uint32_t viewId;
            float4 viewport;
            rg::TextureHandle cloudColor;
            rg::TextureHandle cloudNearColor;
            rg::TextureHandle cloudDepth;
            rg::TextureHandle sceneDepth;
        };

        struct CloudCompositeStorage
        {
            std::shared_ptr<PassShader> shader;
            TRefCountPtr<rhi::BindGroupLayout> layout;
            TRefCountPtr<rhi::Pipeline> pipeline;
            std::vector<BindGroupCache<4>> perViewCaches;
        };

        struct CloudTemporalData
        {
            uint32_t viewId;
            float4 viewport;
            uint32_t historyValid;
            rg::TextureHandle cloudColor;
            rg::TextureHandle cloudDepth;
            rg::TextureHandle historyColor;
            rg::TextureHandle historyDepth;
            rg::TextureHandle cloudNearColor;
            rg::TextureHandle historyNearColor;
            rg::TextureHandle sceneDepth;
        };

        struct CloudTemporalStorage
        {
            struct HistoryState
            {
                bool valid = false;
                VolumetricCloudShaderParameters parameters;
                float4 viewport;
            };
            std::shared_ptr<PassShader> shader;
            TRefCountPtr<rhi::BindGroupLayout> layout;
            TRefCountPtr<rhi::Pipeline> pipeline;
            std::vector<BindGroupCache<7>> perViewCaches;
            std::vector<HistoryState> histories;
        };
    }

    void VolumetricCloudPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        const SceneView& view,
        const VolumetricCloudProxy& cloud,
        const AtmosphereProxy* atmosphere,
        CloudHistory& cloudHistory)
    {
        MaterialProxy* material = cloud.getMaterial();
        if (!material || material->getAttributes().domain != MaterialDomain::Volume)
            return;
        rg::ScopedDebugGroup debugGroup(renderGraph, "VolumetricCloud"_hs);

        float4 fullViewport = view.getViewport();
        uint2 quarterExtent(static_cast<uint32_t>(std::ceil(fullViewport.z * 0.25f)), static_cast<uint32_t>(std::ceil(fullViewport.w * 0.25f)));
        uint2 halfExtent(static_cast<uint32_t>(std::ceil(fullViewport.z * 0.5f)), static_cast<uint32_t>(std::ceil(fullViewport.w * 0.5f)));
        SkyLightProxy* skyLight = scene.getActiveSkyLightProxy();
        rg::TextureHandle cloudColor;
        rg::TextureHandle cloudDepth;
        rg::TextureHandle cloudNearColor;
        renderGraph.addGraphicsPass<CloudData>(
            "VolumetricCloud"_hs,
            [&](rg::RenderGraph::Builder& builder, CloudData& data)
            {
                data.viewId = view.getViewId();
                data.viewport = float4(0, 0, float(quarterExtent.x), float(quarterExtent.y));
                data.scene = &scene;
                data.cloud = &cloud;
                data.atmosphere = atmosphere;
                auto& blackboard = builder.getBlackboard();
                data.sceneDepth = builder.sample(blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(data.viewId)));
                rhi::Buffer& skyLightBuffer = skyLight ? skyLight->getDataBuffer() : rendererContext.getRenderBackend().getDefaultResources().getDummyStorageBuffer();
                data.skyLightData = builder.accessBuffer(
                    getOrImportBuffer(builder, "SkyLightData"_hs(scene.getSceneId()), &skyLightBuffer),
                    rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.blueNoise = builder.sample(getOrImportTexture(
                    builder, "BlueNoiseVec2Texture"_hs, &rendererContext.getRenderBackend().getDefaultResources().getBlueNoiseVec2View()));
                if (atmosphere)
                {
                    data.aerialPerspectiveLut = builder.sample(blackboard.get<rg::TextureHandle>("AerialPerspectiveLut"_hs(data.viewId)));
                    data.transmittanceLut = builder.sample(blackboard.get<rg::TextureHandle>("TransmittanceLut"_hs(scene.getSceneId())));
                }
                rhi::TextureDesc desc;
                desc.type = rhi::TextureType::Texture_2D;
                desc.format = rhi::TextureFormat::RGBA16_SFLOAT;
                desc.extent = { static_cast<uint32_t>(data.viewport.z), static_cast<uint32_t>(data.viewport.w), 1 };
                desc.mipCount = 1;
                desc.layerCount = 1;
                desc.usage = rhi::TextureUsage::Color_Attachment | rhi::TextureUsage::Sampled;
                cloudColor = builder.createTexture("VolumetricCloudColor"_hs(data.viewId), desc);
                data.sceneColor = builder.addColorAttachment(cloudColor, rhi::AttachmentLoadOp::Dont_Care);
                cloudColor = data.sceneColor;
                desc.format = rhi::TextureFormat::RGBA16_SFLOAT;
                cloudDepth = builder.createTexture("VolumetricCloudDepth"_hs(data.viewId), desc);
                data.cloudDepth = builder.addColorAttachment(cloudDepth, rhi::AttachmentLoadOp::Dont_Care);
                cloudDepth = data.cloudDepth;
                desc.format = rhi::TextureFormat::RGBA16_SFLOAT;
                cloudNearColor = builder.createTexture("VolumetricCloudNearColor"_hs(data.viewId), desc);
                data.cloudNearColor = builder.addColorAttachment(cloudNearColor, rhi::AttachmentLoadOp::Dont_Care);
                cloudNearColor = data.cloudNearColor;
            },
            [&rendererContext](rg::ExecuteContext& context, CloudData& data)
            {
                auto& renderBackend = context.getRenderBackend();
                auto& storage = rendererContext.getPassStorage().getOrCreate<VolumetricCloudPass, CloudStorage>();
                if (!storage.layout)
                {
                    rhi::BindGroupLayoutEntry entries[8] = {};
                    entries[0].binding = 0;
                    entries[0].type = rhi::BindingType::Uniform_Buffer;
                    entries[0].access = rhi::BindingAccess::Read_Only;
                    entries[0].count = 1;
                    entries[0].stageFlags = rhi::ShaderStage::Fragment;
                    entries[1].binding = 1;
                    entries[1].type = rhi::BindingType::Sampled_Texture;
                    entries[1].access = rhi::BindingAccess::Read_Only;
                    entries[1].count = 1;
                    entries[1].stageFlags = rhi::ShaderStage::Fragment;
                    entries[1].textureViewType = rhi::TextureViewType::Texture_View_2D;
                    entries[1].textureSampleType = rhi::TextureSampleType::Depth;
                    entries[2].binding = 2;
                    entries[2].type = rhi::BindingType::Sampled_Texture;
                    entries[2].access = rhi::BindingAccess::Read_Only;
                    entries[2].count = 1;
                    entries[2].stageFlags = rhi::ShaderStage::Fragment;
                    entries[2].textureViewType = rhi::TextureViewType::Texture_View_3D;
                    entries[2].textureSampleType = rhi::TextureSampleType::Float;
                    entries[3].binding = 3;
                    entries[3].type = rhi::BindingType::Sampler;
                    entries[3].access = rhi::BindingAccess::Read_Only;
                    entries[3].count = 1;
                    entries[3].stageFlags = rhi::ShaderStage::Fragment;
                    entries[4].binding = 4;
                    entries[4].type = rhi::BindingType::Uniform_Buffer;
                    entries[4].access = rhi::BindingAccess::Read_Only;
                    entries[4].count = 1;
                    entries[4].stageFlags = rhi::ShaderStage::Fragment;
                    entries[5].binding = 5;
                    entries[5].type = rhi::BindingType::Sampled_Texture;
                    entries[5].access = rhi::BindingAccess::Read_Only;
                    entries[5].count = 1;
                    entries[5].stageFlags = rhi::ShaderStage::Fragment;
                    entries[5].textureViewType = rhi::TextureViewType::Texture_View_2D;
                    entries[5].textureSampleType = rhi::TextureSampleType::Float;
                    entries[6].binding = 6;
                    entries[6].type = rhi::BindingType::Storage_Buffer;
                    entries[6].access = rhi::BindingAccess::Read_Only;
                    entries[6].count = 1;
                    entries[6].stageFlags = rhi::ShaderStage::Fragment;
                    entries[7].binding = 7;
                    entries[7].type = rhi::BindingType::Sampled_Texture;
                    entries[7].access = rhi::BindingAccess::Read_Only;
                    entries[7].count = 1;
                    entries[7].stageFlags = rhi::ShaderStage::Fragment;
                    entries[7].textureViewType = rhi::TextureViewType::Texture_View_2D;
                    entries[7].textureSampleType = rhi::TextureSampleType::Float;
                    storage.layout = renderBackend.getBindGroupLayoutCache().getOrCreate(entries);
                }

                if (storage.perViewCaches.size() <= data.viewId)
                    storage.perViewCaches.resize(data.viewId + 1);
                auto& bindings = storage.perViewCaches[data.viewId];
                rhi::Buffer* parameters = &data.cloud->getParametersBuffer();
                rhi::TextureView* depth = context.getTexture(data.sceneDepth);
                rhi::TextureView* aerialPerspectiveLut = data.atmosphere
                    ? context.getTexture(data.aerialPerspectiveLut)
                    : &renderBackend.getDefaultResources().getBlackTexture3DView();
                rhi::Sampler* lutSampler = renderBackend.getSamplerCache().getLinearClampNoMip();
                rhi::Buffer* skyLightData = context.getBuffer(data.skyLightData);
                rhi::TextureView* blueNoise = context.getTexture(data.blueNoise);
                rhi::TextureView* transmittanceLut = data.atmosphere
                    ? context.getTexture(data.transmittanceLut)
                    : &renderBackend.getDefaultResources().getWhiteTextureView();
                rhi::Buffer* atmosphereParameters = data.atmosphere
                    ? &data.atmosphere->getParametersBuffer()
                    : &renderBackend.getDefaultResources().getDummyUniformBuffer();
                if (bindings.needUpdate(parameters, depth, aerialPerspectiveLut, lutSampler, atmosphereParameters, transmittanceLut, skyLightData, blueNoise))
                {
                    bindings.update(renderBackend, *storage.layout, [&](rhi::BindGroup& bindGroup)
                    {
                        rhi::BufferBindingInfo bufferInfo{ parameters, 0, sizeof(VolumetricCloudShaderParameters) };
                        rhi::BufferBindingInfo atmosphereInfo{ atmosphereParameters, 0, sizeof(AtmosphereShaderParameters) };
                        rhi::BufferBindingInfo skyLightInfo{ skyLightData, 0, 8 * sizeof(float4) };
                        rhi::BindGroupEntry entries[8] = {};
                        entries[0] = { 0, rhi::BindingType::Uniform_Buffer, 0, { &bufferInfo, 1 }, {}, {} };
                        entries[1] = { 1, rhi::BindingType::Sampled_Texture, 0, {}, { &depth, 1 }, {} };
                        entries[2] = { 2, rhi::BindingType::Sampled_Texture, 0, {}, { &aerialPerspectiveLut, 1 }, {} };
                        entries[3] = { 3, rhi::BindingType::Sampler, 0, {}, {}, { &lutSampler, 1 } };
                        entries[4] = { 4, rhi::BindingType::Uniform_Buffer, 0, { &atmosphereInfo, 1 }, {}, {} };
                        entries[5] = { 5, rhi::BindingType::Sampled_Texture, 0, {}, { &transmittanceLut, 1 }, {} };
                        entries[6] = { 6, rhi::BindingType::Storage_Buffer, 0, { &skyLightInfo, 1 }, {}, {} };
                        entries[7] = { 7, rhi::BindingType::Sampled_Texture, 0, {}, { &blueNoise, 1 }, {} };
                        bindGroup.update(entries);
                    });
                }

                MaterialProxy& material = *data.cloud->getMaterial();
                VertexLayout vertexLayout(VertexLayoutType::Static_Mesh,
                    VertexAttributeMask::Position | VertexAttributeMask::Normal | VertexAttributeMask::Tangent | VertexAttributeMask::TexCoord0);
                rhi::Pipeline* pipeline = material.getCachedPipeline(BuiltinRenderTags::VolumetricCloud, vertexLayout);
                if (!pipeline)
                {
                    const rhi::BindGroup* materialBindings = material.getParametersBindGroup();
                    auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext,
                        materialBindings ? &materialBindings->getLayout() : nullptr, storage.layout.get());
                    PipelineCache::GraphicsKey key;
                    key.pipelineState = createFullscreenPipelineState();
                    key.pipelineState.shader = material.getOrCreateShaderVariant(BuiltinRenderTags::VolumetricCloud, vertexLayout);
                    key.pipelineState.attachmentFormats = AttachmentFormats::get<rhi::TextureFormat::Undefined, rhi::TextureFormat::RGBA16_SFLOAT, rhi::TextureFormat::RGBA16_SFLOAT, rhi::TextureFormat::RGBA16_SFLOAT>();
                    key.pipelineLayout = pipelineLayout;
                    pipeline = renderBackend.getPipelineCache().getOrCreateGraphicsPipeline(key);
                    material.cachePipeline(BuiltinRenderTags::VolumetricCloud, vertexLayout, pipeline);
                }

                CloudPushConstants constants{};
                constants.lightDirection = data.scene->getMainLightDirection(0);
                constants.hasAtmosphere = data.atmosphere ? 1u : 0u;
                constants.lightIntensity = data.scene->getMainLightIntensity(0);
                auto& cmdList = context.getCommandList();
                setViewportAndScissor(cmdList, data.viewport);
                cmdList.bindPipeline(pipeline);
                auto& viewDataManager = rendererContext.getViewDataManager();
                uint32_t viewOffset = viewDataManager.getViewDataDynamicOffset(data.viewId);
                cmdList.setBindGroup(1, rhi::PipelineBindPoint::Graphics, &pipeline->getLayout(), &viewDataManager.getBindGroup(), { &viewOffset, 1 });
                if (const rhi::BindGroup* materialBindings = material.getParametersBindGroup())
                    cmdList.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &pipeline->getLayout(), materialBindings, {});
                cmdList.setBindGroup(3, rhi::PipelineBindPoint::Graphics, &pipeline->getLayout(), bindings.getBindGroup(), {});
                cmdList.setImmediateData(&pipeline->getLayout(), 0,
                    std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&constants), sizeof(constants)));
                cmdList.draw(3, 1, 0, 0);
            }
        );

        cloudHistory.setCloudHistorySource(&cloud, material);
        if (material->isParametersDirty())
        {
            cloudHistory.resetCloudColorHistory();
            cloudHistory.resetCloudDepthHistory();
        }
        auto& temporalStorage = rendererContext.getPassStorage().getOrCreate<VolumetricCloudPass, CloudTemporalStorage>();
        if (temporalStorage.histories.size() <= view.getViewId())
            temporalStorage.histories.resize(view.getViewId() + 1);
        auto& historyState = temporalStorage.histories[view.getViewId()];
        if (!historyState.valid || !(historyState.parameters == cloud.getParameters()) ||
            historyState.viewport.x != fullViewport.x || historyState.viewport.y != fullViewport.y ||
            historyState.viewport.z != fullViewport.z || historyState.viewport.w != fullViewport.w)
        {
            cloudHistory.resetCloudColorHistory();
            cloudHistory.resetCloudDepthHistory();
            historyState.parameters = cloud.getParameters();
            historyState.viewport = fullViewport;
            historyState.valid = true;
        }
        cloudHistory.ensureCloudColorHistory(halfExtent);
        cloudHistory.ensureCloudDepthHistory(halfExtent);
        auto historyColorRead = renderGraph.importTexture("CloudHistoryColorRead"_hs(view.getViewId()), &cloudHistory.getCloudColorHistoryReadView(), rhi::ResourceState::Shader_Sampled);
        auto historyColorWrite = renderGraph.importTexture("CloudHistoryColorWrite"_hs(view.getViewId()), &cloudHistory.getCloudColorHistoryWriteView(), rhi::ResourceState::Shader_Sampled);
        auto historyDepthRead = renderGraph.importTexture("CloudHistoryDepthRead"_hs(view.getViewId()), &cloudHistory.getCloudDepthHistoryReadView(), rhi::ResourceState::Shader_Sampled);
        auto historyDepthWrite = renderGraph.importTexture("CloudHistoryDepthWrite"_hs(view.getViewId()), &cloudHistory.getCloudDepthHistoryWriteView(), rhi::ResourceState::Shader_Sampled);
        auto historyNearColorRead = renderGraph.importTexture("CloudHistoryNearColorRead"_hs(view.getViewId()), &cloudHistory.getCloudColorNearHistoryReadView(), rhi::ResourceState::Shader_Sampled);
        auto historyNearColorWrite = renderGraph.importTexture("CloudHistoryNearColorWrite"_hs(view.getViewId()), &cloudHistory.getCloudColorNearHistoryWriteView(), rhi::ResourceState::Shader_Sampled);
        rg::TextureHandle reconstructedColor;
        rg::TextureHandle reconstructedDepth;
        rg::TextureHandle reconstructedNearColor;
        renderGraph.addGraphicsPass<CloudTemporalData>(
            "VolumetricCloudTemporal"_hs,
            [&](rg::RenderGraph::Builder& builder, CloudTemporalData& data)
            {
                data.viewId = view.getViewId();
                data.viewport = float4(0, 0, float(halfExtent.x), float(halfExtent.y));
                data.historyValid = cloudHistory.isCloudColorHistoryValid() && cloudHistory.isCloudDepthHistoryValid() ? 1u : 0u;
                data.cloudColor = builder.sample(cloudColor);
                data.cloudDepth = builder.sample(cloudDepth);
                data.historyColor = builder.sample(historyColorRead);
                data.historyDepth = builder.sample(historyDepthRead);
                data.cloudNearColor = builder.sample(cloudNearColor);
                data.historyNearColor = builder.sample(historyNearColorRead);
                data.sceneDepth = builder.sample(builder.getBlackboard().get<rg::TextureHandle>("SceneDepthD"_hs(data.viewId)));
                reconstructedColor = builder.addColorAttachment(historyColorWrite, rhi::AttachmentLoadOp::Dont_Care);
                reconstructedDepth = builder.addColorAttachment(historyDepthWrite, rhi::AttachmentLoadOp::Dont_Care);
                reconstructedNearColor = builder.addColorAttachment(historyNearColorWrite, rhi::AttachmentLoadOp::Dont_Care);
            },
            [&rendererContext](rg::ExecuteContext& context, CloudTemporalData& data)
            {
                auto& backend = context.getRenderBackend();
                auto& storage = rendererContext.getPassStorage().getOrCreate<VolumetricCloudPass, CloudTemporalStorage>();
                if (!storage.shader)
                {
                    storage.shader = std::make_shared<PassShader>(backend.getDevice(), "VolumetricCloudTemporal", makeVertexFragmentBytecode(backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VolumetricCloudTemporal, Vertex), GET_PASS_SHADER_BYTECODE(VolumetricCloudTemporal, Fragment)));
                    storage.layout = createPassBindGroupLayout(backend, generated::kVolumetricCloudTemporal_Bindings);
                    auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, storage.layout.get());
                    PipelineCache::GraphicsKey key;
                    key.pipelineState = createFullscreenPipelineState();
                    key.pipelineState.shader = storage.shader->getVariant();
                    key.pipelineState.attachmentFormats = AttachmentFormats::get<rhi::TextureFormat::Undefined, rhi::TextureFormat::RGBA16_SFLOAT, rhi::TextureFormat::RGBA16_SFLOAT, rhi::TextureFormat::RGBA16_SFLOAT>();
                    key.pipelineLayout = pipelineLayout;
                    storage.pipeline = backend.getPipelineCache().getOrCreateGraphicsPipeline(key);
                }
                if (storage.perViewCaches.size() <= data.viewId)
                    storage.perViewCaches.resize(data.viewId + 1);
                auto& cache = storage.perViewCaches[data.viewId];
                auto* color = context.getTexture(data.cloudColor);
                auto* depth = context.getTexture(data.cloudDepth);
                auto* historyColor = context.getTexture(data.historyColor);
                auto* historyDepth = context.getTexture(data.historyDepth);
                auto* nearColor = context.getTexture(data.cloudNearColor);
                auto* historyNearColor = context.getTexture(data.historyNearColor);
                auto* sceneDepth = context.getTexture(data.sceneDepth);
                if (cache.needUpdate(color, depth, historyColor, historyDepth, nearColor, historyNearColor, sceneDepth))
                    cache.update(backend, *storage.layout, [&](rhi::BindGroup& group)
                    {
                        PassBindGroupWriter writer(generated::kVolumetricCloudTemporal_Bindings);
                        writer.setTexture("CloudColor", color);
                        writer.setTexture("CloudDepth", depth);
                        writer.setTexture("HistoryColor", historyColor);
                        writer.setTexture("HistoryDepth", historyDepth);
                        writer.setTexture("CloudNearColor", nearColor);
                        writer.setTexture("HistoryNearColor", historyNearColor);
                        writer.setTexture("SceneDepth", sceneDepth);
                        writer.apply(group);
                    });
                auto& cmdList = context.getCommandList();
                setViewportAndScissor(cmdList, data.viewport);
                cmdList.bindPipeline(storage.pipeline.get());
                auto& viewDataManager = rendererContext.getViewDataManager();
                uint32_t viewOffset = viewDataManager.getViewDataDynamicOffset(data.viewId);
                cmdList.setBindGroup(1, rhi::PipelineBindPoint::Graphics, &storage.pipeline->getLayout(), &viewDataManager.getBindGroup(), { &viewOffset, 1 });
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &storage.pipeline->getLayout(), cache.getBindGroup(), {});
                cmdList.setImmediateData(&storage.pipeline->getLayout(), 0, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&data.historyValid), sizeof(data.historyValid)));
                cmdList.draw(3, 1, 0, 0);
            });
        cloudHistory.swapCloudColorHistory();
        cloudHistory.swapCloudDepthHistory();

        renderGraph.addGraphicsPass<CloudCompositeData>(
            "VolumetricCloudComposite"_hs,
            [&](rg::RenderGraph::Builder& builder, CloudCompositeData& data)
            {
                data.viewId = view.getViewId();
                data.viewport = view.getViewport();
                auto& blackboard = builder.getBlackboard();
                data.cloudColor = builder.sample(reconstructedColor);
                data.cloudNearColor = builder.sample(reconstructedNearColor);
                data.cloudDepth = builder.sample(reconstructedDepth);
                data.sceneDepth = builder.sample(blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(data.viewId)));
                auto sceneColor = builder.addColorAttachment(blackboard.get<rg::TextureHandle>("SceneColor"_hs(data.viewId)), rhi::AttachmentLoadOp::Load);
                blackboard.put("SceneColor"_hs(data.viewId), sceneColor);
            },
            [&rendererContext](rg::ExecuteContext& context, CloudCompositeData& data)
            {
                auto& backend = context.getRenderBackend();
                auto& storage = rendererContext.getPassStorage().getOrCreate<VolumetricCloudPass, CloudCompositeStorage>();
                if (!storage.shader)
                {
                    storage.shader = std::make_shared<PassShader>(backend.getDevice(), "VolumetricCloudComposite",
                        makeVertexFragmentBytecode(backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VolumetricCloudComposite, Vertex), GET_PASS_SHADER_BYTECODE(VolumetricCloudComposite, Fragment)));
                    storage.layout = createPassBindGroupLayout(backend, generated::kVolumetricCloudComposite_Bindings);
                    auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, storage.layout.get());
                    PipelineCache::GraphicsKey key;
                    key.pipelineState = createFullscreenPipelineState();
                    key.pipelineState.shader = storage.shader->getVariant();
                    key.pipelineState.colorBlendState = ColorBlendState::get<
                        rhi::ColorBlendAttachmentState{ true, rhi::BlendFactor::One, rhi::BlendFactor::Src_Alpha, rhi::BlendOp::Add, rhi::BlendFactor::Zero, rhi::BlendFactor::One, rhi::BlendOp::Add, 0xFF }
                    >();
                    key.pipelineState.attachmentFormats = AttachmentFormats::get<rhi::TextureFormat::Undefined, rhi::TextureFormat::RGBA16_SFLOAT>();
                    key.pipelineLayout = pipelineLayout;
                    storage.pipeline = backend.getPipelineCache().getOrCreateGraphicsPipeline(key);
                }
                if (storage.perViewCaches.size() <= data.viewId)
                    storage.perViewCaches.resize(data.viewId + 1);
                auto& cache = storage.perViewCaches[data.viewId];
                auto* cloud = context.getTexture(data.cloudColor);
                auto* depth = context.getTexture(data.sceneDepth);
                auto* nearColor = context.getTexture(data.cloudNearColor);
                auto* cloudDepth = context.getTexture(data.cloudDepth);
                if (cache.needUpdate(cloud, depth, nearColor, cloudDepth))
                    cache.update(backend, *storage.layout, [&](rhi::BindGroup& bindGroup)
                    {
                        PassBindGroupWriter writer(generated::kVolumetricCloudComposite_Bindings);
                        writer.setTexture("CloudColor", cloud);
                        writer.setTexture("SceneDepth", depth);
                        writer.setTexture("CloudNearColor", nearColor);
                        writer.setTexture("CloudDepth", cloudDepth);
                        writer.apply(bindGroup);
                    });
                auto& cmdList = context.getCommandList();
                setViewportAndScissor(cmdList, data.viewport);
                cmdList.bindPipeline(storage.pipeline.get());
                auto& viewDataManager = rendererContext.getViewDataManager();
                uint32_t viewOffset = viewDataManager.getViewDataDynamicOffset(data.viewId);
                cmdList.setBindGroup(1, rhi::PipelineBindPoint::Graphics, &storage.pipeline->getLayout(), &viewDataManager.getBindGroup(), { &viewOffset, 1 });
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &storage.pipeline->getLayout(), cache.getBindGroup(), {});
                cmdList.setImmediateData(&storage.pipeline->getLayout(), 0, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&data.viewport), sizeof(data.viewport)));
                cmdList.draw(3, 1, 0, 0);
            });
    }
}
