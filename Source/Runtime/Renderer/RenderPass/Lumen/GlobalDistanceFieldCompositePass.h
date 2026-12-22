#pragma once
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/RendererContext.h>

#include <RenderBase/RenderGraph/RenderGraph.h>

namespace hyp
{
    class CameraProxy;

    // Global Distance Field 的 GPU 更新: CPU 只决定 cascade 中心和更新区域, 实例剔除、更新格子筛选、
    // cull grid、brick 分配(GPU free list)、合成全部是这里添加的 compute pass, 见
    // Shader/GlobalDistanceField/GlobalDistanceField*.slang。
    //
    // 独立于 DeferredPipeline 之外(不接入 RenderPipeline.cpp 的正常渲染流程), 跟
    // MeshSDFPass 同样的理由: 先把这条数据链路本身实现对、验证过, 接入实时管线是分开的
    // 下一步。
    class GlobalDistanceFieldCompositePass
    {
    public:
        static void addToRenderGraph(
            rg::RenderGraph& renderGraph,
            RendererContext& rendererContext,
            const SceneProxy& scene,
            const CameraProxy& cameraProxy
        );
    };
}
