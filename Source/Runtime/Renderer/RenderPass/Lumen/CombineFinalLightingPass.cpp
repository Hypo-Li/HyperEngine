#include <Renderer/RenderPass/Lumen/CombineFinalLightingPass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>
#include <Renderer/Lumen/SurfaceCacheAtlas.h>
#include <Renderer/Lumen/LumenScene.h>

#include <RenderBase/RenderBackend.h>
#include <RenderBase/Proxy/MeshShapeProxy.h>

#include <CombineFinalLighting.generated.h>

#include <span>
#include <vector>

namespace hyp
{
    namespace
    {
        // 跟 Shader/Material/CombineFinalLighting.slang 里的 CombineFinalLightingConstants
        // 逐字段对应
        struct CombineFinalLightingConstants
        {
            // mCardPageTable 里存的打包值本身——shader 端用 decodeCardPageAddress() 解出像素
            // 原点+实际尺寸, 子页分配的卡需要知道实际尺寸才能正确设边界检查, 不能再假设
            // 整页
            uint32_t packedAddress;
        };
        static_assert(sizeof(CombineFinalLightingConstants) == 4);

        struct CombineFinalLightingPageTask
        {
            CombineFinalLightingConstants constants;
            uint32_t groupsX;
            uint32_t groupsY;
        };

        struct CombineFinalLightingData
        {
            std::vector<CombineFinalLightingPageTask> tasks;
            rg::TextureHandle albedoAtlas;
            rg::TextureHandle emissiveAtlas;
            rg::TextureHandle directLightingAtlas;
            rg::TextureHandle indirectLightingAtlas;
            rg::TextureHandle finalLightingAtlas;
        };

        struct CombineFinalLightingStorage
        {
            std::shared_ptr<PassShader> shader;
            TRefCountPtr<rhi::BindGroupLayout> bindGroupLayout;
            TRefCountPtr<rhi::Pipeline> pipeline;
            BindGroupCache<5> bindGroupCache;
        };

        rhi::Pipeline* createCombineFinalLightingPipeline(
            RendererContext& rendererContext,
            ShaderVariant shaderVariant,
            const rhi::BindGroupLayout& bindGroupLayout)
        {
            return createComputePipeline(rendererContext, shaderVariant, bindGroupLayout);
        }
    }

    void CombineFinalLightingPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneProxy& scene
    )
    {
        LumenScene* lumenScene = scene.getLumenScene();
        if (!lumenScene)
            return;
        SurfaceCacheAtlas& surfaceCacheAtlas = lumenScene->getSurfaceCacheAtlas();

        auto directLightingAtlasHandle = renderGraph.getBlackboard().get<rg::TextureHandle>("CardDirectLightingUpdated"_hs(scene.getSceneId()));
        auto indirectLightingAtlasHandle = renderGraph.getBlackboard().get<rg::TextureHandle>("CardRadiosityUpdated"_hs(scene.getSceneId()));
        if (!directLightingAtlasHandle.isValid() || !indirectLightingAtlasHandle.isValid())
            return;

        std::vector<CombineFinalLightingPageTask> tasks;
        for (const SurfaceCacheLightingPage& page : lumenScene->getLightingSchedule().combine)
        {
            CombineFinalLightingPageTask task;
            task.constants.packedAddress = page.packedAddress;
            task.groupsX = (uint32_t(page.extent.x) + 7) / 8;
            task.groupsY = (uint32_t(page.extent.y) + 7) / 8;
            tasks.push_back(task);
        }

        if (tasks.empty())
            return;

        renderGraph.addComputePass<CombineFinalLightingData>(
            "CombineFinalLighting"_hs,
            [&](rg::RenderGraph::Builder& builder, CombineFinalLightingData& data)
            {
                data.tasks = std::move(tasks);
                data.albedoAtlas = builder.sample(getOrImportTexture(builder, "CardAtlasAlbedo"_hs(scene.getSceneId()), &surfaceCacheAtlas.getAlbedoAtlasTextureView()));
                data.emissiveAtlas = builder.sample(getOrImportTexture(builder, "CardAtlasEmissive"_hs(scene.getSceneId()), &surfaceCacheAtlas.getEmissiveAtlasTextureView()));
                data.directLightingAtlas = builder.sample(directLightingAtlasHandle);
                data.indirectLightingAtlas = builder.sample(indirectLightingAtlasHandle);
                data.finalLightingAtlas = builder.storage(getOrImportTexture(builder, "CardAtlasFinalLighting"_hs(scene.getSceneId()), &surfaceCacheAtlas.getFinalLightingAtlasTextureView()), rg::AccessType::Write_Only);
                builder.getBlackboard().put("CardAtlasFinalLighting"_hs(scene.getSceneId()), data.finalLightingAtlas);
            },
            [&rendererContext](rg::ExecuteContext& context, CombineFinalLightingData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<CombineFinalLightingPass, CombineFinalLightingStorage>();
                auto& renderBackend = context.getRenderBackend();
                auto& cmdList = context.getCommandList();

                if (!storage.shader)
                {
                    storage.shader = std::make_shared<PassShader>(
                        renderBackend.getDevice(),
                        "CombineFinalLighting",
                        makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(CombineFinalLighting, Compute))
                    );
                }

                if (!storage.bindGroupLayout)
                {
                    storage.bindGroupLayout = createPassBindGroupLayout(renderBackend, generated::kCombineFinalLighting_Bindings);
                }

                if (!storage.pipeline)
                {
                    storage.pipeline = createCombineFinalLightingPipeline(rendererContext, storage.shader->getVariant(), *storage.bindGroupLayout);
                }

                const rhi::TextureView* albedoAtlas = context.getTexture(data.albedoAtlas);
                const rhi::TextureView* emissiveAtlas = context.getTexture(data.emissiveAtlas);
                const rhi::TextureView* directLightingAtlas = context.getTexture(data.directLightingAtlas);
                const rhi::TextureView* indirectLightingAtlas = context.getTexture(data.indirectLightingAtlas);
                const rhi::TextureView* finalLightingAtlas = context.getTexture(data.finalLightingAtlas);

                if (storage.bindGroupCache.needUpdate(albedoAtlas, emissiveAtlas, directLightingAtlas, indirectLightingAtlas, finalLightingAtlas))
                {
                    storage.bindGroupCache.update(
                        renderBackend,
                        *storage.bindGroupLayout,
                        [&](rhi::BindGroup& bindGroup)
                        {
                            PassBindGroupWriter writer(generated::kCombineFinalLighting_Bindings);
                            writer.setTexture("CardAlbedoAtlas", albedoAtlas);
                            writer.setTexture("CardEmissiveAtlas", emissiveAtlas);
                            writer.setTexture("DirectLightingAtlas", directLightingAtlas);
                            writer.setTexture("IndirectLightingAtlas", indirectLightingAtlas);
                            writer.setTexture("FinalLightingAtlas", finalLightingAtlas);
                            writer.apply(bindGroup);
                        }
                    );
                }

                cmdList.bindPipeline(storage.pipeline.get());
                cmdList.setBindGroup(
                    2,
                    rhi::PipelineBindPoint::Compute,
                    &storage.pipeline->getLayout(),
                    storage.bindGroupCache.getBindGroup(),
                    {}
                );

                for (const CombineFinalLightingPageTask& task : data.tasks)
                {
                    cmdList.setImmediateData(
                        &storage.pipeline->getLayout(),
                        0,
                        std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&task.constants), sizeof(task.constants))
                    );
                    cmdList.dispatch(task.groupsX, task.groupsY, 1);
                }
            }
        );
    }
}
