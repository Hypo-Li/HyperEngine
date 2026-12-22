#pragma once
#include <Core/Common/Guid.h>
#include <Core/Common/HString.h>
#include <Core/Common/RefCounted.h>
#include <Core/Object/Object.h>
#include <Core/Reflection/Property.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace hyp
{
    class Class;
}

namespace hyp::ed
{
    struct SnapshotNode
    {
        enum class Kind : uint8_t
        {
            Leaf,
            Object,
            Struct,
            Sequence,
        };

        Kind kind = Kind::Leaf;
        HString name;
        Type* type = nullptr;
        std::shared_ptr<void> leaf;
        Guid guid;
        Class* objectClass = nullptr;
        std::vector<SnapshotNode> children;
    };

    struct PathStep
    {
        HString field;
        size_t index = 0;
    };

    struct PatchEntry
    {
        std::vector<PathStep> path;
        SnapshotNode before;
        SnapshotNode after;
    };

    bool isCompositeType(Type* type);

    SnapshotNode snapshotComposite(Type* type, const void* value);

    void diffSnapshots(const SnapshotNode& before, const SnapshotNode& after, std::vector<PatchEntry>& outPatches);

    std::shared_ptr<void> buildPatchedValue(const Property& property, const void* owner, std::span<const PatchEntry> patches, bool useAfter);

    bool resolveObjectReference(Guid guid, Class* objectClass, Object*& outObject);
}
