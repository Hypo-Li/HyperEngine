#pragma once
#include <Core/Common/Api.h>
#include <Core/Common/Types.h>

#include <cstddef>
#include <memory>
#include <string_view>
#include <vector>

namespace hyp
{
    class PassStorage
    {
        struct Entry
        {
            virtual ~Entry() = default;
        };

        template <typename VALUE>
        struct TypedEntry final : Entry
        {
            VALUE value{};
        };

        template <typename K, typename V>
        struct SlotKey {};

        HYP_API static size_t getOrAllocateSlot(std::string_view typeSignature) noexcept;

    public:
        template <typename KEY, typename VALUE>
        VALUE& getOrCreate()
        {
            static const size_t slot = getOrAllocateSlot(canonicalTypeName<SlotKey<KEY, VALUE>>());
            if (mData.size() <= slot)
                mData.resize(slot + 1);
            if (!mData[slot])
                mData[slot] = std::make_unique<TypedEntry<VALUE>>();
            return static_cast<TypedEntry<VALUE>&>(*mData[slot]).value;
        }

    private:
        std::vector<std::unique_ptr<Entry>> mData;
    };
}
