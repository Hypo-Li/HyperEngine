#include "../ScriptBinding.h"

#include <Core/Common/LogSystem.h>
#include <Engine/Component/Renderer/MeshRenderer.h>
#include <Engine/Component/Renderer/StaticMeshRenderer.h>
#include <Engine/Component/Renderer/SkeletalMeshRenderer.h>

#include <cmath>

namespace hyp::cs
{
    namespace
    {
        bool isSlotInRange(const MeshRenderer& renderer, int32_t index)
        {
            if (index >= 0 && static_cast<uint32_t>(index) < renderer.getOverrideMaterialCount())
                return true;

            LOG_WARN("Mesh renderer material slot {} is out of range", index);
            return false;
        }

        const ScriptBindingModule sMeshRendererBindings("MeshRenderer", [](ScriptBindingBuilder& api)
        {
            api.method("GetOverrideMaterialCount", [](MeshRenderer& renderer)
            {
                return static_cast<int32_t>(renderer.getOverrideMaterialCount());
            });

            api.method("GetOverrideMaterial", [](MeshRenderer& renderer, int32_t index)
            {
                if (!isSlotInRange(renderer, index))
                    return ObjectHandle{};
                return toScriptHandle(renderer.getOverrideMaterial(static_cast<uint32_t>(index)));
            });

            api.method("SetOverrideMaterial", [](MeshRenderer& renderer, int32_t index, ObjectHandle materialHandle) -> uint8_t
            {
                if (!isSlotInRange(renderer, index))
                    return 0;

                Material* material = ScriptTargetTraits<Material>::resolve(materialHandle);
                if (materialHandle.clazz && !material)
                    return 0;
                renderer.setOverrideMaterial(static_cast<uint32_t>(index), material);
                return 1;
            });

            api.method("GetEffectiveMaterial", [](MeshRenderer& renderer, int32_t index)
            {
                if (!isSlotInRange(renderer, index))
                    return ObjectHandle{};
                return toScriptHandle(renderer.getEffectiveMaterial(static_cast<uint32_t>(index)));
            });

            api.method("GetSortOrder", [](MeshRenderer& renderer) { return renderer.getSortOrder(); });
            api.method("SetSortOrder", [](MeshRenderer& renderer, int8_t value) { renderer.setSortOrder(value); });

            api.method("IsCastShadow", [](MeshRenderer& renderer) -> uint8_t { return renderer.isCastShadow() ? 1 : 0; });
            api.method("SetCastShadow", [](MeshRenderer& renderer, uint8_t value) { renderer.setCastShadow(value != 0); });

            api.method("IsReceiveDecals", [](MeshRenderer& renderer) -> uint8_t { return renderer.isReceiveDecals() ? 1 : 0; });
            api.method("SetReceiveDecals", [](MeshRenderer& renderer, uint8_t value) { renderer.setReceiveDecals(value != 0); });
        });

        const ScriptBindingModule sStaticMeshRendererBindings("StaticMeshRenderer", [](ScriptBindingBuilder& api)
        {
            api.method("GetMesh", [](StaticMeshRenderer& renderer) { return toScriptHandle(renderer.getMesh()); });

            api.method("SetMesh", [](StaticMeshRenderer& renderer, ObjectHandle meshHandle) -> uint8_t
            {
                StaticMesh* mesh = ScriptTargetTraits<StaticMesh>::resolve(meshHandle);
                if (meshHandle.clazz && !mesh)
                    return 0;
                renderer.setMesh(mesh);
                return 1;
            });
        });

        const ScriptBindingModule sSkeletalMeshRendererBindings("SkeletalMeshRenderer", [](ScriptBindingBuilder& api)
        {
            api.method("GetMesh", [](SkeletalMeshRenderer& renderer) { return toScriptHandle(renderer.getMesh()); });

            api.method("GetSocketWorldPosition", [](SkeletalMeshRenderer& renderer, int32_t socketIndex, double3* outPosition) -> uint8_t
            {
                if (!outPosition)
                    return 0;
                Quaternion rotation;
                float3 scale;
                return renderer.getSocketWorldTransform(socketIndex, *outPosition, rotation, scale) ? 1 : 0;
            });

            api.method("SetBoneLocalRotationOffset", [](SkeletalMeshRenderer& renderer, int32_t boneIndex, Quaternion offset) -> uint8_t
            {
                return renderer.setBoneLocalRotationOffset(boneIndex, offset) ? 1 : 0;
            });

            api.method("ClearBoneLocalRotationOffset", [](SkeletalMeshRenderer& renderer, int32_t boneIndex) -> uint8_t
            {
                return renderer.clearBoneLocalRotationOffset(boneIndex) ? 1 : 0;
            });
        });
    }
}
