#include "PrefabInstance.h"

#include "../../Framework/Scene.h"

#include <Core/Serialization/CopyContext.h>
#include <Core/Serialization/Copier.h>

#include <algorithm>
#include <cassert>
#include <unordered_set>

namespace hyp
{
    namespace
    {
        // Class::getProperties() 只返回这一层自己声明的属性, 不含基类——同步要覆盖一个节点
        // 全部的反射属性(包括从 Component/Object 继承来的), 这里跟 Copier::collectAllProperties
        // 是同一个逻辑, 因为那份是私有的、不对外开放, 这里单独写一份, 基类优先、跟 Serializer/
        // Copier 保持一致的顺序。
        void collectAllProperties(Class* clazz, std::vector<Property*>& outProperties)
        {
            if (clazz->getBaseClass())
                collectAllProperties(clazz->getBaseClass(), outProperties);
            for (Property* property : clazz->getProperties())
                outProperties.emplace_back(property);
        }

        bool validateReferences(Type* type, const void* value, Object* scope,
            const std::unordered_set<Object*>& allowed)
        {
            auto validObject = [&](Object* object)
            {
                for (Object* current = object; current; current = current->getOwner())
                {
                    if (current == scope)
                        return allowed.contains(object);
                }
                return true;
            };
            if (type->getKind() == Type::Kind::Class)
                return validObject(*static_cast<Object* const*>(value));
            if (type->getKind() == Type::Kind::Structure)
            {
                for (Property* property : static_cast<Structure*>(type)->getProperties())
                {
                    if (property->getCopyPolicy() == CopyPolicy::Deep)
                        return false;
                    if (property->getCopyPolicy() != CopyPolicy::Ignore &&
                        !validateReferences(property->getDeclaredType(), property->getValuePtr(value), scope, allowed))
                        return false;
                }
                return true;
            }
            if (type->getKind() != Type::Kind::Special)
                return true;

            Special* special = static_cast<Special*>(type);
            switch (special->getCase())
            {
            case Special::Case::HypObjSoftRef:
            {
                auto* ref = static_cast<HypObjSoftRef*>(special);
                Object* target = ref->resolve(value);
                // resolve() 返回空时拿不到目标的 owner 链, 无法区分已删除的场景节点与尚未加载的
                // 外部资产, 为防止把无效或场景内部的 Guid 写进模板, 非空但无法解析的软引用一并拒绝。
                return target ? validObject(target) : !ref->getGuid(value).isValid();
            }
            case Special::Case::StdArray:
            {
                auto* array = static_cast<StdArray*>(special);
                for (size_t i = 0; i < array->getElementCount(); ++i)
                    if (!validateReferences(array->getElementType(), array->getElementPtr(value, i), scope, allowed))
                        return false;
                return true;
            }
            case Special::Case::StdVector:
            {
                auto* vector = static_cast<StdVector*>(special);
                for (size_t i = 0; i < vector->getElementCount(value); ++i)
                    if (!validateReferences(vector->getElementType(), vector->getElementPtr(value, i), scope, allowed))
                        return false;
                return true;
            }
            case Special::Case::StdList:
            {
                auto* list = static_cast<StdList*>(special);
                for (const void* element : list->getElementPtrs(value))
                    if (!validateReferences(list->getElementType(), element, scope, allowed)) return false;
                return true;
            }
            case Special::Case::StdSet:
            {
                auto* set = static_cast<StdSet*>(special);
                for (const void* element : set->getElementPtrs(value))
                    if (!validateReferences(set->getElementType(), element, scope, allowed)) return false;
                return true;
            }
            case Special::Case::StdUnorderedSet:
            {
                auto* set = static_cast<StdUnorderedSet*>(special);
                for (const void* element : set->getElementPtrs(value))
                    if (!validateReferences(set->getElementType(), element, scope, allowed)) return false;
                return true;
            }
            case Special::Case::StdOptional:
            {
                auto* optional = static_cast<StdOptional*>(special);
                return !optional->hasValue(value) || validateReferences(optional->getValueType(), optional->getValuePtr(value), scope, allowed);
            }
            case Special::Case::StdMap:
            {
                auto* map = static_cast<StdMap*>(special);
                for (const void* key : map->getKeyPtrs(value))
                    if (!validateReferences(map->getKeyType(), key, scope, allowed)) return false;
                for (const void* item : map->getValuePtrs(value))
                    if (!validateReferences(map->getValueType(), item, scope, allowed)) return false;
                return true;
            }
            case Special::Case::StdUnorderedMap:
            {
                auto* map = static_cast<StdUnorderedMap*>(special);
                for (const void* key : map->getKeyPtrs(value))
                    if (!validateReferences(map->getKeyType(), key, scope, allowed)) return false;
                for (const void* item : map->getValuePtrs(value))
                    if (!validateReferences(map->getValueType(), item, scope, allowed)) return false;
                return true;
            }
            case Special::Case::StdPair:
            {
                auto* pair = static_cast<StdPair*>(special);
                return validateReferences(pair->getFirstType(), pair->getFirstPtr(value), scope, allowed) &&
                    validateReferences(pair->getSecondType(), pair->getSecondPtr(value), scope, allowed);
            }
            case Special::Case::StdVariant:
            {
                auto* variant = static_cast<StdVariant*>(special);
                return validateReferences(variant->getTypes()[variant->getTypeIndex(value)], variant->getValuePtr(value), scope, allowed);
            }
            default:
                return true;
            }
        }
    }

    REGISTER_CLASS(PrefabInstance)

    void PrefabInstance::onRegister()
    {
        if (!mSourcePrefab)
            return;

        mSourcePrefab->addLiveInstance(this);
        updateFromPrefab();
    }

    void PrefabInstance::onUnregister()
    {
        if (mSourcePrefab)
            mSourcePrefab->removeLiveInstance(this);
    }

    void PrefabInstance::setSourcePrefab(Prefab* prefab)
    {
        if (mSourcePrefab == prefab)
            return;

        if (getState() == State::Registered && mSourcePrefab)
            mSourcePrefab->removeLiveInstance(this);

        mSourcePrefab = prefab;

        if (getState() == State::Registered && mSourcePrefab)
            mSourcePrefab->addLiveInstance(this);
    }

    void PrefabInstance::mapNode(Guid templateNodeId, Object* runtimeNode)
    {
        mNodeMap[templateNodeId] = runtimeNode;
        // 映射和"已排除"互斥——一个节点只要被映射了, 就不该再算作 removeNode() 排除过的。
        std::erase(mRemovedNodes, templateNodeId);
    }

    Object* PrefabInstance::resolveNode(Guid templateNodeId) const
    {
        auto it = mNodeMap.find(templateNodeId);
        return it != mNodeMap.end() ? it->second : nullptr;
    }

    void PrefabInstance::registerNodeCopies(CopyContext& context, bool templateToRuntime) const
    {
        for (const auto& [guid, runtimeNode] : mNodeMap)
        {
            Object* templateNode = mSourcePrefab->findNode(guid);
            if (!templateNode || !runtimeNode)
                continue;

            context.registerExternalCopy(templateToRuntime ? templateNode : runtimeNode,
                templateToRuntime ? runtimeNode : templateNode);
            if (templateNode->getClass()->isDerivedFrom(Entity::staticClass()))
            {
                Transform* templateTransform = &static_cast<Entity*>(templateNode)->getTransform();
                Transform* runtimeTransform = &static_cast<Entity*>(runtimeNode)->getTransform();
                context.registerExternalCopy(templateToRuntime ? templateTransform : runtimeTransform,
                    templateToRuntime ? runtimeTransform : templateTransform);
            }
        }
    }

    std::optional<Guid> PrefabInstance::findTemplateNodeId(Object* node) const
    {
        for (const auto& [templateNodeId, runtimeNode] : mNodeMap)
        {
            if (runtimeNode == node)
                return templateNodeId;
        }
        return std::nullopt;
    }

    void PrefabInstance::addOverride(Guid templateNodeId, HString propertyName)
    {
        if (isOverridden(templateNodeId, propertyName))
            return;
        mOverrides.emplace_back(Override{ templateNodeId, propertyName });
    }

    void PrefabInstance::removeOverride(Guid templateNodeId, HString propertyName)
    {
        auto it = std::find_if(
            mOverrides.begin(),
            mOverrides.end(),
            [&](const Override& o) { return o.templateNodeId == templateNodeId && o.propertyName == propertyName; }
        );
        if (it != mOverrides.end())
            mOverrides.erase(it);
    }

    bool PrefabInstance::isOverridden(Guid templateNodeId, HString propertyName) const
    {
        return std::any_of(
            mOverrides.begin(),
            mOverrides.end(),
            [&](const Override& o) { return o.templateNodeId == templateNodeId && o.propertyName == propertyName; }
        );
    }

    std::optional<Guid> PrefabInstance::findTemplateTransformId(const Entity* runtimeEntity) const
    {
        if (!runtimeEntity || !mSourcePrefab)
            return std::nullopt;
        for (const auto& [guid, runtimeNode] : mNodeMap)
        {
            if (runtimeNode != runtimeEntity)
                continue;
            Object* templateNode = mSourcePrefab->findNode(guid);
            if (templateNode && templateNode->getClass()->isDerivedFrom(Entity::staticClass()))
                return static_cast<Entity*>(templateNode)->getTransform().getGuid();
            return std::nullopt;
        }
        return std::nullopt;
    }

    bool PrefabInstance::hasOverridesForEntity(const Entity* entity) const
    {
        if (!entity)
            return false;
        std::optional<Guid> transformId = findTemplateTransformId(entity);
        for (const Override& entry : mOverrides)
        {
            if (transformId && entry.templateNodeId == *transformId)
                return true;
            Object* node = resolveNode(entry.templateNodeId);
            if (node == entity)
                return true;
            if (node && node->getClass()->isDerivedFrom(Component::staticClass()) &&
                static_cast<Component*>(node)->getEntity() == entity)
                return true;
        }
        for (Component* const& component : entity->getAllComponents())
        {
            if (isNodeAdded(component))
                return true;
        }
        return false;
    }

    void PrefabInstance::markNodeRemoved(Guid templateNodeId)
    {
        if (isNodeRemoved(templateNodeId))
            return;
        mRemovedNodes.emplace_back(templateNodeId);
    }

    bool PrefabInstance::isNodeRemoved(Guid templateNodeId) const
    {
        return std::find(mRemovedNodes.begin(), mRemovedNodes.end(), templateNodeId) != mRemovedNodes.end();
    }

    void PrefabInstance::removeOverridesForNode(Guid templateNodeId)
    {
        std::erase_if(
            mOverrides,
            [templateNodeId](const Override& o) { return o.templateNodeId == templateNodeId; }
        );
    }

    Object* PrefabInstance::removeNode(Guid templateNodeId)
    {
        Object* runtimeNode = resolveNode(templateNodeId);
        if (!runtimeNode)
            return nullptr;

        if (runtimeNode->getClass()->isDerivedFrom(Entity::staticClass()))
        {
            if (auto transformId = findTemplateTransformId(static_cast<Entity*>(runtimeNode)))
                removeOverridesForNode(*transformId);
        }
        mNodeMap.erase(templateNodeId);
        removeOverridesForNode(templateNodeId);
        markNodeRemoved(templateNodeId);
        return runtimeNode;
    }

    bool PrefabInstance::isConnectedToInstanceRoot(Entity* entity) const
    {
        Entity* instanceRoot = getEntity();
        for (Entity* current = entity; current; current = current->getParent())
        {
            if (current == instanceRoot)
                return true;
        }
        return false;
    }

    bool PrefabInstance::markNodeAdded(Object* node)
    {
        if (!node)
            return false;

        const bool isComponentNode = node->getClass()->isDerivedFrom(Component::staticClass());
        if (!isComponentNode && !node->getClass()->isDerivedFrom(Entity::staticClass()))
            return false;
        Entity* entity = isComponentNode ? static_cast<Component*>(node)->getEntity() : static_cast<Entity*>(node);
        if (!entity || !isConnectedToInstanceRoot(entity))
            return false;

        Entity* required = isComponentNode ? entity : entity->getParent();
        if ((!isComponentNode && entity != getEntity()) || isComponentNode)
        {
            if (!required || (!findTemplateNodeId(required) && !isNodeAdded(required)))
                return false;
        }

        if (!isNodeAdded(node))
            mAddedNodes.emplace_back(node);
        return true;
    }

    void PrefabInstance::unmarkNodeAdded(Object* node)
    {
        if (!node)
            return;

        TObjSoftRef<Object> target(node);
        auto it = std::find(mAddedNodes.begin(), mAddedNodes.end(), target);
        if (it != mAddedNodes.end())
            mAddedNodes.erase(it);
    }

    bool PrefabInstance::isNodeAdded(Object* node) const
    {
        if (!node)
            return false;

        TObjSoftRef<Object> target(node);
        return std::find(mAddedNodes.begin(), mAddedNodes.end(), target) != mAddedNodes.end();
    }

    void PrefabInstance::removeStaleNodesFromPrefab()
    {
        std::vector<Guid> templateDeleted;
        std::vector<Guid> disconnected;

        Guid rootGuid = mSourcePrefab->getRootEntity()->getGuid();

        for (const auto& [guid, runtimeNode] : mNodeMap)
        {
            Object* templateNode = mSourcePrefab->findNode(guid);
            if (!templateNode)
            {
                templateDeleted.emplace_back(guid);
                continue;
            }

            // 只有 Entity 才有独立的 reparent 概念, Component 只能被显式 attach/remove;
            // 根节点自己挂在场景里哪个位置不受这份实例子树的约束, 两种情况都不检查连通性。
            if (guid == rootGuid || !templateNode->getClass()->isDerivedFrom(Entity::staticClass()))
                continue;

            if (!isConnectedToInstanceRoot(static_cast<Entity*>(runtimeNode)))
                disconnected.emplace_back(guid);
        }

        for (Guid guid : templateDeleted)
        {
            Object* runtimeNode = resolveNode(guid);

            if (runtimeNode->getClass()->isDerivedFrom(Entity::staticClass()))
            {
                // destroyChildren 传 false: 挂在它底下的子 Entity 如果本身没被删, 不该被
                // 连带错杀——Scene::destroyEntity() 会把它们原地重新挂到这个 Entity 的父
                // 节点上, 它们是不是真的也该消失, 交给这个函数自己这轮扫描独立判断。
                getScene()->destroyEntity(static_cast<Entity*>(runtimeNode), false);
            }
            else
            {
                Component* component = static_cast<Component*>(runtimeNode);
                component->getEntity()->removeComponent(component);
            }

            mNodeMap.erase(guid);
            removeOverridesForNode(guid);
        }

        for (Guid guid : disconnected)
        {
            removeNode(guid);
        }

        std::unordered_set<Guid> transformIds;
        for (Entity* const& entity : mSourcePrefab->getEntities())
            transformIds.insert(entity->getTransform().getGuid());
        std::erase_if(mOverrides, [&](const Override& entry)
        {
            return !mSourcePrefab->findNode(entry.templateNodeId) &&
                !transformIds.contains(entry.templateNodeId);
        });
    }

    void PrefabInstance::updateFromPrefab()
    {
        NoGCGuard noGC(GarbageCollector::get());
        if (!mSourcePrefab)
            return;
        if (mSyncedRevision == mSourcePrefab->getRevision())
            return;

        removeStaleNodesFromPrefab();
        std::unordered_map<Guid, Object*> existingNodes = mNodeMap;
        instantiateNewNodesFromPrefab();

        CopyContext context;
        context.setSourceScope(mSourcePrefab);
        registerNodeCopies(context, true);
        Copier copier(context);

        std::vector<Object*> runtimeNodes;

        // 第一遍: 每个节点写完属性就立即调 postLoad()——postLoad() 只保证"这个节点自己的
        // 数据有效", 不依赖别的节点是不是也写完了, 这跟 Serializer.cpp 里 objects[i]->
        // postLoad() 紧跟在那一个对象自己属性读完之后立即调是同一个语义(见
        // Serializer.cpp:585-589), 不能写成"全部节点写完属性再统一 postLoad"这种看起来
        // 像是在等整张图的批量形式, 那是 finalizeLoad() 的语义, 不是 postLoad() 的。
        for (Entity* const& templateEntity : mSourcePrefab->getEntities())
        {
            Object* runtimeEntityNode = resolveNode(templateEntity->getGuid());
            if (!runtimeEntityNode || !existingNodes.contains(templateEntity->getGuid()))
                continue;

            writePropertiesFromTemplate(templateEntity, runtimeEntityNode, copier);
            runtimeEntityNode->postLoad();
            runtimeNodes.emplace_back(runtimeEntityNode);

            Entity* runtimeEntity = static_cast<Entity*>(runtimeEntityNode);
            Transform& runtimeTransform = runtimeEntity->getTransform();
            Transform& templateTransform = templateEntity->getTransform();
            writePropertiesFromTemplate(&templateTransform, &runtimeTransform, copier);
            runtimeTransform.postLoad();

            if (templateEntity != mSourcePrefab->getRootEntity() &&
                !isOverridden(templateTransform.getGuid(), "Parent"_hs))
            {
                Transform* templateParent = templateTransform.getParent();
                Transform* runtimeParent = nullptr;
                if (templateParent)
                {
                    Object* runtimeParentEntity = resolveNode(static_cast<Entity*>(templateParent->getOwner())->getGuid());
                    if (runtimeParentEntity)
                        runtimeParent = &static_cast<Entity*>(runtimeParentEntity)->getTransform();
                }
                if (runtimeTransform.getParent() != runtimeParent)
                    runtimeTransform.setParent(runtimeParent, ReparentMode::Keep_Local);
            }

            for (Component* const& templateComponent : templateEntity->getAllComponents())
            {
                Object* runtimeComponentNode = resolveNode(templateComponent->getGuid());
                if (!runtimeComponentNode || !existingNodes.contains(templateComponent->getGuid()))
                    continue;

                // 写属性之前先 unregister_(): 如果这个 Component 的 onUnregister() 要按
                // 当前(即将被覆盖的旧)属性值去清理 onRegister() 期间建立的状态(比如按旧
                // 半径把自己从某个空间索引里摘掉), 属性已经被新值覆盖再调就会清理错。
                Component* component = static_cast<Component*>(runtimeComponentNode);
                assert(component != this && "PrefabInstance 不是模板节点, 不应该出现在 mNodeMap 里");
                getScene()->unregisterComponentImmediate(component);

                // rebuildObject() 把这个 Component 析构再重新构造, 让 postLoad()/finalizeLoad()
                // 在一个真正"刚构造"的对象上跑, 而不是在一个已经活过一段时间的对象上打补丁——
                // 地址、guid、引用计数都保持不变, 外部(比如 mNodeMap 自己, 或者其它节点的
                // Shallow 指针)持有的裸指针不会失效。
                auto savedOverrides = captureOverriddenValues(templateComponent->getGuid(), component);
                rebuildObject(component);
                writePropertiesFromTemplate(templateComponent, runtimeComponentNode, copier);
                restoreOverriddenValues(component, savedOverrides);

                runtimeComponentNode->postLoad();
                runtimeNodes.emplace_back(runtimeComponentNode);
            }
        }

        // 子节点可能保留了同步前的世界变换缓存。
        getEntity()->getTransform().markChildrenWorldDirty();

        for (Entity* const& templateParent : mSourcePrefab->getEntities())
        {
            Object* node = resolveNode(templateParent->getGuid());
            if (!node)
                continue;
            Entity* runtimeParent = static_cast<Entity*>(node);
            std::vector<Entity*> orderedChildren;
            std::unordered_set<Entity*> orderedSet;
            for (size_t i = 0; i < templateParent->getChildCount(); ++i)
            {
                Entity* templateChild = templateParent->getChild(i);
                Object* runtimeNode = resolveNode(templateChild->getGuid());
                if (!runtimeNode)
                    continue;
                Entity* runtimeChild = static_cast<Entity*>(runtimeNode);
                if (runtimeChild->getParent() != runtimeParent)
                    continue;
                orderedChildren.emplace_back(runtimeChild);
                orderedSet.insert(runtimeChild);
            }

            std::vector<size_t> slots;
            for (size_t i = 0; i < runtimeParent->getChildCount(); ++i)
                if (orderedSet.contains(runtimeParent->getChild(i)))
                    slots.emplace_back(i);

            for (size_t i = 0; i < slots.size(); ++i)
            {
                Entity* current = runtimeParent->getChild(slots[i]);
                Entity* desired = orderedChildren[i];
                if (current == desired)
                    continue;
                const size_t desiredIndex = desired->getSiblingIndex();
                current->setSiblingIndex(desiredIndex);
                desired->setSiblingIndex(slots[i]);
            }
        }

        // 第二遍: 整个 Prefab 范围内所有节点都过完第一遍之后, 才统一调 finalizeLoad()——
        // 对应 Serializer::serializeObject() 里 serializeClass() 全部跑完(唯一入口对应的
        // 整棵树都读完)之后才调 mContext.finalizeLoad() 那个顺序(见 Serializer.cpp:11-19、
        // SerializeContext.cpp:133-141)。Entity::finalizeLoad() 会把自己名下每个 Component
        // 重新送进 Scene::registerComponent() 的排队机制(它们被 rebuildObject() 打回
        // Initial 之后就是这个状态该走的正常路径)——不需要、也不能在这里再手动调一次
        // Component::doRegister(): Scene::mPendingRegisterComponents 里已经有了这条排队
        // 记录, 手动注册只会让下一次 Scene::tick() 的 processPending() 对着一个已经
        // Registered 的组件重复调用 doRegister(), 触发 assert。跟正常的反序列化加载、
        // undo/redo 恢复走的是同一条路: onRegister() 生效推迟到下一帧, 不是立即同步生效。
        for (Object* node : runtimeNodes)
            node->finalizeLoad();

        mSyncedRevision = mSourcePrefab->getRevision();
    }

    void PrefabInstance::instantiateNewNodesFromPrefab()
    {
        // 先只判断有没有新节点(全靠 resolveNode() 查表, 很便宜), 完全没有的话就不用往下
        // 建 CopyContext、也不用付 mSourcePrefab->findNode() 那个线性扫描的成本——这是
        // updateFromPrefab() 每次都会走到的路径, 大多数情况下模板没有结构性变化。
        std::vector<Entity*> newEntities;
        std::vector<std::pair<Entity*, Component*>> newComponents;

        for (Entity* const& templateEntity : mSourcePrefab->getEntities())
        {
            Guid entityGuid = templateEntity->getGuid();
            Object* runtimeEntityNode = resolveNode(entityGuid);
            if (!runtimeEntityNode)
            {
                // 查不到不一定是"模板新增"——也可能是这份实例自己删过, 那种情况不该被
                // 复活, markNodeRemoved() 记录的就是这个意图。
                if (!isNodeRemoved(entityGuid))
                    newEntities.emplace_back(templateEntity);
                continue;
            }

            for (Component* const& templateComponent : templateEntity->getAllComponents())
            {
                Guid componentGuid = templateComponent->getGuid();
                if (!resolveNode(componentGuid) && !isNodeRemoved(componentGuid))
                    newComponents.emplace_back(static_cast<Entity*>(runtimeEntityNode), templateComponent);
            }
        }

        if (newEntities.empty() && newComponents.empty())
            return;

        CopyContext context;
        Copier copier(context);

        // 把已经登记过的映射喂给这份 CopyContext——新节点如果通过 Shallow 引用(比如
        // Transform::mParent)指向某个已存在的节点, populate 阶段才能查到、重定向到运行时
        // 对象, 而不是退化成指向模板。mNodeMap 本身不含 Transform(3.1 还没做), 这里额外
        // 按 Entity 补一条 Transform 的映射。
        registerNodeCopies(context, true);

        Scene* scene = getScene();
        for (Entity* templateEntity : newEntities)
            copier.allocate(templateEntity, scene);
        for (const auto& [runtimeEntity, templateComponent] : newComponents)
            copier.allocate(templateComponent, runtimeEntity);

        copier.copy();

        for (Entity* templateEntity : newEntities)
        {
            mapNode(templateEntity->getGuid(), context.findCopy(templateEntity));
            for (Component* const& templateComponent : templateEntity->getAllComponents())
                mapNode(templateComponent->getGuid(), context.findCopy(templateComponent));
        }

        for (const auto& [runtimeEntity, templateComponent] : newComponents)
        {
            Component* newComponent = static_cast<Component*>(context.findCopy(templateComponent));
            mapNode(templateComponent->getGuid(), newComponent);
            runtimeEntity->attachComponent(newComponent);
        }
    }

    void PrefabInstance::writePropertiesFromTemplate(Object* templateNode, Object* runtimeNode, Copier& copier)
    {
        // 只会被拿 Entity、Entity 身上的 Component、或者 Entity::mTransform 调用。
        bool isComponentNode = runtimeNode->getClass()->isDerivedFrom(Component::staticClass());
        bool isTransformNode = runtimeNode->getClass()->isDerivedFrom(Transform::staticClass());

        std::vector<Property*> properties;
        collectAllProperties(templateNode->getClass(), properties);
        for (Property* property : properties)
        {
            // Deep/Ignore 是结构性槽位(Transform/Components/Children 这类), 由新增/删除
            // 节点那条路径处理, 不归这里管。
            if (property->getCopyPolicy() != CopyPolicy::Shallow)
                continue;
            if (isOverridden(templateNode->getGuid(), property->getName()))
                continue;
            // Entity::mName 是实例自己的场景内身份, 不该跟着模板走——这是产品层面的决定
            // (每个实例的名字本来就该各自独立), 不是缺了通用机制的权宜之计。
            if (!isComponentNode && !isTransformNode && property->getName() == "Name"_hs)
                continue;
            // Transform::mParent 是指向另一个模板节点的 Shallow 类指针, 原样抄值会指到模板
            // 对象上——同步时要重定向到运行时对应节点, 而且实例根节点的 Parent 完全不能跟
            // 模板走(根节点在场景里挂在哪是运行时自己的事), 两种情况都不是这个泛型循环能
            // 处理的, 在 updateFromPrefab() 里单独处理。
            if (isTransformNode && property->getName() == "Parent"_hs)
                continue;
            // 根节点的位置由场景实例决定。
            if (isTransformNode && mSourcePrefab->getRootEntity() &&
                templateNode == &mSourcePrefab->getRootEntity()->getTransform() &&
                property->getName() == "Local Position"_hs)
                continue;

            copier.copyProperty(property, templateNode, runtimeNode);
        }
    }

    std::vector<std::pair<Property*, std::shared_ptr<void>>> PrefabInstance::captureOverriddenValues(Guid templateNodeId, Object* runtimeNode) const
    {
        std::vector<std::pair<Property*, std::shared_ptr<void>>> saved;
        for (const Override& o : mOverrides)
        {
            if (o.templateNodeId != templateNodeId)
                continue;

            Property* property = runtimeNode->getClass()->getProperty(o.propertyName);
            if (!property)
                continue;

            std::shared_ptr<void> snapshot = property->snapshot(runtimeNode);
            if (!snapshot)
                continue;

            saved.emplace_back(property, std::move(snapshot));
        }
        return saved;
    }

    void PrefabInstance::restoreOverriddenValues(Object* runtimeNode, std::vector<std::pair<Property*, std::shared_ptr<void>>>& savedValues)
    {
        for (auto& [property, snapshot] : savedValues)
            property->setRawValue(runtimeNode, snapshot.get());
        savedValues.clear();
    }

    bool PrefabInstance::revertOverride(Guid templateNodeId, HString propertyName)
    {
        NoGCGuard noGC(GarbageCollector::get());
        if (!mSourcePrefab || !getScene() || !isOverridden(templateNodeId, propertyName))
            return false;

        Object* templateNode = mSourcePrefab->findNode(templateNodeId);
        Object* runtimeNode = resolveNode(templateNodeId);
        if (!templateNode)
        {
            for (Entity* const& entity : mSourcePrefab->getEntities())
            {
                if (entity->getTransform().getGuid() != templateNodeId)
                    continue;
                if (entity == mSourcePrefab->getRootEntity() &&
                    (propertyName == "Local Position"_hs || propertyName == "Parent"_hs))
                    return false;
                Object* runtimeEntity = resolveNode(entity->getGuid());
                if (!runtimeEntity)
                    return false;
                templateNode = &entity->getTransform();
                runtimeNode = &static_cast<Entity*>(runtimeEntity)->getTransform();
                break;
            }
        }
        if (!templateNode || !runtimeNode || templateNode->getClass() != runtimeNode->getClass())
            return false;
        Property* property = templateNode->getClass()->getProperty(propertyName);
        if (!property || property->getCopyPolicy() != CopyPolicy::Shallow)
            return false;

        std::unordered_set<Object*> allowed;
        for (const auto& [guid, node] : mNodeMap)
        {
            Object* source = mSourcePrefab->findNode(guid);
            if (!source || !node)
                continue;
            allowed.insert(source);
            if (source->getClass()->isDerivedFrom(Entity::staticClass()))
                allowed.insert(&static_cast<Entity*>(source)->getTransform());
        }
        if (!validateReferences(property->getDeclaredType(), property->getValuePtr(templateNode),
            mSourcePrefab, allowed))
            return false;

        CopyContext context;
        context.setSourceScope(mSourcePrefab);
        registerNodeCopies(context, true);
        Copier copier(context);
        if (templateNode->getClass()->isDerivedFrom(Transform::staticClass()))
        {
            auto* source = static_cast<Transform*>(templateNode);
            auto* target = static_cast<Transform*>(runtimeNode);
            if (propertyName == "Parent"_hs)
            {
                Transform* sourceParent = source->getParent();
                Transform* targetParent = sourceParent ? static_cast<Transform*>(context.findCopy(sourceParent)) : nullptr;
                if (sourceParent && !targetParent)
                    return false;
                if (target->getParent() != targetParent && !target->setParent(targetParent, ReparentMode::Keep_Local))
                    return false;
            }
            else if (propertyName == "Local Position"_hs)
                target->setLocalPosition(source->getLocalPosition());
            else if (propertyName == "Local Rotation"_hs)
                target->setLocalRotation(source->getLocalRotation());
            else if (propertyName == "Local Scale"_hs)
                target->setLocalScale(source->getLocalScale());
            else if (propertyName == "Socket Name"_hs)
                target->setSocketName(source->getSocketName());
            else
                return false;
        }
        else if (runtimeNode->getClass()->isDerivedFrom(Component::staticClass()))
        {
            auto* component = static_cast<Component*>(runtimeNode);
            auto saved = captureOverriddenValues(templateNodeId, component);
            std::erase_if(saved, [&](const auto& entry) { return entry.first == property; });
            getScene()->unregisterComponentImmediate(component);
            rebuildObject(component);
            writePropertiesFromTemplate(templateNode, component, copier);
            copier.copyProperty(property, templateNode, component);
            restoreOverriddenValues(component, saved);
            component->postLoad();
            component->finalizeLoad();
            getScene()->registerComponent(component);
        }
        else
        {
            Object* scratch = createObject(templateNode->getClass(), nullptr);
            copier.copyProperty(property, templateNode, scratch);
            property->setValue(runtimeNode, property->getValuePtr(scratch));
        }
        removeOverride(templateNodeId, propertyName);
        return true;
    }

    bool PrefabInstance::applyToPrefab()
    {
        return applyOverrides(nullptr);
    }

    bool PrefabInstance::revertAllOverrides()
    {
        Scene* scene = getScene();
        if (!scene || !mSourcePrefab || !mSourcePrefab->getRootEntity())
            return false;

        std::vector<Entity*> entities;
        std::vector<Component*> components;
        for (const TObjSoftRef<Object>& ref : mAddedNodes)
        {
            Object* node = ref.resolve();
            if (!node)
                continue;
            if (node->getClass()->isDerivedFrom(Entity::staticClass()))
            {
                Entity* entity = static_cast<Entity*>(node);
                if (entity == getEntity())
                    return false;
                if (isConnectedToInstanceRoot(entity))
                    entities.emplace_back(entity);
            }
            else if (node->getClass()->isDerivedFrom(Component::staticClass()))
            {
                Component* component = static_cast<Component*>(node);
                if (component == this)
                    return false;
                if (component->getEntity() && isConnectedToInstanceRoot(component->getEntity()))
                    components.emplace_back(component);
            }
            else
                return false;
        }

        for (Component* const& component : components)
            component->getEntity()->removeComponent(component);
        for (Entity* const& entity : entities)
            scene->destroyEntity(entity, false);
        mAddedNodes.clear();
        mOverrides.clear();
        mRemovedNodes.clear();
        mSyncedRevision = Guid();
        updateFromPrefab();
        return true;
    }

    bool PrefabInstance::applySingleOverride(Guid templateNodeId, HString propertyName)
    {
        if (!isOverridden(templateNodeId, propertyName))
            return false;
        Override entry{ templateNodeId, propertyName };
        return applyOverrides(&entry);
    }

    bool PrefabInstance::applyOverrides(const Override* singleOverride)
    {
        NoGCGuard noGC(GarbageCollector::get());
        Scene* scene = getScene();
        if (!mSourcePrefab || !mSourcePrefab->getRootEntity() || !scene)
            return false;

        std::unordered_set<Entity*> removedEntities;
        std::unordered_set<Object*> removedObjects;
        std::vector<Component*> removedComponents;
        if (!singleOverride)
        {
            for (Guid guid : mRemovedNodes)
            {
                Object* node = mSourcePrefab->findNode(guid);
                if (!node)
                    continue;
                if (node->getClass()->isDerivedFrom(Entity::staticClass()))
                {
                    auto* entity = static_cast<Entity*>(node);
                    if (entity == mSourcePrefab->getRootEntity())
                        return false;
                    removedEntities.insert(entity);
                    removedObjects.insert(entity);
                }
                else if (node->getClass()->isDerivedFrom(Component::staticClass()))
                {
                    removedComponents.emplace_back(static_cast<Component*>(node));
                    removedObjects.insert(node);
                }
                else
                    return false;
            }
        }

        std::unordered_set<Object*> allowed;
        std::unordered_set<Entity*> promotedEntities;
        std::unordered_map<Transform*, Transform*> transforms;
        std::unordered_map<Transform*, Transform*> parents;
        for (const auto& [guid, runtimeNode] : mNodeMap)
        {
            Object* templateNode = mSourcePrefab->findNode(guid);
            if (!templateNode || !runtimeNode || templateNode->getClass() != runtimeNode->getClass())
                return false;
            if (removedObjects.contains(templateNode) ||
                (templateNode->getClass()->isDerivedFrom(Component::staticClass()) &&
                    removedEntities.contains(static_cast<Component*>(templateNode)->getEntity())))
                continue;
            if (!allowed.insert(runtimeNode).second)
                return false;
            if (templateNode->getClass()->isDerivedFrom(Entity::staticClass()))
            {
                auto* templateEntity = static_cast<Entity*>(templateNode);
                auto* runtimeEntity = static_cast<Entity*>(runtimeNode);
                Transform* templateTransform = &templateEntity->getTransform();
                Transform* runtimeTransform = &runtimeEntity->getTransform();
                allowed.insert(runtimeTransform);
                transforms[runtimeTransform] = templateTransform;
            }
        }
        for (const TObjSoftRef<Object>& ref : mAddedNodes)
        {
            if (singleOverride)
                break;
            Object* node = ref.resolve();
            if (node && node->getClass()->isDerivedFrom(Entity::staticClass()))
            {
                auto* entity = static_cast<Entity*>(node);
                if (!isConnectedToInstanceRoot(entity))
                    continue;
                if (allowed.contains(entity))
                    return false;
                promotedEntities.insert(entity);
                allowed.insert(entity);
                allowed.insert(&entity->getTransform());
                transforms[&entity->getTransform()] = &entity->getTransform();
                for (Component* const& component : entity->getAllComponents())
                    allowed.insert(component);
            }
        }
        for (const TObjSoftRef<Object>& ref : mAddedNodes)
        {
            if (singleOverride)
                break;
            Object* node = ref.resolve();
            if (!node || !node->getClass()->isDerivedFrom(Component::staticClass()))
                continue;
            auto* component = static_cast<Component*>(node);
            Entity* owner = component->getEntity();
            if (owner && isConnectedToInstanceRoot(owner) &&
                (promotedEntities.contains(owner) || findTemplateNodeId(owner)))
                allowed.insert(component);
        }

        for (Entity* const& entity : mSourcePrefab->getEntities())
            parents[&entity->getTransform()] = entity->getTransform().getParent();
        for (Entity* entity : promotedEntities)
        {
            Transform* parent = entity->getTransform().getParent();
            if (parent && !transforms.contains(parent))
                return false;
            parents[&entity->getTransform()] = parent ? transforms.at(parent) : nullptr;
        }

        auto hasCycle = [&]()
        {
            for (const auto& [node, parent] : parents)
            {
                std::unordered_set<Transform*> visited;
                for (Transform* current = node; current; )
                {
                    if (!visited.insert(current).second || !parents.contains(current))
                        return true;
                    current = parents.at(current);
                }
            }
            return false;
        };
        if (hasCycle())
            return false;

        struct PendingOverride
        {
            Object* runtimeNode;
            Object* templateNode;
            Property* property;
        };
        std::vector<PendingOverride> pending;

        for (const Override& o : mOverrides)
        {
            if (singleOverride && (o.templateNodeId != singleOverride->templateNodeId ||
                o.propertyName != singleOverride->propertyName))
                continue;
            Object* runtimeNode = resolveNode(o.templateNodeId);
            Object* templateNode = mSourcePrefab->findNode(o.templateNodeId);
            if (!templateNode)
            {
                for (Entity* const& entity : mSourcePrefab->getEntities())
                {
                    if (entity->getTransform().getGuid() != o.templateNodeId)
                        continue;
                    Object* runtimeEntity = resolveNode(entity->getGuid());
                    if (runtimeEntity)
                    {
                        templateNode = &entity->getTransform();
                        runtimeNode = &static_cast<Entity*>(runtimeEntity)->getTransform();
                    }
                    break;
                }
            }
            if (!runtimeNode || !templateNode)
                return false;
            if (removedObjects.contains(templateNode))
                return false;
            if (templateNode->getClass()->isDerivedFrom(Entity::staticClass()) &&
                removedEntities.contains(static_cast<Entity*>(templateNode)))
                return false;
            if (templateNode->getClass()->isDerivedFrom(Component::staticClass()) &&
                removedEntities.contains(static_cast<Component*>(templateNode)->getEntity()))
                return false;
            if (templateNode->getClass()->isDerivedFrom(Transform::staticClass()) &&
                removedEntities.contains(static_cast<Entity*>(templateNode->getOwner())))
                return false;
            if (templateNode == &mSourcePrefab->getRootEntity()->getTransform() &&
                (o.propertyName == "Local Position"_hs || o.propertyName == "Parent"_hs))
                return false;
            Property* property = runtimeNode->getClass()->getProperty(o.propertyName);
            if (!property || property->getCopyPolicy() != CopyPolicy::Shallow ||
                !validateReferences(property->getDeclaredType(), property->getValuePtr(runtimeNode), scene, allowed))
                return false;
            Transform* parent = nullptr;
            if (templateNode->getClass()->isDerivedFrom(Transform::staticClass()) && o.propertyName == "Parent"_hs)
            {
                auto* runtimeTransform = static_cast<Transform*>(runtimeNode);
                auto* templateTransform = static_cast<Transform*>(templateNode);
                if (templateTransform == &mSourcePrefab->getRootEntity()->getTransform())
                    return false;
                Transform* runtimeParent = runtimeTransform->getParent();
                if (runtimeParent && !transforms.contains(runtimeParent))
                    return false;
                parent = runtimeParent ? transforms.at(runtimeParent) : nullptr;
                if (parent && parent->getOwner()->getClass()->isDerivedFrom(Entity::staticClass()) &&
                    removedEntities.contains(static_cast<Entity*>(parent->getOwner())))
                    return false;
                parents[templateTransform] = parent;
            }
            pending.push_back({ runtimeNode, templateNode, property });
        }
        if (hasCycle())
            return false;

        if (!singleOverride)
            promoteAddedNodesToPrefab();

        CopyContext context;
        registerNodeCopies(context, false);
        Copier copier(context);
        for (const PendingOverride& entry : pending)
        {
            if (entry.templateNode->getClass()->isDerivedFrom(Transform::staticClass()) &&
                entry.property->getName() == "Parent"_hs)
            {
                auto* transform = static_cast<Transform*>(entry.templateNode);
                if (transform->getParent())
                    transform->setParent(nullptr, ReparentMode::Keep_Local);
            }
        }
        for (const PendingOverride& entry : pending)
        {
            if (entry.templateNode->getClass()->isDerivedFrom(Transform::staticClass()) &&
                entry.property->getName() == "Parent"_hs)
            {
                Transform* runtimeParent = static_cast<Transform*>(entry.runtimeNode)->getParent();
                Transform* templateParent = runtimeParent ? static_cast<Transform*>(context.findCopy(runtimeParent)) : nullptr;
                if (templateParent)
                    static_cast<Transform*>(entry.templateNode)->setParent(templateParent, ReparentMode::Keep_Local);
            }
            else
            {
                copier.copyProperty(entry.property, entry.runtimeNode, entry.templateNode);
                if (entry.templateNode->getClass()->isDerivedFrom(Transform::staticClass()))
                {
                    auto* transform = static_cast<Transform*>(entry.templateNode);
                    transform->postLoad();
                    transform->markChildrenWorldDirty();
                }
            }
        }
        if (!singleOverride)
        {
            for (Entity* const& entity : mSourcePrefab->mEntities)
            {
                if (removedEntities.contains(entity))
                    continue;
                Entity* parent = entity->getParent();
                Entity* survivingParent = parent;
                while (survivingParent && removedEntities.contains(survivingParent))
                    survivingParent = survivingParent->getParent();
                if (parent != survivingParent)
                    entity->setParent(survivingParent, ReparentMode::Keep_Local);
            }
            for (Component* const& component : removedComponents)
                component->getEntity()->removeComponent(component);
            for (Entity* entity : removedEntities)
            {
                if (entity->getParent())
                    entity->setParent(nullptr, ReparentMode::Keep_Local);
            }
            std::erase_if(mSourcePrefab->mEntities,
                [&](Entity* const& entity) { return removedEntities.contains(entity); });
            mRemovedNodes.clear();
        }
        if (singleOverride)
            removeOverride(singleOverride->templateNodeId, singleOverride->propertyName);
        else
            mOverrides.clear();
        mSourcePrefab->apply();
        return true;
    }

    void PrefabInstance::promoteAddedNodesToPrefab()
    {
        if (mAddedNodes.empty())
            return;

        std::vector<Entity*> entitiesToPromote;
        std::vector<Component*> componentsToPromote;
        std::vector<TObjSoftRef<Object>> staleAddedNodes;
        for (const TObjSoftRef<Object>& ref : mAddedNodes)
        {
            Object* node = ref.resolve();
            if (!node)
            {
                staleAddedNodes.emplace_back(ref);
                continue;
            }

            bool isEntityNode = node->getClass()->isDerivedFrom(Entity::staticClass());
            Entity* ownerEntity = isEntityNode ? static_cast<Entity*>(node) : static_cast<Component*>(node)->getEntity();
            if (!ownerEntity || !isConnectedToInstanceRoot(ownerEntity))
            {
                staleAddedNodes.emplace_back(ref);
                continue;
            }

            if (isEntityNode)
                entitiesToPromote.emplace_back(static_cast<Entity*>(node));
            else
                componentsToPromote.emplace_back(static_cast<Component*>(node));
        }

        for (const TObjSoftRef<Object>& staleRef : staleAddedNodes)
            std::erase(mAddedNodes, staleRef);

        if (entitiesToPromote.empty() && componentsToPromote.empty())
            return;

        CopyContext context;
        Copier copier(context);

        // 跟 instantiateNewNodesFromPrefab() 同样的道理, 只是方向相反: 这次拷贝的是运行时
        // 对象, 它们的 Shallow 引用(比如 Transform::mParent)如果指向已经追踪的节点, 要能
        // 查到重定向到模板侧的副本, 而不是退化成指向运行时对象。
        registerNodeCopies(context, false);

        for (Entity* entity : entitiesToPromote)
            copier.allocate(entity, mSourcePrefab);

        // 宿主 Entity 也在这批要提升的实体里的 Component, 不用单独拷贝——会随 Entity 的 Deep
        // 拷贝自动带过去; 只有宿主已经是模板里现成的追踪节点时才需要单独处理。宿主既不在这批
        // 里、自己也还没被追踪的(还没轮到它被提升), 这次先跳过, 留在 mAddedNodes 里。
        std::vector<std::pair<Component*, Entity*>> individualComponents;
        for (Component* component : componentsToPromote)
        {
            Entity* ownerEntity = component->getEntity();
            if (std::find(entitiesToPromote.begin(), entitiesToPromote.end(), ownerEntity) != entitiesToPromote.end())
                continue;

            std::optional<Guid> ownerTemplateId = findTemplateNodeId(ownerEntity);
            if (!ownerTemplateId)
                continue;

            Entity* templateOwnerEntity = static_cast<Entity*>(mSourcePrefab->findNode(*ownerTemplateId));
            copier.allocate(component, templateOwnerEntity);
            individualComponents.emplace_back(component, templateOwnerEntity);
        }

        copier.copy();

        for (Entity* entity : entitiesToPromote)
        {
            Entity* templateEntity = static_cast<Entity*>(context.findCopy(entity));
            mSourcePrefab->mEntities.emplace_back(templateEntity);
            mapNode(templateEntity->getGuid(), entity);
            for (Component* const& component : entity->getAllComponents())
            {
                Component* templateComponent = static_cast<Component*>(context.findCopy(component));
                mapNode(templateComponent->getGuid(), component);
                unmarkNodeAdded(component);
            }
            unmarkNodeAdded(entity);
        }

        for (auto& [component, templateOwnerEntity] : individualComponents)
        {
            Component* templateComponent = static_cast<Component*>(context.findCopy(component));
            templateOwnerEntity->attachComponent(templateComponent);
            mapNode(templateComponent->getGuid(), component);
            unmarkNodeAdded(component);
        }
    }

    template <> Type* Reflection::createType<PrefabInstance::Override>()
    {
        auto s = new TStructure<PrefabInstance::Override>("PrefabInstance.Override");
        s->addProperty("Template Node Id", &PrefabInstance::Override::templateNodeId);
        s->addProperty("Property Name", &PrefabInstance::Override::propertyName);
        return s;
    }

    template <> Type* Reflection::createType<PrefabInstance>()
    {
        auto c = new TClass<PrefabInstance, Component>("PrefabInstance");
        c->setDisplayName("Prefab Instance");
        c->addProperty("Source Prefab", &PrefabInstance::mSourcePrefab)->addAttribute(attr::AssetPicker{})->addAttribute(attr::Hidden{});
        c->addProperty("Node Map", &PrefabInstance::mNodeMap, CopyPolicy::Shallow, PropertyFlags::Non_Owning)->addAttribute(attr::Hidden{});
        c->addProperty("Overrides", &PrefabInstance::mOverrides)->addAttribute(attr::Hidden{});
        c->addProperty("Removed Nodes", &PrefabInstance::mRemovedNodes)->addAttribute(attr::Hidden{});
        c->addProperty("Added Nodes", &PrefabInstance::mAddedNodes)->addAttribute(attr::Hidden{});
        c->addProperty("Synced Revision", &PrefabInstance::mSyncedRevision)->addAttribute(attr::Hidden{});
        return c;
    }
}
