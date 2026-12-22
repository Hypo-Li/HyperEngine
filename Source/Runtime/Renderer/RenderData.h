#pragma once
#include <Renderer/Proxy/Light/LocalLightProxy.h>
#include <Renderer/SceneProxyData.h>
#include <Renderer/Visualization/VisualizationItems.h>

#include <RenderBase/Proxy/MaterialProxy.h>
#include <RenderBase/Proxy/GeometryProxy.h>

#include <cassert>
#include <vector>

namespace hyp
{
    class DrawableProxy;

    struct DrawItem
    {
        MaterialProxy* material = nullptr;
        GeometryProxy* geometry = nullptr;
        uint32_t sectionIndex = 0;
        // 写进 sIndices 的值: 网格类绘制项是 meshInstanceIndex, Quad 绘制项是 Quad 实例下标
        uint32_t instanceIndex = 0;
        VertexLayout vertexLayout;
        // 只在 geometry 为空(没有顶点缓冲和索引缓冲, 顶点属性全靠程序化生成)时有效
        uint32_t vertexCount = 0;
        bool receiveDecals = true;
        // 大于 0 时这一项展开成这么多个实例, 各自的 sIndices 字带自己的子实例下标
        uint32_t subInstanceCount = 0;
        // 产出这一项的 drawable, 由代理在构造 draw item 时写入
        const DrawableProxy* source = nullptr;
        uint32_t lodLevel = 0;

        VertexLayout getVertexLayout() const noexcept
        {
            return vertexLayout;
        }

        uint32_t getInstanceCount() const noexcept
        {
            return subInstanceCount > 0 ? subInstanceCount : 1u;
        }

        // 每个实例占两个 uint32: 绘制类型对应的实例下标和子实例下标。
        void appendInstanceWords(std::vector<uint32_t>& words) const
        {
            const uint32_t count = getInstanceCount();
            for (uint32_t subInstance = 0; subInstance < count; ++subInstance)
            {
                words.push_back(instanceIndex);
                words.push_back(subInstance);
            }
        }

        uint32_t getGeometryId() const noexcept
        {
            return geometry ? geometry->getId() : 0;
        }

        // 两个 DrawItem 能不能合并成同一次实例化绘制
        bool hasSameGeometry(const DrawItem& other) const noexcept
        {
            if (geometry != other.geometry || vertexLayout != other.vertexLayout)
                return false;
            return geometry || vertexCount == other.vertexCount;
        }

        void bind(rhi::CommandList& cmdList) const noexcept
        {
            if (geometry)
                geometry->bind(cmdList);
        }

        void draw(rhi::CommandList& cmdList, uint32_t instanceCount, uint32_t firstInstance) const noexcept
        {
            if (geometry)
                geometry->draw(cmdList, sectionIndex, instanceCount, firstInstance);
            else
                cmdList.draw(vertexCount, instanceCount, 0, firstInstance);
        }
    };

    struct DrawItemEntry
    {
        uint64_t sortKey;
        uint32_t itemIndex;

        bool operator<(const DrawItemEntry& other) const
        {
            if (sortKey != other.sortKey)
                return sortKey < other.sortKey;
            return itemIndex < other.itemIndex;
        }
    };

    using DrawItemList = std::vector<DrawItem>;
    using DrawItemBucket = std::vector<DrawItemEntry>;

    struct DrawBatch
    {
        uint32_t itemIndex;
        uint32_t instanceCount;
        uint32_t firstInstance;
    };

    struct DrawBatchList
    {
        std::vector<DrawBatch> batches;
        // 两个 uint32 一条记录; DrawBatch::firstInstance 以记录数为单位。
        std::vector<uint32_t> instanceIndices;
    };

    struct RenderData
    {
        std::shared_ptr<DrawItemList> drawItems;
        std::shared_ptr<DrawItemBucket> preDepthBucket;
        std::shared_ptr<DrawItemBucket> opaqueBucket;
        std::shared_ptr<DrawItemBucket> translucentBucket;
        std::shared_ptr<DrawItemBucket> shadowDepthBucket;
        std::shared_ptr<DrawItemBucket> decalBucket;
        std::shared_ptr<DrawBatchList> opaqueBatches;
        std::shared_ptr<DrawBatchList> shadowDepthBatches;
        std::shared_ptr<DrawBatchList> decalBatches;
        std::shared_ptr<std::vector<LocalLightProxy*>> localLights;
        std::shared_ptr<VisualizationItems> visualizationItems;

        RenderData()
        {
            opaqueBatches = std::make_shared<DrawBatchList>();
            shadowDepthBatches = std::make_shared<DrawBatchList>();
            decalBatches = std::make_shared<DrawBatchList>();
            drawItems = std::make_shared<DrawItemList>();
            preDepthBucket = std::make_shared<DrawItemBucket>();
            opaqueBucket = std::make_shared<DrawItemBucket>();
            translucentBucket = std::make_shared<DrawItemBucket>();
            shadowDepthBucket = std::make_shared<DrawItemBucket>();
            decalBucket = std::make_shared<DrawItemBucket>();
            localLights = std::make_shared<std::vector<LocalLightProxy*>>();
            visualizationItems = std::make_shared<VisualizationItems>();
        }
    };
}
