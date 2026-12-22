#pragma once
#include <Core/Common/Api.h>
#include <RHI/BindGroup.h>
#include <RHI/Device.h>
#include <Core/Common/RefCounted.h>

#include <span>
#include <unordered_map>
#include <vector>

namespace hyp
{
    class HYP_API BindGroupLayoutCache
    {
    public:
        BindGroupLayoutCache(const rhi::Device& device);

        TRefCountPtr<rhi::BindGroupLayout> getOrCreate(std::span<const rhi::BindGroupLayoutEntry> entries);

    private:
        struct Key
        {
            std::vector<rhi::BindGroupLayoutEntry> entries;

            bool operator==(const Key& other) const noexcept;
        };

        struct KeyHash
        {
            size_t operator()(const Key& key) const noexcept;
        };

    private:
        const rhi::Device& mDevice;
        std::unordered_map<Key, TRefCountPtr<rhi::BindGroupLayout>, KeyHash> mCache;
    };
}
