#include "../ScriptBinding.h"

#include <Engine/Framework/Scene.h>
#include <Engine/Component/Collider/Collider.h>

namespace hyp::cs
{
    HString* resolveHStringForInput(uintptr_t handle) noexcept;

    namespace
    {
        SceneQueryParams makeQueryParams(uint32_t mask, uint8_t triggers, const ObjectHandle* entities, int32_t entityCount, const ObjectHandle* colliders, int32_t colliderCount)
        {
            SceneQueryParams params;
            params.layerMask = mask;
            params.includeTriggers = triggers != 0;
            for (int32_t i = 0; i < entityCount; ++i)
                if (Entity* entity = ScriptTargetTraits<Entity>::resolve(entities[i])) params.addIgnoredEntity(entity);
            for (int32_t i = 0; i < colliderCount; ++i)
                if (Collider* collider = ScriptTargetTraits<Collider>::resolve(colliders[i])) params.addIgnoredCollider(collider);
            return params;
        }

        const ScriptBindingModule sSceneBindings("Scene", [](ScriptBindingBuilder& api)
        {
            api.method("Raycast", [](Scene& scene, double3 start, double3 end, uint32_t mask, uint8_t triggers,
                const ObjectHandle* entities, int32_t entityCount, const ObjectHandle* colliders, int32_t colliderCount,
                ObjectHandle* collider, double3* position, float3* normal, float* distance) -> uint8_t
            {
                SceneRaycastHit hit;
                if (!scene.raycast(start, end, hit, makeQueryParams(mask, triggers, entities, entityCount, colliders, colliderCount))) return 0;
                *collider = toScriptHandle(hit.collider);
                *position = hit.position;
                *normal = hit.normal;
                *distance = hit.distance;
                return 1;
            });
            api.method("OverlapSphere", [](Scene& scene, double3 center, float radius, uint32_t mask, uint8_t triggers,
                const ObjectHandle* entities, int32_t entityCount, const ObjectHandle* colliders, int32_t colliderCount,
                ObjectHandle* output, int32_t capacity) -> int32_t
            {
                auto hits = scene.overlapSphere(center, radius, makeQueryParams(mask, triggers, entities, entityCount, colliders, colliderCount));
                for (int32_t i = 0; i < capacity && static_cast<size_t>(i) < hits.size(); ++i) output[i] = toScriptHandle(hits[i]);
                return static_cast<int32_t>(hits.size());
            });
            api.method("CreateEntity", [](Scene& scene, uintptr_t nameHandle)
            {
                HString* name = resolveHStringForInput(nameHandle);
                return toScriptHandle(name ? scene.createEntity(*name) : nullptr);
            });

            api.method("DestroyEntity", [](Scene& scene, ObjectHandle entity, uint8_t destroyChildren) -> uint8_t
            {
                Entity* target = ScriptTargetTraits<Entity>::resolve(entity);
                return target && target->getScene() == &scene && scene.destroyEntity(target, destroyChildren != 0);
            });

            api.method("FindEntity", [](Scene& scene, uintptr_t nameHandle)
            {
                HString* name = resolveHStringForInput(nameHandle);
                return toScriptHandle(name ? scene.findEntity(*name) : nullptr);
            });

            api.method("CreateObject", [](Scene& scene, Class* clazz, ObjectHandle scope)
            {
                return scene.getScriptSystem().getPlayingObjectTable().create(clazz, scope);
            });

            api.method("ReleaseObject", [](Scene& scene, ObjectHandle object) -> uint8_t
            {
                return scene.getScriptSystem().getPlayingObjectTable().release(object) ? 1 : 0;
            });
        });
    }
}
