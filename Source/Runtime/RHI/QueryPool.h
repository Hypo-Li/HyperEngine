#pragma once
#include <Core/Common/RefCounted.h>

#include <cstdint>

namespace hyp::rhi
{
    enum class QueryType : uint8_t
    {
        Timestamp,
    };

    struct QueryPoolDesc
    {
        QueryType type = QueryType::Timestamp;
        uint32_t count = 0;
    };

    struct TimestampInfo
    {
        double periodNs = 1.0;
        uint32_t validBits = 64;
    };

    class Device;
    class QueryPool : public RefCounted
    {
    public:
        QueryPool(const Device& device, const QueryPoolDesc& desc) :
            mDevice(device), mDesc(desc) {}

        virtual ~QueryPool() = default;

        const Device& getDevice() const noexcept
        {
            return mDevice;
        }

        const QueryPoolDesc& getDesc() const noexcept
        {
            return mDesc;
        }

    private:
        const Device& mDevice;
        QueryPoolDesc mDesc;
    };
}
