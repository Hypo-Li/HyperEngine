#include "PropertyPatch.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Core/Object/GarbageCollector.h>
#include <Core/Reflection/Class.h>
#include <Core/Reflection/Reflection.h>
#include <Core/Reflection/Special/StdArray.h>
#include <Core/Reflection/Special/StdVector.h>
#include <Core/Reflection/Structure.h>
#include <Engine/Context.h>

#include <functional>
#include <new>
#include <unordered_map>

namespace hyp::ed
{
    namespace
    {
        constexpr std::align_val_t kValueAlignment{ 64 };

        using CopyLeaf = std::function<void(void*)>;

        std::shared_ptr<void> allocateValue(Type* type)
        {
            void* memory = ::operator new(type->getSize(), kValueAlignment);
            type->construct(memory);
            return std::shared_ptr<void>(memory, [type](void* value)
            {
                type->destruct(value);
                ::operator delete(value, kValueAlignment);
            });
        }

        bool isSequence(Type* type)
        {
            if (type->getKind() != Type::Kind::Special)
                return false;

            const Special::Case specialCase = static_cast<Special*>(type)->getCase();
            return specialCase == Special::Case::StdVector || specialCase == Special::Case::StdArray;
        }

        struct SequenceView
        {
            StdVector* vector = nullptr;
            StdArray* array = nullptr;

            explicit SequenceView(Type* type)
            {
                if (static_cast<Special*>(type)->getCase() == Special::Case::StdVector)
                    vector = static_cast<StdVector*>(type);
                else
                    array = static_cast<StdArray*>(type);
            }

            Type* elementType() const
            {
                return vector ? vector->getElementType() : array->getElementType();
            }

            size_t count(const void* instance) const
            {
                return vector ? vector->getElementCount(instance) : array->getElementCount();
            }

            const void* elementPtr(const void* instance, size_t index) const
            {
                return vector ? vector->getElementPtr(instance, index) : array->getElementPtr(instance, index);
            }

            void* elementPtr(void* instance, size_t index) const
            {
                return vector ? vector->getElementPtr(instance, index) : array->getElementPtr(instance, index);
            }

            void getElement(const void* instance, size_t index, void* out) const
            {
                if (vector)
                    vector->getElement(instance, index, out);
                else
                    array->getElement(instance, index, out);
            }

            void setElement(void* instance, size_t index, const void* value) const
            {
                if (vector)
                    vector->setElement(instance, index, value);
                else
                    array->setElement(instance, index, value);
            }

            bool resize(void* instance, size_t size) const
            {
                if (vector)
                {
                    vector->resize(instance, size);
                    return true;
                }
                return array->getElementCount() == size;
            }
        };

        SnapshotNode snapshotSlot(Type* type, const void* slot, HString name, const CopyLeaf& copyLeaf);

        void snapshotChildren(SnapshotNode& node, Type* type, const void* instance)
        {
            if (type->getKind() == Type::Kind::Structure)
            {
                node.kind = SnapshotNode::Kind::Struct;
                for (Property* property : static_cast<Structure*>(type)->getProperties())
                {
                    node.children.push_back(snapshotSlot(
                        property->getDeclaredType(),
                        property->getValuePtr(instance),
                        property->getName(),
                        [property, instance](void* out) { property->getValue(instance, out); }));
                }
                return;
            }

            node.kind = SnapshotNode::Kind::Sequence;
            const SequenceView sequence(type);
            const size_t count = sequence.count(instance);
            node.children.reserve(count);
            for (size_t i = 0; i < count; ++i)
            {
                node.children.push_back(snapshotSlot(
                    sequence.elementType(),
                    sequence.elementPtr(instance, i),
                    HString(),
                    [sequence, instance, i](void* out) { sequence.getElement(instance, i, out); }));
            }
        }

        SnapshotNode snapshotSlot(Type* type, const void* slot, HString name, const CopyLeaf& copyLeaf)
        {
            SnapshotNode node;
            node.name = name;
            node.type = type;

            if (type->getKind() == Type::Kind::Class)
            {
                node.kind = SnapshotNode::Kind::Object;
                Object* object = *static_cast<Object* const*>(slot);
                if (object)
                {
                    node.guid = object->getGuid();
                    node.objectClass = object->getClass();
                }
                return node;
            }

            if (isCompositeType(type))
            {
                snapshotChildren(node, type, slot);
                return node;
            }

            node.kind = SnapshotNode::Kind::Leaf;
            node.leaf = allocateValue(type);
            copyLeaf(node.leaf.get());
            return node;
        }

        void diffNodes(const SnapshotNode& before, const SnapshotNode& after, std::vector<PathStep>& path, std::vector<PatchEntry>& out)
        {
            bool equal = true;
            switch (before.kind)
            {
            case SnapshotNode::Kind::Object:
                equal = before.guid == after.guid;
                break;
            case SnapshotNode::Kind::Leaf:
                equal = before.type->compare(before.leaf.get(), after.leaf.get());
                break;
            default:
                if (before.children.size() == after.children.size())
                {
                    for (size_t i = 0; i < before.children.size(); ++i)
                    {
                        path.push_back(before.kind == SnapshotNode::Kind::Struct ? PathStep{ before.children[i].name, 0 } : PathStep{ HString(), i });
                        diffNodes(before.children[i], after.children[i], path, out);
                        path.pop_back();
                    }
                    return;
                }
                equal = false;
                break;
            }

            if (!equal)
                out.push_back(PatchEntry{ path, before, after });
        }

        bool assignChild(Type* parentType, void* parent, const PathStep& step, Type* childType, const SnapshotNode& node);

        bool fillComposite(Type* type, void* instance, const SnapshotNode& node)
        {
            if (node.kind == SnapshotNode::Kind::Struct)
            {
                if (type->getKind() != Type::Kind::Structure)
                    return false;

                for (const SnapshotNode& child : node.children)
                {
                    Property* property = static_cast<Structure*>(type)->getProperty(child.name);
                    if (!property || !assignChild(type, instance, PathStep{ child.name, 0 }, property->getDeclaredType(), child))
                        return false;
                }
                return true;
            }

            if (node.kind != SnapshotNode::Kind::Sequence || !isSequence(type))
                return false;

            const SequenceView sequence(type);
            if (!sequence.resize(instance, node.children.size()))
                return false;

            for (size_t i = 0; i < node.children.size(); ++i)
            {
                if (!assignChild(type, instance, PathStep{ HString(), i }, sequence.elementType(), node.children[i]))
                    return false;
            }
            return true;
        }

        bool writeSlot(Type* parentType, void* parent, const PathStep& step, const void* value)
        {
            if (parentType->getKind() == Type::Kind::Structure)
            {
                Property* property = static_cast<Structure*>(parentType)->getProperty(step.field);
                if (!property)
                    return false;

                property->setRawValue(parent, value);
                return true;
            }

            if (!isSequence(parentType))
                return false;

            const SequenceView sequence(parentType);
            if (step.index >= sequence.count(parent))
                return false;

            sequence.setElement(parent, step.index, value);
            return true;
        }

        bool assignChild(Type* parentType, void* parent, const PathStep& step, Type* childType, const SnapshotNode& node)
        {
            if (node.kind == SnapshotNode::Kind::Object)
            {
                NoGCGuard guard(GarbageCollector::get());
                Object* object = nullptr;
                if (!resolveObjectReference(node.guid, node.objectClass, object))
                    return false;

                GCScopeRoot root(GarbageCollector::get(), object);
                return writeSlot(parentType, parent, step, &object);
            }

            if (node.kind == SnapshotNode::Kind::Leaf)
                return writeSlot(parentType, parent, step, node.leaf.get());

            std::shared_ptr<void> value = allocateValue(childType);
            return fillComposite(childType, value.get(), node) && writeSlot(parentType, parent, step, value.get());
        }

        bool stepInto(Type*& type, void*& cursor, const PathStep& step)
        {
            if (type->getKind() == Type::Kind::Structure)
            {
                Property* property = static_cast<Structure*>(type)->getProperty(step.field);
                if (!property)
                    return false;

                cursor = property->getValuePtr(cursor);
                type = property->getDeclaredType();
                return true;
            }

            if (!isSequence(type))
                return false;

            const SequenceView sequence(type);
            if (step.index >= sequence.count(cursor))
                return false;

            cursor = sequence.elementPtr(cursor, step.index);
            type = sequence.elementType();
            return true;
        }

        Type* childTypeOf(Type* parentType, const PathStep& step)
        {
            if (parentType->getKind() == Type::Kind::Structure)
            {
                Property* property = static_cast<Structure*>(parentType)->getProperty(step.field);
                return property ? property->getDeclaredType() : nullptr;
            }

            return isSequence(parentType) ? SequenceView(parentType).elementType() : nullptr;
        }

        bool applyPatch(Type* rootType, void* root, const PatchEntry& patch, bool useAfter)
        {
            const SnapshotNode& node = useAfter ? patch.after : patch.before;
            if (patch.path.empty())
                return fillComposite(rootType, root, node);

            Type* type = rootType;
            void* cursor = root;
            for (size_t i = 0; i + 1 < patch.path.size(); ++i)
            {
                if (!stepInto(type, cursor, patch.path[i]))
                    return false;
            }

            Type* childType = childTypeOf(type, patch.path.back());
            return childType && assignChild(type, cursor, patch.path.back(), childType, node);
        }
    }

    bool isCompositeType(Type* type)
    {
        if (type->getKind() == Type::Kind::Special)
            return isSequence(type);

        if (type->getKind() != Type::Kind::Structure)
            return false;

        static std::unordered_map<Type*, bool> cache;
        auto it = cache.find(type);
        if (it != cache.end())
            return it->second;

        bool composite = false;
        for (Property* property : static_cast<Structure*>(type)->getProperties())
        {
            Type* fieldType = property->getDeclaredType();
            if (fieldType->getKind() == Type::Kind::Class || isCompositeType(fieldType))
            {
                composite = true;
                break;
            }
        }
        cache.emplace(type, composite);
        return composite;
    }

    SnapshotNode snapshotComposite(Type* type, const void* value)
    {
        SnapshotNode node;
        node.type = type;
        snapshotChildren(node, type, value);
        return node;
    }

    void diffSnapshots(const SnapshotNode& before, const SnapshotNode& after, std::vector<PatchEntry>& outPatches)
    {
        std::vector<PathStep> path;
        diffNodes(before, after, path, outPatches);
    }

    std::shared_ptr<void> buildPatchedValue(const Property& property, const void* owner, std::span<const PatchEntry> patches, bool useAfter)
    {
        std::shared_ptr<void> draft = property.snapshot(owner);
        if (!draft)
            return nullptr;

        Type* rootType = property.getDeclaredType();
        for (const PatchEntry& patch : patches)
        {
            if (!applyPatch(rootType, draft.get(), patch, useAfter))
                return nullptr;
        }
        return draft;
    }

    bool resolveObjectReference(Guid guid, Class* objectClass, Object*& outObject)
    {
        outObject = nullptr;
        if (!guid.isValid())
            return true;

        if (objectClass)
        {
            outObject = objectClass->findByGuid(guid);
            if (outObject)
                return true;
        }

        Asset* asset = Context::get().getAssetManager().getAsset(guid);
        if (!asset)
            return false;

        outObject = asset->getOrLoadRootObject<Object>();
        return outObject != nullptr;
    }
}
