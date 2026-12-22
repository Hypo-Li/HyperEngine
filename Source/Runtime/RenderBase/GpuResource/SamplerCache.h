#pragma once
#include <Core/Common/Api.h>
#include <RHI/Sampler.h>
#include <RHI/Device.h>
#include <Core/Common/RefCounted.h>

#include <unordered_map>

namespace hyp
{
    class HYP_API SamplerCache
    {
    public:
        SamplerCache(const rhi::Device& device);

        TRefCountPtr<rhi::Sampler> getOrCreate(const rhi::SamplerDesc& desc);

        TRefCountPtr<rhi::Sampler> getLinearClampNoMip();

        TRefCountPtr<rhi::Sampler> getPointClampNoMip();

        TRefCountPtr<rhi::Sampler> getLinearRepeatNoMip();

        TRefCountPtr<rhi::Sampler> getPointRepeatNoMip();

        TRefCountPtr<rhi::Sampler> getLinearClampMip();

        TRefCountPtr<rhi::Sampler> getLinearRepeatMip();

    private:
        struct Key
        {
            rhi::SamplerDesc desc;

            bool operator==(const Key& other) const noexcept;
        };

        struct KeyHash
        {
            size_t operator()(const Key& key) const noexcept;
        };

        const rhi::Device& mDevice;
        std::unordered_map<Key, TRefCountPtr<rhi::Sampler>, KeyHash> mCache;

        TRefCountPtr<rhi::Sampler> mLinearClampNoMip;
        TRefCountPtr<rhi::Sampler> mPointClampNoMip;
        TRefCountPtr<rhi::Sampler> mLinearRepeatNoMip;
        TRefCountPtr<rhi::Sampler> mPointRepeatNoMip;
        TRefCountPtr<rhi::Sampler> mLinearClampMip;
        TRefCountPtr<rhi::Sampler> mLinearRepeatMip;
    };
}
