#pragma once
#include <RenderBase/Proxy/ProxyHandle.h>
#include <RenderBase/RenderBaseDefines.h>

#include <Core/Common/Guid.h>
#include <Core/Math/Sphere.h>
#include <Core/Math/Vector.h>

#include <bitset>
#include <cstdint>
#include <vector>

namespace hyp
{
    inline constexpr size_t kMaxVisualizerCount = 128;

    using VisualizationMask = std::bitset<kMaxVisualizerCount>;

    enum class VisualizationIconType : uint32_t
    {
        Light,
        Camera,
        SkyLight,
        Joint,
        Collider,
        Mesh,
        Decal,
        Environment,
        Spline,
        Quad,
        GSplat,
    };

    inline constexpr float kVisualizationDefaultIconSize = 16.0f;

    // color/pickId/ignoreDepth 是每种可视化图元都要带的公共字段, 抽出来避免每个 struct
    // 重复写三遍。pickId 只在拾取的那一帧由 HitTestPass 填写, 其余时候是 0
    struct VisualizationItemBase
    {
        float4 color{ 1.0f, 1.0f, 1.0f, 1.0f };
        uint32_t pickId = 0;
        uint32_t subIndex = 0;
        bool ignoreDepth = false;
        Guid owner;

        bool operator==(const VisualizationItemBase&) const = default;
    };

    struct VisualizationIcon : VisualizationItemBase
    {
        double3 position{ 0.0 };
        VisualizationIconType type = VisualizationIconType::Light;
        float size = 1.0f;

        bool operator==(const VisualizationIcon&) const = default;
    };

    struct VisualizationPoint : VisualizationItemBase
    {
        double3 position{ 0.0 };
        float size = 1.0f;

        bool operator==(const VisualizationPoint&) const = default;
    };

    struct VisualizationLine : VisualizationItemBase
    {
        double3 start{ 0.0 };
        double3 end{ 0.0 };

        bool operator==(const VisualizationLine&) const = default;
    };

    struct VisualizationWireframeBox : VisualizationItemBase
    {
        double4x4 transform{ 1.0 };
        float3 halfExtents{ 0.5f, 0.5f, 0.5f };

        bool operator==(const VisualizationWireframeBox&) const = default;
    };

    struct VisualizationWireframeSphere : VisualizationItemBase
    {
        double4x4 transform{ 1.0 };
        float radius = 0.5f;

        bool operator==(const VisualizationWireframeSphere&) const = default;
    };

    struct VisualizationWireframeCapsule : VisualizationItemBase
    {
        double4x4 transform{ 1.0 };
        float radius = 0.5f;
        float halfHeight = 0.5f; // 不含两端半球的那一段圆柱体半高

        bool operator==(const VisualizationWireframeCapsule&) const = default;
    };

    struct VisualizationWireframeCylinder : VisualizationItemBase
    {
        double4x4 transform{ 1.0 };
        float radius = 0.5f;
        float halfHeight = 0.5f;

        bool operator==(const VisualizationWireframeCylinder&) const = default;
    };

    // 锥形光源的可视化惯例形状(放射线 + 边界圆 + 两条正交球冠弧), 不是通用几何锥体的线框——
    // 形状照抄 LightVolume.slang 的 computeConeLocalPosition(), 但这里是烘焙单位网格 + 非均匀
    // 缩放近似任意半角, 不是逐实例现算
    struct VisualizationWireframeSphericalCone : VisualizationItemBase
    {
        double4x4 transform{ 1.0 }; // 锥顶在原点, 轴向沿 -Z(跟聚光灯锥轴约定一致)
        float range = 1.0f;
        float halfAngle = 0.5f; // 弧度

        bool operator==(const VisualizationWireframeSphericalCone&) const = default;
    };

    // geometry 由调用方通过资源自己的 getOrCreateGeometryProxy() 拿到(比如
    // ConvexHull::getOrCreateGeometryProxy()、Mesh::getOrCreateGeometryProxy()),
    // Visualization 这一层不负责创建/缓存几何本身。不叫 XxxMesh 是因为凸包和网格都走这一个
    // 类型, 不是网格专属
    struct VisualizationWireframeGeometry : VisualizationItemBase
    {
        GeometryProxyHandle geometry;
        double4x4 transform{ 1.0 };

        bool operator==(const VisualizationWireframeGeometry&) const = default;
    };

    // 一帧攒出来的全部可视化条目, 按图元种类分组存, 不是一个异构列表——每种类型对应
    // 渲染线程固定的一套顶点展开/管线, 分开存直接对应"每种各画一次 instanced draw"
    struct VisualizationItems
    {
        std::vector<VisualizationIcon> icons;
        std::vector<VisualizationPoint> points;
        std::vector<VisualizationLine> lines;
        std::vector<VisualizationWireframeBox> wireframeBoxes;
        std::vector<VisualizationWireframeSphere> wireframeSpheres;
        std::vector<VisualizationWireframeCapsule> wireframeCapsules;
        std::vector<VisualizationWireframeCylinder> wireframeCylinders;
        std::vector<VisualizationWireframeSphericalCone> wireframeSphericalCones;
        std::vector<VisualizationWireframeGeometry> wireframeGeometries;

        bool empty() const noexcept
        {
            return icons.empty() &&
                points.empty() &&
                lines.empty() &&
                wireframeBoxes.empty() &&
                wireframeSpheres.empty() &&
                wireframeCapsules.empty() &&
                wireframeCylinders.empty() &&
                wireframeSphericalCones.empty() &&
                wireframeGeometries.empty();
        }

        bool operator==(const VisualizationItems&) const = default;
    };

    // 坐标全部是实体局部空间
    struct VisualizationSlot
    {
        Guid component;
        uint8_t visualizerIndex = 0;
        uint8_t priority = 0;
        bool hasOwnVisual = false;
        VisualizationIcon icon;
        VisualizationItems detailItems;
        Sphered bounds{ double3(0.0), 0.0 };

        bool operator==(const VisualizationSlot&) const = default;
    };
}
