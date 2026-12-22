#pragma once
#include <Core/Common/Guid.h>
#include <Core/Math/Vector.h>

#include <cstdint>
#include <future>
#include <memory>

namespace hyp
{
    inline uint32_t packMeshSubIndex(uint32_t lodLevel, uint32_t submeshIndex) noexcept
    {
        return (lodLevel << 16) | (submeshIndex & 0xFFFFu);
    }

    inline uint32_t getMeshSubIndexLod(uint32_t subIndex) noexcept
    {
        return subIndex >> 16;
    }

    inline uint32_t getMeshSubIndexSubmesh(uint32_t subIndex) noexcept
    {
        return subIndex & 0xFFFFu;
    }

    struct HitTestResult
    {
        // 无效表示没点中任何东西
        Guid owner;
        // 含义随 owner 的组件类型而定: 网格是 packMeshSubIndex(lod, submesh), 可视化条目是各自约定的子索引
        uint32_t subIndex = 0;
        // 命中的那个像素(视图内坐标, 原点在左上角)和它的深度, 只有 owner 有效时才有意义
        int2 pixel = int2(0, 0);
        float depth = 0.0f;
    };

    struct HitTestRequest
    {
        // 视图内的像素坐标, 原点在左上角
        int2 pixel;
        // 在点击点周围这个半径内取离点击点最近的命中
        int32_t radius = 0;
        std::shared_ptr<std::promise<HitTestResult>> promise;
    };
}
