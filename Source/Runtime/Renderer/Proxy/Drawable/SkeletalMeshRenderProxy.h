#pragma once
#include <Renderer/Proxy/Drawable/MeshRenderProxy.h>
#include <Renderer/SkinningManager.h>

#include <optional>

namespace hyp
{
    class SkeletalMeshRenderProxy : public MeshRenderProxy
    {
    public:
        SkeletalMeshRenderProxy(SceneProxy& sceneProxy, const Desc& desc);

        ~SkeletalMeshRenderProxy() noexcept override;

        VertexLayoutType getVertexLayoutType() const noexcept override;

        // 分配失败(矩阵表容量耗尽)时 MeshInstanceData 里的区间保持 kInvalidBoneMatrixRangeBase,
        // shader 按单位矩阵画 bind pose, 调用方不需要特殊处理这种降级; boneCount 为 0 时是 no-op
        void allocateSkinning(uint32_t boneCount);

        // 没有分配过时是 no-op
        void freeSkinning() noexcept;

        // 没有分配过时是 no-op
        void updateSkinningMatrices(std::vector<float3x4>&& matrices);

        // 姿势跳变时用, 避免 TAA 把这次不连续当成一帧内的真实运动, 没有分配过时是 no-op
        void markSkinningDiscontinuous() noexcept;

    private:
        std::optional<SkinningHandle> mSkinning;
    };

    template <>
    struct TProxyTraits<ProxyType::Skeletal_Mesh_Render>
    {
        using Proxy = SkeletalMeshRenderProxy;
    };
}
