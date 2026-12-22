#include "GlobeTilePool.h"

#include <limits>

namespace hyp
{
    GlobeTilePool::GlobeTilePool(uint32_t slotCount) :
        mSlots(slotCount)
    {
    }

    uint32_t GlobeTilePool::find(const GlobeTileCoord& coord) const
    {
        const auto it = mCoordToSlot.find(coord);
        return it == mCoordToSlot.end() ? kInvalidGlobeTileSlot : it->second;
    }

    bool GlobeTilePool::isResident(const GlobeTileCoord& coord) const
    {
        return mCoordToSlot.contains(coord);
    }

    bool GlobeTilePool::hasResidentDescendant(const GlobeTileCoord& coord) const
    {
        return mResidentDescendants.contains(coord);
    }

    void GlobeTilePool::addDescendantCounts(const GlobeTileCoord& coord)
    {
        GlobeTileCoord ancestor = coord;
        while (ancestor.level > 0)
        {
            ancestor = ancestor.parent();
            ++mResidentDescendants[ancestor];
        }
    }

    void GlobeTilePool::removeDescendantCounts(const GlobeTileCoord& coord)
    {
        GlobeTileCoord ancestor = coord;
        while (ancestor.level > 0)
        {
            ancestor = ancestor.parent();
            const auto it = mResidentDescendants.find(ancestor);
            if (--it->second == 0)
                mResidentDescendants.erase(it);
        }
    }

    // 从 coord 开始逐级往父瓦片找, 第一块驻留的就是要读的内容。
    // 找到的是祖先时(levelDelta > 0), 本瓦片只占祖先的 1 / 2^levelDelta 见方的一块:
    //   scale  = 1 / 2^levelDelta
    //   offset = 本瓦片在祖先里的格子下标 × scale, 即 (coord.x - 祖先.x × 2^levelDelta) × scale
    // 着色器用 uv × scale + offset 就能在祖先的纹理里取到对应的子区域。
    GlobeTileBinding GlobeTilePool::resolve(const GlobeTileCoord& coord) const
    {
        GlobeTileCoord current = coord;
        while (true)
        {
            const uint32_t slot = find(current);
            if (slot != kInvalidGlobeTileSlot)
            {
                const uint32_t levelDelta = coord.level - current.level;
                const float scale = 1.0f / static_cast<float>(1u << levelDelta);

                GlobeTileBinding binding;
                binding.slot = slot;
                binding.transform = float4(
                    scale, scale,
                    static_cast<float>(coord.x - (current.x << levelDelta)) * scale,
                    static_cast<float>(coord.y - (current.y << levelDelta)) * scale
                );
                binding.levelDelta = levelDelta;
                return binding;
            }
            if (current.level == 0)
                return GlobeTileBinding{};
            current = current.parent();
        }
    }

    void GlobeTilePool::markDrawn(uint32_t slot)
    {
        if (slot == kInvalidGlobeTileSlot)
            return;

        mSlots[slot].drawnFrame = mFrame;
        mSlots[slot].lastUsedFrame = mFrame;
    }

    void GlobeTilePool::markRetained(const GlobeTileCoord& coord)
    {
        const uint32_t slot = find(coord);
        if (slot == kInvalidGlobeTileSlot)
            return;

        mSlots[slot].retainedFrame = mFrame;
        mSlots[slot].lastUsedFrame = mFrame;
    }

    void GlobeTilePool::touch(uint32_t slot)
    {
        mSlots[slot].lastUsedFrame = mFrame;
    }

    bool GlobeTilePool::isProtected(const Slot& slot) const
    {
        return slot.pinned || slot.drawnFrame == mFrame || slot.retainedFrame == mFrame;
    }

    bool GlobeTilePool::isSlotProtected(uint32_t slot) const
    {
        return isProtected(mSlots[slot]);
    }

    uint32_t GlobeTilePool::countProtected() const
    {
        uint32_t count = 0;
        for (const Slot& slot : mSlots)
        {
            if (slot.occupied && isProtected(slot))
                ++count;
        }
        return count;
    }

    uint32_t GlobeTilePool::getAvailableSlotCount() const
    {
        uint32_t count = 0;
        for (const Slot& slot : mSlots)
        {
            if (!slot.occupied || !isProtected(slot))
                ++count;
        }
        return count;
    }

    uint32_t GlobeTilePool::acquire(const GlobeTileCoord& coord, bool pinned)
    {
        const uint32_t existing = find(coord);
        if (existing != kInvalidGlobeTileSlot)
            return existing;

        uint32_t slotIndex = kInvalidGlobeTileSlot;
        for (uint32_t i = 0; i < mSlots.size(); ++i)
        {
            if (!mSlots[i].occupied)
            {
                slotIndex = i;
                break;
            }
        }

        if (slotIndex == kInvalidGlobeTileSlot)
        {
            uint64_t oldestFrame = std::numeric_limits<uint64_t>::max();
            for (uint32_t i = 0; i < mSlots.size(); ++i)
            {
                const Slot& slot = mSlots[i];
                if (!isProtected(slot) && slot.lastUsedFrame < oldestFrame)
                {
                    oldestFrame = slot.lastUsedFrame;
                    slotIndex = i;
                }
            }
            if (slotIndex == kInvalidGlobeTileSlot)
                return kInvalidGlobeTileSlot;
            mCoordToSlot.erase(mSlots[slotIndex].coord);
            removeDescendantCounts(mSlots[slotIndex].coord);
        }

        Slot& slot = mSlots[slotIndex];
        slot = Slot{};
        slot.coord = coord;
        slot.lastUsedFrame = mFrame;
        slot.occupied = true;
        slot.pinned = pinned;
        mCoordToSlot[coord] = slotIndex;
        addDescendantCounts(coord);
        ++mVersion;
        return slotIndex;
    }

    void GlobeTilePool::endFrame()
    {
        ++mFrame;
    }
}
