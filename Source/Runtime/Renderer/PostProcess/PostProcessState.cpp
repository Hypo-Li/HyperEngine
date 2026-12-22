#include <Renderer/PostProcess/PostProcessState.h>

#include <RenderBase/RenderBackend.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace hyp
{
    static constexpr uint32_t kColorGradingLutSize = 32;
    static constexpr uint32_t kExposureCompensationCurveSampleCount = 128;

    PostProcessState::PostProcessState(RenderBackend& renderBackend, uint32_t viewId, const PostProcessSettings& settings) :
        mRenderBackend(renderBackend),
        mViewId(viewId),
        mSettings(settings)
    {

        auto& device = mRenderBackend.getDevice();

        rhi::TextureDesc lutDesc;
        lutDesc.type = rhi::TextureType::Texture_3D;
        lutDesc.format = rhi::TextureFormat::RGBA8_UNORM;
        lutDesc.extent = { kColorGradingLutSize, kColorGradingLutSize, kColorGradingLutSize };
        lutDesc.mipCount = 1;
        lutDesc.layerCount = 1;
        lutDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;
        mColorGradingLut = device.createTexture(lutDesc, rhi::MemoryType::Gpu_Only);
        mColorGradingLutView = mColorGradingLut->createView(rhi::makeTextureDefaultViewDesc(lutDesc));

        rhi::BufferDesc exposureDesc;
        exposureDesc.size = sizeof(float4);
        exposureDesc.usage = rhi::BufferUsage::Storage |
            rhi::BufferUsage::Transfer_Src |
            rhi::BufferUsage::Transfer_Dst;
        mAutoExposureDataBuffer = device.createBuffer(exposureDesc, rhi::MemoryType::Gpu_Only);
        mAutoExposureDataBuffer->setDebugName("AutoExposureData"_hs(mViewId));

        rhi::BufferDesc exposureCurveDesc;
        exposureCurveDesc.size = sizeof(float) * kExposureCompensationCurveSampleCount;
        exposureCurveDesc.usage = rhi::BufferUsage::Uniform | rhi::BufferUsage::Transfer_Dst;
        mExposureCompensationCurveBuffer = device.createBuffer(exposureCurveDesc, rhi::MemoryType::Gpu_Only);
        mExposureCompensationCurveBuffer->setDebugName("ExposureCompensationCurve"_hs(mViewId));

        rhi::BufferDesc readbackDesc;
        readbackDesc.size = sizeof(float4);
        readbackDesc.usage = rhi::BufferUsage::Transfer_Dst;
        for (uint32_t i = 0; i < mAutoExposureReadbackBuffers.size(); ++i)
        {
            auto& readbackBuffer = mAutoExposureReadbackBuffers[i];
            readbackBuffer = device.createBuffer(
                readbackDesc,
                rhi::MemoryType::Gpu_To_Cpu);
            // ring 里三个 buffer 分别带上环内下标——同名的话, 校验层/图形调试器报错时没法区分
            // 具体是哪一个物理 buffer。
            readbackBuffer->setDebugName("AutoExposureReadback"_hs(mViewId)(i));
        }
    }

    PostProcessState::~PostProcessState() noexcept
    {
        mRenderBackend.getDeferredTaskQueue().push(
            [lut = std::move(mColorGradingLut), lutView = std::move(mColorGradingLutView),
             autoExposure = std::move(mAutoExposureDataBuffer),
             exposureCurve = std::move(mExposureCompensationCurveBuffer),
             autoExposureReadbacks = std::move(mAutoExposureReadbackBuffers),
             ao0 = std::move(mAOHistory[0]), ao1 = std::move(mAOHistory[1])]() mutable
            {
                lutView = nullptr; lut = nullptr;
                autoExposure = nullptr; exposureCurve = nullptr;
                for (auto& readback : autoExposureReadbacks) readback = nullptr;
                ao0.view = nullptr; ao0.texture = nullptr;
                ao1.view = nullptr; ao1.texture = nullptr;
            }, kMaxFramesInFlight);
    }

    void PostProcessState::setPostProcessSettings(const PostProcessSettings& settings) noexcept
    {
        const bool aoEnabled =
            !mSettings.ambientOcclusion.enabled && settings.ambientOcclusion.enabled;
        const bool exposureCurveChanged =
            mSettings.exposure.useExposureCompensationCurve != settings.exposure.useExposureCompensationCurve
            || mSettings.exposure.exposureCompensationCurve != settings.exposure.exposureCompensationCurve
            || mSettings.exposure.histogramMinEV100 != settings.exposure.histogramMinEV100
            || mSettings.exposure.histogramMaxEV100 != settings.exposure.histogramMaxEV100;
        // ColorGradingSettings 还没有接完整, 暂时不做逐字段比较, 调用即视为"设置变了"; 调用方
        // (编辑器 UI / 反序列化)需要自己保证不在参数没变的情况下调用, 避免每帧都重建 LUT
        mSettings = settings;
        if (aoEnabled)
            resetAOHistory();
        mColorGradingLutDirty = true;
        mAutoExposureHistoryValid = false;
        mExposureCompensationCurveDirty |= exposureCurveChanged;
    }

    void PostProcessState::notifyCameraCut() noexcept
    {
        resetAOHistory();
    }

    void PostProcessState::prepareColorGradingLut(rhi::CommandList& cmdList)
    {
        if (mColorGradingLutInitialized)
            return;

        rhi::TextureBarrier barrier;
        barrier.texture = mColorGradingLut.get();
        barrier.range = mColorGradingLutView->getDesc().range;
        barrier.oldState = rhi::ResourceState::None;
        barrier.newState = rhi::ResourceState::Shader_Sampled;
        cmdList.insertBarriers({}, { &barrier, 1 });

        mColorGradingLutInitialized = true;
    }

    void PostProcessState::prepareAutoExposureData(rhi::CommandList& cmdList)
    {
        if (mAutoExposureDataInitialized)
            return;

        constexpr float4 kInitialExposure(1.0f);
        auto allocation = mRenderBackend.getStagingAllocator().forceAllocate(sizeof(kInitialExposure));
        std::memcpy(allocation.mappedData, &kInitialExposure, sizeof(kInitialExposure));

        rhi::BufferBarrier preBarrier;
        preBarrier.buffer = mAutoExposureDataBuffer.get();
        preBarrier.offset = 0;
        preBarrier.size = sizeof(kInitialExposure);
        preBarrier.oldState = rhi::ResourceState::None;
        preBarrier.newState = rhi::ResourceState::Transfer_Dst;
        cmdList.insertBarriers({ &preBarrier, 1 });

        rhi::BufferCopyRegion copyRegion;
        copyRegion.srcOffset = allocation.offset;
        copyRegion.dstOffset = 0;
        copyRegion.size = sizeof(kInitialExposure);
        cmdList.copyBuffer(allocation.buffer, mAutoExposureDataBuffer.get(), { &copyRegion, 1 });

        rhi::BufferBarrier postBarrier;
        postBarrier.buffer = mAutoExposureDataBuffer.get();
        postBarrier.offset = 0;
        postBarrier.size = sizeof(kInitialExposure);
        postBarrier.oldState = rhi::ResourceState::Transfer_Dst;
        postBarrier.newState = rhi::ResourceState::Shader_Storage_Read;
        cmdList.insertBarriers({ &postBarrier, 1 });

        mAutoExposureDataInitialized = true;
    }

    void PostProcessState::prepareExposureCompensationCurve(rhi::CommandList& cmdList)
    {
        if (!mExposureCompensationCurveDirty)
            return;

        std::array<float, kExposureCompensationCurveSampleCount> samples{};
        const ExposureSettings& exposure = mSettings.exposure;
        const float minEV100 = exposure.histogramMinEV100;
        const float maxEV100 = std::max(exposure.histogramMaxEV100, minEV100 + 1.0f);
        for (uint32_t i = 0; i < kExposureCompensationCurveSampleCount; ++i)
        {
            const float t = static_cast<float>(i) /
                static_cast<float>(kExposureCompensationCurveSampleCount - 1u);
            samples[i] = exposure.useExposureCompensationCurve
                ? exposure.exposureCompensationCurve.evaluate(minEV100 + (maxEV100 - minEV100) * t)
                : 0.0f;
        }

        auto allocation = mRenderBackend.getStagingAllocator().forceAllocate(sizeof(samples));
        std::memcpy(allocation.mappedData, samples.data(), sizeof(samples));

        rhi::BufferBarrier preBarrier;
        preBarrier.buffer = mExposureCompensationCurveBuffer.get();
        preBarrier.offset = 0;
        preBarrier.size = sizeof(samples);
        preBarrier.oldState = mExposureCompensationCurveBufferInitialized
            ? rhi::ResourceState::Shader_Uniform
            : rhi::ResourceState::None;
        preBarrier.newState = rhi::ResourceState::Transfer_Dst;
        cmdList.insertBarriers({ &preBarrier, 1 });

        rhi::BufferCopyRegion copyRegion;
        copyRegion.srcOffset = allocation.offset;
        copyRegion.dstOffset = 0;
        copyRegion.size = sizeof(samples);
        cmdList.copyBuffer(allocation.buffer, mExposureCompensationCurveBuffer.get(), { &copyRegion, 1 });

        rhi::BufferBarrier postBarrier;
        postBarrier.buffer = mExposureCompensationCurveBuffer.get();
        postBarrier.offset = 0;
        postBarrier.size = sizeof(samples);
        postBarrier.oldState = rhi::ResourceState::Transfer_Dst;
        postBarrier.newState = rhi::ResourceState::Shader_Uniform;
        cmdList.insertBarriers({ &postBarrier, 1 });

        mExposureCompensationCurveBufferInitialized = true;
        mExposureCompensationCurveDirty = false;
    }

    PostProcessState::PreExposureResult PostProcessState::updatePreExposure(uint32_t frameIndex) noexcept
    {
        if (mPreExposureFrameIndex != frameIndex)
        {
            mPreExposureFrameIndex = frameIndex;
            mPrevPreExposure = mPreExposure;
            if (!mSettings.exposure.enabled)
            {
                mPreExposure = 1.0f;
            }
            else if (mSettings.exposure.mode == ExposureMode::Manual)
            {
                constexpr float kLensAttenuation = 0.78f;
                constexpr float kISOSaturationSpeedConstant = 0.78f;
                const float luminanceMax = kISOSaturationSpeedConstant / kLensAttenuation;
                const float aperture = std::max(mSettings.exposure.aperture, 0.001f);
                const float shutterTime = std::max(mSettings.exposure.shutterSpeed, 0.000001f);
                const float iso = std::max(mSettings.exposure.iso, 1.0f);
                const float ev100 = std::log2(aperture * aperture / shutterTime * 100.0f / iso);
                mPreExposure = std::exp2(mSettings.exposure.exposureCompensation) /
                    (luminanceMax * std::exp2(ev100));
            }
            else
            {
                mPreExposure = *mAutoExposureReadbackValue;
            }
            mPreExposure = std::max(mPreExposure, 0.0001f);
        }

        return { mPreExposure, mPrevPreExposure };
    }

    void PostProcessState::ensureAOHistory(uint2 extent)
    {
        if (extent.x == 0 || extent.y == 0)
            return;
        if (extent == mAOHistoryExtent && mAOHistory[0].texture)
            return;

        auto& device = mRenderBackend.getDevice();
        rhi::TextureDesc historyDesc;
        historyDesc.type = rhi::TextureType::Texture_2D;
        historyDesc.format = rhi::TextureFormat::R8_UNORM;
        historyDesc.extent = { extent.x, extent.y, 1 };
        historyDesc.mipCount = 1;
        historyDesc.layerCount = 1;
        // Storage(不是 Color_Attachment)——AOTemporalFilterPass 是 compute pass, 通过 UAV
        // 写入这张纹理, 不是 graphics attachment 输出
        historyDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;

        HistoryTexture newHistories[2];
        for (auto& history : newHistories)
        {
            history.texture = device.createTexture(historyDesc, rhi::MemoryType::Gpu_Only);
            history.view = history.texture->createView(rhi::makeTextureDefaultViewDesc(historyDesc));
        }

        HistoryTexture oldHistory0 = std::move(mAOHistory[0]);
        HistoryTexture oldHistory1 = std::move(mAOHistory[1]);
        mAOHistory[0] = std::move(newHistories[0]);
        mAOHistory[1] = std::move(newHistories[1]);

        if (oldHistory0.texture || oldHistory1.texture)
        {
            mRenderBackend.getDeferredTaskQueue().push(
                [history0 = std::move(oldHistory0), history1 = std::move(oldHistory1)]() mutable
                {
                    history0.view = nullptr;
                    history0.texture = nullptr;
                    history1.view = nullptr;
                    history1.texture = nullptr;
                },
                kMaxFramesInFlight
            );
        }

        mAOHistoryExtent = extent;
        mAOHistoryWriteIndex = 0;
        mAOHistoryInitialized = false;
        mAOHistoryValid = false;
    }

    void PostProcessState::prepareAOHistory(rhi::CommandList& cmdList)
    {
        if (mAOHistoryInitialized || !mAOHistory[0].texture || !mAOHistory[1].texture)
            return;

        rhi::TextureBarrier barriers[2];
        for (uint32_t i = 0; i < 2; ++i)
        {
            barriers[i].texture = mAOHistory[i].texture.get();
            barriers[i].range = mAOHistory[i].view->getDesc().range;
            barriers[i].oldState = rhi::ResourceState::None;
            barriers[i].newState = rhi::ResourceState::Shader_Sampled;
        }
        cmdList.insertBarriers({}, { barriers, 2 });

        mAOHistoryInitialized = true;
    }


}
