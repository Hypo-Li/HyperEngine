#include <Renderer/RenderPass/VirtualGeometry/VirtualGeometryRasterPass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>

#include <bit>

#include <RenderBase/RenderBackend.h>
#include <RenderBase/Proxy/MaterialProxy.h>
#include <RenderBase/Shader/RenderTagRegistry.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <span>

#include <VirtualGeometryInit.generated.h>
#include <VirtualGeometryInstanceCull.generated.h>
#include <VirtualGeometryNodeTraversal.generated.h>
#include <VirtualGeometryMeshletCull.generated.h>
#include <VirtualGeometryRaster.generated.h>
#include <VirtualGeometryRasterDepthOnly.generated.h>
#include <VirtualGeometryRasterMesh.generated.h>
#include <VirtualGeometryRasterMeshDepthOnly.generated.h>
#include <VirtualGeometrySWRaster64.generated.h>
#include <VirtualGeometrySWRaster32.generated.h>
#include <VirtualGeometrySWRasterDepthOnly.generated.h>
#include <VirtualGeometrySWMerge64.generated.h>
#include <VirtualGeometrySWMerge32.generated.h>
#include <VirtualGeometrySWMergeDepthOnly.generated.h>
#include <VirtualGeometryStencil.generated.h>
#include <VirtualGeometryDebugVisualize.generated.h>
#include <VirtualGeometryMaskedBinCount.generated.h>
#include <VirtualGeometryMaskedBinPrefix.generated.h>
#include <VirtualGeometryMaskedBinScatter.generated.h>

namespace hyp
{
    namespace
    {
        constexpr uint32_t kThreadGroupSize = 64;
        constexpr uint32_t kOcclusionFlagFirstPass = 1u << 0;
        constexpr uint32_t kOcclusionFlagEnabled = 1u << 1;
        constexpr uint32_t kOcclusionFlagDepthClamp = 1u << 2;
        constexpr uint32_t kOcclusionFlagSoftwareRaster = 1u << 3;
        constexpr uint32_t kOcclusionFlagMeshShader = 1u << 4;
        constexpr bool kEnableVirtualGeometrySoftwareRaster = true;
        constexpr uint32_t kMaxCandidateNodes = 1u << 20;
        constexpr uint32_t kMaxCandidateMeshlets = 1u << 22;
        constexpr uint32_t kMaxVisibleMeshlets = 1u << 22;
        constexpr uint32_t kMaxMaskedVisibleMeshlets = 1u << 20;
        constexpr uint32_t kMaxDoubleSidedVisibleMeshlets = 1u << 20;
        constexpr uint32_t kDrawIndirectCommandSize = 16;
        constexpr uint32_t kDrawMeshTasksIndirectCommandSize = 12;
        constexpr uint32_t kDrawArgsBufferSize = 10u * sizeof(uint32_t);
        constexpr uint32_t kDoubleSidedDrawArgsOffset = 5u * sizeof(uint32_t);
        constexpr uint32_t kUintPairSize = 8;
        constexpr float kMaxPixelError = 1.0f;

        void bindViewData(rhi::CommandList& cmdList, RendererContext& rendererContext, rhi::PipelineBindPoint bindPoint, uint32_t viewId)
        {
            auto& viewDataManager = rendererContext.getViewDataManager();
            const uint32_t viewDataDynamicOffset = viewDataManager.getViewDataDynamicOffset(viewId);
            cmdList.setBindGroup(
                1,
                bindPoint,
                &rendererContext.getGlobalPipelineLayout(),
                &viewDataManager.getBindGroup(),
                { &viewDataDynamicOffset, 1 }
            );
        }

        AttachmentFormats* getDepthOnlyAttachmentFormats(rhi::TextureFormat format) noexcept
        {
            switch (format)
            {
            case rhi::TextureFormat::D16_UNORM:
                return AttachmentFormats::get<rhi::TextureFormat::D16_UNORM>();
            case rhi::TextureFormat::D32_SFLOAT:
                return AttachmentFormats::get<rhi::TextureFormat::D32_SFLOAT>();
            case rhi::TextureFormat::D32_SFLOAT_S8_UINT:
            default:
                return AttachmentFormats::get<rhi::TextureFormat::D32_SFLOAT_S8_UINT>();
            }
        }

        struct InitPushConstants
        {
            uint32_t argsSlotCount;
            uint32_t postPass;
            uint32_t useMeshShader;
        };

        struct InstanceCullPushConstants
        {
            uint32_t instanceSlotCount;
        };

        struct NodeTraversalPushConstants
        {
            uint32_t level;
            float maxPixelError;
            uint32_t postSeed;
        };

        struct MeshletCullPushConstants
        {
            float maxPixelError;
            uint32_t postOccluded;
        };

        struct DebugPushConstants
        {
            uint32_t mode;
        };

        struct SWRasterPushConstants
        {
            uint32_t width;
            uint32_t height;
            uint32_t writeId;
            uint32_t pixelCount;
            float depthBias;
            float slopeDepthBias;
        };

        struct SWMergePushConstants
        {
            uint32_t width;
            uint32_t pixelCount;
            uint32_t originX;
            uint32_t originY;
        };

        struct RasterPushConstants
        {
            uint32_t doubleSidedPass;
        };

        struct RasterDepthBiasPushConstants
        {
            float depthBias;
            float slopeDepthBias;
            uint32_t doubleSidedPass;
        };

        template <typename T>
        std::span<const uint8_t> asBytes(const T& value)
        {
            return { reinterpret_cast<const uint8_t*>(&value), sizeof(T) };
        }

        bool isDebugVisualizeMode(SceneVisualizeMode mode)
        {
            return mode == SceneVisualizeMode::VirtualGeometryMeshlet
                || mode == SceneVisualizeMode::VirtualGeometryTriangle
                || mode == SceneVisualizeMode::VirtualGeometryLodError;
        }
    }

    struct VirtualGeometryStage
    {
        std::shared_ptr<PassShader> shader;
        TRefCountPtr<rhi::BindGroupLayout> layout;
        TRefCountPtr<rhi::Pipeline> pipeline;
        TRefCountPtr<rhi::Pipeline> doubleSidedPipeline;
    };

    struct VirtualGeometryViewCaches
    {
        BindGroupCache<9> init;
        BindGroupCache<8> instanceCull;
        std::array<BindGroupCache<14>, 2> nodeTraversal;
        BindGroupCache<13> meshletCull;
        BindGroupCache<5> raster;
        BindGroupCache<6> swRaster;
        BindGroupCache<1> swMerge;
        std::array<BindGroupCache<7>, 2> maskedBinCount;
        std::array<BindGroupCache<4>, 2> maskedBinPrefix;
        std::array<BindGroupCache<8>, 2> maskedBinScatter;
        std::array<BindGroupCache<11>, 2> maskedRaster;
        BindGroupCache<3> stencil;
        BindGroupCache<4> debug;
    };

    struct VirtualGeometryStorage
    {
        VirtualGeometryStage init;
        VirtualGeometryStage instanceCull;
        VirtualGeometryStage nodeTraversal;
        VirtualGeometryStage meshletCull;
        VirtualGeometryStage raster;
        VirtualGeometryStage rasterDepthOnly;
        VirtualGeometryStage rasterMesh;
        VirtualGeometryStage rasterMeshDepthOnly;
        VirtualGeometryStage swRaster64;
        VirtualGeometryStage swRaster32;
        VirtualGeometryStage swRasterDepthOnly;
        VirtualGeometryStage swMerge64;
        VirtualGeometryStage swMerge32;
        VirtualGeometryStage swMergeDepthOnly;
        VirtualGeometryStage maskedBinCount;
        VirtualGeometryStage maskedBinPrefix;
        VirtualGeometryStage maskedBinScatter;
        TRefCountPtr<rhi::BindGroupLayout> maskedRasterLayout;
        VirtualGeometryStage stencil;
        VirtualGeometryStage debug;
        std::vector<VirtualGeometryViewCaches> views;

        VirtualGeometryViewCaches& getViewCaches(uint32_t viewId)
        {
            if (views.size() <= viewId)
                views.resize(viewId + 1u);
            return views[viewId];
        }
    };

    struct OcclusionViewParameters
    {
        float4x4 worldToViewRot;
        float4x4 viewToClip;
        float4 cameraOrigin;
    };

    struct OcclusionParameters
    {
        OcclusionViewParameters previousView;
        OcclusionViewParameters currentView;
        float2 hzbUvFactor;
        uint2 hzbBaseExtent;
        uint32_t hzbMipCount;
        uint32_t flags;
        uint32_t requiredInstanceFlags;
        uint32_t padding;
    };
    static_assert(sizeof(OcclusionParameters) == 320u);

    struct OcclusionUploadData
    {
        OcclusionParameters parameters;
        rg::BufferHandle buffer;
    };

    struct OcclusionBuffers
    {
        rg::BufferHandle instances, instanceArgs, nodes, nodeArgs, meshlets, meshletArgs, parameters;
        rg::TextureHandle hzb;
    };

    struct VirtualGeometryInitData
    {
        OcclusionBuffers occlusion;
        uint32_t viewId;
        uint32_t argsSlotCount;
        bool useMeshShader;
        rg::BufferHandle nodeArgsA;
        rg::BufferHandle nodeArgsB;
        rg::BufferHandle candidateMeshletArgs;
        rg::BufferHandle drawArgs;
        rg::BufferHandle swDrawArgs;
        rg::BufferHandle maskedArgs;
    };

    struct VirtualGeometryInstanceCullData
    {
        OcclusionBuffers occlusion;
        uint32_t viewId;
        uint32_t instanceSlotCount;
        const VirtualGeometryManager* manager;
        const rhi::BindGroup* instanceDataBindGroup;
        rg::BufferHandle nodeArgsA;
        rg::BufferHandle nodeQueue0;
    };

    struct VirtualGeometryTraversalData
    {
        OcclusionBuffers occlusion;
        uint32_t viewId;
        uint32_t levelCount;
        float maxPixelError;
        const VirtualGeometryManager* manager;
        const rhi::BindGroup* instanceDataBindGroup;
        std::array<rg::BufferHandle, 2> nodeArgs;
        std::array<rg::BufferHandle, 2> nodeQueues;
        rg::BufferHandle candidateMeshlets;
        rg::BufferHandle candidateMeshletArgs;
    };

    struct VirtualGeometryMeshletCullData
    {
        OcclusionBuffers occlusion;
        uint32_t viewId;
        float maxPixelError;
        const VirtualGeometryManager* manager;
        const rhi::BindGroup* instanceDataBindGroup;
        rg::BufferHandle candidateMeshlets;
        rg::BufferHandle candidateMeshletArgs;
        rg::BufferHandle visibleMeshlets;
        rg::BufferHandle drawArgs;
        rg::BufferHandle swDrawArgs;
        rg::BufferHandle maskedArgs;
    };

    struct VirtualGeometrySWRasterData
    {
        uint32_t viewId;
        uint32_t width;
        uint32_t height;
        uint32_t writeId;
        bool use64Bit;
        bool depthOnly;
        float2 depthBias;
        const VirtualGeometryManager* manager;
        const rhi::BindGroup* instanceDataBindGroup;
        rg::BufferHandle visibleMeshlets;
        rg::BufferHandle swDrawArgs;
        rg::BufferHandle swVBuffer;
    };

    struct VirtualGeometrySWMergeData
    {
        uint32_t viewId;
        float4 viewport;
        bool use64Bit;
        bool depthOnly;
        rhi::TextureFormat depthFormat;
        rhi::CompareOp depthCompareOp;
        bool depthClampEnable;
        rg::TextureHandle depthTarget;
        rg::BufferHandle swVBuffer;
        rg::TextureHandle vbuffer;
        rg::TextureHandle sceneDepth;
    };

    struct VirtualGeometryRasterData
    {
        uint32_t viewId;
        float4 viewport;
        VirtualGeometryOutputMode outputMode;
        rhi::TextureFormat depthFormat;
        rhi::CompareOp depthCompareOp;
        bool depthClampEnable;
        bool useMeshShader;
        float2 depthBias;
        const VirtualGeometryManager* manager;
        const rhi::BindGroup* instanceDataBindGroup;
        rg::TextureHandle vbuffer;
        rg::TextureHandle sceneDepth;
        rg::BufferHandle visibleMeshlets;
        rg::BufferHandle drawArgs;
    };

    struct VirtualGeometryDebugData
    {
        uint32_t viewId;
        float4 viewport;
        uint32_t mode;
        bool valid;
        const VirtualGeometryManager* manager;
        rg::TextureHandle sceneColor;
        rg::TextureHandle vbuffer;
        rg::BufferHandle visibleMeshlets;
    };

    struct VirtualGeometryStencilData
    {
        uint32_t viewId;
        float4 viewport;
        const VirtualGeometryManager* manager;
        rg::TextureHandle vbuffer;
        rg::TextureHandle sceneDepth;
        rg::BufferHandle visibleMeshlets;
    };

    namespace
    {
        rg::TextureHandle addSWRasterAndMergePasses(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            uint32_t viewId,
            const float4& viewport,
            const VirtualGeometryManager* manager,
            rg::BufferHandle& swDrawArgs,
            rg::BufferHandle& visibleMeshlets,
            rg::BufferHandle& swVBuffer,
            bool use64BitSW,
            bool postPass,
            const VirtualGeometryViewDesc& desc,
            rg::TextureHandle depthTarget
        )
        {
            const uint32_t width = std::max(uint32_t(viewport.z), 1u);
            const uint32_t height = std::max(uint32_t(viewport.w), 1u);
            const bool depthOnly = (desc.outputMode == VirtualGeometryOutputMode::DepthOnly);

            auto addSWRasterDispatch = [&](HString passName, uint32_t writeId)
            {
                renderGraph.addComputePass<VirtualGeometrySWRasterData>(
                    passName,
                    [&](rg::RenderGraph::Builder& builder, VirtualGeometrySWRasterData& data)
                    {
                        data.viewId = viewId;
                        data.width = width;
                        data.height = height;
                        data.writeId = writeId;
                        data.use64Bit = use64BitSW;
                        data.depthOnly = depthOnly;
                        data.depthBias = desc.depthBias;
                        data.manager = manager;
                        data.instanceDataBindGroup = &scene.getInstanceDataBindGroup();
                        data.visibleMeshlets = builder.accessBuffer(visibleMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                        data.swDrawArgs = builder.accessBuffer(swDrawArgs, rhi::BufferUsage::Indirect | rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                        data.swVBuffer = builder.accessBuffer(swVBuffer, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                        visibleMeshlets = data.visibleMeshlets;
                        swDrawArgs = data.swDrawArgs;
                        swVBuffer = data.swVBuffer;
                    },
                    [&rendererContext](rg::ExecuteContext& context, VirtualGeometrySWRasterData& data)
                    {
                        auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                        auto& renderBackend = context.getRenderBackend();
                        auto& stage = data.depthOnly ? storage.swRasterDepthOnly : (data.use64Bit ? storage.swRaster64 : storage.swRaster32);

                        if (!stage.shader)
                        {
                            if (data.depthOnly)
                            {
                                stage.shader = std::make_shared<PassShader>(
                                    renderBackend.getDevice(),
                                    "VirtualGeometrySWRasterDepthOnly",
                                    makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometrySWRasterDepthOnly, Compute)));
                                stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometrySWRasterDepthOnly_Bindings);
                            }
                            else
                            {
                                const auto bytecode = data.use64Bit
                                    ? makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometrySWRaster64, Compute))
                                    : makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometrySWRaster32, Compute));
                                stage.shader = std::make_shared<PassShader>(
                                    renderBackend.getDevice(),
                                    data.use64Bit ? "VirtualGeometrySWRaster64" : "VirtualGeometrySWRaster32",
                                    bytecode);
                                stage.layout = createPassBindGroupLayout(
                                    renderBackend,
                                    data.use64Bit ? generated::kVirtualGeometrySWRaster64_Bindings
                                                  : generated::kVirtualGeometrySWRaster32_Bindings);
                            }
                            stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout, &rendererContext.getInstanceDataBindGroupLayout());
                        }

                        auto& cache = storage.getViewCaches(data.viewId).swRaster;
                        const rhi::Buffer* instances = &data.manager->getInstanceTableBuffer();
                        const rhi::Buffer* visible = context.getBuffer(data.visibleMeshlets);
                        const rhi::Buffer* swArgs = context.getBuffer(data.swDrawArgs);
                        const rhi::Buffer* swBuf = context.getBuffer(data.swVBuffer);
                        const rhi::Buffer* pagePool = &data.manager->getPagePoolBuffer();
                        const rhi::Buffer* pageTable = &data.manager->getPageTableBuffer();
                        if (cache.needUpdate(instances, visible, swArgs, swBuf, pagePool, pageTable))
                        {
                            cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                            {
                                const auto& bindings = data.depthOnly
                                    ? generated::kVirtualGeometrySWRasterDepthOnly_Bindings
                                    : (data.use64Bit ? generated::kVirtualGeometrySWRaster64_Bindings
                                                     : generated::kVirtualGeometrySWRaster32_Bindings);
                                PassBindGroupWriter writer(bindings);
                                writer.setBuffer("VGInstances", instances);
                                writer.setBuffer("VisibleMeshlets", visible);
                                writer.setBuffer("SWDrawArgs", swArgs);
                                writer.setBuffer("SWVBuffer", swBuf);
                                writer.setBuffer("PagePool", pagePool);
                                writer.setBuffer("PageTable", pageTable);
                                writer.apply(bindGroup);
                            });
                        }

                        auto& cmdList = context.getCommandList();
                        cmdList.bindPipeline(stage.pipeline.get());
                        bindViewData(cmdList, rendererContext, rhi::PipelineBindPoint::Compute, data.viewId);
                        cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                        cmdList.setBindGroup(3, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), data.instanceDataBindGroup, {});
                        const SWRasterPushConstants constants{ data.width, data.height, data.writeId, data.width * data.height, data.depthBias.x, data.depthBias.y };
                        cmdList.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(constants));
                        cmdList.dispatchIndirect(swArgs, 0);
                    });
            };

            if (depthOnly)
            {
                addSWRasterDispatch("VirtualGeometrySWRasterDepthOnly"_hs, 0u);
            }
            else if (use64BitSW)
            {
                addSWRasterDispatch(postPass ? "VirtualGeometryPostSWRaster64"_hs : "VirtualGeometrySWRaster64"_hs, 0u);
            }
            else
            {
                addSWRasterDispatch(postPass ? "VirtualGeometryPostSWRaster32Depth"_hs : "VirtualGeometrySWRaster32Depth"_hs, 0u);
                addSWRasterDispatch(postPass ? "VirtualGeometryPostSWRaster32Id"_hs : "VirtualGeometrySWRaster32Id"_hs, 1u);
            }

            rg::TextureHandle mergedOutput;
            renderGraph.addGraphicsPass<VirtualGeometrySWMergeData>(
                depthOnly ? "VirtualGeometrySWDepthMerge"_hs : (postPass ? "VirtualGeometryPostSWMerge"_hs : "VirtualGeometrySWMerge"_hs),
                [&](rg::RenderGraph::Builder& builder, VirtualGeometrySWMergeData& data)
                {
                    data.viewId = viewId;
                    data.viewport = viewport;
                    data.use64Bit = use64BitSW;
                    data.depthOnly = depthOnly;
                    data.depthFormat = desc.depthFormat;
                    data.depthCompareOp = desc.depthCompareOp;
                    data.depthClampEnable = desc.depthClampEnable;
                    data.swVBuffer = builder.accessBuffer(swVBuffer, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    swVBuffer = data.swVBuffer;

                    auto& blackboard = builder.getBlackboard();
                    if (depthOnly)
                    {
                        data.sceneDepth = builder.addDepthAttachment(depthTarget, rhi::AttachmentLoadOp::Load, true);
                        mergedOutput = data.sceneDepth;
                    }
                    else
                    {
                        data.vbuffer = builder.addColorAttachment(blackboard.get<rg::TextureHandle>("VGVBuffer"_hs(viewId)), rhi::AttachmentLoadOp::Load);
                        data.sceneDepth = builder.addDepthStencilAttachment(blackboard.get<rg::TextureHandle>("SceneDepth"_hs(viewId)), rhi::AttachmentLoadOp::Load, true, rhi::AttachmentLoadOp::Load, false);
                        blackboard.put("VGVBuffer"_hs(viewId), data.vbuffer);
                        blackboard.put("SceneDepth"_hs(viewId), data.sceneDepth);
                        blackboard.put("SceneDepthD"_hs(viewId), builder.syncTextures(data.sceneDepth, blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(viewId))));
                        blackboard.put("SceneStencil"_hs(viewId), builder.syncTextures(data.sceneDepth, blackboard.get<rg::TextureHandle>("SceneStencil"_hs(viewId))));
                        mergedOutput = data.vbuffer;
                    }
                },
                [&rendererContext](rg::ExecuteContext& context, VirtualGeometrySWMergeData& data)
                {
                    auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                    auto& renderBackend = context.getRenderBackend();
                    auto& stage = data.depthOnly ? storage.swMergeDepthOnly : (data.use64Bit ? storage.swMerge64 : storage.swMerge32);

                    if (!stage.shader)
                    {
                        if (data.depthOnly)
                        {
                            stage.shader = std::make_shared<PassShader>(
                                renderBackend.getDevice(),
                                "VirtualGeometrySWMergeDepthOnly",
                                makeVertexFragmentBytecode(
                                    renderBackend.getRHIBackend(),
                                    GET_PASS_SHADER_BYTECODE(VirtualGeometrySWMergeDepthOnly, Vertex),
                                    GET_PASS_SHADER_BYTECODE(VirtualGeometrySWMergeDepthOnly, Fragment)));
                            stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometrySWMergeDepthOnly_Bindings);
                        }
                        else
                        {
                            const auto bytecode = data.use64Bit
                                ? makeVertexFragmentBytecode(
                                    renderBackend.getRHIBackend(),
                                    GET_PASS_SHADER_BYTECODE(VirtualGeometrySWMerge64, Vertex),
                                    GET_PASS_SHADER_BYTECODE(VirtualGeometrySWMerge64, Fragment))
                                : makeVertexFragmentBytecode(
                                    renderBackend.getRHIBackend(),
                                    GET_PASS_SHADER_BYTECODE(VirtualGeometrySWMerge32, Vertex),
                                    GET_PASS_SHADER_BYTECODE(VirtualGeometrySWMerge32, Fragment));
                            stage.shader = std::make_shared<PassShader>(
                                renderBackend.getDevice(),
                                data.use64Bit ? "VirtualGeometrySWMerge64" : "VirtualGeometrySWMerge32",
                                bytecode);
                            stage.layout = createPassBindGroupLayout(
                                renderBackend,
                                data.use64Bit ? generated::kVirtualGeometrySWMerge64_Bindings
                                              : generated::kVirtualGeometrySWMerge32_Bindings);
                        }
                    }

                    rhi::Pipeline* pipeline = stage.pipeline.get();
                    if (data.depthOnly)
                    {
                        auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, stage.layout.get());
                        PipelineCache::GraphicsKey pipelineKey;
                        pipelineKey.pipelineState = createFullscreenPipelineState();
                        pipelineKey.pipelineState.cullMode = static_cast<uint32_t>(rhi::CullMode::None);
                        pipelineKey.pipelineState.depthTestEnable = 1;
                        pipelineKey.pipelineState.depthWriteEnable = 1;
                        pipelineKey.pipelineState.depthCompareOp = static_cast<uint32_t>(data.depthCompareOp);
                        pipelineKey.pipelineState.depthClampEnable = data.depthClampEnable ? 1u : 0u;
                        pipelineKey.pipelineState.shader = stage.shader->getVariant();
                        pipelineKey.pipelineState.attachmentFormats = getDepthOnlyAttachmentFormats(data.depthFormat);
                        pipelineKey.pipelineLayout = pipelineLayout;
                        pipeline = renderBackend.getPipelineCache().getOrCreateGraphicsPipeline(pipelineKey);
                    }
                    else if (!pipeline)
                    {
                        auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, stage.layout.get());
                        PipelineCache::GraphicsKey pipelineKey;
                        pipelineKey.pipelineState = createFullscreenPipelineState();
                        pipelineKey.pipelineState.cullMode = static_cast<uint32_t>(rhi::CullMode::None);
                        pipelineKey.pipelineState.depthTestEnable = 1;
                        pipelineKey.pipelineState.depthWriteEnable = 1;
                        pipelineKey.pipelineState.depthCompareOp = static_cast<uint32_t>(rhi::CompareOp::Greater_Equal);
                        pipelineKey.pipelineState.shader = stage.shader->getVariant();
                        pipelineKey.pipelineState.attachmentFormats = AttachmentFormats::get<
                            rhi::TextureFormat::D32_SFLOAT_S8_UINT,
                            rhi::TextureFormat::R32_UINT
                        >();
                        pipelineKey.pipelineLayout = pipelineLayout;
                        stage.pipeline = renderBackend.getPipelineCache().getOrCreateGraphicsPipeline(pipelineKey);
                        pipeline = stage.pipeline.get();
                    }

                    auto& cache = storage.getViewCaches(data.viewId).swMerge;
                    const rhi::Buffer* swBuf = context.getBuffer(data.swVBuffer);
                    if (cache.needUpdate(swBuf))
                    {
                        cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                        {
                            const auto& bindings = data.depthOnly
                                ? generated::kVirtualGeometrySWMergeDepthOnly_Bindings
                                : (data.use64Bit ? generated::kVirtualGeometrySWMerge64_Bindings
                                                 : generated::kVirtualGeometrySWMerge32_Bindings);
                            PassBindGroupWriter writer(bindings);
                            writer.setBuffer("SWVBuffer", swBuf);
                            writer.apply(bindGroup);
                        });
                    }

                    auto& cmdList = context.getCommandList();
                    setViewportAndScissor(cmdList, data.viewport);
                    cmdList.bindPipeline(pipeline);
                    cmdList.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &pipeline->getLayout(), cache.getBindGroup(), {});
                    const uint32_t w = std::max(uint32_t(data.viewport.z), 1u);
                    const uint32_t h = std::max(uint32_t(data.viewport.w), 1u);
                    const uint32_t ox = static_cast<uint32_t>(std::max(data.viewport.x, 0.0f));
                    const uint32_t oy = static_cast<uint32_t>(std::max(data.viewport.y, 0.0f));
                    const SWMergePushConstants constants{ w, w * h, ox, oy };
                    cmdList.setImmediateData(&pipeline->getLayout(), 0, asBytes(constants));
                    cmdList.draw(3, 1, 0, 0);
                });

            return mergedOutput;
        }

        struct MaskedMaterialTable
        {
            std::vector<uint32_t> instanceOffsets;
            std::vector<uint32_t> materialBins;
            std::vector<MaterialProxy*> materials;
        };

        MaskedMaterialTable collectMaskedMaterials(const SceneProxy& scene, const VirtualGeometryManager& manager)
        {
            MaskedMaterialTable table;
            table.instanceOffsets.assign(manager.getInstanceSlotCount() * 2u, 0u);
            std::unordered_map<MaterialProxy*, uint32_t> binMap;
            for (auto* proxy : scene.getStaticMeshRenderProxies())
            {
                if (!proxy || !proxy->isVirtualGeometry() || proxy->getVirtualGeometryMaskedMask() == 0ull)
                    continue;
                const uint32_t slot = proxy->getVirtualGeometryInstanceId();
                const auto& proxyMaterials = proxy->getVirtualGeometryMaterials();
                table.instanceOffsets[slot * 2u] = static_cast<uint32_t>(table.materialBins.size());
                table.instanceOffsets[slot * 2u + 1u] = static_cast<uint32_t>(proxyMaterials.size());
                for (MaterialProxy* material : proxyMaterials)
                {
                    if (!material || material->getAttributes().blendMode != BlendMode::Masked)
                    {
                        table.materialBins.push_back(UINT32_MAX);
                        continue;
                    }
                    auto [it, inserted] = binMap.emplace(material, static_cast<uint32_t>(table.materials.size()));
                    if (inserted)
                        table.materials.push_back(material);
                    table.materialBins.push_back(it->second);
                }
            }
            if (table.materialBins.empty())
                table.materialBins.push_back(UINT32_MAX);
            return table;
        }

        TRefCountPtr<rhi::BindGroupLayout> makeMaskedRasterLayout(RenderBackend& backend)
        {
            std::array<rhi::BindGroupLayoutEntry, 11> entries{};
            for (uint32_t i = 0; i < 11u; ++i)
            {
                entries[i].binding = i;
                entries[i].type = rhi::BindingType::Storage_Buffer;
                entries[i].access = rhi::BindingAccess::Read_Only;
                entries[i].count = 1;
                entries[i].stageFlags = rhi::ShaderStage::Graphics;
            }
            return backend.getDevice().createBindGroupLayout(entries);
        }

        struct MaskedBinPushConstants
        {
            uint32_t binCount;
            uint32_t useMeshShader;
        };

        struct MaskedRasterPushConstants
        {
            uint32_t binIndex;
        };

        struct MaskedRasterDepthBiasPushConstants
        {
            uint32_t binIndex;
            float depthBias;
            float slopeDepthBias;
        };

        rg::TextureHandle addMaskedBinningAndRasterPasses(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            uint32_t viewId,
            float4 viewport,
            const VirtualGeometryManager* manager,
            rg::BufferHandle visibleMeshlets,
            rg::BufferHandle maskedArgs,
            bool useMeshShader,
            bool postPass,
            const VirtualGeometryViewDesc& desc,
            rg::TextureHandle currentDepthOutput
        )
        {
            MaskedMaterialTable table = collectMaskedMaterials(scene, *manager);
            if (table.materials.empty())
                return currentDepthOutput;

            const uint32_t binCount = static_cast<uint32_t>(table.materials.size());
            const auto storageTransfer = rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst;

            struct MaskedUploadData
            {
                std::vector<uint32_t> instanceOffsets, materialBins;
                rg::BufferHandle instanceOffsetsBuf, materialBinsBuf, countsBuf;
            };
            rg::BufferHandle instanceOffsetsBuf, materialBinsBuf, countsBuf;
            renderGraph.addTransferPass<MaskedUploadData>(
                postPass ? "VGPostMaskedUpload"_hs : "VGMaskedUpload"_hs,
                [&](rg::RenderGraph::Builder& builder, MaskedUploadData& data)
                {
                    data.instanceOffsets = std::move(table.instanceOffsets);
                    data.materialBins = std::move(table.materialBins);
                    data.instanceOffsetsBuf = builder.accessBuffer(
                        builder.createBuffer((postPass ? "VGPostMaskedInstOffsets"_hs : "VGMaskedInstOffsets"_hs)(viewId),
                            rhi::BufferDesc{ data.instanceOffsets.size() * 4u, storageTransfer }),
                        rhi::BufferUsage::Transfer_Dst, rg::AccessType::Write_Only);
                    data.materialBinsBuf = builder.accessBuffer(
                        builder.createBuffer((postPass ? "VGPostMaskedMatBins"_hs : "VGMaskedMatBins"_hs)(viewId),
                            rhi::BufferDesc{ data.materialBins.size() * 4u, storageTransfer }),
                        rhi::BufferUsage::Transfer_Dst, rg::AccessType::Write_Only);
                    data.countsBuf = builder.accessBuffer(
                        builder.createBuffer((postPass ? "VGPostMaskedBinCounts"_hs : "VGMaskedBinCounts"_hs)(viewId),
                            rhi::BufferDesc{ uint64_t(binCount) * 4u, storageTransfer }),
                        rhi::BufferUsage::Transfer_Dst, rg::AccessType::Write_Only);
                    instanceOffsetsBuf = data.instanceOffsetsBuf;
                    materialBinsBuf = data.materialBinsBuf;
                    countsBuf = data.countsBuf;
                },
                [](rg::ExecuteContext& context, MaskedUploadData& data)
                {
                    auto upload = [&](rg::BufferHandle dstHandle, std::span<const uint32_t> src)
                    {
                        const uint64_t bytes = src.size_bytes();
                        auto alloc = context.getRenderBackend().getStagingAllocator().forceAllocate(bytes);
                        std::memcpy(alloc.mappedData, src.data(), bytes);
                        rhi::BufferCopyRegion region{ alloc.offset, 0, bytes };
                        context.getCommandList().copyBuffer(alloc.buffer, context.getBuffer(dstHandle), { &region, 1 });
                    };
                    upload(data.instanceOffsetsBuf, data.instanceOffsets);
                    upload(data.materialBinsBuf, data.materialBins);
                    context.getCommandList().clearBuffer(context.getBuffer(data.countsBuf), 0, rhi::kWholeBuffer);
                });

            struct MaskedBinData
            {
                uint32_t viewId, binCount, useMeshShader;
                bool postPass;
                const VirtualGeometryManager* manager;
                rg::BufferHandle visibleMeshlets, maskedArgs, instanceOffsets, materialBins;
                rg::BufferHandle counts, offsets, cursors, drawArgs, items;
            };

            rg::BufferHandle offsetsBuf, cursorsBuf, drawArgsBuf, itemsBuf;
            renderGraph.addComputePass<MaskedBinData>(
                postPass ? "VGPostMaskedBinCount"_hs : "VGMaskedBinCount"_hs,
                [&](rg::RenderGraph::Builder& builder, MaskedBinData& data)
                {
                    data.viewId = viewId;
                    data.binCount = binCount;
                    data.useMeshShader = useMeshShader ? 1u : 0u;
                    data.postPass = postPass;
                    data.manager = manager;
                    data.visibleMeshlets = builder.accessBuffer(visibleMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.maskedArgs = builder.accessBuffer(maskedArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.instanceOffsets = builder.accessBuffer(instanceOffsetsBuf, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.materialBins = builder.accessBuffer(materialBinsBuf, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.counts = builder.accessBuffer(countsBuf, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    visibleMeshlets = data.visibleMeshlets;
                    maskedArgs = data.maskedArgs;
                    instanceOffsetsBuf = data.instanceOffsets;
                    materialBinsBuf = data.materialBins;
                    countsBuf = data.counts;
                },
                [&rendererContext](rg::ExecuteContext& context, MaskedBinData& data)
                {
                    auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                    auto& backend = context.getRenderBackend();
                    auto& stage = storage.maskedBinCount;
                    if (!stage.shader)
                    {
                        stage.shader = std::make_shared<PassShader>(backend.getDevice(), "VirtualGeometryMaskedBinCount",
                            makeComputeBytecode(backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryMaskedBinCount, Compute)));
                        stage.layout = createPassBindGroupLayout(backend, generated::kVirtualGeometryMaskedBinCount_Bindings);
                        stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout);
                    }
                    auto& cache = storage.getViewCaches(data.viewId).maskedBinCount[data.postPass ? 1u : 0u];
                    const auto* vis = context.getBuffer(data.visibleMeshlets);
                    const auto* args = context.getBuffer(data.maskedArgs);
                    const auto* instOff = context.getBuffer(data.instanceOffsets);
                    const auto* matBins = context.getBuffer(data.materialBins);
                    const auto* counts = context.getBuffer(data.counts);
                    const auto* pool = &data.manager->getPagePoolBuffer();
                    const auto* pageTable = &data.manager->getPageTableBuffer();
                    if (cache.needUpdate(vis, args, instOff, matBins, counts, pool, pageTable))
                    {
                        cache.update(backend, *stage.layout, [&](rhi::BindGroup& group)
                        {
                            PassBindGroupWriter writer(generated::kVirtualGeometryMaskedBinCount_Bindings);
                            writer.setBuffer("VisibleMeshlets", vis);
                            writer.setBuffer("MaskedArgs", args);
                            writer.setBuffer("VGInstanceMaterialOffsets", instOff);
                            writer.setBuffer("VGMaterialBins", matBins);
                            writer.setBuffer("BinCounts", counts);
                            writer.setBuffer("PagePool", pool);
                            writer.setBuffer("PageTable", pageTable);
                            writer.apply(group);
                        });
                    }
                    auto& cmd = context.getCommandList();
                    cmd.bindPipeline(stage.pipeline.get());
                    cmd.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                    const MaskedBinPushConstants pc{ data.binCount, data.useMeshShader };
                    cmd.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(pc));
                    cmd.dispatch(1024u, 1u, 1u);
                });

            renderGraph.addComputePass<MaskedBinData>(
                postPass ? "VGPostMaskedBinPrefix"_hs : "VGMaskedBinPrefix"_hs,
                [&](rg::RenderGraph::Builder& builder, MaskedBinData& data)
                {
                    data.viewId = viewId;
                    data.binCount = binCount;
                    data.useMeshShader = useMeshShader ? 1u : 0u;
                    data.postPass = postPass;
                    data.counts = builder.accessBuffer(countsBuf, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    data.offsets = builder.accessBuffer(
                        builder.createBuffer((postPass ? "VGPostMaskedBinOffsets"_hs : "VGMaskedBinOffsets"_hs)(viewId),
                            rhi::BufferDesc{ uint64_t(binCount) * 4u, rhi::BufferUsage::Storage }),
                        rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    data.cursors = builder.accessBuffer(
                        builder.createBuffer((postPass ? "VGPostMaskedBinCursors"_hs : "VGMaskedBinCursors"_hs)(viewId),
                            rhi::BufferDesc{ uint64_t(binCount) * 4u, rhi::BufferUsage::Storage }),
                        rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    data.drawArgs = builder.accessBuffer(
                        builder.createBuffer((postPass ? "VGPostMaskedBinDrawArgs"_hs : "VGMaskedBinDrawArgs"_hs)(viewId),
                            rhi::BufferDesc{ uint64_t(binCount) * 16u, rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect }),
                        rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    countsBuf = data.counts;
                    offsetsBuf = data.offsets;
                    cursorsBuf = data.cursors;
                    drawArgsBuf = data.drawArgs;
                },
                [&rendererContext](rg::ExecuteContext& context, MaskedBinData& data)
                {
                    auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                    auto& backend = context.getRenderBackend();
                    auto& stage = storage.maskedBinPrefix;
                    if (!stage.shader)
                    {
                        stage.shader = std::make_shared<PassShader>(backend.getDevice(), "VirtualGeometryMaskedBinPrefix",
                            makeComputeBytecode(backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryMaskedBinPrefix, Compute)));
                        stage.layout = createPassBindGroupLayout(backend, generated::kVirtualGeometryMaskedBinPrefix_Bindings);
                        stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout);
                    }
                    auto& cache = storage.getViewCaches(data.viewId).maskedBinPrefix[data.postPass ? 1u : 0u];
                    const auto* counts = context.getBuffer(data.counts);
                    const auto* offsets = context.getBuffer(data.offsets);
                    const auto* cursors = context.getBuffer(data.cursors);
                    const auto* drawArgs = context.getBuffer(data.drawArgs);
                    if (cache.needUpdate(counts, offsets, cursors, drawArgs))
                    {
                        cache.update(backend, *stage.layout, [&](rhi::BindGroup& group)
                        {
                            PassBindGroupWriter writer(generated::kVirtualGeometryMaskedBinPrefix_Bindings);
                            writer.setBuffer("BinCounts", counts);
                            writer.setBuffer("BinOffsets", offsets);
                            writer.setBuffer("BinCursors", cursors);
                            writer.setBuffer("BinDrawArgs", drawArgs);
                            writer.apply(group);
                        });
                    }
                    auto& cmd = context.getCommandList();
                    cmd.bindPipeline(stage.pipeline.get());
                    cmd.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                    const MaskedBinPushConstants pc{ data.binCount, data.useMeshShader };
                    cmd.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(pc));
                    cmd.dispatch(1u, 1u, 1u);
                });

            renderGraph.addComputePass<MaskedBinData>(
                postPass ? "VGPostMaskedBinScatter"_hs : "VGMaskedBinScatter"_hs,
                [&](rg::RenderGraph::Builder& builder, MaskedBinData& data)
                {
                    data.viewId = viewId;
                    data.binCount = binCount;
                    data.useMeshShader = useMeshShader ? 1u : 0u;
                    data.postPass = postPass;
                    data.manager = manager;
                    data.visibleMeshlets = builder.accessBuffer(visibleMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.maskedArgs = builder.accessBuffer(maskedArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.instanceOffsets = builder.accessBuffer(instanceOffsetsBuf, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.materialBins = builder.accessBuffer(materialBinsBuf, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.cursors = builder.accessBuffer(cursorsBuf, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    data.items = builder.accessBuffer(
                        builder.createBuffer((postPass ? "VGPostMaskedBinItems"_hs : "VGMaskedBinItems"_hs)(viewId),
                            rhi::BufferDesc{ uint64_t(kMaxMaskedVisibleMeshlets) * 4u, rhi::BufferUsage::Storage }),
                        rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    visibleMeshlets = data.visibleMeshlets;
                    maskedArgs = data.maskedArgs;
                    instanceOffsetsBuf = data.instanceOffsets;
                    materialBinsBuf = data.materialBins;
                    cursorsBuf = data.cursors;
                    itemsBuf = data.items;
                },
                [&rendererContext](rg::ExecuteContext& context, MaskedBinData& data)
                {
                    auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                    auto& backend = context.getRenderBackend();
                    auto& stage = storage.maskedBinScatter;
                    if (!stage.shader)
                    {
                        stage.shader = std::make_shared<PassShader>(backend.getDevice(), "VirtualGeometryMaskedBinScatter",
                            makeComputeBytecode(backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryMaskedBinScatter, Compute)));
                        stage.layout = createPassBindGroupLayout(backend, generated::kVirtualGeometryMaskedBinScatter_Bindings);
                        stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout);
                    }
                    auto& cache = storage.getViewCaches(data.viewId).maskedBinScatter[data.postPass ? 1u : 0u];
                    const auto* vis = context.getBuffer(data.visibleMeshlets);
                    const auto* args = context.getBuffer(data.maskedArgs);
                    const auto* instOff = context.getBuffer(data.instanceOffsets);
                    const auto* matBins = context.getBuffer(data.materialBins);
                    const auto* cursors = context.getBuffer(data.cursors);
                    const auto* items = context.getBuffer(data.items);
                    const auto* pool = &data.manager->getPagePoolBuffer();
                    const auto* pageTable = &data.manager->getPageTableBuffer();
                    if (cache.needUpdate(vis, args, instOff, matBins, cursors, items, pool, pageTable))
                    {
                        cache.update(backend, *stage.layout, [&](rhi::BindGroup& group)
                        {
                            PassBindGroupWriter writer(generated::kVirtualGeometryMaskedBinScatter_Bindings);
                            writer.setBuffer("VisibleMeshlets", vis);
                            writer.setBuffer("MaskedArgs", args);
                            writer.setBuffer("VGInstanceMaterialOffsets", instOff);
                            writer.setBuffer("VGMaterialBins", matBins);
                            writer.setBuffer("BinCursors", cursors);
                            writer.setBuffer("BinItems", items);
                            writer.setBuffer("PagePool", pool);
                            writer.setBuffer("PageTable", pageTable);
                            writer.apply(group);
                        });
                    }
                    auto& cmd = context.getCommandList();
                    cmd.bindPipeline(stage.pipeline.get());
                    cmd.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                    const MaskedBinPushConstants pc{ data.binCount, data.useMeshShader };
                    cmd.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(pc));
                    cmd.dispatch(1024u, 1u, 1u);
                });

            struct MaskedRasterData
            {
                uint32_t viewId;
                float4 viewport;
                bool depthOnly;
                bool useMeshShader;
                bool postPass;
                bool depthClampEnable;
                rhi::TextureFormat depthFormat;
                rhi::CompareOp depthCompareOp;
                float2 depthBias;
                const VirtualGeometryManager* manager;
                const SceneProxy* scene;
                std::vector<MaterialProxy*> materials;
                rg::BufferHandle visibleMeshlets, offsets, items, instanceOffsets, materialBins, drawArgs;
                rg::TextureHandle vbuffer, depthTarget;
            };

            rg::TextureHandle mergedOutput = currentDepthOutput;
            renderGraph.addGraphicsPass<MaskedRasterData>(
                postPass ? "VGPostMaskedRaster"_hs : "VGMaskedRaster"_hs,
                [&](rg::RenderGraph::Builder& builder, MaskedRasterData& data)
                {
                    data.viewId = viewId;
                    data.viewport = viewport;
                    data.depthOnly = desc.outputMode == VirtualGeometryOutputMode::DepthOnly;
                    data.useMeshShader = useMeshShader;
                    data.postPass = postPass;
                    data.depthClampEnable = desc.depthClampEnable;
                    data.depthFormat = desc.depthFormat;
                    data.depthCompareOp = desc.depthCompareOp;
                    data.depthBias = desc.depthBias;
                    data.manager = manager;
                    data.scene = &scene;
                    data.materials = std::move(table.materials);
                    data.visibleMeshlets = builder.accessBuffer(visibleMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.offsets = builder.accessBuffer(offsetsBuf, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.items = builder.accessBuffer(itemsBuf, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.instanceOffsets = builder.accessBuffer(instanceOffsetsBuf, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.materialBins = builder.accessBuffer(materialBinsBuf, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.drawArgs = builder.accessBuffer(drawArgsBuf, rhi::BufferUsage::Indirect | rhi::BufferUsage::Storage, rg::AccessType::Read_Only);

                    rg::Blackboard& blackboard = builder.getBlackboard();
                    if (data.depthOnly)
                    {
                        data.depthTarget = builder.addDepthAttachment(currentDepthOutput, rhi::AttachmentLoadOp::Load, true);
                        mergedOutput = data.depthTarget;
                    }
                    else
                    {
                        data.vbuffer = builder.addColorAttachment(blackboard.get<rg::TextureHandle>("VGVBuffer"_hs(viewId)), rhi::AttachmentLoadOp::Load);
                        const rg::TextureHandle sceneDepth = blackboard.get<rg::TextureHandle>("SceneDepth"_hs(viewId));
                        data.depthTarget = builder.addDepthStencilAttachment(sceneDepth, rhi::AttachmentLoadOp::Load, true, rhi::AttachmentLoadOp::Load, false);
                        blackboard.put("VGVBuffer"_hs(viewId), data.vbuffer);
                        blackboard.put("SceneDepth"_hs(viewId), data.depthTarget);
                        blackboard.put("SceneDepthD"_hs(viewId), builder.syncTextures(data.depthTarget, blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(viewId))));
                        blackboard.put("SceneStencil"_hs(viewId), builder.syncTextures(data.depthTarget, blackboard.get<rg::TextureHandle>("SceneStencil"_hs(viewId))));
                        mergedOutput = data.vbuffer;
                    }
                },
                [&rendererContext](rg::ExecuteContext& context, MaskedRasterData& data)
                {
                    auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                    auto& backend = context.getRenderBackend();
                    if (!storage.maskedRasterLayout)
                        storage.maskedRasterLayout = makeMaskedRasterLayout(backend);

                    const auto drawBuffers = data.scene->getVertexLayoutBuffers(VertexLayoutType::Static_Mesh);
                    assert(drawBuffers.size() == 3);
                    const rhi::Buffer* bufferValues[11] = {
                        drawBuffers[0], drawBuffers[1], drawBuffers[2],
                        &data.manager->getInstanceTableBuffer(),
                        context.getBuffer(data.visibleMeshlets),
                        context.getBuffer(data.offsets),
                        context.getBuffer(data.items),
                        context.getBuffer(data.instanceOffsets),
                        context.getBuffer(data.materialBins),
                        &data.manager->getPagePoolBuffer(),
                        &data.manager->getPageTableBuffer()
                    };
                    auto& cache = storage.getViewCaches(data.viewId).maskedRaster[data.postPass ? 1u : 0u];
                    if (cache.needUpdate(
                        bufferValues[0], bufferValues[1], bufferValues[2], bufferValues[3],
                        bufferValues[4], bufferValues[5], bufferValues[6], bufferValues[7],
                        bufferValues[8], bufferValues[9], bufferValues[10]))
                    {
                        cache.update(backend, *storage.maskedRasterLayout, [&](rhi::BindGroup& group)
                        {
                            std::array<rhi::BufferBindingInfo, 11> infos{};
                            std::array<rhi::BindGroupEntry, 11> entries{};
                            for (uint32_t i = 0; i < 11u; ++i)
                            {
                                infos[i] = { bufferValues[i], 0, rhi::kWholeBuffer };
                                entries[i].binding = i;
                                entries[i].type = rhi::BindingType::Storage_Buffer;
                                entries[i].buffers = { &infos[i], 1 };
                            }
                            group.update(entries);
                        });
                    }

                    const HString tag = data.useMeshShader
                        ? (data.depthOnly ? BuiltinRenderTags::VGRasterMaskedMeshDepthOnly : BuiltinRenderTags::VGRasterMaskedMesh)
                        : (data.depthOnly ? BuiltinRenderTags::VGRasterMaskedDepthOnly : BuiltinRenderTags::VGRasterMasked);
                    const VertexLayout vertexLayout(VertexLayoutType::Static_Mesh, VertexAttributeMask::Position);

                    auto& cmd = context.getCommandList();
                    setViewportAndScissor(cmd, data.viewport);
                    const rhi::Buffer* drawArgsBuf = context.getBuffer(data.drawArgs);
                    for (uint32_t bin = 0; bin < data.materials.size(); ++bin)
                    {
                        MaterialProxy* material = data.materials[bin];
                        if (!material)
                            continue;

                        rhi::Pipeline* pipeline = material->getCachedPipeline(tag, vertexLayout);
                        const rhi::BindGroup* parameters = material->getParametersBindGroup();
                        if (!pipeline)
                        {
                            PipelineCache::GraphicsKey key;
                            key.pipelineState = createOpaqueMeshPipelineState(
                                material->getAttributes().doubleSided,
                                data.depthOnly ? data.depthCompareOp : rhi::CompareOp::Greater_Equal);
                            key.pipelineState.depthClampEnable = data.depthOnly && data.depthClampEnable ? 1u : 0u;
                            key.pipelineState.shader = material->getOrCreateShaderVariant(tag, vertexLayout);
                            key.pipelineState.attachmentFormats = data.depthOnly
                                ? getDepthOnlyAttachmentFormats(data.depthFormat)
                                : AttachmentFormats::get<rhi::TextureFormat::D32_SFLOAT_S8_UINT, rhi::TextureFormat::R32_UINT>();
                            key.pipelineLayout = createRenderPassPipelineLayout(
                                rendererContext,
                                parameters ? &parameters->getLayout() : nullptr,
                                storage.maskedRasterLayout.get());
                            pipeline = backend.getPipelineCache().getOrCreateGraphicsPipeline(key).get();
                            material->cachePipeline(tag, vertexLayout, pipeline);
                        }

                        cmd.bindPipeline(pipeline);
                        bindViewData(cmd, rendererContext, rhi::PipelineBindPoint::Graphics, data.viewId);
                        if (parameters)
                            cmd.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &pipeline->getLayout(), parameters, {});
                        cmd.setBindGroup(3, rhi::PipelineBindPoint::Graphics, &pipeline->getLayout(), cache.getBindGroup(), {});
                        if (data.depthOnly)
                        {
                            const MaskedRasterDepthBiasPushConstants pc{ bin, data.depthBias.x, data.depthBias.y };
                            cmd.setImmediateData(&pipeline->getLayout(), 0, asBytes(pc));
                        }
                        else
                        {
                            const MaskedRasterPushConstants pc{ bin };
                            cmd.setImmediateData(&pipeline->getLayout(), 0, asBytes(pc));
                        }
                        if (data.useMeshShader)
                            cmd.drawMeshTasksIndirect(drawArgsBuf, uint64_t(bin) * 16u, 1u, 16u);
                        else
                            cmd.drawIndirect(drawArgsBuf, uint64_t(bin) * 16u, 1u, 16u);
                    }
                });

            return mergedOutput;
        }

        rg::BufferHandle acquireStreamingRequestsForWrite(
            rg::RenderGraph& renderGraph,
            VirtualGeometryManager& manager,
            const SceneProxy& scene
        )
        {
            const HString requestsKey = "VGStreamingRequests"_hs(scene.getSceneId());
            rg::Blackboard& blackboard = renderGraph.getBlackboard();
            if (const rg::BufferHandle existing = blackboard.get<rg::BufferHandle>(requestsKey); existing.isValid())
                return existing;

            rhi::Buffer* requestBuffer = manager.getStreamingRequestBuffer();
            if (!requestBuffer)
                return {};

            struct ClearData
            {
                VirtualGeometryManager* manager;
                rg::BufferHandle streamingRequests;
            };

            rg::BufferHandle clearedHandle;
            renderGraph.addTransferPass<ClearData>(
                "VGStreamingRequestClear"_hs(scene.getSceneId()),
                [&](rg::RenderGraph::Builder& builder, ClearData& data)
                {
                    data.manager = &manager;
                    rg::BufferHandle imported = renderGraph.importBuffer(requestsKey, requestBuffer);
                    data.streamingRequests = builder.accessBuffer(
                        imported, rhi::BufferUsage::Transfer_Dst, rg::AccessType::Write_Only);
                    clearedHandle = data.streamingRequests;
                    builder.getBlackboard().put(requestsKey, clearedHandle);
                },
                [](rg::ExecuteContext& context, ClearData& data)
                {
                    rhi::Buffer* buffer = context.getBuffer(data.streamingRequests);
                    auto& cmdList = context.getCommandList();
                    const bool firstInit = data.manager->consumeStreamingRequestBufferFirstInit();

                    rhi::BufferBarrier preClear;
                    preClear.buffer = buffer;
                    preClear.offset = 0;
                    preClear.size = rhi::kWholeBuffer;
                    preClear.oldState = firstInit ? rhi::ResourceState::None : rhi::ResourceState::Transfer_Src;
                    preClear.newState = rhi::ResourceState::Transfer_Dst;
                    cmdList.insertBarriers({ &preClear, 1 });

                    cmdList.clearBuffer(buffer, 0, sizeof(uint32_t));
                }
            );
            return clearedHandle;
        }

        rg::TextureHandle addRasterPassInternal(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const VirtualGeometryViewDesc& desc
        )
        {
            if (!desc.view)
                return {};

            VirtualGeometryManager* manager = scene.getVirtualGeometryManager();
            if (!manager || manager->getInstanceCount() == 0 || manager->getInstanceSlotCount() == 0 || manager->hasPendingUploads())
                return {};
            rg::ScopedDebugGroup debugGroup(renderGraph, "VirtualGeometryRaster"_hs);

            const SceneView& view = *desc.view;
            const uint32_t viewId = view.getViewId();
            const float4 viewport = (desc.viewport.z > 0.0f && desc.viewport.w > 0.0f) ? desc.viewport : view.getViewport();
            const bool enableOcclusion = desc.enableOcclusionCulling && desc.outputMode == VirtualGeometryOutputMode::VisibilityBuffer;
            const auto& features = rendererContext.getRenderBackend().getDevice().getFeatures();
            const bool useSoftwareRaster = kEnableVirtualGeometrySoftwareRaster;
            const bool use64BitSW = features.shaderInt64 && features.shaderBufferInt64Atomics;

            const uint32_t levelCount = std::max(manager->getMaxHierarchyDepth(), 1u);
            const uint32_t argsSlotCount = levelCount + 1u;
            const uint64_t argsBytes = static_cast<uint64_t>(argsSlotCount) * 4u * sizeof(uint32_t);
            const rhi::BufferUsage argsUsage = rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect;

            rg::BufferHandle nodeArgsA;
            rg::BufferHandle nodeArgsB;
            rg::BufferHandle candidateMeshletArgs;
            rg::BufferHandle drawArgs;
            rg::BufferHandle swDrawArgs;
            rg::BufferHandle maskedArgs;
            rg::BufferHandle nodeQueue0;
            rg::BufferHandle nodeQueue1;
            rg::BufferHandle candidateMeshlets;
            rg::BufferHandle visibleMeshlets;
            OcclusionBuffers occlusion;
            auto& blackboard = renderGraph.getBlackboard();
            bool historyValid = false;
            if (enableOcclusion)
            {
                occlusion.hzb = blackboard.get<rg::TextureHandle>("SceneHZBHistory"_hs(viewId));
                historyValid = blackboard.get<rg::TextureHandle>("SceneHZBHistoryValid"_hs(viewId)).isValid();
            }

            const auto viewData = view.makeViewData();
            const uint2 sceneExtent(uint32_t(viewport.z), uint32_t(viewport.w));
            const uint2 baseExtent(
                std::max(std::bit_ceil(sceneExtent.x) >> 1, 1u),
                std::max(std::bit_ceil(sceneExtent.y) >> 1, 1u));
            const uint32_t mipCount = std::max(static_cast<uint32_t>(std::bit_width(std::max(baseExtent.x, baseExtent.y))) - 1u, 1u);
            OcclusionParameters parameters{};
            parameters.previousView.worldToViewRot = float4x4(viewData.prevWorldToViewRot);
            parameters.previousView.viewToClip = viewData.prevViewToClipUnjittered;
            parameters.previousView.cameraOrigin = float4(float3(viewData.prevCameraOrigin.toDouble3()), 0.0f);
            parameters.currentView.worldToViewRot = float4x4(viewData.worldToViewRot);
            parameters.currentView.viewToClip = viewData.viewToClip;
            parameters.currentView.cameraOrigin = float4(float3(viewData.cameraOrigin.toDouble3()), 0.0f);
            parameters.hzbUvFactor = float2(sceneExtent) / (2.0f * float2(baseExtent));
            parameters.hzbBaseExtent = baseExtent;
            parameters.hzbMipCount = (enableOcclusion && historyValid) ? mipCount : 0u;
            const bool useMeshShader = rendererContext.getRenderBackend().getDevice().getFeatures().meshShader;
            parameters.flags = kOcclusionFlagFirstPass
                | ((enableOcclusion && historyValid) ? kOcclusionFlagEnabled : 0u)
                | (desc.depthClampEnable ? kOcclusionFlagDepthClamp : 0u)
                | (useSoftwareRaster ? kOcclusionFlagSoftwareRaster : 0u)
                | (useMeshShader ? kOcclusionFlagMeshShader : 0u);
            parameters.requiredInstanceFlags = desc.requiredInstanceFlags;

            renderGraph.addTransferPass<OcclusionUploadData>("VGOcclusionUpload"_hs,
                [&](rg::RenderGraph::Builder& builder, OcclusionUploadData& data)
                {
                    data.parameters = parameters;
                    data.buffer = builder.accessBuffer(builder.createBuffer("VGOcclusionParameters"_hs(viewId),
                        rhi::BufferDesc{ sizeof(OcclusionParameters), rhi::BufferUsage::Uniform | rhi::BufferUsage::Transfer_Dst }),
                        rhi::BufferUsage::Transfer_Dst, rg::AccessType::Write_Only);
                    occlusion.parameters = data.buffer;
                },
                [](rg::ExecuteContext& context, OcclusionUploadData& data)
                {
                    auto allocation = context.getRenderBackend().getStagingAllocator().forceAllocate(sizeof(data.parameters));
                    std::memcpy(allocation.mappedData, &data.parameters, sizeof(data.parameters));
                    rhi::BufferCopyRegion region;
                    region.srcOffset = allocation.offset;
                    region.dstOffset = 0;
                    region.size = sizeof(data.parameters);
                    context.getCommandList().copyBuffer(allocation.buffer, context.getBuffer(data.buffer), { &region, 1 });
                });

        renderGraph.addComputePass<VirtualGeometryInitData>(
            "VirtualGeometryInit"_hs,
            [&](rg::RenderGraph::Builder& builder, VirtualGeometryInitData& data)
            {
                data.viewId = viewId;
                data.argsSlotCount = argsSlotCount;
                data.useMeshShader = useMeshShader;

                data.nodeArgsA = builder.accessBuffer(
                    builder.createBuffer("VGNodeArgsA"_hs(viewId), rhi::BufferDesc{ argsBytes, argsUsage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                data.nodeArgsB = builder.accessBuffer(
                    builder.createBuffer("VGNodeArgsB"_hs(viewId), rhi::BufferDesc{ argsBytes, argsUsage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                data.candidateMeshletArgs = builder.accessBuffer(
                    builder.createBuffer("VGCandidateMeshletArgs"_hs(viewId), rhi::BufferDesc{ 4u * sizeof(uint32_t), argsUsage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                data.drawArgs = builder.accessBuffer(
                    builder.createBuffer("VGDrawArgs"_hs(viewId), rhi::BufferDesc{ kDrawArgsBufferSize, argsUsage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                data.swDrawArgs = builder.accessBuffer(
                    builder.createBuffer("VGSWDrawArgs"_hs(viewId), rhi::BufferDesc{ kDrawArgsBufferSize, argsUsage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                data.maskedArgs = builder.accessBuffer(
                    builder.createBuffer("VGMaskedArgs"_hs(viewId), rhi::BufferDesc{ 16u, argsUsage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);

                auto makeArgs = [&](HString name)
                {
                    return builder.accessBuffer(builder.createBuffer(name, rhi::BufferDesc{ 16u, argsUsage }),
                        rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                };
                data.occlusion.instanceArgs = makeArgs("VGOccludedInstanceArgs"_hs(viewId));
                data.occlusion.nodeArgs = makeArgs("VGOccludedNodeArgs"_hs(viewId));
                data.occlusion.meshletArgs = makeArgs("VGOccludedMeshletArgs"_hs(viewId));
                occlusion.instanceArgs = data.occlusion.instanceArgs;
                occlusion.nodeArgs = data.occlusion.nodeArgs;
                occlusion.meshletArgs = data.occlusion.meshletArgs;
                nodeArgsA = data.nodeArgsA;
                nodeArgsB = data.nodeArgsB;
                candidateMeshletArgs = data.candidateMeshletArgs;
                drawArgs = data.drawArgs;
                swDrawArgs = data.swDrawArgs;
                maskedArgs = data.maskedArgs;
            },
            [&rendererContext](rg::ExecuteContext& context, VirtualGeometryInitData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& stage = storage.init;

                if (!stage.shader)
                {
                    stage.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(), "VirtualGeometryInit",
                        makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryInit, Compute)));
                    stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryInit_Bindings);
                    stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout);
                }

                auto& cache = storage.getViewCaches(data.viewId).init;
                const rhi::Buffer* nodeArgsA = context.getBuffer(data.nodeArgsA);
                const rhi::Buffer* nodeArgsB = context.getBuffer(data.nodeArgsB);
                const rhi::Buffer* candidateMeshletArgs = context.getBuffer(data.candidateMeshletArgs);
                const rhi::Buffer* drawArgs = context.getBuffer(data.drawArgs);
                const rhi::Buffer* swDrawArgs = context.getBuffer(data.swDrawArgs);
                const rhi::Buffer* maskedArgs = context.getBuffer(data.maskedArgs);
                const auto* instanceArgs = context.getBuffer(data.occlusion.instanceArgs);
                const auto* occludedNodeArgs = context.getBuffer(data.occlusion.nodeArgs);
                const auto* occludedMeshletArgs = context.getBuffer(data.occlusion.meshletArgs);
                if (cache.needUpdate(nodeArgsA, nodeArgsB, candidateMeshletArgs, drawArgs, swDrawArgs, maskedArgs, instanceArgs, occludedNodeArgs, occludedMeshletArgs))
                {
                    cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                    {
                        PassBindGroupWriter writer(generated::kVirtualGeometryInit_Bindings);
                        writer.setBuffer("OccludedInstanceArgs", instanceArgs);
                        writer.setBuffer("OccludedNodeArgs", occludedNodeArgs);
                        writer.setBuffer("OccludedMeshletArgs", occludedMeshletArgs);
                        writer.setBuffer("NodeArgsA", nodeArgsA);
                        writer.setBuffer("NodeArgsB", nodeArgsB);
                        writer.setBuffer("CandidateMeshletArgs", candidateMeshletArgs);
                        writer.setBuffer("DrawArgs", drawArgs);
                        writer.setBuffer("SWDrawArgs", swDrawArgs);
                        writer.setBuffer("MaskedArgs", maskedArgs);
                        writer.apply(bindGroup);
                    });
                }

                auto& cmdList = context.getCommandList();
                cmdList.bindPipeline(stage.pipeline.get());
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                const InitPushConstants constants{ data.argsSlotCount, 0u, data.useMeshShader ? 1u : 0u };
                cmdList.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(constants));
                cmdList.dispatch((data.argsSlotCount + kThreadGroupSize - 1u) / kThreadGroupSize, 1, 1);
            });

        renderGraph.addComputePass<VirtualGeometryInstanceCullData>(
            "VirtualGeometryInstanceCull"_hs,
            [&](rg::RenderGraph::Builder& builder, VirtualGeometryInstanceCullData& data)
            {
                data.viewId = viewId;
                data.instanceSlotCount = manager->getInstanceSlotCount();
                data.manager = manager;
                data.instanceDataBindGroup = &scene.getInstanceDataBindGroup();

                data.occlusion.hzb = builder.sample(occlusion.hzb.isValid()
                    ? occlusion.hzb
                    : getOrImportTexture(builder, "DefaultBlackTexture"_hs, &rendererContext.getRenderBackend().getDefaultResources().getBlackTextureView()));
                data.occlusion.parameters = builder.accessBuffer(occlusion.parameters, rhi::BufferUsage::Uniform, rg::AccessType::Read_Only);
                const uint64_t occludedInstancesBytes = enableOcclusion ? uint64_t(data.instanceSlotCount) * sizeof(uint32_t) : 16u;
                data.occlusion.instances = builder.accessBuffer(builder.createBuffer("VGOccludedInstances"_hs(viewId),
                    rhi::BufferDesc{ occludedInstancesBytes, rhi::BufferUsage::Storage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                data.occlusion.instanceArgs = builder.accessBuffer(occlusion.instanceArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                occlusion.instances = data.occlusion.instances;
                occlusion.instanceArgs = data.occlusion.instanceArgs;
                data.nodeArgsA = builder.accessBuffer(nodeArgsA, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.nodeQueue0 = builder.accessBuffer(
                    builder.createBuffer("VGNodeQueue0"_hs(viewId), rhi::BufferDesc{ uint64_t(kMaxCandidateNodes) * kUintPairSize, rhi::BufferUsage::Storage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);

                nodeArgsA = data.nodeArgsA;
                nodeQueue0 = data.nodeQueue0;
            },
            [&rendererContext](rg::ExecuteContext& context, VirtualGeometryInstanceCullData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& stage = storage.instanceCull;

                if (!stage.shader)
                {
                    stage.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(), "VirtualGeometryInstanceCull",
                        makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryInstanceCull, Compute)));
                    stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryInstanceCull_Bindings);
                    stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout, &rendererContext.getInstanceDataBindGroupLayout());
                }

                auto& cache = storage.getViewCaches(data.viewId).instanceCull;
                const rhi::Buffer* instances = &data.manager->getInstanceTableBuffer();
                const rhi::Buffer* meshes = &data.manager->getMeshTableBuffer();
                const rhi::Buffer* nodeQueue = context.getBuffer(data.nodeQueue0);
                const rhi::Buffer* nodeArgs = context.getBuffer(data.nodeArgsA);
                const auto* hzb = context.getTexture(data.occlusion.hzb);
                const auto* parameters = context.getBuffer(data.occlusion.parameters);
                const auto* occludedInstances = context.getBuffer(data.occlusion.instances);
                const auto* occludedInstanceArgs = context.getBuffer(data.occlusion.instanceArgs);
                if (cache.needUpdate(instances, meshes, nodeQueue, nodeArgs, hzb, parameters, occludedInstances, occludedInstanceArgs))
                {
                    cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                    {
                        PassBindGroupWriter writer(generated::kVirtualGeometryInstanceCull_Bindings);
                        writer.setTexture("HZB", hzb);
                        writer.setBuffer("Occlusion", parameters);
                        writer.setBuffer("OccludedInstances", occludedInstances);
                        writer.setBuffer("OccludedInstanceArgs", occludedInstanceArgs);
                        writer.setBuffer("VGInstances", instances);
                        writer.setBuffer("VGMeshes", meshes);
                        writer.setBuffer("NodeQueue", nodeQueue);
                        writer.setBuffer("NodeArgs", nodeArgs);
                        writer.apply(bindGroup);
                    });
                }

                auto& cmdList = context.getCommandList();
                cmdList.bindPipeline(stage.pipeline.get());
                bindViewData(cmdList, rendererContext, rhi::PipelineBindPoint::Compute, data.viewId);
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                cmdList.setBindGroup(3, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), data.instanceDataBindGroup, {});
                const InstanceCullPushConstants constants{ data.instanceSlotCount };
                cmdList.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(constants));
                cmdList.dispatch((data.instanceSlotCount + kThreadGroupSize - 1u) / kThreadGroupSize, 1, 1);
            });

        const rg::BufferHandle initialStreamingRequests = acquireStreamingRequestsForWrite(renderGraph, *manager, scene);
        const HString streamingRequestsKey = "VGStreamingRequests"_hs(scene.getSceneId());

        renderGraph.addComputePass<VirtualGeometryTraversalData>(
            "VirtualGeometryNodeTraversal"_hs,
            [&](rg::RenderGraph::Builder& builder, VirtualGeometryTraversalData& data)
            {
                data.viewId = viewId;
                data.levelCount = levelCount;
                data.maxPixelError = desc.maxPixelError;
                data.manager = manager;
                data.instanceDataBindGroup = &scene.getInstanceDataBindGroup();

                data.occlusion.hzb = builder.sample(occlusion.hzb.isValid()
                    ? occlusion.hzb
                    : getOrImportTexture(builder, "DefaultBlackTexture"_hs, &rendererContext.getRenderBackend().getDefaultResources().getBlackTextureView()));
                data.occlusion.parameters = builder.accessBuffer(occlusion.parameters, rhi::BufferUsage::Uniform, rg::AccessType::Read_Only);
                const uint64_t occludedNodesBytes = enableOcclusion ? uint64_t(kMaxCandidateNodes) * 3u * sizeof(uint32_t) : 16u;
                data.occlusion.nodes = builder.accessBuffer(builder.createBuffer("VGOccludedNodes"_hs(viewId),
                    rhi::BufferDesc{ occludedNodesBytes, rhi::BufferUsage::Storage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                data.occlusion.nodeArgs = builder.accessBuffer(occlusion.nodeArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                occlusion.nodes = data.occlusion.nodes;
                occlusion.nodeArgs = data.occlusion.nodeArgs;
                data.nodeArgs[0] = builder.accessBuffer(nodeArgsA, argsUsage, rg::AccessType::Read_Write);
                data.nodeArgs[1] = builder.accessBuffer(nodeArgsB, argsUsage, rg::AccessType::Read_Write);
                data.nodeQueues[0] = builder.accessBuffer(nodeQueue0, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.nodeQueues[1] = builder.accessBuffer(
                    builder.createBuffer("VGNodeQueue1"_hs(viewId), rhi::BufferDesc{ uint64_t(kMaxCandidateNodes) * kUintPairSize, rhi::BufferUsage::Storage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                data.candidateMeshlets = builder.accessBuffer(
                    builder.createBuffer("VGCandidateMeshlets"_hs(viewId), rhi::BufferDesc{ uint64_t(kMaxCandidateMeshlets) * kUintPairSize, rhi::BufferUsage::Storage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                data.candidateMeshletArgs = builder.accessBuffer(candidateMeshletArgs, argsUsage, rg::AccessType::Read_Write);
                if (initialStreamingRequests.isValid())
                {
                    const rg::BufferHandle updatedRequests = builder.accessBuffer(
                        initialStreamingRequests, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    builder.getBlackboard().put(streamingRequestsKey, updatedRequests);
                }

                nodeArgsA = data.nodeArgs[0];
                nodeArgsB = data.nodeArgs[1];
                nodeQueue0 = data.nodeQueues[0];
                nodeQueue1 = data.nodeQueues[1];
                candidateMeshlets = data.candidateMeshlets;
                candidateMeshletArgs = data.candidateMeshletArgs;
            },
            [&rendererContext](rg::ExecuteContext& context, VirtualGeometryTraversalData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& stage = storage.nodeTraversal;

                if (!stage.shader)
                {
                    stage.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(), "VirtualGeometryNodeTraversal",
                        makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryNodeTraversal, Compute)));
                    stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryNodeTraversal_Bindings);
                    stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout, &rendererContext.getInstanceDataBindGroupLayout());
                }

                auto& caches = storage.getViewCaches(data.viewId).nodeTraversal;
                auto& cmdList = context.getCommandList();

                const rhi::Buffer* hierarchyNodes = &data.manager->getHierarchyNodeBuffer();
                const rhi::Buffer* instances = &data.manager->getInstanceTableBuffer();
                const rhi::Buffer* meshes = &data.manager->getMeshTableBuffer();
                const rhi::Buffer* streamingRequests = data.manager->getStreamingRequestBuffer();
                const std::array<rhi::Buffer*, 2> nodeArgs = { context.getBuffer(data.nodeArgs[0]), context.getBuffer(data.nodeArgs[1]) };
                const std::array<rhi::Buffer*, 2> nodeQueues = { context.getBuffer(data.nodeQueues[0]), context.getBuffer(data.nodeQueues[1]) };
                rhi::Buffer* candidateMeshlets = context.getBuffer(data.candidateMeshlets);
                rhi::Buffer* candidateMeshletArgs = context.getBuffer(data.candidateMeshletArgs);

                const auto* hzb = context.getTexture(data.occlusion.hzb);
                const auto* parameters = context.getBuffer(data.occlusion.parameters);
                auto* occludedNodes = context.getBuffer(data.occlusion.nodes);
                auto* occludedNodeArgs = context.getBuffer(data.occlusion.nodeArgs);
                const rhi::ResourceState storageState = rhi::ResourceState::Compute_Shader_Storage;
                const rhi::ResourceState argsState = rhi::ResourceState::Compute_Shader_Storage | rhi::ResourceState::Indirect_Argument;
                std::vector<rhi::BufferBarrier> levelBarriers;
                auto addLevelBarrier = [&levelBarriers](rhi::Buffer* buffer, rhi::ResourceState state)
                {
                    rhi::BufferBarrier barrier;
                    barrier.buffer = buffer;
                    barrier.offset = 0;
                    barrier.size = rhi::kWholeBuffer;
                    barrier.oldState = state;
                    barrier.newState = state;
                    levelBarriers.push_back(barrier);
                };
                addLevelBarrier(nodeArgs[0], argsState);
                addLevelBarrier(nodeArgs[1], argsState);
                addLevelBarrier(nodeQueues[0], storageState);
                addLevelBarrier(nodeQueues[1], storageState);
                addLevelBarrier(candidateMeshlets, storageState);
                addLevelBarrier(candidateMeshletArgs, argsState);
                addLevelBarrier(occludedNodes, rhi::ResourceState::Compute_Shader_Storage_Write);
                addLevelBarrier(occludedNodeArgs, storageState);

                for (uint32_t level = 0; level < data.levelCount; ++level)
                {
                    const uint32_t srcSlot = level % 2u;
                    const uint32_t dstSlot = (level + 1u) % 2u;
                    const rhi::Buffer* queueIn = nodeQueues[srcSlot];
                    const rhi::Buffer* queueOut = nodeQueues[dstSlot];
                    const rhi::Buffer* argsIn = nodeArgs[srcSlot];
                    const rhi::Buffer* argsOut = nodeArgs[dstSlot];

                    auto& cache = caches[srcSlot];
                    if (cache.needUpdate(hierarchyNodes, instances, meshes, queueIn, queueOut, argsIn, argsOut, candidateMeshlets, candidateMeshletArgs, hzb, parameters, occludedNodes, occludedNodeArgs, streamingRequests))
                    {
                        cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kVirtualGeometryNodeTraversal_Bindings);
                            writer.setTexture("HZB", hzb);
                            writer.setBuffer("Occlusion", parameters);
                            writer.setBuffer("OccludedNodes", occludedNodes);
                            writer.setBuffer("OccludedNodeArgs", occludedNodeArgs);
                            writer.setBuffer("HierarchyNodes", hierarchyNodes);
                            writer.setBuffer("VGInstances", instances);
                            writer.setBuffer("VGMeshes", meshes);
                            writer.setBuffer("NodeQueueIn", queueIn);
                            writer.setBuffer("NodeQueueOut", queueOut);
                            writer.setBuffer("NodeArgsIn", argsIn);
                            writer.setBuffer("NodeArgsOut", argsOut);
                            writer.setBuffer("CandidateMeshlets", candidateMeshlets);
                            writer.setBuffer("CandidateMeshletArgs", candidateMeshletArgs);
                            writer.setBuffer("StreamingRequests", streamingRequests);
                            writer.apply(bindGroup);
                        });
                    }

                    context.beginPass();
                    cmdList.bindPipeline(stage.pipeline.get());
                    bindViewData(cmdList, rendererContext, rhi::PipelineBindPoint::Compute, data.viewId);
                    cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                    cmdList.setBindGroup(3, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), data.instanceDataBindGroup, {});
                    const NodeTraversalPushConstants constants{ level, data.maxPixelError, 0u };
                    cmdList.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(constants));
                    cmdList.dispatchIndirect(nodeArgs[srcSlot], static_cast<uint64_t>(level) * 4u * sizeof(uint32_t));
                    context.endPass();

                    if (level + 1u < data.levelCount)
                        cmdList.insertBarriers(levelBarriers);
                }
            },
            rg::PassFlags::Skip_Begin_Pass | rg::PassFlags::Skip_End_Pass);

        renderGraph.addComputePass<VirtualGeometryMeshletCullData>(
            "VirtualGeometryMeshletCull"_hs,
            [&](rg::RenderGraph::Builder& builder, VirtualGeometryMeshletCullData& data)
            {
                data.viewId = viewId;
                data.maxPixelError = desc.maxPixelError;
                data.manager = manager;
                data.instanceDataBindGroup = &scene.getInstanceDataBindGroup();

                data.occlusion.hzb = builder.sample(occlusion.hzb.isValid()
                    ? occlusion.hzb
                    : getOrImportTexture(builder, "DefaultBlackTexture"_hs, &rendererContext.getRenderBackend().getDefaultResources().getBlackTextureView()));
                data.occlusion.parameters = builder.accessBuffer(occlusion.parameters, rhi::BufferUsage::Uniform, rg::AccessType::Read_Only);
                const uint64_t occludedMeshletsBytes = enableOcclusion ? uint64_t(kMaxCandidateMeshlets) * kUintPairSize : 16u;
                data.occlusion.meshlets = builder.accessBuffer(builder.createBuffer("VGOccludedMeshlets"_hs(viewId),
                    rhi::BufferDesc{ occludedMeshletsBytes, rhi::BufferUsage::Storage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                data.occlusion.meshletArgs = builder.accessBuffer(occlusion.meshletArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                occlusion.meshlets = data.occlusion.meshlets;
                occlusion.meshletArgs = data.occlusion.meshletArgs;
                data.candidateMeshlets = builder.accessBuffer(candidateMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.candidateMeshletArgs = builder.accessBuffer(candidateMeshletArgs, argsUsage, rg::AccessType::Read_Only);
                data.visibleMeshlets = builder.accessBuffer(
                    builder.createBuffer("VGVisibleMeshlets"_hs(viewId), rhi::BufferDesc{ uint64_t(kMaxVisibleMeshlets + kMaxMaskedVisibleMeshlets + kMaxDoubleSidedVisibleMeshlets) * kUintPairSize, rhi::BufferUsage::Storage }),
                    rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                data.drawArgs = builder.accessBuffer(drawArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.swDrawArgs = builder.accessBuffer(swDrawArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.maskedArgs = builder.accessBuffer(maskedArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);

                visibleMeshlets = data.visibleMeshlets;
                drawArgs = data.drawArgs;
                swDrawArgs = data.swDrawArgs;
                maskedArgs = data.maskedArgs;
            },
            [&rendererContext](rg::ExecuteContext& context, VirtualGeometryMeshletCullData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& stage = storage.meshletCull;

                if (!stage.shader)
                {
                    stage.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(), "VirtualGeometryMeshletCull",
                        makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryMeshletCull, Compute)));
                    stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryMeshletCull_Bindings);
                    stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout, &rendererContext.getInstanceDataBindGroupLayout());
                }

                auto& cache = storage.getViewCaches(data.viewId).meshletCull;
                const rhi::Buffer* instances = &data.manager->getInstanceTableBuffer();
                const rhi::Buffer* candidateMeshlets = context.getBuffer(data.candidateMeshlets);
                const rhi::Buffer* candidateMeshletArgs = context.getBuffer(data.candidateMeshletArgs);
                const rhi::Buffer* visibleMeshlets = context.getBuffer(data.visibleMeshlets);
                const rhi::Buffer* drawArgs = context.getBuffer(data.drawArgs);
                const rhi::Buffer* swDrawArgs = context.getBuffer(data.swDrawArgs);
                const rhi::Buffer* maskedArgs = context.getBuffer(data.maskedArgs);
                const rhi::Buffer* pagePool = &data.manager->getPagePoolBuffer();
                const rhi::Buffer* pageTable = &data.manager->getPageTableBuffer();
                const auto* hzb = context.getTexture(data.occlusion.hzb);
                const auto* parameters = context.getBuffer(data.occlusion.parameters);
                const auto* occludedMeshlets = context.getBuffer(data.occlusion.meshlets);
                const auto* occludedMeshletArgs = context.getBuffer(data.occlusion.meshletArgs);
                if (cache.needUpdate(instances, candidateMeshlets, candidateMeshletArgs, visibleMeshlets, drawArgs, swDrawArgs, maskedArgs, pagePool, pageTable, hzb, parameters, occludedMeshlets, occludedMeshletArgs))
                {
                    cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                    {
                        PassBindGroupWriter writer(generated::kVirtualGeometryMeshletCull_Bindings);
                        writer.setTexture("HZB", hzb);
                        writer.setBuffer("Occlusion", parameters);
                        writer.setBuffer("OccludedMeshlets", occludedMeshlets);
                        writer.setBuffer("OccludedMeshletArgs", occludedMeshletArgs);
                        writer.setBuffer("VGInstances", instances);
                        writer.setBuffer("CandidateMeshlets", candidateMeshlets);
                        writer.setBuffer("CandidateMeshletArgs", candidateMeshletArgs);
                        writer.setBuffer("VisibleMeshlets", visibleMeshlets);
                        writer.setBuffer("DrawArgs", drawArgs);
                        writer.setBuffer("SWDrawArgs", swDrawArgs);
                        writer.setBuffer("MaskedArgs", maskedArgs);
                        writer.setBuffer("PagePool", pagePool);
                        writer.setBuffer("PageTable", pageTable);
                        writer.apply(bindGroup);
                    });
                }

                auto& cmdList = context.getCommandList();
                cmdList.bindPipeline(stage.pipeline.get());
                bindViewData(cmdList, rendererContext, rhi::PipelineBindPoint::Compute, data.viewId);
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                cmdList.setBindGroup(3, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), data.instanceDataBindGroup, {});
                const MeshletCullPushConstants constants{ data.maxPixelError, 0u };
                cmdList.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(constants));
                cmdList.dispatchIndirect(candidateMeshletArgs, 0);
            });

        blackboard.put("VGNodeArgsA"_hs(viewId), nodeArgsA);
        blackboard.put("VGNodeArgsB"_hs(viewId), nodeArgsB);
        blackboard.put("VGNodeQueue0"_hs(viewId), nodeQueue0);
        blackboard.put("VGNodeQueue1"_hs(viewId), nodeQueue1);
        blackboard.put("VGCandidateMeshlets"_hs(viewId), candidateMeshlets);
        blackboard.put("VGCandidateMeshletArgs"_hs(viewId), candidateMeshletArgs);
        blackboard.put("VGDrawArgs"_hs(viewId), drawArgs);
        blackboard.put("VGSWDrawArgs"_hs(viewId), swDrawArgs);
        blackboard.put("VGOccludedInstances"_hs(viewId), occlusion.instances);
        blackboard.put("VGOccludedInstanceArgs"_hs(viewId), occlusion.instanceArgs);
        blackboard.put("VGOccludedNodes"_hs(viewId), occlusion.nodes);
        blackboard.put("VGOccludedNodeArgs"_hs(viewId), occlusion.nodeArgs);
        blackboard.put("VGOccludedMeshlets"_hs(viewId), occlusion.meshlets);
        blackboard.put("VGOccludedMeshletArgs"_hs(viewId), occlusion.meshletArgs);
        blackboard.put("VGOcclusionParameters"_hs(viewId), occlusion.parameters);

        rg::TextureHandle rasterOutputTarget;
        renderGraph.addGraphicsPass<VirtualGeometryRasterData>(
            "VirtualGeometryRaster"_hs,
            [&](rg::RenderGraph::Builder& builder, VirtualGeometryRasterData& data)
            {
                data.viewId = viewId;
                data.viewport = viewport;
                data.outputMode = desc.outputMode;
                data.depthFormat = desc.depthFormat;
                data.depthCompareOp = desc.depthCompareOp;
                data.depthClampEnable = desc.depthClampEnable;
                data.useMeshShader = useMeshShader;
                data.depthBias = desc.depthBias;
                data.manager = manager;
                data.instanceDataBindGroup = &scene.getInstanceDataBindGroup();

                rg::Blackboard& blackboard = builder.getBlackboard();
                if (desc.outputMode == VirtualGeometryOutputMode::VisibilityBuffer)
                {
                    rhi::TextureDesc vbufferDesc;
                    vbufferDesc.type = rhi::TextureType::Texture_2D;
                    vbufferDesc.format = rhi::TextureFormat::R32_UINT;
                    vbufferDesc.extent = { uint32_t(data.viewport.z), uint32_t(data.viewport.w), 1 };
                    vbufferDesc.mipCount = 1;
                    vbufferDesc.layerCount = 1;
                    vbufferDesc.usage = rhi::TextureUsage::Color_Attachment | rhi::TextureUsage::Sampled;
                    rhi::ClearColorValue emptyVBuffer{};
                    emptyVBuffer.uint32 = uint4(0u);
                    data.vbuffer = builder.addColorAttachment(
                        builder.createTexture("VGVBuffer"_hs(viewId), vbufferDesc),
                        rhi::AttachmentLoadOp::Clear, emptyVBuffer);

                    const rg::TextureHandle sceneDepth = desc.depthTarget.isValid()
                        ? desc.depthTarget
                        : blackboard.get<rg::TextureHandle>("SceneDepth"_hs(viewId));
                    data.sceneDepth = builder.addDepthStencilAttachment(sceneDepth, rhi::AttachmentLoadOp::Load, true, rhi::AttachmentLoadOp::Load, false);
                    blackboard.put("SceneDepth"_hs(viewId), data.sceneDepth);
                    blackboard.put("SceneDepthD"_hs(viewId), builder.syncTextures(data.sceneDepth, blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(viewId))));
                    blackboard.put("SceneStencil"_hs(viewId), builder.syncTextures(data.sceneDepth, blackboard.get<rg::TextureHandle>("SceneStencil"_hs(viewId))));

                    data.visibleMeshlets = builder.accessBuffer(visibleMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.drawArgs = builder.accessBuffer(drawArgs, rhi::BufferUsage::Indirect | rhi::BufferUsage::Storage, rg::AccessType::Read_Only);

                    blackboard.put("VGVBuffer"_hs(viewId), data.vbuffer);
                    blackboard.put("VGVisibleMeshlets"_hs(viewId), data.visibleMeshlets);
                    rasterOutputTarget = data.vbuffer;
                }
                else
                {
                    data.sceneDepth = builder.addDepthAttachment(desc.depthTarget, rhi::AttachmentLoadOp::Load, true);
                    data.visibleMeshlets = builder.accessBuffer(visibleMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.drawArgs = builder.accessBuffer(drawArgs, rhi::BufferUsage::Indirect | rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    rasterOutputTarget = data.sceneDepth;
                }
            },
            [&rendererContext](rg::ExecuteContext& context, VirtualGeometryRasterData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                auto& renderBackend = context.getRenderBackend();
                const bool depthOnly = data.outputMode == VirtualGeometryOutputMode::DepthOnly;
                auto& stage = data.useMeshShader
                    ? (depthOnly ? storage.rasterMeshDepthOnly : storage.rasterMesh)
                    : (depthOnly ? storage.rasterDepthOnly : storage.raster);

                if (!stage.shader)
                {
                    if (data.useMeshShader)
                    {
                        if (depthOnly)
                        {
                            stage.shader = std::make_shared<PassShader>(
                                renderBackend.getDevice(), "VirtualGeometryRasterMeshDepthOnly",
                                makeMeshFragmentBytecode(
                                    renderBackend.getRHIBackend(),
                                    GET_PASS_SHADER_BYTECODE(VirtualGeometryRasterMeshDepthOnly, Mesh),
                                    GET_PASS_SHADER_BYTECODE(VirtualGeometryRasterMeshDepthOnly, Fragment)));
                            stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryRasterMeshDepthOnly_Bindings);
                        }
                        else
                        {
                            stage.shader = std::make_shared<PassShader>(
                                renderBackend.getDevice(), "VirtualGeometryRasterMesh",
                                makeMeshFragmentBytecode(
                                    renderBackend.getRHIBackend(),
                                    GET_PASS_SHADER_BYTECODE(VirtualGeometryRasterMesh, Mesh),
                                    GET_PASS_SHADER_BYTECODE(VirtualGeometryRasterMesh, Fragment)));
                            stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryRasterMesh_Bindings);
                        }
                    }
                    else if (depthOnly)
                    {
                        stage.shader = std::make_shared<PassShader>(
                            renderBackend.getDevice(), "VirtualGeometryRasterDepthOnly",
                            makeVertexFragmentBytecode(
                                renderBackend.getRHIBackend(),
                                GET_PASS_SHADER_BYTECODE(VirtualGeometryRasterDepthOnly, Vertex),
                                GET_PASS_SHADER_BYTECODE(VirtualGeometryRasterDepthOnly, Fragment)));
                        stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryRasterDepthOnly_Bindings);
                    }
                    else
                    {
                        stage.shader = std::make_shared<PassShader>(
                            renderBackend.getDevice(), "VirtualGeometryRaster",
                            makeVertexFragmentBytecode(
                                renderBackend.getRHIBackend(),
                                GET_PASS_SHADER_BYTECODE(VirtualGeometryRaster, Vertex),
                                GET_PASS_SHADER_BYTECODE(VirtualGeometryRaster, Fragment)));
                        stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryRaster_Bindings);
                    }
                }

                rhi::Pipeline* pipeline = stage.pipeline.get();
                rhi::Pipeline* doubleSidedPipeline = stage.doubleSidedPipeline.get();
                if (depthOnly)
                {
                    auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, stage.layout.get(), &rendererContext.getInstanceDataBindGroupLayout());
                    PipelineCache::GraphicsKey pipelineKey;
                    pipelineKey.pipelineState = createOpaqueMeshPipelineState(false, data.depthCompareOp);
                    pipelineKey.pipelineState.depthClampEnable = data.depthClampEnable ? 1u : 0u;
                    pipelineKey.pipelineState.shader = stage.shader->getVariant();
                    pipelineKey.pipelineState.attachmentFormats = getDepthOnlyAttachmentFormats(data.depthFormat);
                    pipelineKey.pipelineLayout = pipelineLayout;
                    pipeline = renderBackend.getPipelineCache().getOrCreateGraphicsPipeline(pipelineKey);

                    pipelineKey.pipelineState.cullMode = static_cast<uint32_t>(rhi::CullMode::None);
                    doubleSidedPipeline = renderBackend.getPipelineCache().getOrCreateGraphicsPipeline(pipelineKey);
                }
                else
                {
                    if (!pipeline)
                    {
                        auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, stage.layout.get(), &rendererContext.getInstanceDataBindGroupLayout());
                        PipelineCache::GraphicsKey pipelineKey;
                        pipelineKey.pipelineState = createOpaqueMeshPipelineState(false, rhi::CompareOp::Greater_Equal);
                        pipelineKey.pipelineState.shader = stage.shader->getVariant();
                        pipelineKey.pipelineState.attachmentFormats = AttachmentFormats::get<
                            rhi::TextureFormat::D32_SFLOAT_S8_UINT,
                            rhi::TextureFormat::R32_UINT
                        >();
                        pipelineKey.pipelineLayout = pipelineLayout;
                        stage.pipeline = renderBackend.getPipelineCache().getOrCreateGraphicsPipeline(pipelineKey);
                        pipeline = stage.pipeline.get();
                    }
                    if (!doubleSidedPipeline)
                    {
                        auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, stage.layout.get(), &rendererContext.getInstanceDataBindGroupLayout());
                        PipelineCache::GraphicsKey pipelineKey;
                        pipelineKey.pipelineState = createOpaqueMeshPipelineState(true, rhi::CompareOp::Greater_Equal);
                        pipelineKey.pipelineState.shader = stage.shader->getVariant();
                        pipelineKey.pipelineState.attachmentFormats = AttachmentFormats::get<
                            rhi::TextureFormat::D32_SFLOAT_S8_UINT,
                            rhi::TextureFormat::R32_UINT
                        >();
                        pipelineKey.pipelineLayout = pipelineLayout;
                        stage.doubleSidedPipeline = renderBackend.getPipelineCache().getOrCreateGraphicsPipeline(pipelineKey);
                        doubleSidedPipeline = stage.doubleSidedPipeline.get();
                    }
                }

                auto& cache = storage.getViewCaches(data.viewId).raster;
                const rhi::Buffer* instances = &data.manager->getInstanceTableBuffer();
                const rhi::Buffer* visibleMeshlets = context.getBuffer(data.visibleMeshlets);
                const rhi::Buffer* drawArgs = context.getBuffer(data.drawArgs);
                const rhi::Buffer* pagePool = &data.manager->getPagePoolBuffer();
                const rhi::Buffer* pageTable = &data.manager->getPageTableBuffer();
                if (cache.needUpdate(instances, visibleMeshlets, drawArgs, pagePool, pageTable))
                {
                    cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                    {
                        const auto bindings = data.useMeshShader
                            ? (depthOnly ? std::span(generated::kVirtualGeometryRasterMeshDepthOnly_Bindings) : std::span(generated::kVirtualGeometryRasterMesh_Bindings))
                            : (depthOnly ? std::span(generated::kVirtualGeometryRasterDepthOnly_Bindings) : std::span(generated::kVirtualGeometryRaster_Bindings));
                        PassBindGroupWriter writer(bindings);
                        writer.setBuffer("VGInstances", instances);
                        writer.setBuffer("VisibleMeshlets", visibleMeshlets);
                        writer.setBuffer("DrawArgs", drawArgs);
                        writer.setBuffer("PagePool", pagePool);
                        writer.setBuffer("PageTable", pageTable);
                        writer.apply(bindGroup);
                    });
                }

                auto& cmdList = context.getCommandList();
                setViewportAndScissor(cmdList, data.viewport);
                const rhi::Buffer* drawArgsBuffer = context.getBuffer(data.drawArgs);
                auto drawOpaquePass = [&](rhi::Pipeline* targetPipeline, uint32_t doubleSidedPass, uint64_t drawArgsOffset)
                {
                    cmdList.bindPipeline(targetPipeline);
                    bindViewData(cmdList, rendererContext, rhi::PipelineBindPoint::Graphics, data.viewId);
                    cmdList.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &targetPipeline->getLayout(), cache.getBindGroup(), {});
                    cmdList.setBindGroup(3, rhi::PipelineBindPoint::Graphics, &targetPipeline->getLayout(), data.instanceDataBindGroup, {});
                    if (depthOnly)
                    {
                        const RasterDepthBiasPushConstants constants{ data.depthBias.x, data.depthBias.y, doubleSidedPass };
                        cmdList.setImmediateData(&targetPipeline->getLayout(), 0, asBytes(constants));
                    }
                    else
                    {
                        const RasterPushConstants constants{ doubleSidedPass };
                        cmdList.setImmediateData(&targetPipeline->getLayout(), 0, asBytes(constants));
                    }
                    if (data.useMeshShader)
                        cmdList.drawMeshTasksIndirect(drawArgsBuffer, drawArgsOffset, 1, kDrawMeshTasksIndirectCommandSize);
                    else
                        cmdList.drawIndirect(drawArgsBuffer, drawArgsOffset, 1, kDrawIndirectCommandSize);
                };
                drawOpaquePass(pipeline, 0u, 0u);
                drawOpaquePass(doubleSidedPipeline, 1u, kDoubleSidedDrawArgsOffset);
            });

        if (useSoftwareRaster)
        {
            struct SWClearData
            {
                rg::BufferHandle swVBuffer;
            };
            const uint64_t pixelCount = uint64_t(std::max(uint32_t(viewport.z), 1u)) * uint64_t(std::max(uint32_t(viewport.w), 1u));
            const uint64_t bytesPerPixel = (desc.outputMode == VirtualGeometryOutputMode::DepthOnly) ? 4u : 8u;
            rg::BufferHandle swVBuffer;
            renderGraph.addTransferPass<SWClearData>(
                "VGSWClear"_hs,
                [&](rg::RenderGraph::Builder& builder, SWClearData& data)
                {
                    data.swVBuffer = builder.accessBuffer(
                        builder.createBuffer("VGSWVBuffer"_hs(viewId), rhi::BufferDesc{ pixelCount * bytesPerPixel, rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst }),
                        rhi::BufferUsage::Transfer_Dst, rg::AccessType::Write_Only);
                    swVBuffer = data.swVBuffer;
                },
                [](rg::ExecuteContext& context, SWClearData& data)
                {
                    context.getCommandList().clearBuffer(context.getBuffer(data.swVBuffer), 0, rhi::kWholeBuffer);
                });

            rasterOutputTarget = addSWRasterAndMergePasses(renderGraph, rendererContext, scene, viewId, viewport, manager,
                swDrawArgs, visibleMeshlets, swVBuffer, use64BitSW, false, desc, rasterOutputTarget);
            if (desc.outputMode == VirtualGeometryOutputMode::VisibilityBuffer)
            {
                blackboard.put("VGSWVBuffer"_hs(viewId), swVBuffer);
            }
        }

        rasterOutputTarget = addMaskedBinningAndRasterPasses(renderGraph, rendererContext, scene, viewId, viewport, manager,
            visibleMeshlets, maskedArgs, useMeshShader, false, desc, rasterOutputTarget);
        if (desc.outputMode == VirtualGeometryOutputMode::VisibilityBuffer)
        {
            blackboard.put("VGVisibleMeshlets"_hs(viewId), visibleMeshlets);
            blackboard.put("VGSWDrawArgs"_hs(viewId), swDrawArgs);
            blackboard.put("VGMaskedArgs"_hs(viewId), maskedArgs);
        }

        if (desc.outputMode == VirtualGeometryOutputMode::VisibilityBuffer)
        {
            renderGraph.addGraphicsPass<VirtualGeometryStencilData>(
                "VirtualGeometryStencil"_hs,
                [&](rg::RenderGraph::Builder& builder, VirtualGeometryStencilData& data)
                {
                    data.viewId = viewId;
                    data.viewport = viewport;
                    data.manager = manager;
                    auto& blackboard = builder.getBlackboard();
                    data.vbuffer = builder.sample(blackboard.get<rg::TextureHandle>("VGVBuffer"_hs(viewId)));
                    data.visibleMeshlets = builder.accessBuffer(visibleMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.sceneDepth = builder.addDepthStencilAttachment(blackboard.get<rg::TextureHandle>("SceneDepth"_hs(viewId)), rhi::AttachmentLoadOp::Load, false, rhi::AttachmentLoadOp::Load, true);
                    blackboard.put("SceneDepth"_hs(viewId), data.sceneDepth);
                    blackboard.put("SceneDepthD"_hs(viewId), builder.syncTextures(data.sceneDepth, blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(viewId))));
                    blackboard.put("SceneStencil"_hs(viewId), builder.syncTextures(data.sceneDepth, blackboard.get<rg::TextureHandle>("SceneStencil"_hs(viewId))));
                },
                [&rendererContext](rg::ExecuteContext& context, VirtualGeometryStencilData& data)
                {
                    auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                    auto& backend = context.getRenderBackend();
                    auto& stage = storage.stencil;
                    if (!stage.shader)
                    {
                        stage.shader = std::make_shared<PassShader>(backend.getDevice(), "VirtualGeometryStencil", makeVertexFragmentBytecode(
                            backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryStencil, Vertex), GET_PASS_SHADER_BYTECODE(VirtualGeometryStencil, Fragment)));
                        stage.layout = createPassBindGroupLayout(backend, generated::kVirtualGeometryStencil_Bindings);
                        PipelineCache::GraphicsKey key;
                        key.pipelineState = createFullscreenPipelineState();
                        key.pipelineState.cullMode = static_cast<uint32_t>(rhi::CullMode::None);
                        key.pipelineState.stencilTestEnable = 1;
                        key.pipelineState.stencilState = StencilState::get<
                            rhi::StencilOpState{ rhi::StencilOp::Keep, rhi::StencilOp::Replace, rhi::StencilOp::Keep, rhi::CompareOp::Always, 0xFF, kNoReceiveDecalStencilBit },
                            rhi::StencilOpState{ rhi::StencilOp::Keep, rhi::StencilOp::Replace, rhi::StencilOp::Keep, rhi::CompareOp::Always, 0xFF, kNoReceiveDecalStencilBit }>();
                        key.pipelineState.shader = stage.shader->getVariant();
                        key.pipelineState.attachmentFormats = AttachmentFormats::get<rhi::TextureFormat::D32_SFLOAT_S8_UINT>();
                        key.pipelineLayout = createRenderPassPipelineLayout(rendererContext, stage.layout.get());
                        stage.pipeline = backend.getPipelineCache().getOrCreateGraphicsPipeline(key);
                    }
                    auto& cache = storage.getViewCaches(data.viewId).stencil;
                    const auto* vbuffer = context.getTexture(data.vbuffer);
                    const auto* visible = context.getBuffer(data.visibleMeshlets);
                    const auto* instances = &data.manager->getInstanceTableBuffer();
                    if (cache.needUpdate(vbuffer, visible, instances))
                        cache.update(backend, *stage.layout, [&](rhi::BindGroup& group)
                        {
                            PassBindGroupWriter writer(generated::kVirtualGeometryStencil_Bindings);
                            writer.setTexture("VBuffer", vbuffer);
                            writer.setBuffer("VisibleMeshlets", visible);
                            writer.setBuffer("VGInstances", instances);
                            writer.apply(group);
                        });
                    auto& cmd = context.getCommandList();
                    setViewportAndScissor(cmd, data.viewport);
                    cmd.bindPipeline(stage.pipeline.get());
                    cmd.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                    for (uint32_t target = 1; ; --target)
                    {
                        cmd.setStencilReference(target ? 0u : kNoReceiveDecalStencilBit);
                        cmd.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(target));
                        cmd.draw(3, 1, 0, 0);
                        if (target == 0) break;
                    }
                });
        }

        return rasterOutputTarget;
        }
    }

    rg::TextureHandle VirtualGeometryRasterPass::addSinglePassToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        const VirtualGeometryViewDesc& desc
    )
    {
        return addRasterPassInternal(renderGraph, rendererContext, scene, desc);
    }

    void VirtualGeometryRasterPass::addMainToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        const SceneView& view
    )
    {
        const VirtualGeometryManager* manager = scene.getVirtualGeometryManager();
        const float errorScale = manager ? manager->getDynamicPixelErrorScale() : 1.0f;
        VirtualGeometryViewDesc desc;
        desc.view = &view;
        desc.viewport = view.getViewport();
        desc.maxPixelError = kMaxPixelError * errorScale;
        desc.enableOcclusionCulling = true;
        desc.outputMode = VirtualGeometryOutputMode::VisibilityBuffer;
        addRasterPassInternal(renderGraph, rendererContext, scene, desc);
    }

    void VirtualGeometryRasterPass::addPostToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        const SceneView& view
    )
    {
        VirtualGeometryManager* manager = scene.getVirtualGeometryManager();
        if (!manager || manager->getInstanceCount() == 0 || manager->getInstanceSlotCount() == 0 || manager->hasPendingUploads())
            return;

        const uint32_t viewId = view.getViewId();
        if (!renderGraph.getBlackboard().get<rg::TextureHandle>("SceneHZBHistoryValid"_hs(viewId)).isValid()
            || !renderGraph.getBlackboard().get<rg::BufferHandle>("VGOccludedInstances"_hs(viewId)).isValid())
            return;
        rg::ScopedDebugGroup debugGroup(renderGraph, "VirtualGeometryPost"_hs);
        const uint32_t levelCount = std::max(manager->getMaxHierarchyDepth(), 1u);
        const uint32_t argsSlotCount = levelCount + 1u;
        const uint64_t argsBytes = static_cast<uint64_t>(argsSlotCount) * 4u * sizeof(uint32_t);
        const rhi::BufferUsage argsUsage = rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect;

        rg::BufferHandle nodeArgsA;
        rg::BufferHandle nodeArgsB;
        rg::BufferHandle candidateMeshletArgs;
        rg::BufferHandle drawArgs;
        rg::BufferHandle swDrawArgs;
        rg::BufferHandle maskedArgs;
        rg::BufferHandle swVBuffer;
        rg::BufferHandle nodeQueue0;
        rg::BufferHandle nodeQueue1;
        rg::BufferHandle candidateMeshlets;
        rg::BufferHandle visibleMeshlets;
        OcclusionBuffers occlusion;
        auto& blackboard = renderGraph.getBlackboard();
        occlusion.hzb = blackboard.get<rg::TextureHandle>("SceneHZB"_hs(viewId));
        occlusion.instances = blackboard.get<rg::BufferHandle>("VGOccludedInstances"_hs(viewId));
        occlusion.instanceArgs = blackboard.get<rg::BufferHandle>("VGOccludedInstanceArgs"_hs(viewId));
        occlusion.nodes = blackboard.get<rg::BufferHandle>("VGOccludedNodes"_hs(viewId));
        occlusion.nodeArgs = blackboard.get<rg::BufferHandle>("VGOccludedNodeArgs"_hs(viewId));
        occlusion.meshlets = blackboard.get<rg::BufferHandle>("VGOccludedMeshlets"_hs(viewId));
        occlusion.meshletArgs = blackboard.get<rg::BufferHandle>("VGOccludedMeshletArgs"_hs(viewId));
        nodeArgsA = blackboard.get<rg::BufferHandle>("VGNodeArgsA"_hs(viewId));
        nodeArgsB = blackboard.get<rg::BufferHandle>("VGNodeArgsB"_hs(viewId));
        nodeQueue0 = blackboard.get<rg::BufferHandle>("VGNodeQueue0"_hs(viewId));
        nodeQueue1 = blackboard.get<rg::BufferHandle>("VGNodeQueue1"_hs(viewId));
        candidateMeshlets = blackboard.get<rg::BufferHandle>("VGCandidateMeshlets"_hs(viewId));
        candidateMeshletArgs = blackboard.get<rg::BufferHandle>("VGCandidateMeshletArgs"_hs(viewId));
        drawArgs = blackboard.get<rg::BufferHandle>("VGDrawArgs"_hs(viewId));
        const bool useSoftwareRaster = kEnableVirtualGeometrySoftwareRaster;
        swDrawArgs = blackboard.get<rg::BufferHandle>("VGSWDrawArgs"_hs(viewId));
        maskedArgs = blackboard.get<rg::BufferHandle>("VGMaskedArgs"_hs(viewId));
        swVBuffer = useSoftwareRaster ? blackboard.get<rg::BufferHandle>("VGSWVBuffer"_hs(viewId)) : rg::BufferHandle{};
        visibleMeshlets = blackboard.get<rg::BufferHandle>("VGVisibleMeshlets"_hs(viewId));
        const auto& features = rendererContext.getRenderBackend().getDevice().getFeatures();
        const bool use64BitSW = features.shaderInt64 && features.shaderBufferInt64Atomics;
        const bool historyValid = blackboard.get<rg::TextureHandle>("SceneHZBHistoryValid"_hs(viewId)).isValid();
        const auto viewData = view.makeViewData();
        const float4 viewport = view.getViewport();
        const uint2 sceneExtent(uint32_t(viewport.z), uint32_t(viewport.w));
        const uint2 baseExtent(
            std::max(std::bit_ceil(sceneExtent.x) >> 1, 1u),
            std::max(std::bit_ceil(sceneExtent.y) >> 1, 1u));
        const uint32_t mipCount = std::max(static_cast<uint32_t>(std::bit_width(std::max(baseExtent.x, baseExtent.y))) - 1u, 1u);
        OcclusionParameters parameters{};
        parameters.previousView.worldToViewRot = float4x4(viewData.prevWorldToViewRot);
        parameters.previousView.viewToClip = viewData.prevViewToClipUnjittered;
        parameters.previousView.cameraOrigin = float4(float3(viewData.prevCameraOrigin.toDouble3()), 0.0f);
        parameters.currentView.worldToViewRot = float4x4(viewData.worldToViewRot);
        parameters.currentView.viewToClip = viewData.viewToClip;
        parameters.currentView.cameraOrigin = float4(float3(viewData.cameraOrigin.toDouble3()), 0.0f);
        parameters.hzbUvFactor = float2(sceneExtent) / (2.0f * float2(baseExtent));
        parameters.hzbBaseExtent = baseExtent;
        parameters.hzbMipCount = historyValid ? mipCount : 0u;
        const bool useMeshShader = rendererContext.getRenderBackend().getDevice().getFeatures().meshShader;
        parameters.flags = kOcclusionFlagEnabled
            | (useSoftwareRaster ? kOcclusionFlagSoftwareRaster : 0u)
            | (useMeshShader ? kOcclusionFlagMeshShader : 0u);

        renderGraph.addTransferPass<OcclusionUploadData>("VGPostOcclusionUpload"_hs,
            [&](rg::RenderGraph::Builder& builder, OcclusionUploadData& data)
            {
                data.parameters = parameters;
                data.buffer = builder.accessBuffer(builder.createBuffer("VGPostOcclusionParameters"_hs(viewId),
                    rhi::BufferDesc{ sizeof(OcclusionParameters), rhi::BufferUsage::Uniform | rhi::BufferUsage::Transfer_Dst }),
                    rhi::BufferUsage::Transfer_Dst, rg::AccessType::Write_Only);
                occlusion.parameters = data.buffer;
            },
            [](rg::ExecuteContext& context, OcclusionUploadData& data)
            {
                auto allocation = context.getRenderBackend().getStagingAllocator().forceAllocate(sizeof(data.parameters));
                std::memcpy(allocation.mappedData, &data.parameters, sizeof(data.parameters));
                rhi::BufferCopyRegion region;
                region.srcOffset = allocation.offset;
                region.dstOffset = 0;
                region.size = sizeof(data.parameters);
                context.getCommandList().copyBuffer(allocation.buffer, context.getBuffer(data.buffer), { &region, 1 });
            });

        renderGraph.addComputePass<VirtualGeometryInitData>(
            "VirtualGeometryPostInit"_hs,
            [&](rg::RenderGraph::Builder& builder, VirtualGeometryInitData& data)
            {
                data.viewId = viewId;
                data.argsSlotCount = argsSlotCount;
                data.useMeshShader = useMeshShader;

                data.nodeArgsA = builder.accessBuffer(nodeArgsA, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.nodeArgsB = builder.accessBuffer(nodeArgsB, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.candidateMeshletArgs = builder.accessBuffer(candidateMeshletArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.drawArgs = builder.accessBuffer(drawArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.swDrawArgs = builder.accessBuffer(swDrawArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.maskedArgs = builder.accessBuffer(maskedArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.occlusion.instanceArgs = builder.accessBuffer(occlusion.instanceArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.occlusion.nodeArgs = builder.accessBuffer(occlusion.nodeArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.occlusion.meshletArgs = builder.accessBuffer(occlusion.meshletArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                occlusion.instanceArgs = data.occlusion.instanceArgs;
                occlusion.nodeArgs = data.occlusion.nodeArgs;
                occlusion.meshletArgs = data.occlusion.meshletArgs;
                nodeArgsA = data.nodeArgsA;
                nodeArgsB = data.nodeArgsB;
                candidateMeshletArgs = data.candidateMeshletArgs;
                drawArgs = data.drawArgs;
                swDrawArgs = data.swDrawArgs;
                maskedArgs = data.maskedArgs;
            },
            [&rendererContext](rg::ExecuteContext& context, VirtualGeometryInitData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& stage = storage.init;

                if (!stage.shader)
                {
                    stage.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(), "VirtualGeometryInit",
                        makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryInit, Compute)));
                    stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryInit_Bindings);
                    stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout);
                }

                auto& cache = storage.getViewCaches(data.viewId).init;
                const rhi::Buffer* nodeArgsA = context.getBuffer(data.nodeArgsA);
                const rhi::Buffer* nodeArgsB = context.getBuffer(data.nodeArgsB);
                const rhi::Buffer* candidateMeshletArgs = context.getBuffer(data.candidateMeshletArgs);
                const rhi::Buffer* drawArgs = context.getBuffer(data.drawArgs);
                const rhi::Buffer* swDrawArgs = context.getBuffer(data.swDrawArgs);
                const rhi::Buffer* maskedArgs = context.getBuffer(data.maskedArgs);
                const auto* instanceArgs = context.getBuffer(data.occlusion.instanceArgs);
                const auto* occludedNodeArgs = context.getBuffer(data.occlusion.nodeArgs);
                const auto* occludedMeshletArgs = context.getBuffer(data.occlusion.meshletArgs);
                if (cache.needUpdate(nodeArgsA, nodeArgsB, candidateMeshletArgs, drawArgs, swDrawArgs, maskedArgs, instanceArgs, occludedNodeArgs, occludedMeshletArgs))
                {
                    cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                    {
                        PassBindGroupWriter writer(generated::kVirtualGeometryInit_Bindings);
                        writer.setBuffer("OccludedInstanceArgs", instanceArgs);
                        writer.setBuffer("OccludedNodeArgs", occludedNodeArgs);
                        writer.setBuffer("OccludedMeshletArgs", occludedMeshletArgs);
                        writer.setBuffer("NodeArgsA", nodeArgsA);
                        writer.setBuffer("NodeArgsB", nodeArgsB);
                        writer.setBuffer("CandidateMeshletArgs", candidateMeshletArgs);
                        writer.setBuffer("DrawArgs", drawArgs);
                        writer.setBuffer("SWDrawArgs", swDrawArgs);
                        writer.setBuffer("MaskedArgs", maskedArgs);
                        writer.apply(bindGroup);
                    });
                }

                auto& cmdList = context.getCommandList();
                cmdList.bindPipeline(stage.pipeline.get());
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                const InitPushConstants constants{ data.argsSlotCount, 1u, data.useMeshShader ? 1u : 0u };
                cmdList.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(constants));
                cmdList.dispatch((data.argsSlotCount + kThreadGroupSize - 1u) / kThreadGroupSize, 1, 1);
            });

        renderGraph.addComputePass<VirtualGeometryInstanceCullData>(
            "VirtualGeometryPostInstanceCull"_hs,
            [&](rg::RenderGraph::Builder& builder, VirtualGeometryInstanceCullData& data)
            {
                data.viewId = viewId;
                data.instanceSlotCount = manager->getInstanceSlotCount();
                data.manager = manager;
                data.instanceDataBindGroup = &scene.getInstanceDataBindGroup();

                data.occlusion.hzb = builder.sample(occlusion.hzb.isValid()
                    ? occlusion.hzb
                    : getOrImportTexture(builder, "DefaultBlackTexture"_hs, &rendererContext.getRenderBackend().getDefaultResources().getBlackTextureView()));
                data.occlusion.parameters = builder.accessBuffer(occlusion.parameters, rhi::BufferUsage::Uniform, rg::AccessType::Read_Only);
                data.occlusion.instances = builder.accessBuffer(occlusion.instances, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.occlusion.instanceArgs = builder.accessBuffer(occlusion.instanceArgs, argsUsage, rg::AccessType::Read_Write);
                occlusion.instances = data.occlusion.instances;
                occlusion.instanceArgs = data.occlusion.instanceArgs;
                data.nodeArgsA = builder.accessBuffer(nodeArgsA, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.nodeQueue0 = builder.accessBuffer(nodeQueue0, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);

                nodeArgsA = data.nodeArgsA;
                nodeQueue0 = data.nodeQueue0;
            },
            [&rendererContext](rg::ExecuteContext& context, VirtualGeometryInstanceCullData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& stage = storage.instanceCull;

                if (!stage.shader)
                {
                    stage.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(), "VirtualGeometryInstanceCull",
                        makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryInstanceCull, Compute)));
                    stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryInstanceCull_Bindings);
                    stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout, &rendererContext.getInstanceDataBindGroupLayout());
                }

                auto& cache = storage.getViewCaches(data.viewId).instanceCull;
                const rhi::Buffer* instances = &data.manager->getInstanceTableBuffer();
                const rhi::Buffer* meshes = &data.manager->getMeshTableBuffer();
                const rhi::Buffer* nodeQueue = context.getBuffer(data.nodeQueue0);
                const rhi::Buffer* nodeArgs = context.getBuffer(data.nodeArgsA);
                const auto* hzb = context.getTexture(data.occlusion.hzb);
                const auto* parameters = context.getBuffer(data.occlusion.parameters);
                const auto* occludedInstances = context.getBuffer(data.occlusion.instances);
                const auto* occludedInstanceArgs = context.getBuffer(data.occlusion.instanceArgs);
                if (cache.needUpdate(instances, meshes, nodeQueue, nodeArgs, hzb, parameters, occludedInstances, occludedInstanceArgs))
                {
                    cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                    {
                        PassBindGroupWriter writer(generated::kVirtualGeometryInstanceCull_Bindings);
                        writer.setTexture("HZB", hzb);
                        writer.setBuffer("Occlusion", parameters);
                        writer.setBuffer("OccludedInstances", occludedInstances);
                        writer.setBuffer("OccludedInstanceArgs", occludedInstanceArgs);
                        writer.setBuffer("VGInstances", instances);
                        writer.setBuffer("VGMeshes", meshes);
                        writer.setBuffer("NodeQueue", nodeQueue);
                        writer.setBuffer("NodeArgs", nodeArgs);
                        writer.apply(bindGroup);
                    });
                }

                auto& cmdList = context.getCommandList();
                cmdList.bindPipeline(stage.pipeline.get());
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                cmdList.setBindGroup(3, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), data.instanceDataBindGroup, {});
                const InstanceCullPushConstants constants{ data.instanceSlotCount };
                cmdList.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(constants));
                cmdList.dispatchIndirect(context.getBuffer(data.occlusion.instanceArgs), 0);
            });

        const rg::BufferHandle initialStreamingRequests = acquireStreamingRequestsForWrite(renderGraph, *manager, scene);
        const HString streamingRequestsKey = "VGStreamingRequests"_hs(scene.getSceneId());

        renderGraph.addComputePass<VirtualGeometryTraversalData>(
            "VirtualGeometryPostNodeTraversal"_hs,
            [&](rg::RenderGraph::Builder& builder, VirtualGeometryTraversalData& data)
            {
                data.viewId = viewId;
                data.levelCount = levelCount;
                data.maxPixelError = kMaxPixelError * manager->getDynamicPixelErrorScale();
                data.manager = manager;
                data.instanceDataBindGroup = &scene.getInstanceDataBindGroup();

                data.occlusion.hzb = builder.sample(occlusion.hzb.isValid()
                    ? occlusion.hzb
                    : getOrImportTexture(builder, "DefaultBlackTexture"_hs, &rendererContext.getRenderBackend().getDefaultResources().getBlackTextureView()));
                data.occlusion.parameters = builder.accessBuffer(occlusion.parameters, rhi::BufferUsage::Uniform, rg::AccessType::Read_Only);
                data.occlusion.nodes = builder.accessBuffer(occlusion.nodes, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.occlusion.nodeArgs = builder.accessBuffer(occlusion.nodeArgs, argsUsage, rg::AccessType::Read_Write);
                occlusion.nodes = data.occlusion.nodes;
                occlusion.nodeArgs = data.occlusion.nodeArgs;
                data.nodeArgs[0] = builder.accessBuffer(nodeArgsA, argsUsage, rg::AccessType::Read_Write);
                data.nodeArgs[1] = builder.accessBuffer(nodeArgsB, argsUsage, rg::AccessType::Read_Write);
                data.nodeQueues[0] = builder.accessBuffer(nodeQueue0, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.nodeQueues[1] = builder.accessBuffer(nodeQueue1, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.candidateMeshlets = builder.accessBuffer(candidateMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.candidateMeshletArgs = builder.accessBuffer(candidateMeshletArgs, argsUsage, rg::AccessType::Read_Write);
                if (initialStreamingRequests.isValid())
                {
                    const rg::BufferHandle updatedRequests = builder.accessBuffer(
                        initialStreamingRequests, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    builder.getBlackboard().put(streamingRequestsKey, updatedRequests);
                }

                nodeArgsA = data.nodeArgs[0];
                nodeArgsB = data.nodeArgs[1];
                nodeQueue0 = data.nodeQueues[0];
                nodeQueue1 = data.nodeQueues[1];
                candidateMeshlets = data.candidateMeshlets;
                candidateMeshletArgs = data.candidateMeshletArgs;
            },
            [&rendererContext](rg::ExecuteContext& context, VirtualGeometryTraversalData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& stage = storage.nodeTraversal;

                if (!stage.shader)
                {
                    stage.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(), "VirtualGeometryNodeTraversal",
                        makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryNodeTraversal, Compute)));
                    stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryNodeTraversal_Bindings);
                    stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout, &rendererContext.getInstanceDataBindGroupLayout());
                }

                auto& caches = storage.getViewCaches(data.viewId).nodeTraversal;
                auto& cmdList = context.getCommandList();

                const rhi::Buffer* hierarchyNodes = &data.manager->getHierarchyNodeBuffer();
                const rhi::Buffer* instances = &data.manager->getInstanceTableBuffer();
                const rhi::Buffer* meshes = &data.manager->getMeshTableBuffer();
                const rhi::Buffer* streamingRequests = data.manager->getStreamingRequestBuffer();
                const std::array<rhi::Buffer*, 2> nodeArgs = { context.getBuffer(data.nodeArgs[0]), context.getBuffer(data.nodeArgs[1]) };
                const std::array<rhi::Buffer*, 2> nodeQueues = { context.getBuffer(data.nodeQueues[0]), context.getBuffer(data.nodeQueues[1]) };
                rhi::Buffer* candidateMeshlets = context.getBuffer(data.candidateMeshlets);
                rhi::Buffer* candidateMeshletArgs = context.getBuffer(data.candidateMeshletArgs);

                const auto* hzb = context.getTexture(data.occlusion.hzb);
                const auto* parameters = context.getBuffer(data.occlusion.parameters);
                auto* occludedNodes = context.getBuffer(data.occlusion.nodes);
                auto* occludedNodeArgs = context.getBuffer(data.occlusion.nodeArgs);
                const rhi::ResourceState storageState = rhi::ResourceState::Compute_Shader_Storage;
                const rhi::ResourceState argsState = rhi::ResourceState::Compute_Shader_Storage | rhi::ResourceState::Indirect_Argument;
                std::vector<rhi::BufferBarrier> levelBarriers;
                auto addLevelBarrier = [&levelBarriers](rhi::Buffer* buffer, rhi::ResourceState state)
                {
                    rhi::BufferBarrier barrier;
                    barrier.buffer = buffer;
                    barrier.offset = 0;
                    barrier.size = rhi::kWholeBuffer;
                    barrier.oldState = state;
                    barrier.newState = state;
                    levelBarriers.push_back(barrier);
                };
                addLevelBarrier(nodeArgs[0], argsState);
                addLevelBarrier(nodeArgs[1], argsState);
                addLevelBarrier(nodeQueues[0], storageState);
                addLevelBarrier(nodeQueues[1], storageState);
                addLevelBarrier(candidateMeshlets, storageState);
                addLevelBarrier(candidateMeshletArgs, argsState);
                addLevelBarrier(occludedNodes, storageState);
                addLevelBarrier(occludedNodeArgs, argsState);

                for (uint32_t level = 0; level < data.levelCount; ++level)
                {
                    const uint32_t srcSlot = level % 2u;
                    const uint32_t dstSlot = (level + 1u) % 2u;
                    const rhi::Buffer* queueIn = nodeQueues[srcSlot];
                    const rhi::Buffer* queueOut = nodeQueues[dstSlot];
                    const rhi::Buffer* argsIn = nodeArgs[srcSlot];
                    const rhi::Buffer* argsOut = nodeArgs[dstSlot];

                    auto& cache = caches[srcSlot];
                    if (cache.needUpdate(hierarchyNodes, instances, meshes, queueIn, queueOut, argsIn, argsOut, candidateMeshlets, candidateMeshletArgs, hzb, parameters, occludedNodes, occludedNodeArgs, streamingRequests))
                    {
                        cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kVirtualGeometryNodeTraversal_Bindings);
                            writer.setTexture("HZB", hzb);
                            writer.setBuffer("Occlusion", parameters);
                            writer.setBuffer("OccludedNodes", occludedNodes);
                            writer.setBuffer("OccludedNodeArgs", occludedNodeArgs);
                            writer.setBuffer("HierarchyNodes", hierarchyNodes);
                            writer.setBuffer("VGInstances", instances);
                            writer.setBuffer("VGMeshes", meshes);
                            writer.setBuffer("NodeQueueIn", queueIn);
                            writer.setBuffer("NodeQueueOut", queueOut);
                            writer.setBuffer("NodeArgsIn", argsIn);
                            writer.setBuffer("NodeArgsOut", argsOut);
                            writer.setBuffer("CandidateMeshlets", candidateMeshlets);
                            writer.setBuffer("CandidateMeshletArgs", candidateMeshletArgs);
                            writer.setBuffer("StreamingRequests", streamingRequests);
                            writer.apply(bindGroup);
                        });
                    }

                    context.beginPass();
                    cmdList.bindPipeline(stage.pipeline.get());
                    cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                    cmdList.setBindGroup(3, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), data.instanceDataBindGroup, {});
                    if (level == 0u)
                    {
                        const NodeTraversalPushConstants seedConstants{ 0u, data.maxPixelError, 1u };
                        cmdList.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(seedConstants));
                        cmdList.dispatchIndirect(occludedNodeArgs, 0);
                        context.endPass();
                        cmdList.insertBarriers(levelBarriers);
                        context.beginPass();
                        cmdList.bindPipeline(stage.pipeline.get());
                        cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                        cmdList.setBindGroup(3, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), data.instanceDataBindGroup, {});
                    }
                    const NodeTraversalPushConstants constants{ level, data.maxPixelError, 0u };
                    cmdList.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(constants));
                    cmdList.dispatchIndirect(nodeArgs[srcSlot], static_cast<uint64_t>(level) * 4u * sizeof(uint32_t));
                    context.endPass();

                    if (level + 1u < data.levelCount)
                        cmdList.insertBarriers(levelBarriers);
                }
            },
            rg::PassFlags::Skip_Begin_Pass | rg::PassFlags::Skip_End_Pass);

        renderGraph.addComputePass<VirtualGeometryMeshletCullData>(
            "VirtualGeometryPostMeshletCull"_hs,
            [&](rg::RenderGraph::Builder& builder, VirtualGeometryMeshletCullData& data)
            {
                data.viewId = viewId;
                data.maxPixelError = kMaxPixelError * manager->getDynamicPixelErrorScale();
                data.manager = manager;
                data.instanceDataBindGroup = &scene.getInstanceDataBindGroup();

                data.occlusion.hzb = builder.sample(occlusion.hzb.isValid()
                    ? occlusion.hzb
                    : getOrImportTexture(builder, "DefaultBlackTexture"_hs, &rendererContext.getRenderBackend().getDefaultResources().getBlackTextureView()));
                data.occlusion.parameters = builder.accessBuffer(occlusion.parameters, rhi::BufferUsage::Uniform, rg::AccessType::Read_Only);
                data.occlusion.meshlets = builder.accessBuffer(occlusion.meshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.occlusion.meshletArgs = builder.accessBuffer(occlusion.meshletArgs, argsUsage, rg::AccessType::Read_Write);
                occlusion.meshlets = data.occlusion.meshlets;
                occlusion.meshletArgs = data.occlusion.meshletArgs;
                data.candidateMeshlets = builder.accessBuffer(candidateMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.candidateMeshletArgs = builder.accessBuffer(candidateMeshletArgs, argsUsage, rg::AccessType::Read_Only);
                data.visibleMeshlets = builder.accessBuffer(visibleMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.drawArgs = builder.accessBuffer(drawArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.swDrawArgs = builder.accessBuffer(swDrawArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                data.maskedArgs = builder.accessBuffer(maskedArgs, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);

                visibleMeshlets = data.visibleMeshlets;
                drawArgs = data.drawArgs;
                swDrawArgs = data.swDrawArgs;
                maskedArgs = data.maskedArgs;
            },
            [&rendererContext](rg::ExecuteContext& context, VirtualGeometryMeshletCullData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& stage = storage.meshletCull;

                if (!stage.shader)
                {
                    stage.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(), "VirtualGeometryMeshletCull",
                        makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryMeshletCull, Compute)));
                    stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryMeshletCull_Bindings);
                    stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout, &rendererContext.getInstanceDataBindGroupLayout());
                }

                auto& cache = storage.getViewCaches(data.viewId).meshletCull;
                const rhi::Buffer* instances = &data.manager->getInstanceTableBuffer();
                const rhi::Buffer* candidateMeshlets = context.getBuffer(data.candidateMeshlets);
                const rhi::Buffer* candidateMeshletArgs = context.getBuffer(data.candidateMeshletArgs);
                const rhi::Buffer* visibleMeshlets = context.getBuffer(data.visibleMeshlets);
                const rhi::Buffer* drawArgs = context.getBuffer(data.drawArgs);
                const rhi::Buffer* swDrawArgs = context.getBuffer(data.swDrawArgs);
                const rhi::Buffer* maskedArgs = context.getBuffer(data.maskedArgs);
                const rhi::Buffer* pagePool = &data.manager->getPagePoolBuffer();
                const rhi::Buffer* pageTable = &data.manager->getPageTableBuffer();
                const auto* hzb = context.getTexture(data.occlusion.hzb);
                const auto* parameters = context.getBuffer(data.occlusion.parameters);
                const auto* occludedMeshlets = context.getBuffer(data.occlusion.meshlets);
                const auto* occludedMeshletArgs = context.getBuffer(data.occlusion.meshletArgs);
                if (cache.needUpdate(instances, candidateMeshlets, candidateMeshletArgs, visibleMeshlets, drawArgs, swDrawArgs, maskedArgs, pagePool, pageTable, hzb, parameters, occludedMeshlets, occludedMeshletArgs))
                {
                    cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                    {
                        PassBindGroupWriter writer(generated::kVirtualGeometryMeshletCull_Bindings);
                        writer.setTexture("HZB", hzb);
                        writer.setBuffer("Occlusion", parameters);
                        writer.setBuffer("OccludedMeshlets", occludedMeshlets);
                        writer.setBuffer("OccludedMeshletArgs", occludedMeshletArgs);
                        writer.setBuffer("VGInstances", instances);
                        writer.setBuffer("CandidateMeshlets", candidateMeshlets);
                        writer.setBuffer("CandidateMeshletArgs", candidateMeshletArgs);
                        writer.setBuffer("VisibleMeshlets", visibleMeshlets);
                        writer.setBuffer("DrawArgs", drawArgs);
                        writer.setBuffer("SWDrawArgs", swDrawArgs);
                        writer.setBuffer("MaskedArgs", maskedArgs);
                        writer.setBuffer("PagePool", pagePool);
                        writer.setBuffer("PageTable", pageTable);
                        writer.apply(bindGroup);
                    });
                }

                auto& cmdList = context.getCommandList();
                context.beginPass();
                cmdList.bindPipeline(stage.pipeline.get());
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                cmdList.setBindGroup(3, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), data.instanceDataBindGroup, {});
                const MeshletCullPushConstants constants{ data.maxPixelError, 0u };
                cmdList.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(constants));
                cmdList.dispatchIndirect(candidateMeshletArgs, 0);
                context.endPass();
                rhi::BufferBarrier barriers[3];
                barriers[0].buffer = context.getBuffer(data.visibleMeshlets);
                barriers[1].buffer = context.getBuffer(data.drawArgs);
                barriers[2].buffer = context.getBuffer(data.swDrawArgs);
                for (auto& barrier : barriers)
                {
                    barrier.offset = 0;
                    barrier.size = rhi::kWholeBuffer;
                    barrier.oldState = rhi::ResourceState::Compute_Shader_Storage;
                    barrier.newState = rhi::ResourceState::Compute_Shader_Storage;
                }
                cmdList.insertBarriers(barriers);
                context.beginPass();
                cmdList.bindPipeline(stage.pipeline.get());
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                cmdList.setBindGroup(3, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), data.instanceDataBindGroup, {});
                const MeshletCullPushConstants pendingConstants{ data.maxPixelError, 1u };
                cmdList.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(pendingConstants));
                cmdList.dispatchIndirect(context.getBuffer(data.occlusion.meshletArgs), 0);
                context.endPass();
            }, rg::PassFlags::Skip_Begin_Pass | rg::PassFlags::Skip_End_Pass);

        blackboard.put("VGNodeArgsA"_hs(viewId), nodeArgsA);
        blackboard.put("VGNodeArgsB"_hs(viewId), nodeArgsB);
        blackboard.put("VGNodeQueue0"_hs(viewId), nodeQueue0);
        blackboard.put("VGNodeQueue1"_hs(viewId), nodeQueue1);
        blackboard.put("VGCandidateMeshlets"_hs(viewId), candidateMeshlets);
        blackboard.put("VGCandidateMeshletArgs"_hs(viewId), candidateMeshletArgs);
        blackboard.put("VGDrawArgs"_hs(viewId), drawArgs);
        blackboard.put("VGSWDrawArgs"_hs(viewId), swDrawArgs);
        blackboard.put("VGOccludedInstances"_hs(viewId), occlusion.instances);
        blackboard.put("VGOccludedInstanceArgs"_hs(viewId), occlusion.instanceArgs);
        blackboard.put("VGOccludedNodes"_hs(viewId), occlusion.nodes);
        blackboard.put("VGOccludedNodeArgs"_hs(viewId), occlusion.nodeArgs);
        blackboard.put("VGOccludedMeshlets"_hs(viewId), occlusion.meshlets);
        blackboard.put("VGOccludedMeshletArgs"_hs(viewId), occlusion.meshletArgs);
        blackboard.put("VGOcclusionParameters"_hs(viewId), occlusion.parameters);

        renderGraph.addGraphicsPass<VirtualGeometryRasterData>(
            "VirtualGeometryPostRaster"_hs,
            [&](rg::RenderGraph::Builder& builder, VirtualGeometryRasterData& data)
            {
                data.viewId = viewId;
                data.viewport = view.getViewport();
                data.useMeshShader = useMeshShader;
                data.manager = manager;
                data.instanceDataBindGroup = &scene.getInstanceDataBindGroup();

                rg::Blackboard& blackboard = builder.getBlackboard();
                data.vbuffer = builder.addColorAttachment(blackboard.get<rg::TextureHandle>("VGVBuffer"_hs(viewId)), rhi::AttachmentLoadOp::Load);
                const rg::TextureHandle sceneDepth = blackboard.get<rg::TextureHandle>("SceneDepth"_hs(viewId));
                data.sceneDepth = builder.addDepthStencilAttachment(sceneDepth, rhi::AttachmentLoadOp::Load, true, rhi::AttachmentLoadOp::Load, false);
                blackboard.put("SceneDepth"_hs(viewId), data.sceneDepth);
                blackboard.put("SceneDepthD"_hs(viewId), builder.syncTextures(data.sceneDepth, blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(viewId))));
                blackboard.put("SceneStencil"_hs(viewId), builder.syncTextures(data.sceneDepth, blackboard.get<rg::TextureHandle>("SceneStencil"_hs(viewId))));

                data.visibleMeshlets = builder.accessBuffer(visibleMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.drawArgs = builder.accessBuffer(drawArgs, rhi::BufferUsage::Indirect | rhi::BufferUsage::Storage, rg::AccessType::Read_Only);

                blackboard.put("VGVBuffer"_hs(viewId), data.vbuffer);
                blackboard.put("VGVisibleMeshlets"_hs(viewId), data.visibleMeshlets);
            },
            [&rendererContext](rg::ExecuteContext& context, VirtualGeometryRasterData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& stage = data.useMeshShader ? storage.rasterMesh : storage.raster;

                if (!stage.shader)
                {
                    if (data.useMeshShader)
                    {
                        stage.shader = std::make_shared<PassShader>(
                            renderBackend.getDevice(), "VirtualGeometryRasterMesh",
                            makeMeshFragmentBytecode(
                                renderBackend.getRHIBackend(),
                                GET_PASS_SHADER_BYTECODE(VirtualGeometryRasterMesh, Mesh),
                                GET_PASS_SHADER_BYTECODE(VirtualGeometryRasterMesh, Fragment)));
                        stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryRasterMesh_Bindings);
                    }
                    else
                    {
                        stage.shader = std::make_shared<PassShader>(
                            renderBackend.getDevice(), "VirtualGeometryRaster",
                            makeVertexFragmentBytecode(
                                renderBackend.getRHIBackend(),
                                GET_PASS_SHADER_BYTECODE(VirtualGeometryRaster, Vertex),
                                GET_PASS_SHADER_BYTECODE(VirtualGeometryRaster, Fragment)));
                        stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryRaster_Bindings);
                    }
                }
                if (!stage.pipeline)
                {
                    auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, stage.layout.get(), &rendererContext.getInstanceDataBindGroupLayout());
                    PipelineCache::GraphicsKey pipelineKey;
                    pipelineKey.pipelineState = createOpaqueMeshPipelineState(false, rhi::CompareOp::Greater_Equal);
                    pipelineKey.pipelineState.shader = stage.shader->getVariant();
                    pipelineKey.pipelineState.attachmentFormats = AttachmentFormats::get<
                        rhi::TextureFormat::D32_SFLOAT_S8_UINT,
                        rhi::TextureFormat::R32_UINT
                    >();
                    pipelineKey.pipelineLayout = pipelineLayout;
                    stage.pipeline = renderBackend.getPipelineCache().getOrCreateGraphicsPipeline(pipelineKey);
                }
                if (!stage.doubleSidedPipeline)
                {
                    auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, stage.layout.get(), &rendererContext.getInstanceDataBindGroupLayout());
                    PipelineCache::GraphicsKey pipelineKey;
                    pipelineKey.pipelineState = createOpaqueMeshPipelineState(true, rhi::CompareOp::Greater_Equal);
                    pipelineKey.pipelineState.shader = stage.shader->getVariant();
                    pipelineKey.pipelineState.attachmentFormats = AttachmentFormats::get<
                        rhi::TextureFormat::D32_SFLOAT_S8_UINT,
                        rhi::TextureFormat::R32_UINT
                    >();
                    pipelineKey.pipelineLayout = pipelineLayout;
                    stage.doubleSidedPipeline = renderBackend.getPipelineCache().getOrCreateGraphicsPipeline(pipelineKey);
                }

                auto& cache = storage.getViewCaches(data.viewId).raster;
                const rhi::Buffer* instances = &data.manager->getInstanceTableBuffer();
                const rhi::Buffer* visibleMeshlets = context.getBuffer(data.visibleMeshlets);
                const rhi::Buffer* drawArgs = context.getBuffer(data.drawArgs);
                const rhi::Buffer* pagePool = &data.manager->getPagePoolBuffer();
                const rhi::Buffer* pageTable = &data.manager->getPageTableBuffer();
                if (cache.needUpdate(instances, visibleMeshlets, drawArgs, pagePool, pageTable))
                {
                    cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                    {
                        PassBindGroupWriter writer(data.useMeshShader
                            ? std::span(generated::kVirtualGeometryRasterMesh_Bindings)
                            : std::span(generated::kVirtualGeometryRaster_Bindings));
                        writer.setBuffer("VGInstances", instances);
                        writer.setBuffer("VisibleMeshlets", visibleMeshlets);
                        writer.setBuffer("DrawArgs", drawArgs);
                        writer.setBuffer("PagePool", pagePool);
                        writer.setBuffer("PageTable", pageTable);
                        writer.apply(bindGroup);
                    });
                }

                auto& cmdList = context.getCommandList();
                setViewportAndScissor(cmdList, data.viewport);
                const rhi::Buffer* drawArgsBuffer = context.getBuffer(data.drawArgs);
                auto drawPostOpaquePass = [&](rhi::Pipeline* targetPipeline, uint32_t doubleSidedPass, uint64_t drawArgsOffset)
                {
                    cmdList.bindPipeline(targetPipeline);
                    bindViewData(cmdList, rendererContext, rhi::PipelineBindPoint::Graphics, data.viewId);
                    cmdList.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &targetPipeline->getLayout(), cache.getBindGroup(), {});
                    cmdList.setBindGroup(3, rhi::PipelineBindPoint::Graphics, &targetPipeline->getLayout(), data.instanceDataBindGroup, {});
                    const RasterPushConstants constants{ doubleSidedPass };
                    cmdList.setImmediateData(&targetPipeline->getLayout(), 0, asBytes(constants));
                    if (data.useMeshShader)
                        cmdList.drawMeshTasksIndirect(drawArgsBuffer, drawArgsOffset, 1, kDrawMeshTasksIndirectCommandSize);
                    else
                        cmdList.drawIndirect(drawArgsBuffer, drawArgsOffset, 1, kDrawIndirectCommandSize);
                };
                drawPostOpaquePass(stage.pipeline.get(), 0u, 0u);
                drawPostOpaquePass(stage.doubleSidedPipeline.get(), 1u, kDoubleSidedDrawArgsOffset);
            });

        VirtualGeometryViewDesc postDesc;
        postDesc.view = &view;
        postDesc.viewport = viewport;
        postDesc.outputMode = VirtualGeometryOutputMode::VisibilityBuffer;
        if (useSoftwareRaster)
        {
            addSWRasterAndMergePasses(renderGraph, rendererContext, scene, viewId, viewport, manager,
                swDrawArgs, visibleMeshlets, swVBuffer, use64BitSW, true, postDesc, {});
            blackboard.put("VGSWVBuffer"_hs(viewId), swVBuffer);
        }
        addMaskedBinningAndRasterPasses(renderGraph, rendererContext, scene, viewId, viewport, manager,
            visibleMeshlets, maskedArgs, useMeshShader, true, postDesc, {});
        blackboard.put("VGVisibleMeshlets"_hs(viewId), visibleMeshlets);
        blackboard.put("VGSWDrawArgs"_hs(viewId), swDrawArgs);
        blackboard.put("VGMaskedArgs"_hs(viewId), maskedArgs);

        renderGraph.addGraphicsPass<VirtualGeometryStencilData>(
            "VirtualGeometryPostStencil"_hs,
            [&](rg::RenderGraph::Builder& builder, VirtualGeometryStencilData& data)
            {
                data.viewId = viewId;
                data.viewport = view.getViewport();
                data.manager = manager;
                auto& blackboard = builder.getBlackboard();
                data.vbuffer = builder.sample(blackboard.get<rg::TextureHandle>("VGVBuffer"_hs(viewId)));
                data.visibleMeshlets = builder.accessBuffer(visibleMeshlets, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                data.sceneDepth = builder.addDepthStencilAttachment(blackboard.get<rg::TextureHandle>("SceneDepth"_hs(viewId)), rhi::AttachmentLoadOp::Load, false, rhi::AttachmentLoadOp::Load, true);
                blackboard.put("SceneDepth"_hs(viewId), data.sceneDepth);
                blackboard.put("SceneDepthD"_hs(viewId), builder.syncTextures(data.sceneDepth, blackboard.get<rg::TextureHandle>("SceneDepthD"_hs(viewId))));
                blackboard.put("SceneStencil"_hs(viewId), builder.syncTextures(data.sceneDepth, blackboard.get<rg::TextureHandle>("SceneStencil"_hs(viewId))));
            },
            [&rendererContext](rg::ExecuteContext& context, VirtualGeometryStencilData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                auto& backend = context.getRenderBackend();
                auto& stage = storage.stencil;
                if (!stage.shader)
                {
                    stage.shader = std::make_shared<PassShader>(backend.getDevice(), "VirtualGeometryStencil", makeVertexFragmentBytecode(
                        backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryStencil, Vertex), GET_PASS_SHADER_BYTECODE(VirtualGeometryStencil, Fragment)));
                    stage.layout = createPassBindGroupLayout(backend, generated::kVirtualGeometryStencil_Bindings);
                    PipelineCache::GraphicsKey key;
                    key.pipelineState = createFullscreenPipelineState();
                    key.pipelineState.cullMode = static_cast<uint32_t>(rhi::CullMode::None);
                    key.pipelineState.stencilTestEnable = 1;
                    key.pipelineState.stencilState = StencilState::get<
                        rhi::StencilOpState{ rhi::StencilOp::Keep, rhi::StencilOp::Replace, rhi::StencilOp::Keep, rhi::CompareOp::Always, 0xFF, kNoReceiveDecalStencilBit },
                        rhi::StencilOpState{ rhi::StencilOp::Keep, rhi::StencilOp::Replace, rhi::StencilOp::Keep, rhi::CompareOp::Always, 0xFF, kNoReceiveDecalStencilBit }>();
                    key.pipelineState.shader = stage.shader->getVariant();
                    key.pipelineState.attachmentFormats = AttachmentFormats::get<rhi::TextureFormat::D32_SFLOAT_S8_UINT>();
                    key.pipelineLayout = createRenderPassPipelineLayout(rendererContext, stage.layout.get());
                    stage.pipeline = backend.getPipelineCache().getOrCreateGraphicsPipeline(key);
                }
                auto& cache = storage.getViewCaches(data.viewId).stencil;
                const auto* vbuffer = context.getTexture(data.vbuffer);
                const auto* visible = context.getBuffer(data.visibleMeshlets);
                const auto* instances = &data.manager->getInstanceTableBuffer();
                if (cache.needUpdate(vbuffer, visible, instances))
                    cache.update(backend, *stage.layout, [&](rhi::BindGroup& group)
                    {
                        PassBindGroupWriter writer(generated::kVirtualGeometryStencil_Bindings);
                        writer.setTexture("VBuffer", vbuffer);
                        writer.setBuffer("VisibleMeshlets", visible);
                        writer.setBuffer("VGInstances", instances);
                        writer.apply(group);
                    });
                auto& cmd = context.getCommandList();
                setViewportAndScissor(cmd, data.viewport);
                cmd.bindPipeline(stage.pipeline.get());
                cmd.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                for (uint32_t target = 1; ; --target)
                {
                    cmd.setStencilReference(target ? 0u : kNoReceiveDecalStencilBit);
                    cmd.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(target));
                    cmd.draw(3, 1, 0, 0);
                    if (target == 0) break;
                }
            });
    }

    void VirtualGeometryRasterPass::addDebugVisualizeToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        const SceneView& view
    )
    {
        const SceneVisualizeMode visualizeMode = scene.getSceneVisualizeMode();
        const VirtualGeometryManager* manager = scene.getVirtualGeometryManager();
        if (!isDebugVisualizeMode(visualizeMode) || !manager)
            return;

        const uint32_t viewId = view.getViewId();
        if (!renderGraph.getBlackboard().get<rg::TextureHandle>("VGVBuffer"_hs(viewId)).isValid())
            return;

        renderGraph.addGraphicsPass<VirtualGeometryDebugData>(
            "VirtualGeometryDebugVisualize"_hs,
            [&](rg::RenderGraph::Builder& builder, VirtualGeometryDebugData& data)
            {
                data.viewId = viewId;
                data.viewport = view.getViewport();
                data.manager = manager;
                data.mode = visualizeMode == SceneVisualizeMode::VirtualGeometryMeshlet ? 0u
                    : visualizeMode == SceneVisualizeMode::VirtualGeometryTriangle ? 1u
                    : 2u;

                rg::Blackboard& blackboard = builder.getBlackboard();
                const rg::TextureHandle sceneColor = blackboard.get<rg::TextureHandle>("SceneColor"_hs(viewId));
                data.sceneColor = builder.addColorAttachment(sceneColor, rhi::AttachmentLoadOp::Load);
                blackboard.put("SceneColor"_hs(viewId), data.sceneColor);

                data.vbuffer = builder.sample(blackboard.get<rg::TextureHandle>("VGVBuffer"_hs(viewId)));
                data.visibleMeshlets = builder.accessBuffer(
                    blackboard.get<rg::BufferHandle>("VGVisibleMeshlets"_hs(viewId)),
                    rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
            },
            [&rendererContext](rg::ExecuteContext& context, VirtualGeometryDebugData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryRasterPass, VirtualGeometryStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& stage = storage.debug;

                if (!stage.shader)
                {
                    stage.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(), "VirtualGeometryDebugVisualize",
                        makeVertexFragmentBytecode(
                            renderBackend.getRHIBackend(),
                            GET_PASS_SHADER_BYTECODE(VirtualGeometryDebugVisualize, Vertex),
                            GET_PASS_SHADER_BYTECODE(VirtualGeometryDebugVisualize, Fragment)));
                    stage.layout = createPassBindGroupLayout(renderBackend, generated::kVirtualGeometryDebugVisualize_Bindings);

                    auto* pipelineLayout = createRenderPassPipelineLayout(rendererContext, stage.layout.get());
                    auto pipelineState = createFullscreenPipelineState();
                    pipelineState.cullMode = static_cast<uint32_t>(rhi::CullMode::None);
                    pipelineState.depthCompareOp = static_cast<uint32_t>(rhi::CompareOp::Always);
                    pipelineState.shader = stage.shader->getVariant();
                    pipelineState.attachmentFormats = AttachmentFormats::get<
                        rhi::TextureFormat::Undefined,
                        rhi::TextureFormat::RGBA16_SFLOAT
                    >();

                    PipelineCache::GraphicsKey pipelineKey;
                    pipelineKey.pipelineState = pipelineState;
                    pipelineKey.pipelineLayout = pipelineLayout;
                    stage.pipeline = renderBackend.getPipelineCache().getOrCreateGraphicsPipeline(pipelineKey);
                }

                auto& cache = storage.getViewCaches(data.viewId).debug;
                const rhi::TextureView* vbuffer = context.getTexture(data.vbuffer);
                const rhi::Buffer* visibleMeshlets = context.getBuffer(data.visibleMeshlets);
                const rhi::Buffer* pagePool = &data.manager->getPagePoolBuffer();
                const rhi::Buffer* pageTable = &data.manager->getPageTableBuffer();
                if (cache.needUpdate(vbuffer, visibleMeshlets, pagePool, pageTable))
                {
                    cache.update(renderBackend, *stage.layout, [&](rhi::BindGroup& bindGroup)
                    {
                        PassBindGroupWriter writer(generated::kVirtualGeometryDebugVisualize_Bindings);
                        writer.setTexture("VBuffer", vbuffer);
                        writer.setBuffer("VisibleMeshlets", visibleMeshlets);
                        writer.setBuffer("PagePool", pagePool);
                        writer.setBuffer("PageTable", pageTable);
                        writer.apply(bindGroup);
                    });
                }

                auto& cmdList = context.getCommandList();
                setViewportAndScissor(cmdList, data.viewport);
                cmdList.bindPipeline(stage.pipeline.get());
                cmdList.setBindGroup(2, rhi::PipelineBindPoint::Graphics, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                const DebugPushConstants constants{ data.mode };
                cmdList.setImmediateData(&stage.pipeline->getLayout(), 0, asBytes(constants));
                cmdList.draw(3, 1, 0, 0);
            });
    }

    void VirtualGeometryRasterPass::addStreamingReadbackToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene
    )
    {
        VirtualGeometryManager* manager = scene.getVirtualGeometryManager();
        if (!manager || !manager->getStreamingRequestBuffer())
            return;

        const HString streamingRequestsKey = "VGStreamingRequests"_hs(scene.getSceneId());
        const rg::BufferHandle streamingRequestsHandle = renderGraph.getBlackboard().get<rg::BufferHandle>(streamingRequestsKey);
        if (!streamingRequestsHandle.isValid())
            return;

        struct StreamingReadbackData
        {
            VirtualGeometryManager* manager;
            rg::BufferHandle streamingRequests;
            rg::BufferHandle readback;
            TRefCountPtr<rhi::Buffer> readbackBuffer;
        };

        TRefCountPtr<rhi::Buffer> readbackBuffer = manager->acquireStreamingReadbackBuffer();
        if (!readbackBuffer)
            return;

        const HString readbackKey = "VGStreamingReadback"_hs(readbackBuffer->getUniqueId());
        renderGraph.addTransferPass<StreamingReadbackData>(
            "VGStreamingReadback"_hs(scene.getSceneId()),
            [&](rg::RenderGraph::Builder& builder, StreamingReadbackData& data)
            {
                builder.markSideEffect();
                data.manager = manager;
                data.readbackBuffer = readbackBuffer;
                data.streamingRequests = builder.accessBuffer(
                    streamingRequestsHandle, rhi::BufferUsage::Transfer_Src, rg::AccessType::Read_Only);
                auto readbackHandle = renderGraph.importBuffer(readbackKey, readbackBuffer.get());
                data.readback = builder.accessBuffer(readbackHandle, rhi::BufferUsage::Transfer_Dst, rg::AccessType::Write_Only);
            },
            [&rendererContext](rg::ExecuteContext& context, StreamingReadbackData& data)
            {
                rhi::Buffer* src = context.getBuffer(data.streamingRequests);
                rhi::Buffer* dst = context.getBuffer(data.readback);
                auto& cmdList = context.getCommandList();

                rhi::BufferCopyRegion copyRegion;
                copyRegion.srcOffset = 0;
                copyRegion.dstOffset = 0;
                copyRegion.size = kVGStreamingRequestBufferSize;
                cmdList.copyBuffer(src, dst, { &copyRegion, 1 });

                std::weak_ptr<bool> alive = data.manager->getAliveGuard();
                rendererContext.getRenderBackend().getDeferredTaskQueue().push(
                    [manager = data.manager, alive, readback = std::move(data.readbackBuffer)]() mutable
                    {
                        if (alive.expired())
                            return;
                        const void* mapped = readback->map();
                        if (!mapped)
                            return;

                        uint32_t rawCount = 0;
                        std::memcpy(&rawCount, mapped, sizeof(uint32_t));
                        const uint32_t count = std::min(rawCount, kMaxVGStreamingRequests);
                        if (count > 0)
                        {
                            const auto* requests = reinterpret_cast<const VirtualGeometryStreamingRequest*>(
                                static_cast<const uint8_t*>(mapped) + sizeof(uint32_t));
                            manager->enqueueCompletedStreamingRequests({ requests, count });
                        }
                        readback->unmap();
                    },
                    kMaxFramesInFlight
                );
            }
        );
    }
}
