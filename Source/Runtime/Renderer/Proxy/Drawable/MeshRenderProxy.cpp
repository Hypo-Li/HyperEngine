#include <Renderer/Proxy/Drawable/MeshRenderProxy.h>
#include <Renderer/Proxy/Drawable/StaticMeshRenderProxy.h>
#include <Renderer/Proxy/Drawable/SkeletalMeshRenderProxy.h>
#include <Renderer/Proxy/Drawable/SplineMeshRenderProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

#include <RenderBase/Proxy/MaterialProxy.h>
#include <RenderBase/Proxy/ProxyManager.h>

#include <Core/Common/LogSystem.h>

#include <optional>

namespace hyp
{
    MeshRenderProxy* getMeshRenderProxy(ProxyManager& proxyManager, ProxyType type, ProxyHandle handle)
    {
        switch (type)
        {
        case ProxyType::Static_Mesh_Render:
            return proxyManager.getProxy(StaticMeshRenderProxyHandle(handle));
        case ProxyType::Skeletal_Mesh_Render:
            return proxyManager.getProxy(SkeletalMeshRenderProxyHandle(handle));
        case ProxyType::Spline_Mesh_Render:
            return proxyManager.getProxy(SplineMeshRenderProxyHandle(handle));
        default:
            return nullptr;
        }
    }

    MeshRenderProxy::MeshRenderProxy(SceneProxy& sceneProxy, const Desc& desc) :
        DrawableProxy(sceneProxy, desc.drawable),
        mMeshInstanceIndex(sceneProxy.acquireMeshInstanceIndex()),
        mReceiveDecals(desc.receiveDecals)
    {
        sceneProxy.getMeshInstanceData(mMeshInstanceIndex) = MeshInstanceData{
            .instanceIndex = getInstanceIndex(),
            .meshShapeDataOffset = 0,
            .cardRangeSlotBase = kGlobalDistanceFieldInvalidCardRangeSlotBase,
            .boneMatrixRangeBase = kInvalidBoneMatrixRangeBase,
            .prevBoneMatrixRangeBase = kInvalidBoneMatrixRangeBase,
            .padding = 0,
            .splineIntervalBase = kInvalidSplineIntervalBase,
            .flags = static_cast<uint32_t>(MeshInstanceFlags::None)
        };
        sceneProxy.markMeshInstanceDataUpdated(mMeshInstanceIndex);
    }

    MeshRenderProxy::~MeshRenderProxy() noexcept
    {
        getSceneProxy().releaseMeshInstanceIndex(mMeshInstanceIndex);
    }

    void MeshRenderProxy::setDrawItems(std::vector<DrawItem>&& drawItems, std::vector<LODRange>&& lodRanges) noexcept
    {
        mDrawItems = std::move(drawItems);
        const VertexLayoutType layoutType = getVertexLayoutType();
        for (DrawItem& drawItem : mDrawItems)
        {
            if (drawItem.geometry)
                drawItem.vertexLayout = VertexLayout(layoutType, drawItem.geometry->getVertexAttributeMask(), drawItem.geometry->getVertexEncoding());
            drawItem.receiveDecals = mReceiveDecals;
            drawItem.subInstanceCount = mSubInstanceCount;
            drawItem.source = this;
        }
        mLodRanges = std::move(lodRanges);
        onDrawItemsChanged();
    }

    void MeshRenderProxy::onDrawItemsChanged()
    {
    }

    void MeshRenderProxy::setReceiveDecals(bool receiveDecals) noexcept
    {
        mReceiveDecals = receiveDecals;
        for (DrawItem& drawItem : mDrawItems)
        {
            drawItem.receiveDecals = mReceiveDecals;
        }
    }

    void MeshRenderProxy::setSubInstanceCount(uint32_t subInstanceCount) noexcept
    {
        mSubInstanceCount = subInstanceCount;
        for (DrawItem& drawItem : mDrawItems)
        {
            drawItem.subInstanceCount = mSubInstanceCount;
        }
    }
}
