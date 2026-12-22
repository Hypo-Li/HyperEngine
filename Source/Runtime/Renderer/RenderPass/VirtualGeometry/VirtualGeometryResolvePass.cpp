#include <Renderer/RenderPass/VirtualGeometry/VirtualGeometryResolvePass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>
#include <Renderer/Proxy/Drawable/StaticMeshRenderProxy.h>
#include <RenderBase/Proxy/MaterialProxy.h>
#include <RenderBase/RenderBackend.h>
#include <VirtualGeometryBinCount.generated.h>
#include <VirtualGeometryBinReserve.generated.h>
#include <VirtualGeometryBinScatter.generated.h>

#include <array>
#include <algorithm>
#include <cassert>
#include <cstring>
#include <unordered_map>

namespace hyp
{
    namespace
    {
        struct BinStage
        {
            std::shared_ptr<PassShader> shader;
            TRefCountPtr<rhi::BindGroupLayout> layout;
            TRefCountPtr<rhi::Pipeline> pipeline;
        };

        struct ViewCaches
        {
            std::array<BindGroupCache<13>, 3> bins;
            BindGroupCache<20> resolve;
        };

        struct Storage
        {
            std::array<BinStage, 3> stages;
            TRefCountPtr<rhi::BindGroupLayout> resolveLayout;
            std::vector<ViewCaches> views;
        };

        struct Buffers
        {
            rg::BufferHandle instanceOffsets, materialBins, flags, counts, offsets, cursors, allocation, args, items;
        };

        struct UploadData
        {
            Buffers buffers;
            std::vector<uint32_t> instanceOffsets, materialBins, flags;
        };

        struct BinData
        {
            Buffers buffers;
            rg::TextureHandle vbuffer;
            rg::BufferHandle visible;
            const VirtualGeometryManager* manager;
            uint32_t viewId, width, height, binCount, stage;
        };

        struct ResolveData
        {
            Buffers buffers;
            rg::TextureHandle vbuffer;
            rg::BufferHandle visible;
            std::array<rg::TextureHandle, 7> outputs;
            std::vector<MaterialProxy*> materials;
            const VirtualGeometryManager* manager;
            const SceneProxy* scene;
            uint32_t viewId;
        };

        rhi::BindGroupLayoutEntry bufferEntry(uint32_t binding)
        {
            rhi::BindGroupLayoutEntry entry;
            entry.binding = binding;
            entry.type = rhi::BindingType::Storage_Buffer;
            entry.access = rhi::BindingAccess::Read_Only;
            entry.count = 1;
            entry.stageFlags = rhi::ShaderStage::Compute;
            return entry;
        }

        TRefCountPtr<rhi::BindGroupLayout> makeResolveLayout(RenderBackend& backend)
        {
            auto& cache = backend.getBindGroupLayoutCache();
            auto drawLayout = RendererContext::createVertexLayoutBindGroupLayout(cache, VertexLayoutType::Static_Mesh);
            std::vector<rhi::BindGroupLayoutEntry> entries(drawLayout->getEntries().begin(), drawLayout->getEntries().end());
            const uint32_t base = static_cast<uint32_t>(entries.size());
            rhi::BindGroupLayoutEntry texture;
            texture.binding = base;
            texture.type = rhi::BindingType::Sampled_Texture;
            texture.access = rhi::BindingAccess::Read_Only;
            texture.count = 1;
            texture.textureViewType = rhi::TextureViewType::Texture_View_2D;
            texture.textureSampleType = rhi::TextureSampleType::Uint;
            texture.stageFlags = rhi::ShaderStage::Compute;
            entries.push_back(texture);
            for (uint32_t i = 1; i <= 7; ++i) entries.push_back(bufferEntry(base + i));
            const rhi::TextureFormat formats[] = { rhi::TextureFormat::RGBA16_SFLOAT, rhi::TextureFormat::RGB10A2_UNORM,
                rhi::TextureFormat::RGBA8_UNORM, rhi::TextureFormat::RGBA8_UNORM, rhi::TextureFormat::RGBA8_UNORM,
                rhi::TextureFormat::R32_UINT, rhi::TextureFormat::RGBA16_UNORM };
            for (uint32_t i = 0; i < 7; ++i)
            {
                rhi::BindGroupLayoutEntry output;
                output.binding = base + 8 + i;
                output.type = rhi::BindingType::Storage_Texture;
                output.access = rhi::BindingAccess::Write_Only;
                output.count = 1;
                output.textureViewType = rhi::TextureViewType::Texture_View_2D;
                output.storageTextureFormat = formats[i];
                output.stageFlags = rhi::ShaderStage::Compute;
                entries.push_back(output);
            }
            entries.push_back(bufferEntry(base + 15));
            entries.push_back(bufferEntry(base + 16));
            return cache.getOrCreate(entries);
        }

        void upload(rg::ExecuteContext& context, rg::BufferHandle target, const std::vector<uint32_t>& values)
        {
            const uint64_t size = values.size() * sizeof(uint32_t);
            auto allocation = context.getRenderBackend().getStagingAllocator().forceAllocate(size);
            std::memcpy(allocation.mappedData, values.data(), size);
            rhi::BufferCopyRegion region;
            region.srcOffset = allocation.offset;
            region.dstOffset = 0;
            region.size = size;
            context.getCommandList().copyBuffer(allocation.buffer, context.getBuffer(target), { &region, 1 });
        }
    }

    void VirtualGeometryResolvePass::addToRenderGraph(rg::RenderGraph& graph, RendererContext& rendererContext, const SceneProxy& scene, const SceneView& view)
    {
        const auto* manager = scene.getVirtualGeometryManager();
        const uint32_t viewId = view.getViewId();
        auto& blackboard = graph.getBlackboard();
        if (!manager || manager->getInstanceCount() == 0 || manager->hasPendingUploads()
            || !blackboard.get<rg::TextureHandle>("VGVBuffer"_hs(viewId)).isValid()) return;

        std::vector<uint32_t> instanceOffsets(manager->getInstanceSlotCount() * 2u, 0u), materialBins, flags;
        std::vector<MaterialProxy*> materials;
        std::unordered_map<MaterialProxy*, uint32_t> binMap;
        for (auto* proxy : scene.getStaticMeshRenderProxies())
        {
            if (!proxy->isVirtualGeometry()) continue;
            const uint32_t slot = proxy->getVirtualGeometryInstanceId();
            const auto& proxyMaterials = proxy->getVirtualGeometryMaterials();
            instanceOffsets[slot * 2u] = static_cast<uint32_t>(materialBins.size());
            instanceOffsets[slot * 2u + 1u] = static_cast<uint32_t>(proxyMaterials.size());
            for (MaterialProxy* material : proxyMaterials)
            {
                if (!material) { materialBins.push_back(UINT32_MAX); continue; }
                auto [it, inserted] = binMap.emplace(material, static_cast<uint32_t>(materials.size()));
                if (inserted)
                {
                    materials.push_back(material);
                    flags.push_back(material->usesImplicitDerivatives() ? 1u : 0u);
                }
                materialBins.push_back(it->second);
            }
        }
        if (materials.empty()) return;
        if (materialBins.empty()) materialBins.push_back(UINT32_MAX);
        const uint32_t binCount = static_cast<uint32_t>(materials.size());
        const uint32_t width = static_cast<uint32_t>(view.getViewport().z);
        const uint32_t height = static_cast<uint32_t>(view.getViewport().w);
        if (width == 0 || height == 0) return;
        const uint64_t maxItems = uint64_t((width + 1u) / 2u) * ((height + 1u) / 2u) * 4u;
        Buffers buffers;
        const auto storageTransfer = rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst;
        graph.addTransferPass<UploadData>("VGResolveUpload"_hs,
            [&](rg::RenderGraph::Builder& builder, UploadData& data)
            {
                data.instanceOffsets = std::move(instanceOffsets);
                data.materialBins = std::move(materialBins);
                data.flags = std::move(flags);
                auto make = [&](HString name, uint64_t size, rhi::BufferUsage usage)
                { return builder.accessBuffer(builder.createBuffer(name, rhi::BufferDesc{ size, usage }), rhi::BufferUsage::Transfer_Dst, rg::AccessType::Write_Only); };
                data.buffers.instanceOffsets = make("VGInstanceMaterialOffsets"_hs(viewId), data.instanceOffsets.size() * 4u, storageTransfer);
                data.buffers.materialBins = make("VGMaterialBins"_hs(viewId), data.materialBins.size() * 4u, storageTransfer);
                data.buffers.flags = make("VGBinFlags"_hs(viewId), binCount * 4u, storageTransfer);
                data.buffers.counts = make("VGBinCounts"_hs(viewId), binCount * 4u, storageTransfer);
                data.buffers.cursors = make("VGBinCursors"_hs(viewId), binCount * 4u, storageTransfer);
                data.buffers.allocation = make("VGBinAllocation"_hs(viewId), 4u, storageTransfer);
                buffers = data.buffers;
            },
            [](rg::ExecuteContext& context, UploadData& data)
            {
                upload(context, data.buffers.instanceOffsets, data.instanceOffsets);
                upload(context, data.buffers.materialBins, data.materialBins);
                upload(context, data.buffers.flags, data.flags);
                auto& cmd = context.getCommandList();
                cmd.clearBuffer(context.getBuffer(data.buffers.counts), 0, rhi::kWholeBuffer);
                cmd.clearBuffer(context.getBuffer(data.buffers.cursors), 0, rhi::kWholeBuffer);
                cmd.clearBuffer(context.getBuffer(data.buffers.allocation), 0, rhi::kWholeBuffer);
            });

        for (uint32_t stage = 0; stage < 3; ++stage)
        {
            graph.addComputePass<BinData>(stage == 0 ? "VGBinCount"_hs : stage == 1 ? "VGBinReserve"_hs : "VGBinScatter"_hs,
                [&](rg::RenderGraph::Builder& builder, BinData& data)
                {
                    data.stage = stage; data.manager = manager; data.viewId = viewId;
                    data.width = width; data.height = height; data.binCount = binCount;
                    auto read = [&](rg::BufferHandle h) { return builder.accessBuffer(h, rhi::BufferUsage::Storage, rg::AccessType::Read_Only); };
                    auto write = [&](rg::BufferHandle h) { return builder.accessBuffer(h, rhi::BufferUsage::Storage, rg::AccessType::Read_Write); };
                    data.buffers.instanceOffsets = read(buffers.instanceOffsets);
                    data.buffers.materialBins = read(buffers.materialBins);
                    data.buffers.flags = read(buffers.flags);
                    if (stage != 1)
                    {
                        data.vbuffer = builder.sample(blackboard.get<rg::TextureHandle>("VGVBuffer"_hs(viewId)));
                        data.visible = read(blackboard.get<rg::BufferHandle>("VGVisibleMeshlets"_hs(viewId)));
                    }
                    data.buffers.counts = stage == 0 ? write(buffers.counts) : read(buffers.counts);
                    if (stage == 0) buffers.counts = data.buffers.counts;
                    if (stage == 1)
                    {
                        data.buffers.allocation = write(buffers.allocation); buffers.allocation = data.buffers.allocation;
                        data.buffers.cursors = write(buffers.cursors); buffers.cursors = data.buffers.cursors;
                        data.buffers.offsets = builder.accessBuffer(builder.createBuffer("VGBinOffsets"_hs(viewId), rhi::BufferDesc{ uint64_t(binCount) * 4u, rhi::BufferUsage::Storage }), rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                        data.buffers.args = builder.accessBuffer(builder.createBuffer("VGBinIndirectArgs"_hs(viewId), rhi::BufferDesc{ uint64_t(binCount) * 16u, rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect }), rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                        buffers.offsets = data.buffers.offsets; buffers.args = data.buffers.args;
                    }
                    if (stage == 2)
                    {
                        data.buffers.offsets = read(buffers.offsets);
                        data.buffers.cursors = write(buffers.cursors); buffers.cursors = data.buffers.cursors;
                        data.buffers.items = builder.accessBuffer(builder.createBuffer("VGBinItems"_hs(viewId), rhi::BufferDesc{ maxItems * 8u, rhi::BufferUsage::Storage }), rhi::BufferUsage::Storage, rg::AccessType::Write_Only);
                        buffers.items = data.buffers.items;
                    }
                },
                [&rendererContext](rg::ExecuteContext& context, BinData& data)
                {
                    auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryResolvePass, Storage>();
                    if (storage.views.size() <= data.viewId) storage.views.resize(data.viewId + 1u);
                    auto& stage = storage.stages[data.stage];
                    auto& backend = context.getRenderBackend();
                    const std::span<const rhi::PassShaderBindingDesc> bindings = data.stage == 0 ? std::span<const rhi::PassShaderBindingDesc>(generated::kVirtualGeometryBinCount_Bindings)
                        : data.stage == 1 ? std::span<const rhi::PassShaderBindingDesc>(generated::kVirtualGeometryBinReserve_Bindings) : std::span<const rhi::PassShaderBindingDesc>(generated::kVirtualGeometryBinScatter_Bindings);
                    if (!stage.shader)
                    {
                        auto code = data.stage == 0 ? makeComputeBytecode(backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryBinCount, Compute))
                            : data.stage == 1 ? makeComputeBytecode(backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryBinReserve, Compute))
                            : makeComputeBytecode(backend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(VirtualGeometryBinScatter, Compute));
                        stage.shader = std::make_shared<PassShader>(backend.getDevice(), "VirtualGeometryBin", code);
                        stage.layout = createPassBindGroupLayout(backend, bindings);
                        stage.pipeline = createComputePipeline(rendererContext, stage.shader->getVariant(), *stage.layout);
                    }
                    auto get = [&](rg::BufferHandle h) -> const rhi::Buffer* { return h.isValid() ? context.getBuffer(h) : nullptr; };
                    const auto* vbuffer = data.stage != 1 ? context.getTexture(data.vbuffer) : nullptr;
                    const auto* visible = get(data.visible);
                    const auto* instanceOffsets = get(data.buffers.instanceOffsets); const auto* materialBins = get(data.buffers.materialBins);
                    const auto* flags = get(data.buffers.flags); const auto* counts = get(data.buffers.counts);
                    const auto* offsets = get(data.buffers.offsets); const auto* cursors = get(data.buffers.cursors);
                    const auto* allocation = get(data.buffers.allocation); const auto* args = get(data.buffers.args); const auto* items = get(data.buffers.items);
                    const auto* pool = &data.manager->getPagePoolBuffer(); const auto* table = &data.manager->getPageTableBuffer();
                    auto& cache = storage.views[data.viewId].bins[data.stage];
                    if (cache.needUpdate(vbuffer, visible, instanceOffsets, materialBins, flags, counts, offsets, cursors, allocation, args, items, pool, table))
                        cache.update(backend, *stage.layout, [&](rhi::BindGroup& group)
                        {
                            PassBindGroupWriter writer(bindings);
                            for (const auto& binding : bindings)
                            {
                                const std::string_view name = binding.name;
                                if (name == "VBuffer") writer.setTexture(name, vbuffer);
                                else if (name == "VisibleMeshlets") writer.setBuffer(name, visible);
                                else if (name == "VGInstanceMaterialOffsets") writer.setBuffer(name, instanceOffsets);
                                else if (name == "VGMaterialBins") writer.setBuffer(name, materialBins);
                                else if (name == "VGBinFlags") writer.setBuffer(name, flags);
                                else if (name == "VGBinCounts") writer.setBuffer(name, counts);
                                else if (name == "VGBinOffsets") writer.setBuffer(name, offsets);
                                else if (name == "VGBinCursors") writer.setBuffer(name, cursors);
                                else if (name == "VGBinAllocation") writer.setBuffer(name, allocation);
                                else if (name == "VGBinIndirectArgs") writer.setBuffer(name, args);
                                else if (name == "VGBinItems") writer.setBuffer(name, items);
                                else if (name == "PagePool") writer.setBuffer(name, pool);
                                else if (name == "PageTable") writer.setBuffer(name, table);
                            }
                            writer.apply(group);
                        });
                    auto& cmd = context.getCommandList();
                    cmd.bindPipeline(stage.pipeline.get());
                    cmd.setBindGroup(2, rhi::PipelineBindPoint::Compute, &stage.pipeline->getLayout(), cache.getBindGroup(), {});
                    const uint32_t constants[] = { data.width, data.height, data.binCount };
                    cmd.setImmediateData(&stage.pipeline->getLayout(), 0, { reinterpret_cast<const uint8_t*>(constants), sizeof(constants) });
                    const uint32_t threads = data.stage == 1 ? data.binCount : ((data.width + 1u) / 2u) * ((data.height + 1u) / 2u);
                    const uint32_t groups = (threads + 63u) / 64u;
                    cmd.dispatch(std::min(groups, 32768u), (groups + 32767u) / 32768u, 1u);
                });
        }

        graph.addComputePass<ResolveData>("VirtualGeometryResolve"_hs,
            [&](rg::RenderGraph::Builder& builder, ResolveData& data)
            {
                data.manager = manager; data.scene = &scene; data.viewId = viewId; data.materials = std::move(materials);
                auto read = [&](rg::BufferHandle h) { return builder.accessBuffer(h, rhi::BufferUsage::Storage, rg::AccessType::Read_Only); };
                data.vbuffer = builder.sample(blackboard.get<rg::TextureHandle>("VGVBuffer"_hs(viewId)));
                data.visible = read(blackboard.get<rg::BufferHandle>("VGVisibleMeshlets"_hs(viewId)));
                data.buffers.instanceOffsets = read(buffers.instanceOffsets);
                data.buffers.materialBins = read(buffers.materialBins);
                data.buffers.counts = read(buffers.counts);
                data.buffers.offsets = read(buffers.offsets);
                data.buffers.items = read(buffers.items);
                data.buffers.args = builder.accessBuffer(buffers.args, rhi::BufferUsage::Indirect, rg::AccessType::Read_Only);
                const HString names[] = { "SceneColor"_hs(viewId), "GBufferA"_hs(viewId), "GBufferB"_hs(viewId),
                    "GBufferCLinear"_hs(viewId), "GBufferD"_hs(viewId), "GBufferE"_hs(viewId), "Velocity"_hs(viewId) };
                for (uint32_t i = 0; i < 7; ++i)
                {
                    data.outputs[i] = builder.storage(blackboard.get<rg::TextureHandle>(names[i]), rg::AccessType::Read_Write);
                    blackboard.put(names[i], data.outputs[i]);
                }
                blackboard.put("GBufferC"_hs(viewId), builder.syncTextures(data.outputs[3], blackboard.get<rg::TextureHandle>("GBufferC"_hs(viewId))));
            },
            [&rendererContext](rg::ExecuteContext& context, ResolveData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<VirtualGeometryResolvePass, Storage>();
                if (storage.views.size() <= data.viewId) storage.views.resize(data.viewId + 1u);
                auto& backend = context.getRenderBackend();
                if (!storage.resolveLayout) storage.resolveLayout = makeResolveLayout(backend);
                const auto drawBuffers = data.scene->getVertexLayoutBuffers(VertexLayoutType::Static_Mesh);
                assert(drawBuffers.size() == 3);
                const rhi::Buffer* bufferValues[] = { drawBuffers[0], drawBuffers[1], drawBuffers[2],
                    &data.manager->getInstanceTableBuffer(), context.getBuffer(data.visible), context.getBuffer(data.buffers.counts),
                    context.getBuffer(data.buffers.offsets), context.getBuffer(data.buffers.items),
                    &data.manager->getPagePoolBuffer(), &data.manager->getPageTableBuffer(),
                    context.getBuffer(data.buffers.instanceOffsets), context.getBuffer(data.buffers.materialBins) };
                const rhi::TextureView* vbuffer = context.getTexture(data.vbuffer);
                std::array<const rhi::TextureView*, 7> outputs;
                for (uint32_t i = 0; i < 7; ++i) outputs[i] = context.getTexture(data.outputs[i]);
                auto& cache = storage.views[data.viewId].resolve;
                if (cache.needUpdate(vbuffer, outputs[0], outputs[1], outputs[2], outputs[3], outputs[4], outputs[5], outputs[6],
                    bufferValues[0], bufferValues[1], bufferValues[2], bufferValues[3], bufferValues[4], bufferValues[5],
                    bufferValues[6], bufferValues[7], bufferValues[8], bufferValues[9], bufferValues[10], bufferValues[11]))
                    cache.update(backend, *storage.resolveLayout, [&](rhi::BindGroup& group)
                    {
                        std::array<rhi::BufferBindingInfo, 12> infos;
                        std::array<rhi::BindGroupEntry, 20> entries{};
                        uint32_t n = 0;
                        for (uint32_t i = 0; i < 12; ++i)
                        {
                            infos[i] = { bufferValues[i], 0, rhi::kWholeBuffer };
                            entries[n].binding = i < 3 ? i : (i < 10 ? i + 1 : i + 8);
                            entries[n].type = rhi::BindingType::Storage_Buffer;
                            entries[n].buffers = { &infos[i], 1 };
                            ++n;
                        }
                        entries[n].binding = 3;
                        entries[n].type = rhi::BindingType::Sampled_Texture;
                        entries[n].textures = { &vbuffer, 1 }; ++n;
                        for (uint32_t i = 0; i < 7; ++i)
                        {
                            entries[n].binding = 11 + i;
                            entries[n].type = rhi::BindingType::Storage_Texture;
                            entries[n].textures = { &outputs[i], 1 }; ++n;
                        }
                        group.update({ entries.data(), n });
                    });
                const VertexLayout vertexLayout(VertexLayoutType::Static_Mesh, VertexAttributeMask::Position);
                auto& cmd = context.getCommandList();
                for (uint32_t i = 0; i < data.materials.size(); ++i)
                {
                    MaterialProxy& material = *data.materials[i];
                    const HString tag = material.usesImplicitDerivatives() ? BuiltinRenderTags::VGResolve : BuiltinRenderTags::VGResolveGrad;
                    auto* pipeline = material.getCachedPipeline(tag, vertexLayout);
                    const auto* parameters = material.getParametersBindGroup();
                    if (!pipeline)
                    {
                        PipelineCache::ComputeKey key;
                        key.shader = material.getOrCreateShaderVariant(tag, vertexLayout);
                        key.pipelineLayout = createRenderPassPipelineLayout(rendererContext, parameters ? &parameters->getLayout() : nullptr, storage.resolveLayout.get());
                        pipeline = backend.getPipelineCache().getOrCreateComputePipeline(key).get();
                        material.cachePipeline(tag, vertexLayout, pipeline);
                    }
                    cmd.bindPipeline(pipeline);
                    if (parameters) cmd.setBindGroup(2, rhi::PipelineBindPoint::Compute, &pipeline->getLayout(), parameters, {});
                    cmd.setBindGroup(3, rhi::PipelineBindPoint::Compute, &pipeline->getLayout(), cache.getBindGroup(), {});
                    cmd.setImmediateData(&pipeline->getLayout(), 0, { reinterpret_cast<const uint8_t*>(&i), sizeof(i) });
                    cmd.dispatchIndirect(context.getBuffer(data.buffers.args), uint64_t(i) * 16u);
                }
            });
    }
}
