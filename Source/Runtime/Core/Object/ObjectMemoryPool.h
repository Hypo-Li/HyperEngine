#pragma once
#include <memory>
#include <cassert>
#include <cmath>
#include <bitset>

#include "ObjectDefines.h"
#include "GarbageCollector.h"
#include "../Common/Types.h"

namespace hyp
{
    template <ObjectType T, AllocateFrequency ALLOC_FREQ>
    class ObjectMemoryPool
    {
        // 每个 Chunk 中包含的对象数量
        static constexpr size_t kChunkCapacity = poolChunkCapacity<T, ALLOC_FREQ>();
    public:
        ObjectMemoryPool()
        {
            mGenerations.reserve(kChunkCapacity);
            mFreeSlots.reserve(kChunkCapacity);
        }

        ~ObjectMemoryPool()
        {
            assert(mFreeSlots.size() == mGenerations.size());
        }

        T* allocate(ObjectHandle& handle)
        {
            if (mFreeSlots.empty())
            {
                uint32_t slotOffset = static_cast<uint32_t>(mChunks.size() * kChunkCapacity);
                mChunks.emplace_back(std::make_unique<Chunk>());
                GarbageCollector::get().recordChunkAllocation();
                mGenerations.resize(mGenerations.size() + kChunkCapacity, 0);

                mFreeSlots.resize(kChunkCapacity);
                for (size_t i = 0; i < kChunkCapacity; ++i)
                {
                    mFreeSlots[i] = static_cast<uint32_t>(slotOffset + (kChunkCapacity - i - 1));
                }
            }
            uint32_t slot = mFreeSlots.back();
            mFreeSlots.pop_back();
            handle.slot = slot;
            if (mGenerations[slot] == 0)
                ++mGenerations[slot];
            handle.generation = mGenerations[slot];

            Chunk& chunk = *mChunks[slot / kChunkCapacity];
            chunk.active.set(slot % kChunkCapacity);
            GarbageCollector::get().recordObjectAllocation();
            T* object = std::launder(reinterpret_cast<T*>(chunk.slots[slot % kChunkCapacity].storage));
            return object;
        }

        void free(ObjectHandle handle)
        {
            assert(isValid(handle));

            Chunk& chunk = *mChunks[handle.slot / kChunkCapacity];
            chunk.active.reset(handle.slot % kChunkCapacity);
            mGenerations[handle.slot]++;
            mFreeSlots.emplace_back(handle.slot);
        }

        bool isValid(ObjectHandle handle) const noexcept
        {
            return handle.slot < mGenerations.size() && mGenerations[handle.slot] == handle.generation &&
                mChunks[handle.slot / kChunkCapacity]->active.test(handle.slot % kChunkCapacity);
        }

        T* resolve(ObjectHandle handle) const noexcept
        {
            if (!isValid(handle))
                return nullptr;
            const Chunk& chunk = *mChunks[handle.slot / kChunkCapacity];
            auto* storage = const_cast<uint8_t*>(chunk.slots[handle.slot % kChunkCapacity].storage);
            return std::launder(reinterpret_cast<T*>(storage));
        }

        size_t getActiveCount() const noexcept { return mGenerations.size() - mFreeSlots.size(); }
        size_t getPoolCapacity() const noexcept { return mGenerations.size(); }
        size_t getChunkCount() const noexcept { return mChunks.size(); }
        size_t getPoolBytes() const noexcept { return mChunks.size() * sizeof(Chunk); }

        // 调用方必须保证遍历期间没有对象构造、析构或并发修改池。
        template <typename Fn>
        void forEachActive(Fn&& fn) const
        {
            for (const auto& chunk : mChunks)
            {
                if (chunk->active.none())
                    continue;

                for (size_t i = 0; i < kChunkCapacity; ++i)
                {
                    if (chunk->active.test(i))
                    {
                        auto* storage = const_cast<uint8_t*>(chunk->slots[i].storage);
                        fn(std::launder(reinterpret_cast<T*>(storage)));
                    }
                }
            }
        }

    private:
        struct Chunk
        {
            struct Slot { alignas(T) uint8_t storage[sizeof(T)]; };
            std::array<Slot, kChunkCapacity> slots;
            std::bitset<kChunkCapacity> active;
        };
        std::vector<std::unique_ptr<Chunk>> mChunks;
        std::vector<uint32_t> mGenerations;
        std::vector<uint32_t> mFreeSlots;
    };
}
