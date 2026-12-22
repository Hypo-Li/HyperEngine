#include "EntityGizmoTarget.h"
#include "../SceneSelection.h"
#include "../UndoStack.h"

#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Scene.h>
#include <Engine/Component/Prefab/PrefabInstance.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace hyp::ed
{
    namespace
    {
        struct GizmoOverride
        {
            Guid instanceId;
            Guid transformId;
            HString propertyName;
            bool wasOverridden;
        };

        void restoreGizmoOverrides(const std::vector<GizmoOverride>& entries, bool forward)
        {
            for (const GizmoOverride& entry : entries)
            {
                auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(entry.instanceId));
                if (!instance)
                    continue;
                if (forward || entry.wasOverridden)
                    instance->addOverride(entry.transformId, entry.propertyName);
                else
                    instance->removeOverride(entry.transformId, entry.propertyName);
            }
        }
    }

    bool EntityGizmoTarget::begin(Scene& scene, const SceneSelection& selection, GizmoMode mode, const GeoCoordSystem* globe)
    {
        mRoots.clear();
        mMode = mode;
        mGlobe.reset();
        if (globe)
            mGlobe = *globe;

        const std::unordered_set<Guid>& selectedIds = selection.getSelectedEntityIds();
        for (const Guid& id : selectedIds)
        {
            Entity* entity = scene.findEntity(id);
            if (!entity)
                continue;

            bool hasSelectedAncestor = false;
            for (Entity* ancestor = entity->getParent(); ancestor; ancestor = ancestor->getParent())
            {
                if (selectedIds.contains(ancestor->getGuid()))
                {
                    hasSelectedAncestor = true;
                    break;
                }
            }
            if (hasSelectedAncestor)
                continue;

            const Transform& transform = entity->getTransform();
            mRoots.push_back(Root{ EntityRef::capture(*entity), transform.getWorldPosition(), transform.getWorldRotation(), transform.getWorldScale(), transform.getLocalScale() });
        }

        if (mRoots.empty())
            return false;

        Entity* pivotEntity = selection.getLastSelectedEntity();
        mPivot = pivotEntity ? pivotEntity->getTransform().getWorldPosition() : mRoots.front().position;
        if (mGlobe)
            mPivotEnu = glm::mat3_cast(glm::dquat(mGlobe->makeEnuRotation(mPivot)));
        return true;
    }

    void EntityGizmoTarget::apply(const GizmoDelta& delta)
    {
        glm::dquat rotationDelta = glm::angleAxis(delta.rotationAngle, delta.rotationAxis);
        for (const Root& root : mRoots)
        {
            double3 position = root.position;
            Quaternion rotation = root.rotation;
            float3 scale = root.scale;

            switch (mMode)
            {
            case GizmoMode::Translate:
                if (mGlobe)
                {
                    // Gizmo 给的是沿枢轴处东北天的直线位移; 分解成 (东, 北, 上) 后, 每个实体在自己的位置沿地表走,
                    // 东北天旋转(世界旋转相对当地东北天)保持不变, 所以世界旋转随位置改变
                    const double3 enuOffset(
                        glm::dot(delta.translation, mPivotEnu[0]),
                        glm::dot(delta.translation, mPivotEnu[1]),
                        glm::dot(delta.translation, mPivotEnu[2]));
                    position = mGlobe->moveAlongSurface(root.position, enuOffset);
                    const Quaternion oldEnu = mGlobe->makeEnuRotation(root.position);
                    const Quaternion newEnu = mGlobe->makeEnuRotation(position);
                    rotation = glm::normalize(newEnu * glm::inverse(oldEnu) * root.rotation);
                }
                else
                {
                    position += delta.translation;
                }
                break;
            case GizmoMode::Rotate:
                position = mPivot + rotationDelta * (root.position - mPivot);
                rotation = Quaternion(glm::normalize(rotationDelta * glm::dquat(root.rotation)));
                break;
            case GizmoMode::Scale:
            {
                // 照 UE AActor::EditorApplyScale: 相对缩放按分量直接加增量, 位置偏移转进实体自己的本地坐标系再按新旧缩放之比缩放
                float3 newLocalScale = (root.localScale + float3(delta.scale)) * float3(delta.scaleFactor);
                float3 safeLocalScale(root.localScale.x != 0.0f ? root.localScale.x : 1.0f, root.localScale.y != 0.0f ? root.localScale.y : 1.0f, root.localScale.z != 0.0f ? root.localScale.z : 1.0f);
                glm::dquat entityRotation(root.rotation);
                double3 localOffset = glm::inverse(entityRotation) * (root.position - mPivot);
                localOffset *= double3(newLocalScale / safeLocalScale);
                position = mPivot + entityRotation * localOffset;

                Transform& transform = root.ref.resolve()->getTransform();
                transform.setLocalScale(newLocalScale);
                transform.setWorldPosition(position);
                continue;
            }
            }

            root.ref.resolve()->getTransform().setWorldTransform(position, rotation, scale);
        }
    }

    void EntityGizmoTarget::write(const std::vector<Root>& roots)
    {
        for (const Root& root : roots)
            root.ref.resolve()->getTransform().setWorldTransform(root.position, root.rotation, root.scale);
    }

    void EntityGizmoTarget::end(UndoStack& undoStack)
    {
        std::vector<Root> before = std::move(mRoots);
        mRoots.clear();

        std::vector<Root> after;
        std::vector<GizmoOverride> overrides;
        after.reserve(before.size());
        bool changed = false;
        for (const Root& root : before)
        {
            const Transform& transform = root.ref.resolve()->getTransform();
            Root current{ root.ref, transform.getWorldPosition(), transform.getWorldRotation(), transform.getWorldScale(), transform.getLocalScale() };
            changed |= current.position != root.position || current.rotation != root.rotation ||
                current.scale != root.scale || current.localScale != root.localScale;
            after.push_back(current);

            Entity* entity = root.ref.resolve();
            if (entity->getComponent<PrefabInstance>())
                continue;
            for (Entity* ancestor = entity->getParent(); ancestor; ancestor = ancestor->getParent())
            {
                PrefabInstance* instance = ancestor->getComponent<PrefabInstance>();
                if (!instance)
                    continue;
                std::optional<Guid> templateId = instance->findTemplateTransformId(entity);
                if (!templateId)
                    break;
                auto record = [&](HString propertyName)
                {
                    overrides.push_back({ instance->getGuid(), *templateId, propertyName,
                        instance->isOverridden(*templateId, propertyName) });
                };
                if (current.position != root.position)
                    record("Local Position"_hs);
                if (current.rotation != root.rotation)
                    record("Local Rotation"_hs);
                if (current.localScale != root.localScale)
                    record("Local Scale"_hs);
                break;
            }
        }

        if (!changed)
            return;

        restoreGizmoOverrides(overrides, true);
        const char* name = mMode == GizmoMode::Translate ? "Move Entities" : mMode == GizmoMode::Rotate ? "Rotate Entities" : "Scale Entities";
        undoStack.push(name,
            [before = std::move(before), overrides]() { write(before); restoreGizmoOverrides(overrides, false); },
            [after = std::move(after), overrides]() { write(after); restoreGizmoOverrides(overrides, true); });
    }

    void EntityGizmoTarget::cancel()
    {
        write(mRoots);
        mRoots.clear();
    }
}
