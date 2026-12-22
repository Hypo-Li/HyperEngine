#pragma once
#include <Renderer/ViewState/CloudHistory.h>
#include <Renderer/ViewState/LumenHistory.h>
#include <Renderer/ViewState/SceneHistory.h>

namespace hyp
{
    class ViewRenderState
    {
    public:
        explicit ViewRenderState(RenderBackend& backend) noexcept : mCloudHistory(backend), mLumenHistory(backend), mSceneHistory(backend) {}
        CloudHistory& getCloudHistory() noexcept { return mCloudHistory; }
        LumenHistory& getLumenHistory() noexcept { return mLumenHistory; }
        SceneHistory& getSceneHistory() noexcept { return mSceneHistory; }
        void setFrameIndex(uint32_t frameIndex) noexcept
        {
            mCloudHistory.setFrameIndex(frameIndex);
            mLumenHistory.setFrameIndex(frameIndex);
            mSceneHistory.setFrameIndex(frameIndex);
        }
        void notifyCameraCut() noexcept
        {
            mCloudHistory.notifyCameraCut();
            mLumenHistory.notifyCameraCut();
            mSceneHistory.notifyCameraCut();
        }
    private:
        CloudHistory mCloudHistory;
        LumenHistory mLumenHistory;
        SceneHistory mSceneHistory;
    };
}
