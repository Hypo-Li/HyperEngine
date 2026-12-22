#include <Renderer/ViewState/SceneHistory.h>
#include <RenderBase/RenderBackend.h>
#include <utility>

namespace hyp
{
    SceneHistory::~SceneHistory() noexcept
    {
        mRenderBackend.getDeferredTaskQueue().push(
            [color0 = std::move(mSceneColorHistory[0]), color1 = std::move(mSceneColorHistory[1]),
             depth = std::move(mSceneDepthHistory), hzb0 = std::move(mSceneHZBHistory[0]),
             hzb1 = std::move(mSceneHZBHistory[1])]() mutable
            {
                color0.view = nullptr; color0.texture = nullptr;
                color1.view = nullptr; color1.texture = nullptr;
                depth.view = nullptr; depth.texture = nullptr;
                hzb0.view = nullptr; hzb0.texture = nullptr;
                hzb1.view = nullptr; hzb1.texture = nullptr;
            }, kMaxFramesInFlight);
    }

    void SceneHistory::ensureSceneColorHistory(uint2 extent)
    {
        if (extent.x == 0 || extent.y == 0)
            return;
        if (extent == mSceneColorHistoryExtent && mSceneColorHistory[0].texture)
            return;

        auto& device = mRenderBackend.getDevice();
        rhi::TextureDesc historyDesc;
        historyDesc.type = rhi::TextureType::Texture_2D;
        historyDesc.format = rhi::TextureFormat::RGBA16_SFLOAT;
        historyDesc.extent = { extent.x, extent.y, 1 };
        historyDesc.mipCount = 1;
        historyDesc.layerCount = 1;
        historyDesc.usage = rhi::TextureUsage::Color_Attachment | rhi::TextureUsage::Sampled | rhi::TextureUsage::Transfer_Dst;

        HistoryTexture newHistories[2];
        for (auto& history : newHistories)
        {
            history.texture = device.createTexture(historyDesc, rhi::MemoryType::Gpu_Only);
            history.view = history.texture->createView(rhi::makeTextureDefaultViewDesc(historyDesc));
        }

        // TextureView only keeps a raw reference to its Texture. Keep each old pair alive while
        // installing the replacement, then retire it after all in-flight frames have completed.
        HistoryTexture oldHistory0 = std::move(mSceneColorHistory[0]);
        HistoryTexture oldHistory1 = std::move(mSceneColorHistory[1]);
        mSceneColorHistory[0] = std::move(newHistories[0]);
        mSceneColorHistory[1] = std::move(newHistories[1]);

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

        mSceneColorHistoryExtent = extent;
        mSceneColorHistoryWriteIndex = 0;
        mSceneColorHistoryInitialized = false;
        // 尺寸变了(或者第一次创建)意味着旧纹理里的内容(如果有的话)跟这一帧的分辨率对不上,
        // 不能再拿去混——下一次 TAAPass 只能直接输出当前帧颜色, 直到这一帧写完一次新的 history
        mSceneColorHistoryValid = false;
    }

    void SceneHistory::prepareSceneColorHistory(rhi::CommandList& cmdList)
    {
        if (mSceneColorHistoryInitialized || !mSceneColorHistory[0].texture || !mSceneColorHistory[1].texture)
            return;

        rhi::TextureBarrier barriers[2];
        for (uint32_t i = 0; i < 2; ++i)
        {
            barriers[i].texture = mSceneColorHistory[i].texture.get();
            barriers[i].range = mSceneColorHistory[i].view->getDesc().range;
            barriers[i].oldState = rhi::ResourceState::None;
            barriers[i].newState = rhi::ResourceState::Shader_Sampled;
        }
        cmdList.insertBarriers({}, { barriers, 2 });

        mSceneColorHistoryInitialized = true;
    }

    void SceneHistory::ensureSceneDepthHistory(uint2 extent)
    {
        if (extent.x == 0 || extent.y == 0)
            return;
        if (extent == mSceneDepthHistoryExtent && mSceneDepthHistory.texture)
            return;

        auto& device = mRenderBackend.getDevice();
        rhi::TextureDesc historyDesc;
        historyDesc.type = rhi::TextureType::Texture_2D;
        historyDesc.format = rhi::TextureFormat::R32_SFLOAT;
        historyDesc.extent = { extent.x, extent.y, 1 };
        historyDesc.mipCount = 1;
        historyDesc.layerCount = 1;
        historyDesc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;

        HistoryTexture newHistory;
        newHistory.texture = device.createTexture(historyDesc, rhi::MemoryType::Gpu_Only);
        newHistory.view = newHistory.texture->createView(rhi::makeTextureDefaultViewDesc(historyDesc));

        HistoryTexture oldHistory = std::move(mSceneDepthHistory);
        mSceneDepthHistory = std::move(newHistory);

        if (oldHistory.texture)
        {
            mRenderBackend.getDeferredTaskQueue().push(
                [history = std::move(oldHistory)]() mutable
                {
                    history.view = nullptr;
                    history.texture = nullptr;
                },
                kMaxFramesInFlight
            );
        }

        mSceneDepthHistoryExtent = extent;
        mSceneDepthHistoryInitialized = false;
        mSceneDepthHistoryValid = false;
    }

    void SceneHistory::prepareSceneDepthHistory(rhi::CommandList& cmdList)
    {
        if (mSceneDepthHistoryInitialized || !mSceneDepthHistory.texture)
            return;

        rhi::TextureBarrier barrier;
        barrier.texture = mSceneDepthHistory.texture.get();
        barrier.range = mSceneDepthHistory.view->getDesc().range;
        barrier.oldState = rhi::ResourceState::None;
        barrier.newState = rhi::ResourceState::Shader_Sampled;
        cmdList.insertBarriers({}, { &barrier, 1 });

        mSceneDepthHistoryInitialized = true;
    }

    void SceneHistory::ensureSceneHZBHistory(uint2 sceneExtent, uint2 baseExtent, uint32_t mipCount)
    {
        if (sceneExtent.x == 0u || sceneExtent.y == 0u || mipCount == 0u)
        {
            resetSceneHZBHistory();
            return;
        }
        if (sceneExtent == mSceneHZBHistorySceneExtent && baseExtent == mSceneHZBHistoryBaseExtent
            && mipCount == mSceneHZBHistoryMipCount && mSceneHZBHistory[0].texture)
            return;

        rhi::TextureDesc desc;
        desc.type = rhi::TextureType::Texture_2D;
        desc.format = rhi::TextureFormat::RG32_SFLOAT;
        desc.extent = { baseExtent.x, baseExtent.y, 1u };
        desc.mipCount = mipCount;
        desc.layerCount = 1u;
        desc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;
        HistoryTexture histories[2];
        for (auto& history : histories)
        {
            history.texture = mRenderBackend.getDevice().createTexture(desc, rhi::MemoryType::Gpu_Only);
            history.view = history.texture->createView(rhi::makeTextureDefaultViewDesc(desc));
        }
        HistoryTexture old0 = std::move(mSceneHZBHistory[0]);
        HistoryTexture old1 = std::move(mSceneHZBHistory[1]);
        mSceneHZBHistory[0] = std::move(histories[0]);
        mSceneHZBHistory[1] = std::move(histories[1]);
        if (old0.texture || old1.texture)
        {
            mRenderBackend.getDeferredTaskQueue().push(
                [history0 = std::move(old0), history1 = std::move(old1)]() mutable
                {
                    history0.view = nullptr; history0.texture = nullptr;
                    history1.view = nullptr; history1.texture = nullptr;
                }, kMaxFramesInFlight);
        }
        mSceneHZBHistorySceneExtent = sceneExtent;
        mSceneHZBHistoryBaseExtent = baseExtent;
        mSceneHZBHistoryMipCount = mipCount;
        mSceneHZBHistoryWriteIndex = 0u;
        mSceneHZBHistoryInitialized = false;
        resetSceneHZBHistory();
    }

    void SceneHistory::prepareSceneHZBHistory(rhi::CommandList& cmdList)
    {
        if (mSceneHZBHistoryInitialized || !mSceneHZBHistory[0].texture || !mSceneHZBHistory[1].texture)
            return;
        rhi::TextureBarrier barriers[2];
        for (uint32_t i = 0; i < 2; ++i)
        {
            barriers[i].texture = mSceneHZBHistory[i].texture.get();
            barriers[i].range = mSceneHZBHistory[i].view->getDesc().range;
            barriers[i].oldState = rhi::ResourceState::None;
            barriers[i].newState = rhi::ResourceState::Shader_Sampled;
        }
        cmdList.insertBarriers({}, { barriers, 2 });
        mSceneHZBHistoryInitialized = true;
    }

}
