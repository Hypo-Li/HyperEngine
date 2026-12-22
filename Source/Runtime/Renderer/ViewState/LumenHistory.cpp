#include <Renderer/ViewState/LumenHistory.h>
#include <RenderBase/RenderBackend.h>
#include <utility>

namespace hyp
{
    LumenHistory::~LumenHistory() noexcept
    {
        mRenderBackend.getDeferredTaskQueue().push(
            [history1 = std::move(mDiffuseIndirectHistory[0]),
             history2 = std::move(mDiffuseIndirectHistory[1]),
             history3 = std::move(mShortRangeAOHistory[0]),
             history4 = std::move(mShortRangeAOHistory[1]),
             history5 = std::move(mRoughSpecularIndirectHistory[0]),
             history6 = std::move(mRoughSpecularIndirectHistory[1]),
             history7 = std::move(mScreenProbeLightingHistoryRadiance),
             history8 = std::move(mScreenProbeLightingHistorySceneDepth),
             history9 = std::move(mReflectionSpecularHistory[0]),
             history10 = std::move(mReflectionSpecularHistory[1]),
             history11 = std::move(mReflectionNumFramesHistory[0]),
             history12 = std::move(mReflectionNumFramesHistory[1])]() mutable
            {
                history1.view = nullptr; history1.texture = nullptr;
                history2.view = nullptr; history2.texture = nullptr;
                history3.view = nullptr; history3.texture = nullptr;
                history4.view = nullptr; history4.texture = nullptr;
                history5.view = nullptr; history5.texture = nullptr;
                history6.view = nullptr; history6.texture = nullptr;
                history7.view = nullptr; history7.texture = nullptr;
                history8.view = nullptr; history8.texture = nullptr;
                history9.view = nullptr; history9.texture = nullptr;
                history10.view = nullptr; history10.texture = nullptr;
                history11.view = nullptr; history11.texture = nullptr;
                history12.view = nullptr; history12.texture = nullptr;
            }, kMaxFramesInFlight);
    }

    void LumenHistory::notifyCameraCut() noexcept
    {
        resetDiffuseIndirectHistory();
        resetScreenProbeLightingHistory();
    }

    void LumenHistory::ensureDiffuseIndirectHistory(uint2 extent)
    {
        if (extent.x == 0 || extent.y == 0)
            return;
        if (extent == mDiffuseIndirectHistoryExtent && mDiffuseIndirectHistory[0].texture)
            return;

        auto& device = mRenderBackend.getDevice();
        rhi::TextureDesc historyDesc;
        historyDesc.type = rhi::TextureType::Texture_2D;
        historyDesc.format = rhi::TextureFormat::RGBA16_SFLOAT;
        historyDesc.extent = { extent.x, extent.y, 1 };
        historyDesc.mipCount = 1;
        historyDesc.layerCount = 1;
        // Storage(不是 Color_Attachment)——ScreenProbeTemporalFilterPass 是 compute pass,
        // 通过 UAV 写入这张纹理
        historyDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;

        HistoryTexture newHistories[2];
        for (auto& history : newHistories)
        {
            history.texture = device.createTexture(historyDesc, rhi::MemoryType::Gpu_Only);
            history.view = history.texture->createView(rhi::makeTextureDefaultViewDesc(historyDesc));
        }

        HistoryTexture oldHistory0 = std::move(mDiffuseIndirectHistory[0]);
        HistoryTexture oldHistory1 = std::move(mDiffuseIndirectHistory[1]);
        mDiffuseIndirectHistory[0] = std::move(newHistories[0]);
        mDiffuseIndirectHistory[1] = std::move(newHistories[1]);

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

        mDiffuseIndirectHistoryExtent = extent;
        mDiffuseIndirectHistoryWriteIndex = 0;
        mDiffuseIndirectHistoryInitialized = false;
        mDiffuseIndirectHistoryValid = false;
    }

    void LumenHistory::prepareDiffuseIndirectHistory(rhi::CommandList& cmdList)
    {
        if (mDiffuseIndirectHistoryInitialized || !mDiffuseIndirectHistory[0].texture || !mDiffuseIndirectHistory[1].texture)
            return;

        rhi::TextureBarrier barriers[2];
        for (uint32_t i = 0; i < 2; ++i)
        {
            barriers[i].texture = mDiffuseIndirectHistory[i].texture.get();
            barriers[i].range = mDiffuseIndirectHistory[i].view->getDesc().range;
            barriers[i].oldState = rhi::ResourceState::None;
            barriers[i].newState = rhi::ResourceState::Shader_Sampled;
        }
        cmdList.insertBarriers({}, { barriers, 2 });

        mDiffuseIndirectHistoryInitialized = true;
    }

    void LumenHistory::ensureShortRangeAOHistory(uint2 extent)
    {
        if (extent.x == 0 || extent.y == 0)
            return;
        if (extent == mShortRangeAOHistoryExtent && mShortRangeAOHistory[0].texture)
            return;

        auto& device = mRenderBackend.getDevice();
        rhi::TextureDesc historyDesc;
        historyDesc.type = rhi::TextureType::Texture_2D;
        historyDesc.format = rhi::TextureFormat::R32_UINT;
        historyDesc.extent = { extent.x, extent.y, 1 };
        historyDesc.mipCount = 1;
        historyDesc.layerCount = 1;
        historyDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;

        HistoryTexture newHistories[2];
        for (auto& history : newHistories)
        {
            history.texture = device.createTexture(historyDesc, rhi::MemoryType::Gpu_Only);
            history.view = history.texture->createView(rhi::makeTextureDefaultViewDesc(historyDesc));
        }

        HistoryTexture oldHistory0 = std::move(mShortRangeAOHistory[0]);
        HistoryTexture oldHistory1 = std::move(mShortRangeAOHistory[1]);
        mShortRangeAOHistory[0] = std::move(newHistories[0]);
        mShortRangeAOHistory[1] = std::move(newHistories[1]);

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

        mShortRangeAOHistoryExtent = extent;
        mShortRangeAOHistoryWriteIndex = 0;
        mShortRangeAOHistoryInitialized = false;
    }

    void LumenHistory::prepareShortRangeAOHistory(rhi::CommandList& cmdList)
    {
        if (mShortRangeAOHistoryInitialized || !mShortRangeAOHistory[0].texture || !mShortRangeAOHistory[1].texture)
            return;

        rhi::TextureBarrier barriers[2];
        for (uint32_t i = 0; i < 2; ++i)
        {
            barriers[i].texture = mShortRangeAOHistory[i].texture.get();
            barriers[i].range = mShortRangeAOHistory[i].view->getDesc().range;
            barriers[i].oldState = rhi::ResourceState::None;
            barriers[i].newState = rhi::ResourceState::Shader_Sampled;
        }
        cmdList.insertBarriers({}, { barriers, 2 });

        mShortRangeAOHistoryInitialized = true;
    }

    void LumenHistory::ensureRoughSpecularIndirectHistory(uint2 extent)
    {
        if (extent.x == 0 || extent.y == 0)
            return;
        if (extent == mRoughSpecularIndirectHistoryExtent && mRoughSpecularIndirectHistory[0].texture)
            return;

        auto& device = mRenderBackend.getDevice();
        rhi::TextureDesc historyDesc;
        historyDesc.type = rhi::TextureType::Texture_2D;
        historyDesc.format = rhi::TextureFormat::RGBA16_SFLOAT;
        historyDesc.extent = { extent.x, extent.y, 1 };
        historyDesc.mipCount = 1;
        historyDesc.layerCount = 1;
        historyDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;

        HistoryTexture newHistories[2];
        for (auto& history : newHistories)
        {
            history.texture = device.createTexture(historyDesc, rhi::MemoryType::Gpu_Only);
            history.view = history.texture->createView(rhi::makeTextureDefaultViewDesc(historyDesc));
        }

        HistoryTexture oldHistory0 = std::move(mRoughSpecularIndirectHistory[0]);
        HistoryTexture oldHistory1 = std::move(mRoughSpecularIndirectHistory[1]);
        mRoughSpecularIndirectHistory[0] = std::move(newHistories[0]);
        mRoughSpecularIndirectHistory[1] = std::move(newHistories[1]);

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

        mRoughSpecularIndirectHistoryExtent = extent;
        mRoughSpecularIndirectHistoryWriteIndex = 0;
        mRoughSpecularIndirectHistoryInitialized = false;
    }

    void LumenHistory::prepareRoughSpecularIndirectHistory(rhi::CommandList& cmdList)
    {
        if (mRoughSpecularIndirectHistoryInitialized || !mRoughSpecularIndirectHistory[0].texture || !mRoughSpecularIndirectHistory[1].texture)
            return;

        rhi::TextureBarrier barriers[2];
        for (uint32_t i = 0; i < 2; ++i)
        {
            barriers[i].texture = mRoughSpecularIndirectHistory[i].texture.get();
            barriers[i].range = mRoughSpecularIndirectHistory[i].view->getDesc().range;
            barriers[i].oldState = rhi::ResourceState::None;
            barriers[i].newState = rhi::ResourceState::Shader_Sampled;
        }
        cmdList.insertBarriers({}, { barriers, 2 });

        mRoughSpecularIndirectHistoryInitialized = true;
    }

    void LumenHistory::ensureScreenProbeLightingHistory(uint2 radianceExtent, uint2 depthExtent)
    {
        if (radianceExtent.x == 0 || radianceExtent.y == 0 || depthExtent.x == 0 || depthExtent.y == 0)
            return;
        if (radianceExtent == mScreenProbeLightingHistoryRadianceExtent
            && depthExtent == mScreenProbeLightingHistoryDepthExtent
            && mScreenProbeLightingHistoryRadiance.texture
            && mScreenProbeLightingHistorySceneDepth.texture)
            return;

        auto& device = mRenderBackend.getDevice();

        rhi::TextureDesc radianceDesc;
        radianceDesc.type = rhi::TextureType::Texture_2D;
        radianceDesc.format = rhi::TextureFormat::RG11B10_UFLOAT;
        radianceDesc.extent = { radianceExtent.x, radianceExtent.y, 1 };
        radianceDesc.mipCount = 1;
        radianceDesc.layerCount = 1;
        radianceDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;

        rhi::TextureDesc depthDesc;
        depthDesc.type = rhi::TextureType::Texture_2D;
        depthDesc.format = rhi::TextureFormat::R32_SFLOAT;
        depthDesc.extent = { depthExtent.x, depthExtent.y, 1 };
        depthDesc.mipCount = 1;
        depthDesc.layerCount = 1;
        depthDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;

        HistoryTexture newRadiance;
        newRadiance.texture = device.createTexture(radianceDesc, rhi::MemoryType::Gpu_Only);
        newRadiance.view = newRadiance.texture->createView(rhi::makeTextureDefaultViewDesc(radianceDesc));

        HistoryTexture newDepth;
        newDepth.texture = device.createTexture(depthDesc, rhi::MemoryType::Gpu_Only);
        newDepth.view = newDepth.texture->createView(rhi::makeTextureDefaultViewDesc(depthDesc));

        HistoryTexture oldRadiance = std::move(mScreenProbeLightingHistoryRadiance);
        HistoryTexture oldDepth = std::move(mScreenProbeLightingHistorySceneDepth);
        mScreenProbeLightingHistoryRadiance = std::move(newRadiance);
        mScreenProbeLightingHistorySceneDepth = std::move(newDepth);

        if (oldRadiance.texture || oldDepth.texture)
        {
            mRenderBackend.getDeferredTaskQueue().push(
                [radiance = std::move(oldRadiance), depth = std::move(oldDepth)]() mutable
                {
                    radiance.view = nullptr;
                    radiance.texture = nullptr;
                    depth.view = nullptr;
                    depth.texture = nullptr;
                },
                kMaxFramesInFlight
            );
        }

        mScreenProbeLightingHistoryRadianceExtent = radianceExtent;
        mScreenProbeLightingHistoryDepthExtent = depthExtent;
        mScreenProbeLightingHistoryInitialized = false;
        mScreenProbeLightingHistoryValid = false;
    }

    void LumenHistory::prepareScreenProbeLightingHistory(rhi::CommandList& cmdList)
    {
        if (mScreenProbeLightingHistoryInitialized
            || !mScreenProbeLightingHistoryRadiance.texture
            || !mScreenProbeLightingHistorySceneDepth.texture)
            return;

        rhi::TextureBarrier barriers[2];
        barriers[0].texture = mScreenProbeLightingHistoryRadiance.texture.get();
        barriers[0].range = mScreenProbeLightingHistoryRadiance.view->getDesc().range;
        barriers[0].oldState = rhi::ResourceState::None;
        barriers[0].newState = rhi::ResourceState::Shader_Sampled;
        barriers[1].texture = mScreenProbeLightingHistorySceneDepth.texture.get();
        barriers[1].range = mScreenProbeLightingHistorySceneDepth.view->getDesc().range;
        barriers[1].oldState = rhi::ResourceState::None;
        barriers[1].newState = rhi::ResourceState::Shader_Sampled;
        cmdList.insertBarriers({}, { barriers, 2 });

        mScreenProbeLightingHistoryInitialized = true;
    }

    void LumenHistory::ensureReflectionHistory(uint2 extent)
    {
        if (extent.x == 0 || extent.y == 0)
            return;
        if (extent == mReflectionHistoryExtent && mReflectionSpecularHistory[0].texture)
            return;

        auto& device = mRenderBackend.getDevice();

        rhi::TextureDesc specularDesc;
        specularDesc.type = rhi::TextureType::Texture_2D;
        specularDesc.format = rhi::TextureFormat::RGBA16_SFLOAT;
        specularDesc.extent = { extent.x, extent.y, 1 };
        specularDesc.mipCount = 1;
        specularDesc.layerCount = 1;
        specularDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;

        rhi::TextureDesc numFramesDesc;
        numFramesDesc.type = rhi::TextureType::Texture_2D;
        numFramesDesc.format = rhi::TextureFormat::R8_UNORM;
        numFramesDesc.extent = { extent.x, extent.y, 1 };
        numFramesDesc.mipCount = 1;
        numFramesDesc.layerCount = 1;
        numFramesDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;

        HistoryTexture newSpecular[2];
        HistoryTexture newNumFrames[2];
        for (uint32_t i = 0; i < 2; ++i)
        {
            newSpecular[i].texture = device.createTexture(specularDesc, rhi::MemoryType::Gpu_Only);
            newSpecular[i].view = newSpecular[i].texture->createView(rhi::makeTextureDefaultViewDesc(specularDesc));
            newNumFrames[i].texture = device.createTexture(numFramesDesc, rhi::MemoryType::Gpu_Only);
            newNumFrames[i].view = newNumFrames[i].texture->createView(rhi::makeTextureDefaultViewDesc(numFramesDesc));
        }

        HistoryTexture oldSpecular0 = std::move(mReflectionSpecularHistory[0]);
        HistoryTexture oldSpecular1 = std::move(mReflectionSpecularHistory[1]);
        HistoryTexture oldNumFrames0 = std::move(mReflectionNumFramesHistory[0]);
        HistoryTexture oldNumFrames1 = std::move(mReflectionNumFramesHistory[1]);
        mReflectionSpecularHistory[0] = std::move(newSpecular[0]);
        mReflectionSpecularHistory[1] = std::move(newSpecular[1]);
        mReflectionNumFramesHistory[0] = std::move(newNumFrames[0]);
        mReflectionNumFramesHistory[1] = std::move(newNumFrames[1]);

        if (oldSpecular0.texture || oldSpecular1.texture || oldNumFrames0.texture || oldNumFrames1.texture)
        {
            mRenderBackend.getDeferredTaskQueue().push(
                [specular0 = std::move(oldSpecular0), specular1 = std::move(oldSpecular1),
                 numFrames0 = std::move(oldNumFrames0), numFrames1 = std::move(oldNumFrames1)]() mutable
                {
                    specular0.view = nullptr;
                    specular0.texture = nullptr;
                    specular1.view = nullptr;
                    specular1.texture = nullptr;
                    numFrames0.view = nullptr;
                    numFrames0.texture = nullptr;
                    numFrames1.view = nullptr;
                    numFrames1.texture = nullptr;
                },
                kMaxFramesInFlight
            );
        }

        mReflectionHistoryExtent = extent;
        mReflectionHistoryWriteIndex = 0;
        mReflectionHistoryInitialized = false;
        mReflectionHistoryValid = false;
    }

    void LumenHistory::prepareReflectionHistory(rhi::CommandList& cmdList)
    {
        if (mReflectionHistoryInitialized
            || !mReflectionSpecularHistory[0].texture || !mReflectionSpecularHistory[1].texture
            || !mReflectionNumFramesHistory[0].texture || !mReflectionNumFramesHistory[1].texture)
            return;

        rhi::TextureBarrier barriers[4];
        barriers[0].texture = mReflectionSpecularHistory[0].texture.get();
        barriers[0].range = mReflectionSpecularHistory[0].view->getDesc().range;
        barriers[1].texture = mReflectionSpecularHistory[1].texture.get();
        barriers[1].range = mReflectionSpecularHistory[1].view->getDesc().range;
        barriers[2].texture = mReflectionNumFramesHistory[0].texture.get();
        barriers[2].range = mReflectionNumFramesHistory[0].view->getDesc().range;
        barriers[3].texture = mReflectionNumFramesHistory[1].texture.get();
        barriers[3].range = mReflectionNumFramesHistory[1].view->getDesc().range;
        for (auto& barrier : barriers)
        {
            barrier.oldState = rhi::ResourceState::None;
            barrier.newState = rhi::ResourceState::Shader_Sampled;
        }
        cmdList.insertBarriers({}, { barriers, 4 });

        mReflectionHistoryInitialized = true;
    }
}
