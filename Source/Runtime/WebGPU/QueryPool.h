#pragma once
#include "Device.h"

#include <RHI/QueryPool.h>

#include <dawn/webgpu.h>

namespace hyp::wgpu
{
    class QueryPool : public rhi::QueryPool
    {
    public:
        QueryPool(const Device& device, const rhi::QueryPoolDesc& desc);

        ~QueryPool() override;

        const Device& getWgpuDevice() const noexcept
        {
            return static_cast<const Device&>(getDevice());
        }

        WGPUQuerySet getHandle() const noexcept
        {
            return mQuerySet;
        }

    private:
        WGPUQuerySet mQuerySet = nullptr;
    };
}
