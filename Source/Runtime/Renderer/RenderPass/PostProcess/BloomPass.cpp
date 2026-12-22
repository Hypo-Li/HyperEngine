#include <Renderer/RenderPass/PostProcess/BloomPass.h>
#include <Renderer/RenderPass/RenderPassUtils.h>

#include <BloomDownsample.generated.h>
#include <BloomUpsample.generated.h>

#include <array>
#include <bit>

namespace hyp
{
    namespace
    {
        // BloomSettings::iterations 的上限——决定了下面按 mip 索引区分身份的静态 HString 数组
        // 要开多大, 8 级降采样已经远超实际会用到的范围(半分辨率图再降 8 次早就到 1x1 了)
        constexpr uint32_t kMaxBloomIterations = 8;

        struct BloomDownsampleConstants
        {
            float2 srcTexelSize;
            uint32_t useKarisAverage;
            float pad;
        };
        static_assert(sizeof(BloomDownsampleConstants) == 16);

        struct BloomUpsampleConstants
        {
            float2 srcTexelSize;
            float radius;
            float weight;
            // 非零表示这一步要叠加到 dst mip 已有的内容上, 对应 shader 里的 read-modify-write
            // 分支——升采样从 render pass(硬件 (One,One) blend)迁移成 compute pass(storage
            // image 写)之后, 混合方式没法再交给 blend state, 得由 shader 自己按这个标志判断。
            uint32_t additiveBlend;
        };
        static_assert(sizeof(BloomUpsampleConstants) == 20);

        // 升采样每一步在已有真实内容的 mip 上做加法混合(见 BloomUpsample.slang 里 weight 的
        // 注释), 权重 0.5 的等比衰减让累加结果收敛, 不随 iterations 线性暴涨。最后一步写进
        // 从未被写过的专属 mip0, 起点是 0, 不需要衰减
        constexpr float kUpsampleAccumulateWeight = 0.5f;
        constexpr float kUpsampleFinalWeight = 1.0f;

        struct BloomData
        {
            uint32_t viewId;
            uint32_t iterations;
            uint2 halfResolution;
            float upsampleRadius;
            rg::TextureHandle sceneColorHalfRes;
            rg::TextureHandle mips[kMaxBloomIterations + 1];
        };

        struct BloomPassStorage
        {
            RenderPassStage<3> downsample;
            RenderPassStage<3> upsample;
        };

        // BloomPyramid 每一级 mip 的 subtexture 名字——mip 索引已经在字符串里区分开了,
        // 剩下的 HString::operator()(number) 用来按 viewId 再区分不同视口各自的金字塔
        const HString kMipNames[kMaxBloomIterations + 1] = {
            "BloomPyramidMip0"_hs,
            "BloomPyramidMip1"_hs,
            "BloomPyramidMip2"_hs,
            "BloomPyramidMip3"_hs,
            "BloomPyramidMip4"_hs,
            "BloomPyramidMip5"_hs,
            "BloomPyramidMip6"_hs,
            "BloomPyramidMip7"_hs,
            "BloomPyramidMip8"_hs,
        };

        uint2 mipResolution(uint2 baseResolution, uint32_t mip)
        {
            return uint2(
                std::max(baseResolution.x >> mip, 1u),
                std::max(baseResolution.y >> mip, 1u));
        }

        // halfResolution 能有意义地对半降采样几次(降到 1x1 为止)——不看这个直接按用户设置的
        // iterations 跑满, 分辨率小的时候后面几级会在已经是 1x1 的纹理上反复空转(mipResolution()
        // 的 max(...,1u) 只保证不出现 0 大小, 不会主动少跑几级)。std::bit_width(x)-1 就是
        // floor(log2(x)), min 维度为 0/1 时钳到至少 1, 跟原来"iterations 至少是 1"的下限保持一致。
        uint32_t maxIterationsForResolution(uint2 resolution)
        {
            uint32_t minDim = std::min(resolution.x, resolution.y);
            if (minDim <= 1u)
                return 1u;
            return std::max(static_cast<uint32_t>(std::bit_width(minDim)) - 1u, 1u);
        }

        rhi::TextureViewDesc makeMipViewDesc(uint32_t mip)
        {
            rhi::TextureViewDesc desc;
            desc.type = rhi::TextureViewType::Texture_View_2D;
            desc.format = rhi::TextureFormat::RGBA16_SFLOAT;
            desc.range.aspect = rhi::TextureAspect::Color;
            desc.range.baseMip = mip;
            desc.range.mipCount = 1;
            desc.range.baseLayer = 0;
            desc.range.layerCount = 1;
            return desc;
        }
    }

    void BloomPass::addToRenderGraph(
        rg::RenderGraph& renderGraph,
        RendererContext& rendererContext,
        const SceneView& view,
        PostProcessState& postProcess)
    {
        rg::ScopedDebugGroup debugGroup(renderGraph, "Bloom"_hs);
        const uint32_t viewId = view.getViewId();
        const BloomSettings& bloomSettings = postProcess.getPostProcessSettings().bloom;
        const float upsampleRadius = bloomSettings.upsampleRadius;

        const float4 viewport = view.getViewport();
        const uint2 halfResolution(
            (static_cast<uint32_t>(viewport.z) + 1u) / 2u,
            (static_cast<uint32_t>(viewport.w) + 1u) / 2u);

        // 先按用户设置钳到 [1, kMaxBloomIterations], 再钳到这个分辨率实际能撑住的级数——
        // 小视口(比如编辑器缩略图、极端窄的分屏)不应该跑满 8 级降采样, 后面几级只是在 1x1
        // 纹理上空转, 见 maxIterationsForResolution() 的注释。
        const uint32_t iterations = std::min(
            std::clamp(bloomSettings.iterations, 1u, kMaxBloomIterations),
            maxIterationsForResolution(halfResolution));

        // BloomPyramid 的 mip0 是专属给最终半分辨率输出用的("BloomTexture"), 从不参与降采样,
        // 只在升采样链路的最后一步被写入一次——所以整张纹理开 iterations+1 级 mip, 但降采样只
        // 产出 mip1..mipIterations, mip0 单独留到最后。
        //
        // 降采样/升采样全部是 compute dispatch(storage image 读写), 不用 color attachment:
        // render pass 里读写同一张纹理的不同 mip 会落在同一个 WebGPU synchronization scope
        // 里被判定为非法。
        renderGraph.addComputePass<BloomData>(
            "Bloom"_hs,
            [&](rg::RenderGraph::Builder& builder, BloomData& data)
            {
                data.viewId = viewId;
                data.iterations = iterations;
                data.halfResolution = halfResolution;
                data.upsampleRadius = upsampleRadius;

                rhi::TextureDesc pyramidDesc;
                pyramidDesc.type = rhi::TextureType::Texture_2D;
                pyramidDesc.format = rhi::TextureFormat::RGBA16_SFLOAT;
                pyramidDesc.extent = { halfResolution.x, halfResolution.y, 1u };
                pyramidDesc.mipCount = iterations + 1u;
                pyramidDesc.layerCount = 1u;
                pyramidDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;
                rg::TextureHandle pyramid = builder.createTexture("BloomPyramid"_hs(viewId), pyramidDesc);

                data.sceneColorHalfRes = builder.sample(
                    builder.getBlackboard().get<rg::TextureHandle>("SceneColorHalfRes"_hs(viewId)));

                for (uint32_t mip = 1u; mip <= iterations; ++mip)
                    data.mips[mip] = builder.createSubTexture(kMipNames[mip](viewId), pyramid, makeMipViewDesc(mip));

                pyramid = builder.storage(pyramid, rg::AccessType::Write_Only);

                // mip0 是唯一对外可见的一级, 句柄要取写入之后的版本给下游 sample
                data.mips[0] = builder.createSubTexture(kMipNames[0](viewId), pyramid, makeMipViewDesc(0u));
                builder.getBlackboard().put("BloomTexture"_hs(viewId), data.mips[0]);
            },
            [&rendererContext](rg::ExecuteContext& context, BloomData& data)
            {
                auto& storage = rendererContext.getPassStorage().getOrCreate<BloomPass, BloomPassStorage>();
                auto& renderBackend = context.getRenderBackend();

                storage.downsample.ensureInitialized(rendererContext, "BloomDownsample",
                    makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(BloomDownsample, Compute)),
                    generated::kBloomDownsample_Bindings,
                    [&](ShaderVariant variant, const rhi::BindGroupLayout& layout)
                    {
                        return createComputePipeline(rendererContext, variant, layout);
                    });
                storage.upsample.ensureInitialized(rendererContext, "BloomUpsample",
                    makeComputeBytecode(renderBackend.getRHIBackend(), GET_PASS_SHADER_BYTECODE(BloomUpsample, Compute)),
                    generated::kBloomUpsample_Bindings,
                    [&](ShaderVariant variant, const rhi::BindGroupLayout& layout)
                    {
                        return createComputePipeline(rendererContext, variant, layout);
                    });

                auto& cmdList = context.getCommandList();
                rhi::Sampler* sampler = renderBackend.getSamplerCache().getLinearClampNoMip();
                rhi::TextureView* mip1 = context.getTexture(data.mips[1]);

                auto makeMipBarrier = [&](uint32_t mip, rhi::ResourceState oldState, rhi::ResourceState newState)
                {
                    rhi::TextureBarrier barrier;
                    barrier.texture = &mip1->getTexture();
                    barrier.range = mip1->getDesc().range;
                    barrier.range.baseMip = mip;
                    barrier.range.mipCount = 1u;
                    barrier.oldState = oldState;
                    barrier.newState = newState;
                    return barrier;
                };

                for (uint32_t step = 0u; step < data.iterations; ++step)
                {
                    const uint32_t dstMip = step + 1u;
                    const uint2 srcResolution = mipResolution(data.halfResolution, step);
                    const BloomDownsampleConstants constants = {
                        float2(1.0f / float(srcResolution.x), 1.0f / float(srcResolution.y)),
                        step == 0u ? 1u : 0u,
                        0.0f
                    };

                    if (step > 0u)
                    {
                        rhi::TextureBarrier barrier = makeMipBarrier(
                            step,
                            rhi::ResourceState::Compute_Shader_Storage_Write,
                            rhi::ResourceState::Compute_Shader_Sampled);
                        cmdList.insertBarriers({}, { &barrier, 1 });
                    }

                    rhi::TextureView* src = step == 0u
                        ? context.getTexture(data.sceneColorHalfRes)
                        : context.getTexture(data.mips[step]);
                    rhi::TextureView* dst = context.getTexture(data.mips[dstMip]);
                    auto* bindGroup = storage.downsample.getOrUpdateBindGroupForIndex(
                        renderBackend, data.viewId, step, [&](rhi::BindGroup& group)
                        {
                            PassBindGroupWriter writer(generated::kBloomDownsample_Bindings);
                            writer.setSampler("LinearClampSampler", sampler);
                            writer.setTexture("SrcTexture", src);
                            writer.setTexture("DstTexture", dst);
                            writer.apply(group);
                        }, sampler, src, dst);

                    const uint2 groupCount = dispatchGroupCountFor(mipResolution(data.halfResolution, dstMip));
                    cmdList.beginComputePass();
                    cmdList.bindPipeline(storage.downsample.pipeline());
                    cmdList.setBindGroup(
                        2,
                        rhi::PipelineBindPoint::Compute,
                        &storage.downsample.pipeline()->getLayout(),
                        bindGroup,
                        {});
                    cmdList.setImmediateData(
                        &storage.downsample.pipeline()->getLayout(),
                        0,
                        std::span<const uint8_t>(
                            reinterpret_cast<const uint8_t*>(&constants),
                            sizeof(constants)));
                    cmdList.dispatch(groupCount.x, groupCount.y, 1u);
                    cmdList.endComputePass();
                }

                for (uint32_t step = 0u; step < data.iterations; ++step)
                {
                    const uint32_t srcMip = data.iterations - step;
                    const uint32_t dstMip = srcMip - 1u;
                    const bool finalStep = dstMip == 0u;
                    const uint2 srcResolution = mipResolution(data.halfResolution, srcMip);
                    const BloomUpsampleConstants constants = {
                        float2(1.0f / float(srcResolution.x), 1.0f / float(srcResolution.y)),
                        data.upsampleRadius,
                        finalStep ? kUpsampleFinalWeight : kUpsampleAccumulateWeight,
                        finalStep ? 0u : 1u
                    };

                    // 最后一步的 dst 是 mip0, 进入 pass 时已是 Storage_Write, 不需要转换
                    std::array<rhi::TextureBarrier, 2> barriers;
                    uint32_t barrierCount = 0u;
                    barriers[barrierCount++] = makeMipBarrier(
                        srcMip,
                        step == 0u ? rhi::ResourceState::Compute_Shader_Storage_Write : rhi::ResourceState::Compute_Shader_Storage,
                        rhi::ResourceState::Compute_Shader_Sampled);
                    if (!finalStep)
                    {
                        barriers[barrierCount++] = makeMipBarrier(
                            dstMip,
                            rhi::ResourceState::Compute_Shader_Sampled,
                            rhi::ResourceState::Compute_Shader_Storage);
                    }
                    cmdList.insertBarriers({}, { barriers.data(), barrierCount });

                    rhi::TextureView* src = context.getTexture(data.mips[srcMip]);
                    rhi::TextureView* dst = context.getTexture(data.mips[dstMip]);
                    auto* bindGroup = storage.upsample.getOrUpdateBindGroupForIndex(
                        renderBackend, data.viewId, step, [&](rhi::BindGroup& group)
                        {
                            PassBindGroupWriter writer(generated::kBloomUpsample_Bindings);
                            writer.setSampler("LinearClampSampler", sampler);
                            writer.setTexture("SrcTexture", src);
                            writer.setTexture("DstTexture", dst);
                            writer.apply(group);
                        }, sampler, src, dst);

                    const uint2 groupCount = dispatchGroupCountFor(mipResolution(data.halfResolution, dstMip));
                    cmdList.beginComputePass();
                    cmdList.bindPipeline(storage.upsample.pipeline());
                    cmdList.setBindGroup(
                        2,
                        rhi::PipelineBindPoint::Compute,
                        &storage.upsample.pipeline()->getLayout(),
                        bindGroup,
                        {});
                    cmdList.setImmediateData(
                        &storage.upsample.pipeline()->getLayout(),
                        0,
                        std::span<const uint8_t>(
                            reinterpret_cast<const uint8_t*>(&constants),
                            sizeof(constants)));
                    cmdList.dispatch(groupCount.x, groupCount.y, 1u);
                    cmdList.endComputePass();
                }
            },
            rg::PassFlags::Skip_Begin_Pass | rg::PassFlags::Skip_End_Pass);
    }
}
