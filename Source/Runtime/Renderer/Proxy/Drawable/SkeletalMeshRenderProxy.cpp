#include <Renderer/Proxy/Drawable/SkeletalMeshRenderProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

#include <Core/Common/LogSystem.h>

namespace hyp
{
    SkeletalMeshRenderProxy::SkeletalMeshRenderProxy(SceneProxy& sceneProxy, const Desc& desc) :
        MeshRenderProxy(sceneProxy, desc)
    {
        sceneProxy.registerElement(this);
    }

    SkeletalMeshRenderProxy::~SkeletalMeshRenderProxy() noexcept
    {
        freeSkinning();
        getSceneProxy().unregisterElement(this);
    }

    VertexLayoutType SkeletalMeshRenderProxy::getVertexLayoutType() const noexcept
    {
        return VertexLayoutType::Skeletal_Mesh;
    }

    void SkeletalMeshRenderProxy::allocateSkinning(uint32_t boneCount)
    {
        assert(!mSkinning && "重复分配前必须先 freeSkinning()");
        if (boneCount == 0)
            return;

        SceneProxy& sceneProxy = getSceneProxy();
        std::optional<SkinningManager::Allocation> allocation =
            sceneProxy.getOrCreateSkinningManager().allocate(boneCount, getMeshInstanceIndex());
        if (!allocation)
        {
            LOG_WARN("SkinningManager matrix table capacity exhausted; instance {} is not skinned for now", getInstanceIndex());
            return;
        }

        mSkinning = allocation->handle;

        MeshInstanceData& meshInstanceData = sceneProxy.getMeshInstanceData(getMeshInstanceIndex());
        meshInstanceData.boneMatrixRangeBase = allocation->base;
        meshInstanceData.prevBoneMatrixRangeBase = allocation->base;
        sceneProxy.markMeshInstanceDataUpdated(getMeshInstanceIndex());
    }

    void SkeletalMeshRenderProxy::freeSkinning() noexcept
    {
        if (!mSkinning)
            return;

        SceneProxy& sceneProxy = getSceneProxy();
        sceneProxy.getSkinningManager()->free(*mSkinning);
        mSkinning.reset();

        MeshInstanceData& meshInstanceData = sceneProxy.getMeshInstanceData(getMeshInstanceIndex());
        meshInstanceData.boneMatrixRangeBase = kInvalidBoneMatrixRangeBase;
        meshInstanceData.prevBoneMatrixRangeBase = kInvalidBoneMatrixRangeBase;
        sceneProxy.markMeshInstanceDataUpdated(getMeshInstanceIndex());
    }

    void SkeletalMeshRenderProxy::markSkinningDiscontinuous() noexcept
    {
        if (!mSkinning)
            return;

        getSceneProxy().getSkinningManager()->markDiscontinuous(*mSkinning);
    }

    void SkeletalMeshRenderProxy::updateSkinningMatrices(std::vector<float3x4>&& matrices)
    {
        if (!mSkinning)
            return;

        getSceneProxy().getSkinningManager()->update(*mSkinning, std::move(matrices));
    }
}
