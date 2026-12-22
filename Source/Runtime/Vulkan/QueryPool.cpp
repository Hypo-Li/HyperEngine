#include "QueryPool.h"

namespace hyp::vk
{
    QueryPool::QueryPool(const Device& device, const rhi::QueryPoolDesc& desc) : rhi::QueryPool(device, desc)
    {
        VkQueryPoolCreateInfo createInfo = {};
        createInfo.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        createInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
        createInfo.queryCount = desc.count;

        vkCreateQueryPool(device.getHandle(), &createInfo, nullptr, &mQueryPool);
    }

    QueryPool::~QueryPool() noexcept
    {
        vkDestroyQueryPool(getVkDevice().getHandle(), mQueryPool, nullptr);
    }
}
