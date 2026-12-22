#pragma once
#include <Core/Common/Api.h>
#include <array>
#include <memory>

#include <RHI/Texture.h>
#include <RHI/Buffer.h>
#include <RHI/CommandList.h>
#include <RenderBase/RenderBaseDefines.h>

#include <Renderer/PostProcess/PostProcessSettings.h>

namespace hyp
{
    class RenderBackend;

    // 一个相机视图的后处理渲染状态: PostProcessSettings 本身 + 围绕它的常驻 GPU 资源
    // (Color Grading LUT、AutoExposure buffer、TAA/AO 的 ping-pong history)。跟 CameraProxy
    // 是组合关系, 不是通过 ProxyType/ProxyManager 管理生命周期的独立 Proxy——不叫 XXXProxy 是为了
    // 不让人误以为能用 proxyManager.getProxy() 拿到它, 见 CameraProxy::getPostProcessState()。
    class HYP_API PostProcessState
    {
    public:
        PostProcessState(RenderBackend& renderBackend, uint32_t viewId, const PostProcessSettings& settings);

        ~PostProcessState() noexcept;

        PostProcessState(const PostProcessState&) = delete;
        PostProcessState& operator=(const PostProcessState&) = delete;

        uint32_t getViewId() const noexcept
        {
            return mViewId;
        }

        void setPostProcessSettings(const PostProcessSettings& settings) noexcept;

        const PostProcessSettings& getPostProcessSettings() const noexcept
        {
            return mSettings;
        }

        // 相机瞬移/切换关卡/编辑器切场景这类"上一帧画面和这一帧毫无关系"的场合调用, 让 TAA/AO
        // 都不要拿 history 去混——具体哪些效果有时域历史、该怎么失效, 是这个类自己的内部知识,
        // 调用方(CameraProxy::markCameraCut())不需要逐个知道
        void notifyCameraCut() noexcept;

        // ColorGradingPass 用: 常驻的 Color Grading 3D LUT 只在 Tone Mapping / Color Grading
        // 参数变化时才需要重新生成一次, 平时的帧直接采样上一次生成的结果
        rhi::TextureView& getColorGradingLutView() const noexcept
        {
            return *mColorGradingLutView;
        }

        bool isColorGradingLutDirty() const noexcept
        {
            return mColorGradingLutDirty;
        }

        void clearColorGradingLutDirty() noexcept
        {
            mColorGradingLutDirty = false;
        }

        // LUT 纹理刚创建时是 Undefined layout, 但 import 进 render graph 时永远声明成
        // Shader_Sampled——RenderGraph 会在这张纹理本帧最后一次被用完后自动插入 barrier, 把它转回
        // import 时声明的 defaultState, 如果这里声明成 None/Undefined, 每帧末尾都会被转换到
        // Undefined layout 导致内容丢失。所以第一次真正使用前必须先手动插一次 None -> Shader_Sampled
        // 的 barrier(仿 TextureProxy::prepare()), 之后 declare 的 Shader_Sampled 才是真话。
        void prepareColorGradingLut(rhi::CommandList& cmdList);

        rhi::Buffer& getAutoExposureDataBuffer() const noexcept
        {
            return *mAutoExposureDataBuffer;
        }

        rhi::Buffer& getExposureCompensationCurveBuffer() const noexcept
        {
            return *mExposureCompensationCurveBuffer;
        }

        std::shared_ptr<float> getAutoExposureReadbackValue() const noexcept
        {
            return mAutoExposureReadbackValue;
        }

        TRefCountPtr<rhi::Buffer> acquireAutoExposureReadbackBuffer() noexcept
        {
            TRefCountPtr<rhi::Buffer> result = mAutoExposureReadbackBuffers[mAutoExposureReadbackIndex];
            mAutoExposureReadbackIndex =
                (mAutoExposureReadbackIndex + 1u) % mAutoExposureReadbackBuffers.size();
            return result;
        }

        // Initializes the camera-owned exposure buffer before its first render-graph import.
        void prepareAutoExposureData(rhi::CommandList& cmdList);

        // Uploads the 128 uniformly sampled curve values only when the settings changed.
        void prepareExposureCompensationCurve(rhi::CommandList& cmdList);

        bool isAutoExposureHistoryValid() const noexcept
        {
            return mAutoExposureHistoryValid;
        }

        void markAutoExposureHistoryValid() noexcept
        {
            mAutoExposureHistoryValid = true;
        }

        struct PreExposureResult
        {
            float current;
            float previous;
        };

        // CameraProxy::getSceneViewGroup() 每帧调用一次, 按 frameIndex 去重(同一帧内重复调用
        // 不会重复推进 previous)——语义和调用约束跟原来 CameraProxy::getSceneViewGroup() 里那段
        // 内联逻辑完全一致, 只是挪了地方。
        PreExposureResult updatePreExposure(uint32_t frameIndex) noexcept;

        // AO 用: 跟 mTAAHistory 并列的另一套常驻 ping-pong history, 单通道、compute pass 写入
        // (不是 graphics attachment), 语义和调用方式跟 TAA history 完全对应, 只是服务的是
        // AOTemporalFilterPass 而不是 TAAPass——两套历史互相独立, AO 的收敛速度/裁剪策略不会
        // 牵扯到 TAA, 反之亦然
        void ensureAOHistory(uint2 extent);

        void prepareAOHistory(rhi::CommandList& cmdList);

        void resetAOHistory() noexcept
        {
            mAOHistoryValid = false;
        }

        bool isAOHistoryValid() const noexcept
        {
            return mAOHistoryValid;
        }

        rhi::TextureView& getAOHistoryReadView() const noexcept
        {
            return *mAOHistory[mAOHistoryWriteIndex ^ 1].view;
        }

        rhi::TextureView& getAOHistoryWriteView() const noexcept
        {
            return *mAOHistory[mAOHistoryWriteIndex].view;
        }

        void swapAOHistory() noexcept
        {
            mAOHistoryWriteIndex ^= 1;
            mAOHistoryValid = true;
        }

    private:
        RenderBackend& mRenderBackend;
        uint32_t mViewId;

        PostProcessSettings mSettings;

        TRefCountPtr<rhi::Texture> mColorGradingLut;
        TRefCountPtr<rhi::TextureView> mColorGradingLutView;
        bool mColorGradingLutDirty = true;
        bool mColorGradingLutInitialized = false;

        TRefCountPtr<rhi::Buffer> mAutoExposureDataBuffer;
        TRefCountPtr<rhi::Buffer> mExposureCompensationCurveBuffer;
        // One extra slot is required because DeferredTaskQueue runs at endFrame(): a readback
        // deferred by kMaxFramesInFlight ticks is consumed after the matching GPU flight slot
        // has been waited, but before this ring wraps back to the same readback buffer.
        std::array<TRefCountPtr<rhi::Buffer>, kMaxFramesInFlight + 1u> mAutoExposureReadbackBuffers;
        uint32_t mAutoExposureReadbackIndex = 0;
        std::shared_ptr<float> mAutoExposureReadbackValue = std::make_shared<float>(1.0f);
        float mPreExposure = 1.0f;
        float mPrevPreExposure = 1.0f;
        uint32_t mPreExposureFrameIndex = ~0u;
        bool mAutoExposureDataInitialized = false;
        bool mExposureCompensationCurveBufferInitialized = false;
        bool mExposureCompensationCurveDirty = true;
        bool mAutoExposureHistoryValid = false;

        // 常驻 ping-pong history 纹理的通用载体——TAA 和 AO 各自一套(mTAAHistory/mAOHistory),
        // 结构完全一样(一张纹理 + 一张 view), 没有必要各定义一个同形状的结构体
        struct HistoryTexture
        {
            TRefCountPtr<rhi::Texture> texture;
            TRefCountPtr<rhi::TextureView> view;
        };
        HistoryTexture mAOHistory[2];
        uint2 mAOHistoryExtent = { 0, 0 };
        uint32_t mAOHistoryWriteIndex = 0;
        bool mAOHistoryValid = false;
        bool mAOHistoryInitialized = false;

    };
}
