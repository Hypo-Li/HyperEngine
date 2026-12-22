#include "ComponentVisualizers.h"

#include <Engine/Component/Collider/BoxCollider.h>
#include <Engine/Component/Collider/CapsuleCollider.h>
#include <Engine/Component/Collider/CompoundCollider.h>
#include <Engine/Component/Collider/ConvexHullCollider.h>
#include <Engine/Component/Collider/CylinderCollider.h>
#include <Engine/Component/Collider/MeshCollider.h>
#include <Engine/Component/Collider/PlaneCollider.h>
#include <Engine/Component/Collider/SphereCollider.h>
#include <Engine/Framework/Entity.h>

#include <Core/Math/Math.h>

#include <cmath>

namespace hyp::ed
{
    namespace
    {
        double4x4 makeCenterTransform(const Collider& collider)
        {
            double4x4 transform(1.0);
            transform[3] = double4(double3(collider.getCenter()), 1.0);
            return transform;
        }

        // 实体世界矩阵会再乘到这个变换上, 所以这里补一个 physicsScale / worldScale, 让最终显示的缩放
        // 恰好是物理实际使用的缩放
        double4x4 makePhysicsScaleCenterTransform(const Collider& collider)
        {
            const float3 worldScale = collider.getEntity()->getTransform().getWorldScale();
            const float3 physicsScale = collider.getPhysicsScale();

            double4x4 transform = makeCenterTransform(collider);
            for (int axis = 0; axis < 3; ++axis)
            {
                if (std::abs(worldScale[axis]) > 1e-6f)
                    transform[axis][axis] = double(physicsScale[axis]) / double(worldScale[axis]);
            }
            return transform;
        }

        class BoxColliderVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const BoxCollider& collider = static_cast<const BoxCollider&>(component);
                setRepresentative(slot, kVisualizationPriorityCollider, VisualizationIconType::Collider, false);

                VisualizationWireframeBox box;
                box.transform = makeCenterTransform(collider);
                box.halfExtents = collider.getHalfExtent();
                slot.detailItems.wireframeBoxes.push_back(box);
                slot.bounds = Sphered(double3(collider.getCenter()), Math::length(box.halfExtents));
            }
        };

        class SphereColliderVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const SphereCollider& collider = static_cast<const SphereCollider&>(component);
                setRepresentative(slot, kVisualizationPriorityCollider, VisualizationIconType::Collider, false);

                VisualizationWireframeSphere sphere;
                sphere.transform = makePhysicsScaleCenterTransform(collider);
                sphere.radius = collider.getRadius();
                slot.detailItems.wireframeSpheres.push_back(sphere);
                slot.bounds = Sphered(double3(collider.getCenter()), sphere.radius);
            }
        };

        class CapsuleColliderVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const CapsuleCollider& collider = static_cast<const CapsuleCollider&>(component);
                setRepresentative(slot, kVisualizationPriorityCollider, VisualizationIconType::Collider, false);

                VisualizationWireframeCapsule capsule;
                capsule.transform = makePhysicsScaleCenterTransform(collider);
                capsule.radius = collider.getRadius();
                capsule.halfHeight = collider.getHalfHeight();
                slot.detailItems.wireframeCapsules.push_back(capsule);
                slot.bounds = Sphered(double3(collider.getCenter()), capsule.radius + capsule.halfHeight);
            }
        };

        class CylinderColliderVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const CylinderCollider& collider = static_cast<const CylinderCollider&>(component);
                setRepresentative(slot, kVisualizationPriorityCollider, VisualizationIconType::Collider, false);

                VisualizationWireframeCylinder cylinder;
                cylinder.transform = makePhysicsScaleCenterTransform(collider);
                cylinder.radius = collider.getRadius();
                cylinder.halfHeight = collider.getHalfHeight();
                slot.detailItems.wireframeCylinders.push_back(cylinder);
                slot.bounds = Sphered(double3(collider.getCenter()), std::hypot(cylinder.radius, cylinder.halfHeight));
            }
        };

        class ConvexHullColliderVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const ConvexHullCollider& collider = static_cast<const ConvexHullCollider&>(component);
                setRepresentative(slot, kVisualizationPriorityCollider, VisualizationIconType::Collider, false);

                ConvexHull* hull = collider.getHull();
                if (!hull || hull->getPointCount() == 0)
                    return;

                VisualizationWireframeGeometry geometry;
                geometry.geometry = hull->getOrCreateGeometryProxy();
                geometry.transform = makeCenterTransform(collider);
                slot.detailItems.wireframeGeometries.push_back(geometry);

                const Boxf& boundingBox = hull->getOrUpdateBoundingBox();
                slot.bounds = Sphered(double3(collider.getCenter()) + double3(boundingBox.getCenter()), Math::length(boundingBox.getExtent()));
            }
        };

        class MeshColliderVisualizer : public ComponentVisualizer
        {
        public:
            void build(const Component& component, VisualizationSlot& slot) const override
            {
                const MeshCollider& collider = static_cast<const MeshCollider&>(component);
                setRepresentative(slot, kVisualizationPriorityCollider, VisualizationIconType::Collider, false);

                StaticMesh* mesh = collider.getMesh();
                if (!mesh)
                    return;

                VisualizationWireframeGeometry geometry;
                geometry.geometry = mesh->getOrCreateGeometryProxy(collider.getLODLevel());
                slot.detailItems.wireframeGeometries.push_back(geometry);

                const Boxf& boundingBox = mesh->getOrUpdateBounds().getBox();
                slot.bounds = Sphered(double3(boundingBox.getCenter()), Math::length(boundingBox.getExtent()));
            }
        };

        using ColliderIconVisualizer = IconVisualizer<kVisualizationPriorityCollider, VisualizationIconType::Collider>;

        ComponentVisualizerRegistrar<BoxCollider, BoxColliderVisualizer> gBoxColliderVisualizer;
        ComponentVisualizerRegistrar<SphereCollider, SphereColliderVisualizer> gSphereColliderVisualizer;
        ComponentVisualizerRegistrar<CapsuleCollider, CapsuleColliderVisualizer> gCapsuleColliderVisualizer;
        ComponentVisualizerRegistrar<CylinderCollider, CylinderColliderVisualizer> gCylinderColliderVisualizer;
        ComponentVisualizerRegistrar<ConvexHullCollider, ConvexHullColliderVisualizer> gConvexHullColliderVisualizer;
        ComponentVisualizerRegistrar<MeshCollider, MeshColliderVisualizer> gMeshColliderVisualizer;
        ComponentVisualizerRegistrar<PlaneCollider, ColliderIconVisualizer> gPlaneColliderVisualizer;
        ComponentVisualizerRegistrar<CompoundCollider, ColliderIconVisualizer> gCompoundColliderVisualizer;
    }
}
