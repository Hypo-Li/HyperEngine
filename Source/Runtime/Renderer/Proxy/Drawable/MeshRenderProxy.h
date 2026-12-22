#pragma once
#include <Renderer/RenderData.h>
#include <Renderer/SceneView.h>
#include <Renderer/Proxy/Drawable/DrawableProxy.h>

#include <RenderBase/RenderBaseDefines.h>

#include <Core/Math/Box.h>
#include <Core/Math/Vector.h>
#include <Core/Math/Matrix.h>

#include <span>
#include <vector>

namespace hyp
{
    class ProxyManager;

    class MeshRenderProxy : public DrawableProxy
    {
    public:
        struct Desc
        {
            DrawableProxy::Desc drawable;
            bool receiveDecals = true;
        };

        MeshRenderProxy(SceneProxy& sceneProxy, const Desc& desc);

        ~MeshRenderProxy() noexcept override;

        virtual VertexLayoutType getVertexLayoutType() const noexcept = 0;

        virtual void setReceiveDecals(bool receiveDecals) noexcept;

        struct LODRange
        {
            uint32_t startItem;
            uint32_t itemCount;
            float minScreenPercentage;
        };
        void setDrawItems(std::vector<DrawItem>&& drawItems, std::vector<LODRange>&& lodRanges) noexcept;

        std::span<const DrawItem> getDrawItems(const SceneView& view) const noexcept override
        {
            return getDrawItemsLOD0();
        }

        // LOD 选择目前(见 getDrawItems)恒定是 LOD0, 没有真的按 view 算——给不需要
        // SceneView 的消费方(比如 CardCapturePass, 它的"视角"是 card 自己的正交投影,
        // 不是场景相机, 构造一个 SceneView 纯粹是为了凑参数)一个不用假装有 view 的入口
        std::span<const DrawItem> getDrawItemsLOD0() const noexcept
        {
            if (mLodRanges.empty())
                return {};

            auto lodRange = mLodRanges[0];
            if (lodRange.itemCount == 0)
                return {};
            return { &mDrawItems[lodRange.startItem], lodRange.itemCount };
        }

        // 这个实例在 SceneProxy 逐 mesh 实例表(见 SceneProxyData.h 里 MeshInstanceData 的
        // 注释)里的下标——跟 getInstanceIndex() 一样, 构造时分配、析构时归还, 恒有效。
        // GlobalDistanceField 的 Object Grid 存的就是这个下标(不是 getInstanceIndex() 那个
        // 通用场景下标), 命中反查阶段靠它去查 meshShapeDataOffset/cardRangeSlotBase
        uint32_t getMeshInstanceIndex() const noexcept
        {
            return mMeshInstanceIndex;
        }

    protected:
        virtual void onDrawItemsChanged();

        void setSubInstanceCount(uint32_t subInstanceCount) noexcept;

    private:
        std::vector<DrawItem> mDrawItems;
        std::vector<LODRange> mLodRanges;
        uint32_t mMeshInstanceIndex;
        bool mReceiveDecals;
        uint32_t mSubInstanceCount = 0;
    };

    MeshRenderProxy* getMeshRenderProxy(ProxyManager& proxyManager, ProxyType type, ProxyHandle handle);
}
