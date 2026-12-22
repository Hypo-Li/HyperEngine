#pragma once
#include <Core/Common/Api.h>
#include <dawn/webgpu.h>

#include <RHI/Device.h>
#include <RHI/Context.h>

#include "Features.h"

namespace hyp::wgpu
{
    class HYP_API Device : public rhi::Device
    {
    public:
        Device(const rhi::ContextDesc& desc, WGPUInstance instance, WGPUAdapter adapter);

        ~Device();

        void waitIdle() const override;

        rhi::DeviceMemoryStats getMemoryStats() const override;

        TRefCountPtr<rhi::BindGroupLayout> createBindGroupLayout(std::span<const rhi::BindGroupLayoutEntry> entries) const override;

        TRefCountPtr<rhi::BindGroup> createBindGroup(const rhi::BindGroupLayout& layout) const override;

        TRefCountPtr<rhi::ShaderModule> createShaderModule(rhi::ShaderStage stage, std::vector<uint8_t>&& code, rhi::ShaderCodeFormat codeFormat) const override;

        TRefCountPtr<rhi::PipelineLayout> createPipelineLayout(const rhi::PipelineLayoutDesc& desc) const override;

        TRefCountPtr<rhi::Pipeline> createGraphicsPipeline(const rhi::GraphicsPipelineDesc& desc) const override;

        TRefCountPtr<rhi::Pipeline> createComputePipeline(const rhi::ComputePipelineDesc& desc) const override;

        TRefCountPtr<rhi::Fence> createFence() const override;

        TRefCountPtr<rhi::QueryPool> createQueryPool(const rhi::QueryPoolDesc& desc) const override;

        rhi::TimestampInfo getTimestampInfo() const override;

        bool calibrateTimestamps(uint64_t& outGpuTicks, double& outCpuSeconds) const override;

        TRefCountPtr<rhi::CommandList> createCommandList(rhi::QueueType queueType) const override;

        void submit(
            rhi::CommandList* commandList,
            rhi::Fence* waitFence,
            uint64_t waitValue,
            rhi::Fence* signalFence,
            uint64_t signalValue,
            rhi::SubmitFlags flags
        ) const override;

        WGPUInstance getInstance() const noexcept
        {
            return mInstance;
        }

        WGPUAdapter getAdapter() const noexcept
        {
            return mAdapter;
        }

        WGPUDevice getHandle() const noexcept
        {
            return mDevice;
        }

        WGPUQueue getQueue() const noexcept
        {
            return mQueue;
        }

        const FeatureSupport& getWgpuFeatures() const noexcept
        {
            return mWgpuFeatures;
        }

    protected:
        TRefCountPtr<rhi::Buffer> createBufferImpl(const rhi::BufferDesc& desc, rhi::MemoryType memoryType) const override;

        TRefCountPtr<rhi::Texture> createTextureImpl(const rhi::TextureDesc& desc, rhi::MemoryType memoryType) const override;

        TRefCountPtr<rhi::Sampler> createSamplerImpl(const rhi::SamplerDesc& desc) const override;

    private:
        WGPUInstance mInstance;
        WGPUAdapter mAdapter;
        WGPUDevice mDevice;
        WGPUQueue mQueue;
        FeatureSupport mWgpuFeatures;
    };
}
