#pragma once
#include "GlobeTile.h"

#include <Core/Math/Vector.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace hyp
{
    inline constexpr uint32_t kInvalidGlobeTileSlot = 0xffffffffu;

    // "要画这块瓦片, 该读纹理数组的哪一层、层里的哪个区域"。由 GlobeTilePool::resolve 返回, 最终写进瓦片记录交给着色器。
    // 瓦片自己的数据已经驻留时, 读自己那一层的整张纹理(transform 是恒等的); 数据还没到时, 退而读最近的已驻留祖先那一层,
    // 并用 transform 只取祖先里对应本瓦片的那个子区域(等于把粗的数据放大了画)。
    struct GlobeTileBinding
    {
        // 纹理数组的层号; 没有任何可用数据时是 kInvalidGlobeTileSlot
        uint32_t slot = kInvalidGlobeTileSlot;
        // (x 缩放, y 缩放, x 偏移, y 偏移): 把"本瓦片内的 UV"映射成"所读那一层内的 UV"; 缩放 = 1 / 2^levelDelta
        float4 transform = float4(1.0f, 1.0f, 0.0f, 0.0f);
        // 想要的瓦片的级别减去实际使用的内容的级别, 自有瓦片为 0
        uint32_t levelDelta = 0;
    };

    // 纹理数组每一层(槽位)放的是哪块瓦片的簿记: 坐标 ↔ 槽位的双向查找、哪些槽位本帧受保护、空间不够时淘汰谁。
    // 只做簿记, 不接触任何 GPU 资源, 也不知道数据来自什么投影, 只应在渲染线程使用。
    //
    // 槽位的生命周期:
    //   空闲 → acquire 占用 → 每帧被标记"画着"(markDrawn)或"保留"(markRetained)就受保护 → 不受保护的按最近使用时间(LRU)淘汰。
    //   钉住(pinned)的槽位永远不淘汰, 用来常驻低级别的底图, 保证放大前总有东西可画。
    class GlobeTilePool
    {
    public:
        explicit GlobeTilePool(uint32_t slotCount);

        uint32_t getSlotCount() const noexcept
        {
            return static_cast<uint32_t>(mSlots.size());
        }

        uint64_t getFrame() const noexcept
        {
            return mFrame;
        }

        // 驻留集合每变化一次(占用新槽位或淘汰旧槽位)加 1, 用来判断选择结果是否还有效
        uint64_t getVersion() const noexcept
        {
            return mVersion;
        }

        // 这块瓦片自己放在哪个槽位; 没驻留时返回 kInvalidGlobeTileSlot
        uint32_t find(const GlobeTileCoord& coord) const;

        // 这块瓦片自己的数据是否已经放进了某个槽位
        bool isResident(const GlobeTileCoord& coord) const;

        // 是否有比它更深的瓦片已经驻留
        bool hasResidentDescendant(const GlobeTileCoord& coord) const;

        // 自己没驻留时返回最近的已驻留祖先的内容; 一个都没有时 slot 为 kInvalidGlobeTileSlot
        GlobeTileBinding resolve(const GlobeTileCoord& coord) const;

        // 标记这个槽位本帧正在被画, 本帧内不会被淘汰
        void markDrawn(uint32_t slot);

        // 标记这块瓦片本帧需要保留(作为后备), 本帧内不会被淘汰; 瓦片没驻留时什么也不做
        void markRetained(const GlobeTileCoord& coord);

        // 只刷新最近使用时间(不加保护), 让正在被 CPU 查询的槽位不容易被淘汰
        void touch(uint32_t slot);

        // 受保护的槽位不能被淘汰: 钉住的、本帧正在画的、本帧被保留的
        bool isSlotProtected(uint32_t slot) const;

        uint32_t countProtected() const;

        // 空闲槽位加可淘汰槽位, 即本帧还能接收多少新瓦片
        uint32_t getAvailableSlotCount() const;

        // 为 coord 取一个槽位: 已经有就直接返回; 否则先找空闲槽位; 没有空闲的就淘汰不受保护的槽位里最久没用过的;
        // 全部受保护时返回 kInvalidGlobeTileSlot, 调用方只能放弃这块瓦片。新槽位的内容(像素)由调用方随后填进去。
        uint32_t acquire(const GlobeTileCoord& coord, bool pinned);

        // 帧末推进帧号, 槽位的"本帧画着/保留"标记按帧号比较, 帧号一变就自动失效
        void endFrame();

    private:
        struct Slot
        {
            GlobeTileCoord coord;
            // 最近一次被用到的帧号, 淘汰时挑这个最小的(LRU)
            uint64_t lastUsedFrame = 0;
            // 等于当前帧号表示本帧正在被画 / 本帧被保留; 这两种情况下槽位受保护, 不能被淘汰
            uint64_t drawnFrame = 0;
            uint64_t retainedFrame = 0;
            bool occupied = false;
            // 钉住的槽位永不淘汰
            bool pinned = false;
        };

        bool isProtected(const Slot& slot) const;

        void addDescendantCounts(const GlobeTileCoord& coord);

        void removeDescendantCounts(const GlobeTileCoord& coord);

    private:
        // 当前帧号, 每帧 endFrame 加 1
        uint64_t mFrame = 1;
        uint64_t mVersion = 0;
        std::vector<Slot> mSlots;
        // 瓦片 → 槽位的反查表, 与 mSlots 里 occupied 的槽位保持一致
        std::unordered_map<GlobeTileCoord, uint32_t, GlobeTileCoordHash> mCoordToSlot;
        // 每块瓦片有多少个驻留的后代, 只保存大于 0 的项
        std::unordered_map<GlobeTileCoord, uint32_t, GlobeTileCoordHash> mResidentDescendants;
    };
}
