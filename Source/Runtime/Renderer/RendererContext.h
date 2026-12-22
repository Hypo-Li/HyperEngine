#pragma once
#include <Core/Common/Api.h>
#include <Renderer/IndicesBuffer.h>
#include <Renderer/SceneView.h>
#include <Renderer/PassStorage.h>

#include <RenderBase/RenderBackend.h>
#include <RenderBase/GpuResource/VertexLayout.h>
#include <RHI/BindGroup.h>

#include <cassert>
#include <span>
#include <vector>

namespace hyp
{
    class HYP_API RendererContext
    {
    public:
        RendererContext(RenderBackend& renderBackend);
        RendererContext(const RendererContext&) = delete;
        RendererContext& operator=(const RendererContext&) = delete;

        ~RendererContext() = default;

        RenderBackend& getRenderBackend() noexcept
        {
            return mRenderBackend;
        }

        ViewDataManager& getViewDataManager() noexcept
        {
            return mViewDataManager;
        }

        PassStorage& getPassStorage() noexcept
        {
            return mPassStorage;
        }

        IndicesBuffer& getIndicesBuffer() noexcept
        {
            return mIndicesBuffer;
        }

        const rhi::PipelineLayout& getGlobalPipelineLayout() const noexcept
        {
            return *mGlobalPipelineLayout;
        }

        const rhi::BindGroupLayout& getGlobalDataBindGroupLayout() const noexcept
        {
            return *mGlobalDataBindGroupLayout;
        }

        static TRefCountPtr<rhi::BindGroupLayout> createInstanceDataBindGroupLayout(BindGroupLayoutCache& cache);

        static TRefCountPtr<rhi::BindGroupLayout> createStaticMeshBindGroupLayout(BindGroupLayoutCache& cache);

        static TRefCountPtr<rhi::BindGroupLayout> createSkeletalBindGroupLayout(BindGroupLayoutCache& cache);

        static TRefCountPtr<rhi::BindGroupLayout> createQuadBindGroupLayout(BindGroupLayoutCache& cache);

        static TRefCountPtr<rhi::BindGroupLayout> createSplineBindGroupLayout(BindGroupLayoutCache& cache);

        static TRefCountPtr<rhi::BindGroupLayout> createDecalBindGroupLayout(BindGroupLayoutCache& cache);

        static TRefCountPtr<rhi::BindGroupLayout> createGlobeBindGroupLayout(BindGroupLayoutCache& cache);

        static TRefCountPtr<rhi::BindGroupLayout> createVertexLayoutBindGroupLayout(BindGroupLayoutCache& cache, VertexLayoutType vertexLayoutType);

        // 拼出一个顶点布局的绑定组里的全部缓冲: 先是 SceneProxy 提供的(InstanceData、索引缓冲等), 再是这个顶点布局自己的, 下标就是绑定号
        static std::vector<const rhi::Buffer*> makeVertexLayoutBuffers(
            std::span<const rhi::Buffer* const> sceneBuffers,
            std::span<const rhi::Buffer* const> layoutBuffers);

        // 把缓冲整个绑定到绑定组, 第 i 个缓冲写到绑定号 i
        static void writeVertexLayoutBuffers(rhi::BindGroup& bindGroup, std::span<const rhi::Buffer* const> buffers);

        const rhi::BindGroupLayout& getInstanceDataBindGroupLayout() const noexcept
        {
            return *mInstanceDataBindGroupLayout;
        }

        const rhi::BindGroupLayout& getStaticMeshBindGroupLayout() const noexcept
        {
            return *mStaticMeshBindGroupLayout;
        }

        const rhi::BindGroupLayout& getSkeletalBindGroupLayout() const noexcept
        {
            return *mSkeletalBindGroupLayout;
        }

        const rhi::BindGroupLayout& getQuadBindGroupLayout() const noexcept
        {
            return *mQuadBindGroupLayout;
        }

        const rhi::BindGroupLayout& getSplineBindGroupLayout() const noexcept
        {
            return *mSplineBindGroupLayout;
        }

        const rhi::BindGroupLayout& getDecalBindGroupLayout() const noexcept
        {
            return *mDecalBindGroupLayout;
        }

        const rhi::BindGroupLayout& getGlobeBindGroupLayout() const noexcept
        {
            return *mGlobeBindGroupLayout;
        }

        const rhi::BindGroupLayout& getVertexLayoutBindGroupLayout(VertexLayoutType vertexLayoutType) const noexcept
        {
            switch (vertexLayoutType)
            {
            case VertexLayoutType::Static_Mesh: return *mStaticMeshBindGroupLayout;
            case VertexLayoutType::Skeletal_Mesh: return *mSkeletalBindGroupLayout;
            case VertexLayoutType::Quad: return *mQuadBindGroupLayout;
            case VertexLayoutType::Decal: return *mDecalBindGroupLayout;
            case VertexLayoutType::Spline_Mesh: return *mSplineBindGroupLayout;
            case VertexLayoutType::Globe: return *mGlobeBindGroupLayout;
            case VertexLayoutType::Unknown: break;
            }
            assert(false && "Invalid VertexLayoutType");
            return *mStaticMeshBindGroupLayout;
        }

    private:
        void initGlobalPipelineLayout();

    private:
        RenderBackend& mRenderBackend;
        TRefCountPtr<const rhi::BindGroupLayout> mGlobalDataBindGroupLayout;
        TRefCountPtr<const rhi::BindGroupLayout> mInstanceDataBindGroupLayout;
        TRefCountPtr<const rhi::BindGroupLayout> mStaticMeshBindGroupLayout;
        TRefCountPtr<const rhi::BindGroupLayout> mSkeletalBindGroupLayout;
        TRefCountPtr<const rhi::BindGroupLayout> mQuadBindGroupLayout;
        TRefCountPtr<const rhi::BindGroupLayout> mSplineBindGroupLayout;
        TRefCountPtr<const rhi::BindGroupLayout> mDecalBindGroupLayout;
        TRefCountPtr<const rhi::BindGroupLayout> mGlobeBindGroupLayout;
        TRefCountPtr<const rhi::PipelineLayout> mGlobalPipelineLayout;

        ViewDataManager mViewDataManager;
        IndicesBuffer mIndicesBuffer;
        PassStorage mPassStorage;
    };
}
