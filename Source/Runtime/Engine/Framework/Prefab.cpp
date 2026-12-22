#include "Prefab.h"

#include "../Component/Prefab/PrefabInstance.h"
#include "Scene.h"

#include <Core/Serialization/CopyContext.h>
#include <Core/Serialization/Copier.h>

#include <algorithm>
#include <cassert>
#include <functional>
#include <unordered_set>

namespace hyp
{
    REGISTER_CLASS(Prefab)

    namespace
    {
        void collectSubtreeEntities(Entity* entity, std::vector<Entity*>& outEntities)
        {
            outEntities.emplace_back(entity);
            for (size_t i = 0; i < entity->getChildCount(); ++i)
                collectSubtreeEntities(entity->getChild(i), outEntities);
        }

        void collectProperties(Class* clazz, std::vector<Property*>& properties)
        {
            if (clazz->getBaseClass())
                collectProperties(clazz->getBaseClass(), properties);
            for (Property* property : clazz->getProperties())
                properties.emplace_back(property);
        }

        using ReferenceVisitor = std::function<bool(Object*, bool, bool)>;

        bool visitReferences(Type* type, const void* value, CopyPolicy policy, const ReferenceVisitor& visit)
        {
            if (type->getKind() == Type::Kind::Class)
                return visit(*static_cast<Object* const*>(value), policy == CopyPolicy::Deep, false);
            if (type->getKind() == Type::Kind::Structure)
            {
                for (Property* property : static_cast<Structure*>(type)->getProperties())
                {
                    if (property->getCopyPolicy() != CopyPolicy::Ignore &&
                        !visitReferences(property->getDeclaredType(), property->getValuePtr(value), property->getCopyPolicy(), visit))
                        return false;
                }
                return true;
            }
            if (type->getKind() != Type::Kind::Special)
                return true;

            Special* special = static_cast<Special*>(type);
            auto check = [&](Type* childType, const void* child) { return visitReferences(childType, child, policy, visit); };
            switch (special->getCase())
            {
            case Special::Case::HypObjSoftRef:
            {
                auto* ref = static_cast<HypObjSoftRef*>(special);
                Object* target = ref->resolve(value);
                return visit(target, false, !target && ref->getGuid(value).isValid());
            }
            case Special::Case::StdArray:
            {
                auto* a = static_cast<StdArray*>(special);
                for (size_t i = 0; i < a->getElementCount(); ++i)
                    if (!check(a->getElementType(), a->getElementPtr(value, i))) return false;
                break;
            }
            case Special::Case::StdVector:
            {
                auto* a = static_cast<StdVector*>(special);
                for (size_t i = 0; i < a->getElementCount(value); ++i)
                    if (!check(a->getElementType(), a->getElementPtr(value, i))) return false;
                break;
            }
            case Special::Case::StdList:
            {
                auto* a = static_cast<StdList*>(special);
                for (const void* item : a->getElementPtrs(value))
                    if (!check(a->getElementType(), item)) return false;
                break;
            }
            case Special::Case::StdSet:
            {
                auto* a = static_cast<StdSet*>(special);
                for (const void* item : a->getElementPtrs(value))
                    if (!check(a->getElementType(), item)) return false;
                break;
            }
            case Special::Case::StdUnorderedSet:
            {
                auto* a = static_cast<StdUnorderedSet*>(special);
                for (const void* item : a->getElementPtrs(value))
                    if (!check(a->getElementType(), item)) return false;
                break;
            }
            case Special::Case::StdOptional:
            {
                auto* a = static_cast<StdOptional*>(special);
                return !a->hasValue(value) || check(a->getValueType(), a->getValuePtr(value));
            }
            case Special::Case::StdMap:
            {
                auto* a = static_cast<StdMap*>(special);
                for (const void* item : a->getKeyPtrs(value)) if (!check(a->getKeyType(), item)) return false;
                for (const void* item : a->getValuePtrs(value)) if (!check(a->getValueType(), item)) return false;
                break;
            }
            case Special::Case::StdUnorderedMap:
            {
                auto* a = static_cast<StdUnorderedMap*>(special);
                for (const void* item : a->getKeyPtrs(value)) if (!check(a->getKeyType(), item)) return false;
                for (const void* item : a->getValuePtrs(value)) if (!check(a->getValueType(), item)) return false;
                break;
            }
            case Special::Case::StdPair:
            {
                auto* a = static_cast<StdPair*>(special);
                return check(a->getFirstType(), a->getFirstPtr(value)) && check(a->getSecondType(), a->getSecondPtr(value));
            }
            case Special::Case::StdVariant:
            {
                auto* a = static_cast<StdVariant*>(special);
                return check(a->getTypes()[a->getTypeIndex(value)], a->getValuePtr(value));
            }
            default:
                break;
            }
            return true;
        }

        bool isStructuralProperty(Object* node, Property* property)
        {
            return (node->getClass()->isDerivedFrom(Entity::staticClass()) &&
                (property->getName() == "Transform"_hs || property->getName() == "Components"_hs)) ||
                (node->getClass()->isDerivedFrom(Transform::staticClass()) && property->getName() == "Parent"_hs);
        }

        class PrefabReentrancyGuard
        {
        public:
            explicit PrefabReentrancyGuard(const Prefab* prefab) noexcept :
                mPrefab(prefab)
            {
                auto& stack = getStack();
                if (std::find(stack.begin(), stack.end(), prefab) != stack.end())
                    return;

                stack.emplace_back(prefab);
                mEntered = true;
            }

            ~PrefabReentrancyGuard()
            {
                if (!mEntered)
                    return;

                auto& stack = getStack();
                assert(!stack.empty() && stack.back() == mPrefab);
                stack.pop_back();
            }

            bool entered() const noexcept
            {
                return mEntered;
            }

        private:
            static std::vector<const Prefab*>& getStack() noexcept
            {
                thread_local std::vector<const Prefab*> sStack;
                return sStack;
            }

            const Prefab* mPrefab = nullptr;
            bool mEntered = false;
        };
    }

    Prefab* Prefab::createFromEntity(Entity* rootEntity)
    {
        NoGCGuard noGC(GarbageCollector::get());
        if (!rootEntity)
            return nullptr;

        Prefab* prefab = createObject<Prefab>(nullptr);

        std::vector<Entity*> entities;
        collectSubtreeEntities(rootEntity, entities);

        CopyContext context;
        Copier copier(context);
        for (Entity* entity : entities)
            copier.allocate(entity, prefab);
        copier.copy();

        for (Entity* entity : entities)
        {
            Entity* copyEntity = static_cast<Entity*>(context.findCopy(entity));
            // 当前不支持嵌套 Prefab, 剥离实例上原有的 PrefabInstance 组件避免新模板携带脏追踪状态。
            if (PrefabInstance* existingInstance = copyEntity->getComponent<PrefabInstance>())
                copyEntity->removeComponent(existingInstance);
            prefab->mEntities.emplace_back(copyEntity);
        }
        prefab->mRootEntity = static_cast<Entity*>(context.findCopy(rootEntity));

        return prefab;
    }

    Prefab::ApplyResult Prefab::applyFromSubtree(Entity* editRoot,
        std::unordered_map<Guid, Guid>& editToTemplateId, std::optional<Guid> expectedRevision)
    {
        NoGCGuard noGC(GarbageCollector::get());
        if (!editRoot)
            return ApplyResult::InvalidInput;
        if (expectedRevision && mRevision != *expectedRevision)
            return ApplyResult::RevisionConflict;

        std::vector<Entity*> sources;
        collectSubtreeEntities(editRoot, sources);
        std::vector<Object*> nodes;
        std::unordered_set<Object*> nodeSet;
        for (Entity* entity : sources)
        {
            if (entity->getComponent<PrefabInstance>())
                return ApplyResult::InvalidInput;
            nodes.emplace_back(entity);
            nodes.emplace_back(&entity->getTransform());
            for (Component* const& component : entity->getAllComponents())
                nodes.emplace_back(component);
        }
        for (Object* node : nodes)
            nodeSet.insert(node);
        for (Entity* const& entity : mEntities)
            if (nodeSet.contains(entity))
                return ApplyResult::InvalidInput;

        struct DeepReference { Object* object; Object* owner; };
        std::vector<DeepReference> deepObjects;
        std::vector<Object*> referencedObjects;
        std::unordered_set<Object*> discovered = nodeSet;
        std::vector<Object*> scan = nodes;
        for (size_t i = 0; i < scan.size(); ++i)
        {
            Object* node = scan[i];
            std::vector<Property*> properties;
            collectProperties(node->getClass(), properties);
            for (Property* property : properties)
            {
                if (property->getCopyPolicy() == CopyPolicy::Ignore ||
                    (nodeSet.contains(node) && isStructuralProperty(node, property)))
                    continue;
                bool valid = visitReferences(property->getDeclaredType(), property->getValuePtr(node),
                    property->getCopyPolicy(), [&](Object* target, bool deep, bool unresolved)
                    {
                        if (unresolved)
                            return true;
                        if (!target)
                            return true;
                        referencedObjects.emplace_back(target);
                        if (deep && discovered.insert(target).second)
                        {
                            if (target->getClass()->isDerivedFrom(Entity::staticClass()) ||
                                target->getClass()->isDerivedFrom(Component::staticClass()) ||
                                target->getClass()->isDerivedFrom(Transform::staticClass()) ||
                                target->getClass()->isDerivedFrom(Scene::staticClass()))
                                return false;
                            deepObjects.push_back({ target, node });
                            scan.emplace_back(target);
                        }
                        return true;
                    });
                if (!valid)
                    return ApplyResult::InvalidInput;
            }
        }
        for (Object* target : referencedObjects)
        {
            bool belongsToSubtree = false;
            for (Object* owner = target; owner; owner = owner->getOwner())
            {
                belongsToSubtree = belongsToSubtree || nodeSet.contains(owner);
                if (owner->getClass()->isDerivedFrom(Scene::staticClass()) &&
                    (!belongsToSubtree || !discovered.contains(target)))
                    return ApplyResult::InvalidInput;
            }
        }

        std::unordered_map<Guid, Object*> templateNodes;
        for (Entity* const& entity : mEntities)
        {
            templateNodes.emplace(entity->getGuid(), entity);
            templateNodes.emplace(entity->getTransform().getGuid(), &entity->getTransform());
            for (Component* const& component : entity->getAllComponents())
                templateNodes.emplace(component->getGuid(), component);
        }
        CopyContext context;
        std::unordered_set<Object*> reused;
        auto findReusable = [&](Object* source, Object* owner) -> Object*
        {
            auto id = editToTemplateId.find(source->getGuid());
            if (id == editToTemplateId.end())
                return nullptr;
            auto found = templateNodes.find(id->second);
            if (found == templateNodes.end() || found->second->getClass() != source->getClass() ||
                found->second->getOwner() != owner || !reused.insert(found->second).second)
                return nullptr;
            return found->second;
        };

        std::vector<Entity*> newEntities;
        for (Entity* source : sources)
        {
            Entity* target = static_cast<Entity*>(findReusable(source, this));
            if (!target)
            {
                Object* created = createObject(source->getClass(), this);
                target = static_cast<Entity*>(created);
                newEntities.emplace_back(target);
            }
            else
                newEntities.emplace_back(target);
            context.registerExternalCopy(source, target);
            context.registerExternalCopy(&source->getTransform(), &target->getTransform());
            editToTemplateId[source->getGuid()] = target->getGuid();
            editToTemplateId[source->getTransform().getGuid()] = target->getTransform().getGuid();
            for (Component* const& component : source->getAllComponents())
            {
                Component* copy = static_cast<Component*>(findReusable(component, target));
                if (!copy)
                    copy = target->addComponent(component->getClass());
                context.registerExternalCopy(component, copy);
                editToTemplateId[component->getGuid()] = copy->getGuid();
            }
        }

        Copier copier(context);
        for (const DeepReference& entry : deepObjects)
            copier.allocate(entry.object, context.findCopy(entry.owner));
        for (Object* node : nodes)
        {
            Object* target = context.findCopy(node);
            std::vector<Property*> properties;
            collectProperties(node->getClass(), properties);
            for (Property* property : properties)
                if (property->getCopyPolicy() != CopyPolicy::Ignore && !isStructuralProperty(node, property))
                    copier.copyProperty(property, node, target);
            target->postCopy();
        }
        copier.copy();

        for (Entity* const& entity : mEntities)
            if (entity->getParent())
                entity->setParent(nullptr, ReparentMode::Keep_Local);
        for (Entity* source : sources)
        {
            Entity* target = static_cast<Entity*>(context.findCopy(source));
            std::unordered_set<Component*> retained;
            size_t index = 0;
            for (Component* const& component : source->getAllComponents())
            {
                Component* copy = static_cast<Component*>(context.findCopy(component));
                retained.insert(copy);
                target->moveComponent(copy, index++);
            }
            std::vector<Component*> removed;
            for (Component* const& component : target->getAllComponents())
                if (!retained.contains(component))
                    removed.emplace_back(component);
            for (Component* const& component : removed)
                target->removeComponent(component);
            if (source != editRoot)
                target->setParent(static_cast<Entity*>(context.findCopy(source->getParent())), ReparentMode::Keep_Local);
        }
        mRootEntity = static_cast<Entity*>(context.findCopy(editRoot));
        mEntities = std::move(newEntities);
        apply();
        return ApplyResult::Success;
    }

    Entity* Prefab::instantiate(Scene* scene)
    {
        NoGCGuard noGC(GarbageCollector::get());
        if (!scene || !mRootEntity)
            return nullptr;

        PrefabReentrancyGuard guard(this);
        if (!guard.entered())
        {
            assert(false && "Circular Prefab instantiation detected.");
            return nullptr;
        }

        CopyContext context;
        Copier copier(context);

        for (Entity* const& templateEntity : mEntities)
            copier.allocate(templateEntity, scene);
        copier.copy();

        Entity* runtimeRoot = static_cast<Entity*>(context.findCopy(mRootEntity));

        PrefabInstance* instance = runtimeRoot->addComponent<PrefabInstance>();
        instance->setSourcePrefab(this);

        for (Entity* const& templateEntity : mEntities)
        {
            instance->mapNode(templateEntity->getGuid(), context.findCopy(templateEntity));
            for (Component* const& templateComponent : templateEntity->getAllComponents())
                instance->mapNode(templateComponent->getGuid(), context.findCopy(templateComponent));
        }

        // 新实例化出来的对象已经是当前 mRevision 的最新状态, 同步修订号避免下一帧 onRegister() 白白重建一次。
        instance->mSyncedRevision = mRevision;

        return runtimeRoot;
    }

    void Prefab::apply()
    {
        PrefabReentrancyGuard guard(this);
        if (!guard.entered())
        {
            assert(false && "Circular Prefab apply detected.");
            return;
        }

        mRevision = Guid::newGuid();

        for (PrefabInstance* instance : mLiveInstances)
        {
            Scene* scene = instance->getScene();
            if (scene && scene->getPlayState() == PlayState::Stopped)
                instance->updateFromPrefab();
        }
    }

    void Prefab::addLiveInstance(PrefabInstance* instance)
    {
        if (!instance)
            return;
        if (std::find(mLiveInstances.begin(), mLiveInstances.end(), instance) != mLiveInstances.end())
            return;
        mLiveInstances.emplace_back(instance);
    }

    void Prefab::removeLiveInstance(PrefabInstance* instance)
    {
        auto it = std::find(mLiveInstances.begin(), mLiveInstances.end(), instance);
        if (it == mLiveInstances.end())
            return;
        mLiveInstances.erase(it);
    }

    Object* Prefab::findNode(Guid nodeId) const
    {
        for (Entity* const& entity : mEntities)
        {
            if (entity->getGuid() == nodeId)
                return entity;

            for (Component* const& component : entity->getAllComponents())
            {
                if (component->getGuid() == nodeId)
                    return component;
            }
        }
        return nullptr;
    }

    template <> Type* Reflection::createType<Prefab>()
    {
        auto c = new TClass<Prefab, Object, AllocateFrequency::Low>("Prefab");
        c->addProperty("Entities", &Prefab::mEntities, CopyPolicy::Deep);
        c->addProperty("Root Entity", &Prefab::mRootEntity, CopyPolicy::Shallow, PropertyFlags::Non_Owning);
        c->addProperty("Revision", &Prefab::mRevision);
        return c;
    }
}
