#pragma once
#include "Device.h"

#include <RHI/QueryPool.h>

namespace hyp::vk
{
    class QueryPool : public rhi::QueryPool
    {
    public:
        QueryPool(const Device& device, const rhi::QueryPoolDesc& desc);

        ~QueryPool() noexcept override;

        const Device& getVkDevice() const noexcept
        {
            return static_cast<const Device&>(getDevice());
        }

        VkQueryPool getHandle() const noexcept
        {
            return mQueryPool;
        }

    private:
        VkQueryPool mQueryPool = VK_NULL_HANDLE;
    };
}
