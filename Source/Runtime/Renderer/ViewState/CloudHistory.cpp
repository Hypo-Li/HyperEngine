#include <Renderer/ViewState/CloudHistory.h>
#include <RenderBase/RenderBackend.h>
#include <utility>

namespace hyp
{
    CloudHistory::~CloudHistory() noexcept
    {
        mRenderBackend.getDeferredTaskQueue().push(
            [history0 = std::move(mCloudColorHistory[0]),
             history1 = std::move(mCloudColorHistory[1]),
             history2 = std::move(mCloudColorNearHistory[0]),
             history3 = std::move(mCloudColorNearHistory[1]),
             history4 = std::move(mCloudDepthHistory[0]),
             history5 = std::move(mCloudDepthHistory[1])]() mutable
            {
                history0.view = nullptr; history0.texture = nullptr;
                history1.view = nullptr; history1.texture = nullptr;
                history2.view = nullptr; history2.texture = nullptr;
                history3.view = nullptr; history3.texture = nullptr;
                history4.view = nullptr; history4.texture = nullptr;
                history5.view = nullptr; history5.texture = nullptr;
            }, kMaxFramesInFlight);
    }

    void CloudHistory::notifyCameraCut() noexcept
    {
        resetCloudColorHistory();
        resetCloudDepthHistory();
    }

    void CloudHistory::ensureCloudColorHistory(uint2 extent)
    {
        if (extent.x == 0 || extent.y == 0)
            return;
        if (extent == mCloudColorHistoryExtent && mCloudColorHistory[0].texture)
            return;

        auto& device = mRenderBackend.getDevice();
        rhi::TextureDesc historyDesc;
        historyDesc.type = rhi::TextureType::Texture_2D;
        historyDesc.format = rhi::TextureFormat::RGBA16_SFLOAT;
        historyDesc.extent = { extent.x, extent.y, 1 };
        historyDesc.mipCount = 1;
        historyDesc.layerCount = 1;
        historyDesc.usage = rhi::TextureUsage::Color_Attachment | rhi::TextureUsage::Sampled;

        HistoryTexture newHistories[2];
        for (auto& history : newHistories)
        {
            history.texture = device.createTexture(historyDesc, rhi::MemoryType::Gpu_Only);
            history.view = history.texture->createView(rhi::makeTextureDefaultViewDesc(historyDesc));
        }

        HistoryTexture newNearHistories[2];
        for (auto& history : newNearHistories)
        {
            history.texture = device.createTexture(historyDesc, rhi::MemoryType::Gpu_Only);
            history.view = history.texture->createView(rhi::makeTextureDefaultViewDesc(historyDesc));
        }

        // TextureView only keeps a raw reference to its Texture. Keep each old pair alive while
        // installing the replacement, then retire it after all in-flight frames have completed.
        HistoryTexture oldHistory0 = std::move(mCloudColorHistory[0]);
        HistoryTexture oldHistory1 = std::move(mCloudColorHistory[1]);
        HistoryTexture oldNearHistory0 = std::move(mCloudColorNearHistory[0]);
        HistoryTexture oldNearHistory1 = std::move(mCloudColorNearHistory[1]);
        mCloudColorHistory[0] = std::move(newHistories[0]);
        mCloudColorHistory[1] = std::move(newHistories[1]);
        mCloudColorNearHistory[0] = std::move(newNearHistories[0]);
        mCloudColorNearHistory[1] = std::move(newNearHistories[1]);

        if (oldHistory0.texture || oldHistory1.texture)
        {
            mRenderBackend.getDeferredTaskQueue().push(
                [history0 = std::move(oldHistory0), history1 = std::move(oldHistory1), near0 = std::move(oldNearHistory0), near1 = std::move(oldNearHistory1)]() mutable
                {
                    history0.view = nullptr;
                    history0.texture = nullptr;
                    history1.view = nullptr;
                    history1.texture = nullptr;
                    near0.view = nullptr; near0.texture = nullptr;
                    near1.view = nullptr; near1.texture = nullptr;
                },
                kMaxFramesInFlight
            );
        }

        mCloudColorHistoryExtent = extent;
        mCloudColorHistoryWriteIndex = 0;
        mCloudColorHistoryInitialized = false;
        // 尺寸变了(或者第一次创建)意味着旧纹理里的内容(如果有的话)跟这一帧的分辨率对不上,
        // 不能再拿去混——下一次 TAAPass 只能直接输出当前帧颜色, 直到这一帧写完一次新的 history
        mCloudColorHistoryValid = false;
    }

    void CloudHistory::prepareCloudColorHistory(rhi::CommandList& cmdList)
    {
        if (mCloudColorHistoryInitialized || !mCloudColorHistory[0].texture || !mCloudColorHistory[1].texture)
            return;

        rhi::TextureBarrier barriers[4];
        for (uint32_t i = 0; i < 2; ++i)
        {
            barriers[i].texture = mCloudColorHistory[i].texture.get();
            barriers[i].range = mCloudColorHistory[i].view->getDesc().range;
            barriers[i].oldState = rhi::ResourceState::None;
            barriers[i].newState = rhi::ResourceState::Shader_Sampled;
            barriers[i + 2].texture = mCloudColorNearHistory[i].texture.get();
            barriers[i + 2].range = mCloudColorNearHistory[i].view->getDesc().range;
            barriers[i + 2].oldState = rhi::ResourceState::None;
            barriers[i + 2].newState = rhi::ResourceState::Shader_Sampled;
        }
        cmdList.insertBarriers({}, { barriers, 4 });

        mCloudColorHistoryInitialized = true;
    }

    void CloudHistory::ensureCloudDepthHistory(uint2 extent)
    {
        if (extent.x == 0 || extent.y == 0)
            return;
        if (extent == mCloudDepthHistoryExtent && mCloudDepthHistory[0].texture)
            return;

        auto& device = mRenderBackend.getDevice();
        rhi::TextureDesc historyDesc;
        historyDesc.type = rhi::TextureType::Texture_2D;
        historyDesc.format = rhi::TextureFormat::RGBA16_SFLOAT;
        historyDesc.extent = { extent.x, extent.y, 1 };
        historyDesc.mipCount = 1;
        historyDesc.layerCount = 1;
        historyDesc.usage = rhi::TextureUsage::Color_Attachment | rhi::TextureUsage::Sampled;

        HistoryTexture newHistories[2];
        for (auto& history : newHistories)
        {
            history.texture = device.createTexture(historyDesc, rhi::MemoryType::Gpu_Only);
            history.view = history.texture->createView(rhi::makeTextureDefaultViewDesc(historyDesc));
        }

        // TextureView only keeps a raw reference to its Texture. Keep each old pair alive while
        // installing the replacement, then retire it after all in-flight frames have completed.
        HistoryTexture oldHistory0 = std::move(mCloudDepthHistory[0]);
        HistoryTexture oldHistory1 = std::move(mCloudDepthHistory[1]);
        mCloudDepthHistory[0] = std::move(newHistories[0]);
        mCloudDepthHistory[1] = std::move(newHistories[1]);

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

        mCloudDepthHistoryExtent = extent;
        mCloudDepthHistoryWriteIndex = 0;
        mCloudDepthHistoryInitialized = false;
        // 尺寸变了(或者第一次创建)意味着旧纹理里的内容(如果有的话)跟这一帧的分辨率对不上,
        // 不能再拿去混——下一次 TAAPass 只能直接输出当前帧颜色, 直到这一帧写完一次新的 history
        mCloudDepthHistoryValid = false;
    }

    void CloudHistory::prepareCloudDepthHistory(rhi::CommandList& cmdList)
    {
        if (mCloudDepthHistoryInitialized || !mCloudDepthHistory[0].texture || !mCloudDepthHistory[1].texture)
            return;

        rhi::TextureBarrier barriers[2];
        for (uint32_t i = 0; i < 2; ++i)
        {
            barriers[i].texture = mCloudDepthHistory[i].texture.get();
            barriers[i].range = mCloudDepthHistory[i].view->getDesc().range;
            barriers[i].oldState = rhi::ResourceState::None;
            barriers[i].newState = rhi::ResourceState::Shader_Sampled;
        }
        cmdList.insertBarriers({}, { barriers, 2 });

        mCloudDepthHistoryInitialized = true;
    }

}
