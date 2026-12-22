#include "QueryPool.h"

namespace hyp::wgpu
{
    QueryPool::QueryPool(const Device& device, const rhi::QueryPoolDesc& desc) : rhi::QueryPool(device, desc)
    {
        WGPUQuerySetDescriptor querySetDesc = WGPU_QUERY_SET_DESCRIPTOR_INIT;
        querySetDesc.label = WGPUStringView{ "UnnamedWebGPU QuerySet", WGPU_STRLEN };
        querySetDesc.type = WGPUQueryType_Timestamp;
        querySetDesc.count = desc.count;

        mQuerySet = wgpuDeviceCreateQuerySet(device.getHandle(), &querySetDesc);
    }

    QueryPool::~QueryPool()
    {
        if (mQuerySet)
        {
            wgpuQuerySetRelease(mQuerySet);
            mQuerySet = nullptr;
        }
    }
}
