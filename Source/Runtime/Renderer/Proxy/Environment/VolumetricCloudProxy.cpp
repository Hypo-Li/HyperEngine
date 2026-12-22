#include <Renderer/Proxy/Environment/VolumetricCloudProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

#include <RenderBase/RenderBackend.h>

#include <cstring>
#include <utility>

namespace hyp
{
    VolumetricCloudProxy::VolumetricCloudProxy(SceneProxy& sceneProxy, const Desc& desc) :
        SceneElementProxy(sceneProxy, desc.visible),
        mMaterial(desc.material),
        mParameters(desc.parameters)
    {
        auto& device = getRenderBackend().getDevice();
        rhi::BufferDesc bufferDesc;
        bufferDesc.size = sizeof(VolumetricCloudShaderParameters);
        bufferDesc.usage = rhi::BufferUsage::Uniform | rhi::BufferUsage::Transfer_Dst;
        mParametersBuffer = device.createBuffer(bufferDesc, rhi::MemoryType::Gpu_Only);

        sceneProxy.registerElement(this);
    }

    VolumetricCloudProxy::~VolumetricCloudProxy() noexcept
    {
        getSceneProxy().unregisterElement(this);
        getRenderBackend().getDeferredTaskQueue().push(
            [parametersBuffer = std::move(mParametersBuffer)]() mutable
            {
                parametersBuffer = nullptr;
            },
            kMaxFramesInFlight
        );
    }

    void VolumetricCloudProxy::updateParameters(const VolumetricCloudShaderParameters& parameters)
    {
        mParameters = parameters;
        mParametersDirty = true;
    }

    void VolumetricCloudProxy::prepare(rhi::CommandList& cmdList)
    {
        if (mParametersDirty)
            uploadToGPU(cmdList);
    }

    void VolumetricCloudProxy::uploadToGPU(rhi::CommandList& cmdList)
    {
        auto& stagingAllocator = getRenderBackend().getStagingAllocator();
        auto allocation = stagingAllocator.forceAllocate(sizeof(mParameters));
        std::memcpy(allocation.mappedData, &mParameters, sizeof(mParameters));

        rhi::BufferBarrier preBarrier;
        preBarrier.buffer = mParametersBuffer.get();
        preBarrier.offset = 0;
        preBarrier.size = sizeof(mParameters);
        preBarrier.oldState = rhi::ResourceState::Shader_Uniform;
        preBarrier.newState = rhi::ResourceState::Transfer_Dst;
        cmdList.insertBarriers({ &preBarrier, 1 });

        rhi::BufferCopyRegion copyRegion;
        copyRegion.srcOffset = allocation.offset;
        copyRegion.dstOffset = 0;
        copyRegion.size = sizeof(mParameters);
        cmdList.copyBuffer(allocation.buffer, mParametersBuffer.get(), { &copyRegion, 1 });

        rhi::BufferBarrier postBarrier;
        postBarrier.buffer = mParametersBuffer.get();
        postBarrier.offset = 0;
        postBarrier.size = sizeof(mParameters);
        postBarrier.oldState = rhi::ResourceState::Transfer_Dst;
        postBarrier.newState = rhi::ResourceState::Shader_Uniform;
        cmdList.insertBarriers({ &postBarrier, 1 });

        mParametersDirty = false;
    }
}
