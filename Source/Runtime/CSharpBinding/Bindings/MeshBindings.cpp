#include "../ScriptBinding.h"

#include <Core/Common/LogSystem.h>
#include <Engine/Mesh/Mesh.h>
#include <Engine/Mesh/SkeletalMesh.h>
#include <Engine/Skeleton/Skeleton.h>

namespace hyp::cs
{
    HString* resolveHStringForInput(uintptr_t handle) noexcept;

    namespace
    {
        const ScriptBindingModule sMeshBindings("Mesh", [](ScriptBindingBuilder& api)
        {
            api.method("GetLODCount", [](Mesh& mesh) { return static_cast<int32_t>(mesh.getLODCount()); });
            api.method("GetMaterialCount", [](Mesh& mesh) { return static_cast<int32_t>(mesh.getMaterialCount()); });

            api.method("GetMaterial", [](Mesh& mesh, int32_t index)
            {
                if (index < 0 || static_cast<uint32_t>(index) >= mesh.getMaterialCount())
                {
                    LOG_WARN("Mesh material index {} is out of range", index);
                    return ObjectHandle{};
                }
                return toScriptHandle(mesh.getMaterial(static_cast<uint32_t>(index)));
            });

            api.method("GetSectionCount", [](Mesh& mesh, int32_t lodLevel) -> int32_t
            {
                if (lodLevel < 0 || static_cast<uint32_t>(lodLevel) >= mesh.getLODCount())
                {
                    LOG_WARN("Mesh LOD level {} is out of range", lodLevel);
                    return 0;
                }
                return static_cast<int32_t>(mesh.getLOD(static_cast<uint32_t>(lodLevel)).sections.size());
            });
        });

        const ScriptBindingModule sSkeletalMeshBindings("SkeletalMesh", [](ScriptBindingBuilder& api)
        {
            api.method("GetSkeleton", [](SkeletalMesh& mesh) { return toScriptHandle(mesh.getSkeleton()); });
        });

        const ScriptBindingModule sSkeletonBindings("Skeleton", [](ScriptBindingBuilder& api)
        {
            api.method("FindBoneIndex", [](Skeleton& skeleton, uintptr_t name) -> int32_t
            {
                HString* boneName = resolveHStringForInput(name);
                return boneName ? skeleton.findBoneIndex(*boneName) : -1;
            });
            api.method("FindSocketIndex", [](Skeleton& skeleton, uintptr_t name) -> int32_t
            {
                HString* socketName = resolveHStringForInput(name);
                return socketName ? skeleton.findSocketIndex(*socketName) : -1;
            });
        });
    }
}
