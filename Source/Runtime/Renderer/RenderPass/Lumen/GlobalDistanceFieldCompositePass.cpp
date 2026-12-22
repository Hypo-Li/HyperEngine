#include <Renderer/RenderPass/Lumen/GlobalDistanceFieldCompositePass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>

#include <RenderBase/RenderBaseDefines.h>
#include <RenderBase/GpuResource/DistanceFieldBrickAtlas.h>
#include <Renderer/Proxy/CameraProxy.h>
#include <Renderer/Lumen/GlobalDistanceField.h>
#include <Renderer/Lumen/LumenScene.h>

#include <Core/Common/LogSystem.h>

#include <GlobalDistanceFieldUpdateReset.generated.h>
#include <GlobalDistanceFieldFreeListInit.generated.h>
#include <GlobalDistanceFieldFreeListReturn.generated.h>
#include <GlobalDistanceFieldCullInstances.generated.h>
#include <GlobalDistanceFieldBuildTiles.generated.h>
#include <GlobalDistanceFieldCullGrid.generated.h>
#include <GlobalDistanceFieldAllocate.generated.h>
#include <GlobalDistanceFieldComposite.generated.h>

#include <array>
#include <vector>

namespace hyp
{
    namespace
    {
        // 偏移跟 GlobalDistanceFieldState.slang 里的 kGlobalDistanceFieldControl* 必须保持一致
        constexpr uint32_t kControlWordCount = 16;
        constexpr uint32_t kControlCullTileArgsOffset = 6 * sizeof(uint32_t);
        constexpr uint32_t kControlCellTileArgsOffset = 9 * sizeof(uint32_t);
        constexpr uint32_t kControlComposeArgsOffset = 12 * sizeof(uint32_t);

        constexpr uint32_t kThreadsPerGroup = 64;
        constexpr uint32_t kResetModeCounters = 0;
        constexpr uint32_t kResetModeCountersAndState = 1;
        constexpr uint32_t kResetModeInitTables = 2;

        struct ResetPushConstants
        {
            uint32_t mode;
        };

        struct FreeListInitPushConstants
        {
            uint32_t capacity;
        };

        struct FreeListReturnPushConstants
        {
            uint32_t freeReturnCapacity;
        };

        struct CullInstancesPushConstants
        {
            uint32_t isDynamicLayer;
            uint32_t instanceCapacity;
            uint32_t instanceCount;
        };

        struct BuildTilesPushConstants
        {
            uint32_t layer;
        };

        struct CullGridPushConstants
        {
            uint32_t instanceCapacity;
            uint32_t objectArrayCapacity;
        };

        struct AllocatePushConstants
        {
            uint32_t isDynamicLayer;
            uint32_t freeReturnCapacity;
            int32_t sourceAtlasBrickGridExtent;
        };

        struct ComposePushConstants
        {
            int32_t sourceAtlasBrickGridExtent;
            int32_t outputAtlasBrickGridExtent;
            uint32_t isDynamicLayer;
        };

        struct GlobalDistanceFieldStage
        {
            std::shared_ptr<PassShader> shader;
            TRefCountPtr<rhi::BindGroupLayout> layout;
            TRefCountPtr<rhi::Pipeline> pipeline;
        };

        struct GlobalDistanceFieldBindGroupCaches
        {
            BindGroupCache<2> reset;
            BindGroupCache<2> freeListInit;
            BindGroupCache<4> freeListReturn;
            BindGroupCache<5> cullInstances;
            BindGroupCache<4> buildTiles;
            BindGroupCache<8> cullGrid;
            BindGroupCache<13> allocate;
            BindGroupCache<10> compose;
        };

        struct GlobalDistanceFieldUpdateStorage
        {
            GlobalDistanceFieldStage reset;
            GlobalDistanceFieldStage freeListInit;
            GlobalDistanceFieldStage freeListReturn;
            GlobalDistanceFieldStage cullInstances;
            GlobalDistanceFieldStage buildTiles;
            GlobalDistanceFieldStage cullGrid;
            GlobalDistanceFieldStage allocate;
            GlobalDistanceFieldStage compose;

            std::vector<std::array<GlobalDistanceFieldBindGroupCaches, GlobalDistanceField::Layer_Count>> perView;
        };

        struct GlobalDistanceFieldUpdateData
        {
            uint32_t viewId = 0;
            uint32_t layer = 0;
            const rhi::BindGroup* drawBindGroup = nullptr;

            rg::BufferHandle gdfState;
            rg::BufferHandle control;
            rg::BufferHandle objectList;
            rg::BufferHandle cellTiles;
            rg::BufferHandle cullTiles;
            rg::BufferHandle cullGridHeader;
            rg::BufferHandle cullGridObjects;
            rg::BufferHandle freeReturnList;
            rg::BufferHandle composeTiles;
            rg::BufferHandle freeList;
            rg::BufferHandle freeListAllocator;
            rg::BufferHandle meshShapeData;
            rg::BufferHandle meshInstanceData;
            rg::BufferHandle objectGrid;
            rg::TextureHandle sourceAtlas;
            rg::TextureHandle outputAtlas;

            std::vector<uint32_t> requestWords;
            uint32_t dispatchGroupCount = 1;
        };

        struct GlobalDistanceFieldPreparePassData
        {
        };

        void ensureStage(
            GlobalDistanceFieldStage& stage,
            RendererContext& rendererContext,
            const char* name,
            std::span<const uint32_t> spirv,
            std::string_view wgsl,
            std::span<const rhi::PassShaderBindingDesc> bindings,
            const rhi::BindGroupLayout* drawLayout)
        {
            if (stage.pipeline)
                return;

            RenderBackend& renderBackend = rendererContext.getRenderBackend();
            stage.shader = std::make_shared<PassShader>(
                renderBackend.getDevice(),
                name,
                makeComputeBytecode(renderBackend.getRHIBackend(), spirv, wgsl));
            stage.layout = createPassBindGroupLayout(renderBackend, bindings);
            stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout, drawLayout);
        }

        template <typename PushConstants>
        void bindStage(
            rhi::CommandList& cmdList,
            GlobalDistanceFieldStage& stage,
            rhi::BindGroup* passBindGroup,
            const rhi::BindGroup* drawBindGroup,
            const PushConstants& constants)
        {
            cmdList.bindPipeline(stage.pipeline.get());
            cmdList.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), passBindGroup, {});
            if (drawBindGroup)
                cmdList.setBindGroup(3, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), drawBindGroup, {});
            cmdList.setImmediateData(
                &stage.pipeline->getLayout(),
                0,
                std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&constants), sizeof(constants)));
        }

        GlobalDistanceFieldUpdateStorage& getStorage(RendererContext& rendererContext)
        {
            return rendererContext.getPassStorage().getOrCreate<GlobalDistanceFieldCompositePass, GlobalDistanceFieldUpdateStorage>();
        }

        std::array<GlobalDistanceFieldBindGroupCaches, GlobalDistanceField::Layer_Count>& getCaches(GlobalDistanceFieldUpdateStorage& storage, uint32_t viewId)
        {
            if (storage.perView.size() <= viewId)
                storage.perView.resize(viewId + 1);
            return storage.perView[viewId];
        }

        uint32_t groupCount(uint32_t threadCount)
        {
            return (threadCount + kThreadsPerGroup - 1) / kThreadsPerGroup;
        }
    }

    void GlobalDistanceFieldCompositePass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene,
        const CameraProxy& cameraProxy)
    {
        LumenScene* lumenScene = scene.getLumenScene();
        if (!lumenScene)
            return;
        rg::ScopedDebugGroup debugGroup(renderGraph, "GlobalDistanceFieldComposite"_hs);

        RenderBackend& renderBackend = rendererContext.getRenderBackend();
        DistanceFieldBrickAtlas& sourceAtlasPool = renderBackend.getMeshDistanceFieldBrickAtlas();
        MeshShapeDataTable& objectTable = renderBackend.getMeshShapeDataTable();
        DistanceFieldBrickAtlas& outputAtlasPool = lumenScene->getGlobalDistanceFieldBrickAtlas();

        renderGraph.addTransferPass<GlobalDistanceFieldPreparePassData>(
            "GlobalDistanceFieldCompositePrepare"_hs,
            [](rg::RenderGraph::Builder& builder, GlobalDistanceFieldPreparePassData&)
            {
                builder.markSideEffect();
            },
            [&rendererContext, &outputAtlasPool](rg::ExecuteContext& context, GlobalDistanceFieldPreparePassData&)
            {
                auto& cmdList = context.getCommandList();
                rendererContext.getRenderBackend().getMeshDistanceFieldBrickAtlas().prepare(cmdList);
                rendererContext.getRenderBackend().getMeshShapeDataTable().prepare(cmdList);
                outputAtlasPool.prepare(cmdList);
            }
        );

        if (!sourceAtlasPool.isInitialized() || sourceAtlasPool.hasPendingUploads() || objectTable.hasPendingUploads() || !outputAtlasPool.isInitialized())
            return;

        GlobalDistanceField& gdf = cameraProxy.getGlobalDistanceField();
        const int3 outputBrickGridExtent = outputAtlasPool.getBrickGridExtent();
        gdf.ensureBuffers(static_cast<uint32_t>(outputBrickGridExtent.x) * outputBrickGridExtent.y * outputBrickGridExtent.z);

        GlobalDistanceField::UpdatePlan plan = gdf.beginUpdate(cameraProxy.getWorldPosition());

        std::array<bool, GlobalDistanceField::Layer_Count> layerHasWork{};
        bool anyWork = false;
        for (uint32_t layer = 0; layer < GlobalDistanceField::Layer_Count; ++layer)
        {
            for (uint32_t cascadeIndex = 0; cascadeIndex < kGlobalDistanceFieldCascadeCount; ++cascadeIndex)
            {
                if (plan.requestWords[kGlobalDistanceFieldUpdateRequestCountOffset + layer * kGlobalDistanceFieldCascadeCount + cascadeIndex] != 0)
                    layerHasWork[layer] = true;
            }
            anyWork = anyWork || layerHasWork[layer];
        }
        if (!anyWork)
            return;

        const uint32_t viewId = cameraProxy.getViewId();
        const uint32_t brickCapacity = lumenScene->getGlobalDistanceFieldBrickCapacity();
        const uint32_t instanceCapacity = SceneProxy::getMeshInstanceCapacity();
        const uint32_t instanceCount = scene.getMeshInstanceCount();
        const uint32_t cullGridObjectCapacity =
            kGlobalDistanceFieldCullTilesPerCascade * kGlobalDistanceFieldCascadeCount * kGlobalDistanceFieldCullGridAverageObjectsPerTile;

        auto importTextureIfNeeded = [&](HString key, rhi::TextureView* view)
        {
            rg::Blackboard& blackboard = renderGraph.getBlackboard();
            rg::TextureHandle handle = blackboard.get<rg::TextureHandle>(key);
            if (!handle.isValid())
            {
                handle = renderGraph.importTexture(key, view, rhi::ResourceState::Shader_Sampled);
                blackboard.put(key, handle);
            }
            return handle;
        };
        auto importBufferIfNeeded = [&](HString key, rhi::Buffer* buffer)
        {
            rg::Blackboard& blackboard = renderGraph.getBlackboard();
            rg::BufferHandle handle = blackboard.get<rg::BufferHandle>(key);
            if (!handle.isValid())
            {
                handle = renderGraph.importBuffer(key, buffer);
                blackboard.put(key, handle);
            }
            return handle;
        };

        auto sourceAtlasHandle = importTextureIfNeeded("SparseBrickAtlas"_hs, &sourceAtlasPool.getAtlasTextureView());
        auto objectTableHandle = importBufferIfNeeded("MeshShapeDataTable"_hs, objectTable.getBuffer());
        HString gdfStateKey = "GlobalDistanceFieldIndirection"_hs(viewId);
        auto gdfStateHandle = importBufferIfNeeded(gdfStateKey, gdf.getIndirectionBuffer());
        HString meshInstanceDataKey = "SceneMeshInstanceData"_hs(scene.getSceneId());
        auto meshInstanceDataHandle = importBufferIfNeeded(meshInstanceDataKey, &scene.getMeshInstanceDataBuffer());
        HString objectGridKey = "GlobalDistanceFieldObjectGrid"_hs(viewId);
        rg::BufferHandle objectGridHandle = importBufferIfNeeded(objectGridKey, gdf.getObjectGridBuffer());
        HString outputAtlasKey = "GlobalDistanceFieldAtlas"_hs(viewId);
        rg::TextureHandle outputAtlasHandle = importTextureIfNeeded(outputAtlasKey, &outputAtlasPool.getAtlasTextureView());
        HString freeListKey = "GlobalDistanceFieldFreeList"_hs(scene.getSceneId());
        rg::BufferHandle freeListHandle = importBufferIfNeeded(freeListKey, lumenScene->getGlobalDistanceFieldFreeListBuffer());
        HString freeListAllocatorKey = "GlobalDistanceFieldFreeListAllocator"_hs(scene.getSceneId());
        rg::BufferHandle freeListAllocatorHandle = importBufferIfNeeded(freeListAllocatorKey, lumenScene->getGlobalDistanceFieldFreeListAllocatorBuffer());

        const int3 sourceBrickGridExtent = sourceAtlasPool.getBrickGridExtent();
        const rhi::BindGroup* drawBindGroup = &scene.getStaticMeshBindGroup();

        if (lumenScene->consumeGlobalDistanceFieldFreeListInit())
        {
            renderGraph.addComputePass<GlobalDistanceFieldUpdateData>(
                "GlobalDistanceFieldFreeListInit"_hs,
                [&](rg::RenderGraph::Builder& builder, GlobalDistanceFieldUpdateData& data)
                {
                    data.viewId = viewId;
                    data.freeList = builder.accessBuffer(freeListHandle, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    freeListHandle = data.freeList;
                    data.freeListAllocator = builder.accessBuffer(freeListAllocatorHandle, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    freeListAllocatorHandle = data.freeListAllocator;
                    data.dispatchGroupCount = groupCount(brickCapacity);
                },
                [&rendererContext, brickCapacity](rg::ExecuteContext& context, GlobalDistanceFieldUpdateData& data)
                {
                    auto& storage = getStorage(rendererContext);
                    ensureStage(storage.freeListInit, rendererContext, "GlobalDistanceFieldFreeListInit",
                        GET_PASS_SHADER_BYTECODE(GlobalDistanceFieldFreeListInit, Compute),
                        generated::kGlobalDistanceFieldFreeListInit_Bindings, nullptr);

                    auto& cache = getCaches(storage, data.viewId)[0].freeListInit;
                    rhi::Buffer* freeList = context.getBuffer(data.freeList);
                    rhi::Buffer* allocator = context.getBuffer(data.freeListAllocator);
                    if (cache.needUpdate(freeList, allocator))
                    {
                        cache.update(context.getRenderBackend(), *storage.freeListInit.layout, [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kGlobalDistanceFieldFreeListInit_Bindings);
                            writer.setBuffer("FreeList", freeList);
                            writer.setBuffer("FreeListAllocator", allocator);
                            writer.apply(bindGroup);
                        });
                    }

                    auto& cmdList = context.getCommandList();
                    bindStage(cmdList, storage.freeListInit, cache.getBindGroup(), nullptr, FreeListInitPushConstants{ brickCapacity });
                    cmdList.dispatch(data.dispatchGroupCount, 1, 1);
                }
            );
        }

        if (gdf.consumeTableInit())
        {
            renderGraph.addComputePass<GlobalDistanceFieldUpdateData>(
                "GlobalDistanceFieldInitTables"_hs,
                [&](rg::RenderGraph::Builder& builder, GlobalDistanceFieldUpdateData& data)
                {
                    data.viewId = viewId;
                    data.drawBindGroup = drawBindGroup;
                    data.gdfState = builder.accessBuffer(gdfStateHandle, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    gdfStateHandle = data.gdfState;
                    data.control = builder.createBuffer(
                        "GlobalDistanceFieldInitControl"_hs(viewId),
                        rhi::BufferDesc{ kControlWordCount * sizeof(uint32_t), rhi::BufferUsage::Storage });
                    data.control = builder.accessBuffer(data.control, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    data.dispatchGroupCount = groupCount(kGlobalDistanceFieldCascadeStateOffset);
                },
                [&rendererContext](rg::ExecuteContext& context, GlobalDistanceFieldUpdateData& data)
                {
                    auto& storage = getStorage(rendererContext);
                    ensureStage(storage.reset, rendererContext, "GlobalDistanceFieldUpdateReset",
                        GET_PASS_SHADER_BYTECODE(GlobalDistanceFieldUpdateReset, Compute),
                        generated::kGlobalDistanceFieldUpdateReset_Bindings, &rendererContext.getStaticMeshBindGroupLayout());

                    auto& cache = getCaches(storage, data.viewId)[0].reset;
                    rhi::Buffer* gdfState = context.getBuffer(data.gdfState);
                    rhi::Buffer* control = context.getBuffer(data.control);
                    if (cache.needUpdate(gdfState, control))
                    {
                        cache.update(context.getRenderBackend(), *storage.reset.layout, [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kGlobalDistanceFieldUpdateReset_Bindings);
                            writer.setBuffer("GdfState", gdfState);
                            writer.setBuffer("Control", control);
                            writer.apply(bindGroup);
                        });
                    }

                    auto& cmdList = context.getCommandList();
                    bindStage(cmdList, storage.reset, cache.getBindGroup(), data.drawBindGroup, ResetPushConstants{ kResetModeInitTables });
                    cmdList.dispatch(data.dispatchGroupCount, 1, 1);
                }
            );
        }

        bool stateUploaded = false;
        for (uint32_t layer = 0; layer < GlobalDistanceField::Layer_Count; ++layer)
        {
            if (!layerHasWork[layer])
                continue;

            const bool isDynamicLayer = layer == GlobalDistanceField::Layer_Dynamic;
            const uint32_t layerKey = viewId * GlobalDistanceField::Layer_Count + layer;

            rg::BufferHandle controlHandle;
            rg::BufferHandle objectListHandle;
            rg::BufferHandle cellTilesHandle;
            rg::BufferHandle cullTilesHandle;
            rg::BufferHandle cullGridHeaderHandle;
            rg::BufferHandle cullGridObjectsHandle;
            rg::BufferHandle freeReturnListHandle;
            rg::BufferHandle composeTilesHandle;

            renderGraph.addComputePass<GlobalDistanceFieldUpdateData>(
                "GlobalDistanceFieldReset"_hs,
                [&](rg::RenderGraph::Builder& builder, GlobalDistanceFieldUpdateData& data)
                {
                    data.viewId = viewId;
                    data.layer = layer;
                    data.drawBindGroup = drawBindGroup;
                    data.gdfState = builder.accessBuffer(gdfStateHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    gdfStateHandle = data.gdfState;

                    controlHandle = builder.createBuffer(
                        "GlobalDistanceFieldControl"_hs(layerKey),
                        rhi::BufferDesc{ kControlWordCount * sizeof(uint32_t), rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect });
                    data.control = builder.accessBuffer(controlHandle, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    controlHandle = data.control;

                    if (!stateUploaded)
                        data.requestWords = plan.requestWords;
                },
                [&rendererContext](rg::ExecuteContext& context, GlobalDistanceFieldUpdateData& data)
                {
                    auto& storage = getStorage(rendererContext);
                    ensureStage(storage.reset, rendererContext, "GlobalDistanceFieldUpdateReset",
                        GET_PASS_SHADER_BYTECODE(GlobalDistanceFieldUpdateReset, Compute),
                        generated::kGlobalDistanceFieldUpdateReset_Bindings, &rendererContext.getStaticMeshBindGroupLayout());

                    auto& cache = getCaches(storage, data.viewId)[data.layer].reset;
                    rhi::Buffer* gdfState = context.getBuffer(data.gdfState);
                    rhi::Buffer* control = context.getBuffer(data.control);
                    if (cache.needUpdate(gdfState, control))
                    {
                        cache.update(context.getRenderBackend(), *storage.reset.layout, [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kGlobalDistanceFieldUpdateReset_Bindings);
                            writer.setBuffer("GdfState", gdfState);
                            writer.setBuffer("Control", control);
                            writer.apply(bindGroup);
                        });
                    }

                    auto& cmdList = context.getCommandList();
                    uint32_t mode = kResetModeCounters;
                    if (!data.requestWords.empty())
                    {
                        if (!rendererContext.getIndicesBuffer().upload(cmdList, data.requestWords))
                            return;
                        mode = kResetModeCountersAndState;
                    }
                    bindStage(cmdList, storage.reset, cache.getBindGroup(), data.drawBindGroup, ResetPushConstants{ mode });
                    cmdList.dispatch(1, 1, 1);
                }
            );
            stateUploaded = true;

            renderGraph.addComputePass<GlobalDistanceFieldUpdateData>(
                "GlobalDistanceFieldCullInstances"_hs,
                [&](rg::RenderGraph::Builder& builder, GlobalDistanceFieldUpdateData& data)
                {
                    data.viewId = viewId;
                    data.layer = layer;
                    data.drawBindGroup = drawBindGroup;
                    data.gdfState = builder.accessBuffer(gdfStateHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.meshShapeData = builder.accessBuffer(objectTableHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.meshInstanceData = builder.accessBuffer(meshInstanceDataHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.control = builder.accessBuffer(controlHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    controlHandle = data.control;

                    objectListHandle = builder.createBuffer(
                        "GlobalDistanceFieldObjectList"_hs(layerKey),
                        rhi::BufferDesc{ kGlobalDistanceFieldCascadeCount * instanceCapacity * sizeof(uint32_t), rhi::BufferUsage::Storage });
                    data.objectList = builder.accessBuffer(objectListHandle, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    objectListHandle = data.objectList;
                    data.dispatchGroupCount = groupCount(instanceCapacity);
                },
                [&rendererContext, isDynamicLayer, instanceCapacity, instanceCount](rg::ExecuteContext& context, GlobalDistanceFieldUpdateData& data)
                {
                    auto& storage = getStorage(rendererContext);
                    ensureStage(storage.cullInstances, rendererContext, "GlobalDistanceFieldCullInstances",
                        GET_PASS_SHADER_BYTECODE(GlobalDistanceFieldCullInstances, Compute),
                        generated::kGlobalDistanceFieldCullInstances_Bindings, &rendererContext.getStaticMeshBindGroupLayout());

                    auto& cache = getCaches(storage, data.viewId)[data.layer].cullInstances;
                    rhi::Buffer* gdfState = context.getBuffer(data.gdfState);
                    rhi::Buffer* meshShapeData = context.getBuffer(data.meshShapeData);
                    rhi::Buffer* meshInstanceData = context.getBuffer(data.meshInstanceData);
                    rhi::Buffer* control = context.getBuffer(data.control);
                    rhi::Buffer* objectList = context.getBuffer(data.objectList);
                    if (cache.needUpdate(gdfState, meshShapeData, meshInstanceData, control, objectList))
                    {
                        cache.update(context.getRenderBackend(), *storage.cullInstances.layout, [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kGlobalDistanceFieldCullInstances_Bindings);
                            writer.setBuffer("GdfState", gdfState);
                            writer.setBuffer("MeshShapeData", meshShapeData);
                            writer.setBuffer("MeshInstanceDataBuffer", meshInstanceData);
                            writer.setBuffer("Control", control);
                            writer.setBuffer("ObjectList", objectList);
                            writer.apply(bindGroup);
                        });
                    }

                    auto& cmdList = context.getCommandList();
                    bindStage(cmdList, storage.cullInstances, cache.getBindGroup(), data.drawBindGroup,
                        CullInstancesPushConstants{ isDynamicLayer ? 1u : 0u, instanceCapacity, instanceCount });
                    cmdList.dispatch(data.dispatchGroupCount, 1, 1);
                }
            );

            renderGraph.addComputePass<GlobalDistanceFieldUpdateData>(
                "GlobalDistanceFieldBuildTiles"_hs,
                [&](rg::RenderGraph::Builder& builder, GlobalDistanceFieldUpdateData& data)
                {
                    data.viewId = viewId;
                    data.layer = layer;
                    data.drawBindGroup = drawBindGroup;
                    data.gdfState = builder.accessBuffer(gdfStateHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.control = builder.accessBuffer(controlHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    controlHandle = data.control;

                    cellTilesHandle = builder.createBuffer(
                        "GlobalDistanceFieldCellTiles"_hs(layerKey),
                        rhi::BufferDesc{ kGlobalDistanceFieldCascadeCount * kGlobalDistanceFieldCellsPerCascade * sizeof(uint32_t), rhi::BufferUsage::Storage });
                    data.cellTiles = builder.accessBuffer(cellTilesHandle, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    cellTilesHandle = data.cellTiles;

                    cullTilesHandle = builder.createBuffer(
                        "GlobalDistanceFieldCullTiles"_hs(layerKey),
                        rhi::BufferDesc{ kGlobalDistanceFieldCascadeCount * kGlobalDistanceFieldCullTilesPerCascade * sizeof(uint32_t), rhi::BufferUsage::Storage });
                    data.cullTiles = builder.accessBuffer(cullTilesHandle, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    cullTilesHandle = data.cullTiles;
                },
                [&rendererContext](rg::ExecuteContext& context, GlobalDistanceFieldUpdateData& data)
                {
                    auto& storage = getStorage(rendererContext);
                    ensureStage(storage.buildTiles, rendererContext, "GlobalDistanceFieldBuildTiles",
                        GET_PASS_SHADER_BYTECODE(GlobalDistanceFieldBuildTiles, Compute),
                        generated::kGlobalDistanceFieldBuildTiles_Bindings, &rendererContext.getStaticMeshBindGroupLayout());

                    auto& cache = getCaches(storage, data.viewId)[data.layer].buildTiles;
                    rhi::Buffer* gdfState = context.getBuffer(data.gdfState);
                    rhi::Buffer* control = context.getBuffer(data.control);
                    rhi::Buffer* cellTiles = context.getBuffer(data.cellTiles);
                    rhi::Buffer* cullTiles = context.getBuffer(data.cullTiles);
                    if (cache.needUpdate(gdfState, control, cellTiles, cullTiles))
                    {
                        cache.update(context.getRenderBackend(), *storage.buildTiles.layout, [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kGlobalDistanceFieldBuildTiles_Bindings);
                            writer.setBuffer("GdfState", gdfState);
                            writer.setBuffer("Control", control);
                            writer.setBuffer("CellTiles", cellTiles);
                            writer.setBuffer("CullTiles", cullTiles);
                            writer.apply(bindGroup);
                        });
                    }

                    auto& cmdList = context.getCommandList();
                    bindStage(cmdList, storage.buildTiles, cache.getBindGroup(), data.drawBindGroup, BuildTilesPushConstants{ data.layer });
                    cmdList.dispatch(kGlobalDistanceFieldCullGridResolution, kGlobalDistanceFieldCullGridResolution,
                        kGlobalDistanceFieldCullGridResolution * kGlobalDistanceFieldCascadeCount);
                }
            );

            renderGraph.addComputePass<GlobalDistanceFieldUpdateData>(
                "GlobalDistanceFieldCullGrid"_hs,
                [&](rg::RenderGraph::Builder& builder, GlobalDistanceFieldUpdateData& data)
                {
                    data.viewId = viewId;
                    data.layer = layer;
                    data.drawBindGroup = drawBindGroup;
                    data.gdfState = builder.accessBuffer(gdfStateHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.meshShapeData = builder.accessBuffer(objectTableHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.meshInstanceData = builder.accessBuffer(meshInstanceDataHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.control = builder.accessBuffer(controlHandle, rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect, rg::AccessType::Read_Write);
                    controlHandle = data.control;
                    data.objectList = builder.accessBuffer(objectListHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.cullTiles = builder.accessBuffer(cullTilesHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);

                    cullGridHeaderHandle = builder.createBuffer(
                        "GlobalDistanceFieldCullGridHeader"_hs(layerKey),
                        rhi::BufferDesc{ kGlobalDistanceFieldCascadeCount * kGlobalDistanceFieldCullTilesPerCascade * 2 * sizeof(uint32_t), rhi::BufferUsage::Storage });
                    data.cullGridHeader = builder.accessBuffer(cullGridHeaderHandle, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    cullGridHeaderHandle = data.cullGridHeader;

                    cullGridObjectsHandle = builder.createBuffer(
                        "GlobalDistanceFieldCullGridObjects"_hs(layerKey),
                        rhi::BufferDesc{ cullGridObjectCapacity * sizeof(uint32_t), rhi::BufferUsage::Storage });
                    data.cullGridObjects = builder.accessBuffer(cullGridObjectsHandle, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    cullGridObjectsHandle = data.cullGridObjects;
                },
                [&rendererContext, instanceCapacity, cullGridObjectCapacity](rg::ExecuteContext& context, GlobalDistanceFieldUpdateData& data)
                {
                    auto& storage = getStorage(rendererContext);
                    ensureStage(storage.cullGrid, rendererContext, "GlobalDistanceFieldCullGrid",
                        GET_PASS_SHADER_BYTECODE(GlobalDistanceFieldCullGrid, Compute),
                        generated::kGlobalDistanceFieldCullGrid_Bindings, &rendererContext.getStaticMeshBindGroupLayout());

                    auto& cache = getCaches(storage, data.viewId)[data.layer].cullGrid;
                    rhi::Buffer* gdfState = context.getBuffer(data.gdfState);
                    rhi::Buffer* meshShapeData = context.getBuffer(data.meshShapeData);
                    rhi::Buffer* meshInstanceData = context.getBuffer(data.meshInstanceData);
                    rhi::Buffer* control = context.getBuffer(data.control);
                    rhi::Buffer* objectList = context.getBuffer(data.objectList);
                    rhi::Buffer* cullTiles = context.getBuffer(data.cullTiles);
                    rhi::Buffer* cullGridHeader = context.getBuffer(data.cullGridHeader);
                    rhi::Buffer* cullGridObjects = context.getBuffer(data.cullGridObjects);
                    if (cache.needUpdate(gdfState, meshShapeData, meshInstanceData, control, objectList, cullTiles, cullGridHeader, cullGridObjects))
                    {
                        cache.update(context.getRenderBackend(), *storage.cullGrid.layout, [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kGlobalDistanceFieldCullGrid_Bindings);
                            writer.setBuffer("GdfState", gdfState);
                            writer.setBuffer("MeshShapeData", meshShapeData);
                            writer.setBuffer("MeshInstanceDataBuffer", meshInstanceData);
                            writer.setBuffer("Control", control);
                            writer.setBuffer("ObjectList", objectList);
                            writer.setBuffer("CullTiles", cullTiles);
                            writer.setBuffer("CullGridHeader", cullGridHeader);
                            writer.setBuffer("CullGridObjects", cullGridObjects);
                            writer.apply(bindGroup);
                        });
                    }

                    auto& cmdList = context.getCommandList();
                    bindStage(cmdList, storage.cullGrid, cache.getBindGroup(), data.drawBindGroup,
                        CullGridPushConstants{ instanceCapacity, cullGridObjectCapacity });
                    cmdList.dispatchIndirect(control, kControlCullTileArgsOffset);
                }
            );

            renderGraph.addComputePass<GlobalDistanceFieldUpdateData>(
                "GlobalDistanceFieldAllocate"_hs,
                [&](rg::RenderGraph::Builder& builder, GlobalDistanceFieldUpdateData& data)
                {
                    data.viewId = viewId;
                    data.layer = layer;
                    data.drawBindGroup = drawBindGroup;
                    data.gdfState = builder.accessBuffer(gdfStateHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    gdfStateHandle = data.gdfState;
                    data.meshShapeData = builder.accessBuffer(objectTableHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.meshInstanceData = builder.accessBuffer(meshInstanceDataHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.sourceAtlas = builder.sample(sourceAtlasHandle);
                    data.control = builder.accessBuffer(controlHandle, rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect, rg::AccessType::Read_Write);
                    controlHandle = data.control;
                    data.cellTiles = builder.accessBuffer(cellTilesHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.cullGridHeader = builder.accessBuffer(cullGridHeaderHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.cullGridObjects = builder.accessBuffer(cullGridObjectsHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.freeList = builder.accessBuffer(freeListHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    freeListHandle = data.freeList;
                    data.freeListAllocator = builder.accessBuffer(freeListAllocatorHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    freeListAllocatorHandle = data.freeListAllocator;

                    freeReturnListHandle = builder.createBuffer(
                        "GlobalDistanceFieldFreeReturnList"_hs(layerKey),
                        rhi::BufferDesc{ brickCapacity * sizeof(uint32_t), rhi::BufferUsage::Storage });
                    data.freeReturnList = builder.accessBuffer(freeReturnListHandle, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    freeReturnListHandle = data.freeReturnList;

                    composeTilesHandle = builder.createBuffer(
                        "GlobalDistanceFieldComposeTiles"_hs(layerKey),
                        rhi::BufferDesc{ kGlobalDistanceFieldCascadeCount * kGlobalDistanceFieldCellsPerCascade * sizeof(uint32_t), rhi::BufferUsage::Storage });
                    data.composeTiles = builder.accessBuffer(composeTilesHandle, rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                    composeTilesHandle = data.composeTiles;
                },
                [&rendererContext, isDynamicLayer, brickCapacity, sourceExtent = sourceBrickGridExtent.x](rg::ExecuteContext& context, GlobalDistanceFieldUpdateData& data)
                {
                    auto& storage = getStorage(rendererContext);
                    auto& renderBackend = context.getRenderBackend();
                    ensureStage(storage.allocate, rendererContext, "GlobalDistanceFieldAllocate",
                        GET_PASS_SHADER_BYTECODE(GlobalDistanceFieldAllocate, Compute),
                        generated::kGlobalDistanceFieldAllocate_Bindings, &rendererContext.getStaticMeshBindGroupLayout());

                    auto& cache = getCaches(storage, data.viewId)[data.layer].allocate;
                    rhi::Buffer* gdfState = context.getBuffer(data.gdfState);
                    rhi::Buffer* meshShapeData = context.getBuffer(data.meshShapeData);
                    rhi::Buffer* meshInstanceData = context.getBuffer(data.meshInstanceData);
                    const rhi::TextureView* sourceAtlas = context.getTexture(data.sourceAtlas);
                    rhi::Sampler* linearSampler = renderBackend.getSamplerCache().getLinearClampNoMip();
                    rhi::Buffer* control = context.getBuffer(data.control);
                    rhi::Buffer* cellTiles = context.getBuffer(data.cellTiles);
                    rhi::Buffer* cullGridHeader = context.getBuffer(data.cullGridHeader);
                    rhi::Buffer* cullGridObjects = context.getBuffer(data.cullGridObjects);
                    rhi::Buffer* freeList = context.getBuffer(data.freeList);
                    rhi::Buffer* freeListAllocator = context.getBuffer(data.freeListAllocator);
                    rhi::Buffer* freeReturnList = context.getBuffer(data.freeReturnList);
                    rhi::Buffer* composeTiles = context.getBuffer(data.composeTiles);
                    if (cache.needUpdate(gdfState, meshShapeData, meshInstanceData, sourceAtlas, linearSampler, control, cellTiles,
                        cullGridHeader, cullGridObjects, freeList, freeListAllocator, freeReturnList, composeTiles))
                    {
                        cache.update(renderBackend, *storage.allocate.layout, [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kGlobalDistanceFieldAllocate_Bindings);
                            writer.setBuffer("GdfState", gdfState);
                            writer.setBuffer("MeshShapeData", meshShapeData);
                            writer.setBuffer("MeshInstanceDataBuffer", meshInstanceData);
                            writer.setTexture("SourceBrickAtlas", sourceAtlas);
                            writer.setSampler("LinearSampler", linearSampler);
                            writer.setBuffer("Control", control);
                            writer.setBuffer("CellTiles", cellTiles);
                            writer.setBuffer("CullGridHeader", cullGridHeader);
                            writer.setBuffer("CullGridObjects", cullGridObjects);
                            writer.setBuffer("FreeList", freeList);
                            writer.setBuffer("FreeListAllocator", freeListAllocator);
                            writer.setBuffer("FreeReturnList", freeReturnList);
                            writer.setBuffer("ComposeTiles", composeTiles);
                            writer.apply(bindGroup);
                        });
                    }

                    auto& cmdList = context.getCommandList();
                    bindStage(cmdList, storage.allocate, cache.getBindGroup(), data.drawBindGroup,
                        AllocatePushConstants{ isDynamicLayer ? 1u : 0u, brickCapacity, sourceExtent });
                    cmdList.dispatchIndirect(control, kControlCellTileArgsOffset);
                }
            );

            renderGraph.addComputePass<GlobalDistanceFieldUpdateData>(
                "GlobalDistanceFieldFreeListReturn"_hs,
                [&](rg::RenderGraph::Builder& builder, GlobalDistanceFieldUpdateData& data)
                {
                    data.viewId = viewId;
                    data.layer = layer;
                    data.freeList = builder.accessBuffer(freeListHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    freeListHandle = data.freeList;
                    data.freeListAllocator = builder.accessBuffer(freeListAllocatorHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    freeListAllocatorHandle = data.freeListAllocator;
                    data.freeReturnList = builder.accessBuffer(freeReturnListHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.control = builder.accessBuffer(controlHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.dispatchGroupCount = groupCount(brickCapacity);
                },
                [&rendererContext, brickCapacity](rg::ExecuteContext& context, GlobalDistanceFieldUpdateData& data)
                {
                    auto& storage = getStorage(rendererContext);
                    ensureStage(storage.freeListReturn, rendererContext, "GlobalDistanceFieldFreeListReturn",
                        GET_PASS_SHADER_BYTECODE(GlobalDistanceFieldFreeListReturn, Compute),
                        generated::kGlobalDistanceFieldFreeListReturn_Bindings, nullptr);

                    auto& cache = getCaches(storage, data.viewId)[data.layer].freeListReturn;
                    rhi::Buffer* freeList = context.getBuffer(data.freeList);
                    rhi::Buffer* freeListAllocator = context.getBuffer(data.freeListAllocator);
                    rhi::Buffer* freeReturnList = context.getBuffer(data.freeReturnList);
                    rhi::Buffer* control = context.getBuffer(data.control);
                    if (cache.needUpdate(freeList, freeListAllocator, freeReturnList, control))
                    {
                        cache.update(context.getRenderBackend(), *storage.freeListReturn.layout, [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kGlobalDistanceFieldFreeListReturn_Bindings);
                            writer.setBuffer("FreeList", freeList);
                            writer.setBuffer("FreeListAllocator", freeListAllocator);
                            writer.setBuffer("FreeReturnList", freeReturnList);
                            writer.setBuffer("Control", control);
                            writer.apply(bindGroup);
                        });
                    }

                    auto& cmdList = context.getCommandList();
                    bindStage(cmdList, storage.freeListReturn, cache.getBindGroup(), nullptr, FreeListReturnPushConstants{ brickCapacity });
                    cmdList.dispatch(data.dispatchGroupCount, 1, 1);
                }
            );

            renderGraph.addComputePass<GlobalDistanceFieldUpdateData>(
                "GlobalDistanceFieldCompose"_hs,
                [&](rg::RenderGraph::Builder& builder, GlobalDistanceFieldUpdateData& data)
                {
                    data.viewId = viewId;
                    data.layer = layer;
                    data.drawBindGroup = drawBindGroup;
                    data.gdfState = builder.accessBuffer(gdfStateHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.meshShapeData = builder.accessBuffer(objectTableHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.meshInstanceData = builder.accessBuffer(meshInstanceDataHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.sourceAtlas = builder.sample(sourceAtlasHandle);
                    data.outputAtlas = builder.storage(outputAtlasHandle, rg::AccessType::Read_Write);
                    outputAtlasHandle = data.outputAtlas;
                    data.objectGrid = builder.accessBuffer(objectGridHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Write);
                    objectGridHandle = data.objectGrid;
                    data.composeTiles = builder.accessBuffer(composeTilesHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.cullGridHeader = builder.accessBuffer(cullGridHeaderHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.cullGridObjects = builder.accessBuffer(cullGridObjectsHandle, rhi::BufferUsage::Storage, rg::AccessType::Read_Only);
                    data.control = builder.accessBuffer(controlHandle, rhi::BufferUsage::Indirect, rg::AccessType::Read_Only);
                },
                [&rendererContext, isDynamicLayer, sourceExtent = sourceBrickGridExtent.x, outputExtent = outputBrickGridExtent.x](rg::ExecuteContext& context, GlobalDistanceFieldUpdateData& data)
                {
                    auto& storage = getStorage(rendererContext);
                    auto& renderBackend = context.getRenderBackend();
                    ensureStage(storage.compose, rendererContext, "GlobalDistanceFieldComposite",
                        GET_PASS_SHADER_BYTECODE(GlobalDistanceFieldComposite, Compute),
                        generated::kGlobalDistanceFieldComposite_Bindings, &rendererContext.getStaticMeshBindGroupLayout());

                    auto& cache = getCaches(storage, data.viewId)[data.layer].compose;
                    rhi::Buffer* gdfState = context.getBuffer(data.gdfState);
                    rhi::Buffer* meshShapeData = context.getBuffer(data.meshShapeData);
                    rhi::Buffer* meshInstanceData = context.getBuffer(data.meshInstanceData);
                    const rhi::TextureView* sourceAtlas = context.getTexture(data.sourceAtlas);
                    const rhi::TextureView* outputAtlas = context.getTexture(data.outputAtlas);
                    rhi::Sampler* linearSampler = renderBackend.getSamplerCache().getLinearClampNoMip();
                    rhi::Buffer* objectGrid = context.getBuffer(data.objectGrid);
                    rhi::Buffer* composeTiles = context.getBuffer(data.composeTiles);
                    rhi::Buffer* cullGridHeader = context.getBuffer(data.cullGridHeader);
                    rhi::Buffer* cullGridObjects = context.getBuffer(data.cullGridObjects);
                    rhi::Buffer* control = context.getBuffer(data.control);
                    if (cache.needUpdate(gdfState, meshShapeData, sourceAtlas, linearSampler, outputAtlas, meshInstanceData,
                        objectGrid, composeTiles, cullGridHeader, cullGridObjects))
                    {
                        cache.update(renderBackend, *storage.compose.layout, [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kGlobalDistanceFieldComposite_Bindings);
                            writer.setBuffer("GdfState", gdfState);
                            writer.setBuffer("MeshShapeData", meshShapeData);
                            writer.setTexture("SourceBrickAtlas", sourceAtlas);
                            writer.setSampler("LinearSampler", linearSampler);
                            writer.setTexture("OutputBrickAtlas", outputAtlas);
                            writer.setBuffer("MeshInstanceDataBuffer", meshInstanceData);
                            writer.setBuffer("ObjectGrid", objectGrid);
                            writer.setBuffer("ComposeTiles", composeTiles);
                            writer.setBuffer("CullGridHeader", cullGridHeader);
                            writer.setBuffer("CullGridObjects", cullGridObjects);
                            writer.apply(bindGroup);
                        });
                    }

                    auto& cmdList = context.getCommandList();
                    bindStage(cmdList, storage.compose, cache.getBindGroup(), data.drawBindGroup,
                        ComposePushConstants{ sourceExtent, outputExtent, isDynamicLayer ? 1u : 0u });
                    cmdList.dispatchIndirect(control, kControlComposeArgsOffset);
                }
            );
        }

        renderGraph.getBlackboard().put(gdfStateKey, gdfStateHandle);
        renderGraph.getBlackboard().put(outputAtlasKey, outputAtlasHandle);
        renderGraph.getBlackboard().put(objectGridKey, objectGridHandle);
        renderGraph.getBlackboard().put(freeListKey, freeListHandle);
        renderGraph.getBlackboard().put(freeListAllocatorKey, freeListAllocatorHandle);
    }
}
