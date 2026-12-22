#include "Scene.h"
#include "../Context.h"
#include "../Component/Collider/Collider.h"
#include "../Component/Script/ScriptExecutor.h"
#include "../Input/InputSystem.h"
#include "../Physics/PhysicsSystem.h"
#include "../Physics/PhysicsScene.h"
#include <Core/Object/GarbageCollector.h>

#include <RenderBase/RenderFrontend.h>
#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/Proxy/CameraProxy.h>
#include <Renderer/SceneRenderer.h>

#include <algorithm>
#include <cstdarg>
#include <functional>
#include <unordered_set>

namespace hyp
{
    namespace
    {
        // 按 Class* 地址排序——只是为了让同一批组件每次 tick 的相对顺序稳定, 不代表类型
        // 之间有什么优先级含义。
        bool compareComponentByClass(Component* a, Component* b)
        {
            auto aPtr = reinterpret_cast<std::uintptr_t>(a->getClass());
            auto bPtr = reinterpret_cast<std::uintptr_t>(b->getClass());
            return aPtr < bPtr;
        }

    }

    REGISTER_CLASS(Scene)

    Scene::Scene()
        : mScriptSystem(this)
    {
    }

    Scene::~Scene() = default;

    void Scene::visitObjectReferences(ObjectReferenceVisitor& visitor) const
    {
        Object::visitObjectReferences(visitor);
        for (Entity* entity : mPendingDestroyEntities)
            if (entity) visitor.visit(entity);
        for (Component* component : mPendingRegisterComponents)
            if (component) visitor.visit(component);
        for (Component* component : mPendingUnregisterComponents)
            if (component) visitor.visit(component);
        for (Component* component : mRetiringComponents)
            if (component) visitor.visit(component);
    }

    void Scene::preDestroy()
    {
        if (mPlayState != PlayState::Stopped)
            setPlayState(PlayState::Stopped);
        releaseInputMapping();

        // onEndPlay()/onUnregister() 里新入队的实体和组件, 单次 processPending() 处理不完
        do
        {
            for (Entity*& entity : mEntities)
                mPendingDestroyEntities.push_back(std::move(entity));
            mEntities.clear();
            mEntityByGuid.clear();
            mEntityByName.clear();
            processPending();
        }
        while (!mEntities.empty() || !mPendingDestroyEntities.empty()
            || !mPendingUnregisterComponents.empty() || !mPendingRegisterComponents.empty() || !mRetiringComponents.empty());

        assert(mPendingUnregisterComponents.empty());
        assert(mPendingRegisterComponents.empty());

        if (mPhysicsScene)
        {
            Context::get().getPhysicsSystem().destroyScene(mPhysicsScene);
            mPhysicsScene = nullptr;
        }

        if (mProxyHandle.isValid())
        {
            destroySceneProxy(mProxyHandle);
            Context::get().getRenderFrontend().freeProxyHandle(mProxyHandle);
            mProxyHandle.reset();
        }
        retire();
        Object::preDestroy();
    }

    void Scene::finalizeLoad()
    {
        // mEntities 本身是反射属性, 反序列化 Scene 这个对象的时候已经被直接填好了(跟
        // Entity::mComponents 被自己的反序列化直接填好是同一个道理), 这里不需要、也不能再
        // emplace_back 一遍——只需要补上反射没有覆盖到的部分: mEntityByName/mEntityByGuid
        // 都不是反射属性, 要重新建一遍(顺手用 makeUniqueName() 兜底一下文件本身如果真的存了
        // 重复名字的情况, 不假设存盘时一定是干净的)。每个 Entity 自己的 Component 注册留给
        // Entity::finalizeLoad() 处理, 不在这里重复做。
        for (Entity* const& entity : mEntities)
        {
            Entity* rawEntity = entity;
            rawEntity->mName = makeUniqueName(rawEntity->mName, rawEntity);
            mEntityByGuid.emplace(rawEntity->getGuid(), rawEntity);
        }

        normalizeFolders();
    }

    Entity* Scene::createEntity(HString name)
    {
        Entity* newEntity = createObject<Entity>(this);
        setEntityName(newEntity, name);
        mEntities.emplace_back(newEntity);
        mEntityByGuid.emplace(newEntity->getGuid(), newEntity);
        markChanged();
        return newEntity;
    }

    void Scene::registerEntity(Entity* entity)
    {
        // 不走 setEntityName(): 那个接口是"改名, 新名字跟当前相同就什么都不做"的语义, 对
        // "把复制出来的、名字字符串跟原对象一字不差的 Entity 接进来"这种场景不适用(原对象自己
        // 也在这个 Scene 里的话, 会误判"没有变化"直接跳过, 撞名冲突永远不会被消解)。
        // makeUniqueName() 本身就会把最终选定的名字插进 mEntityByName, 直接用它的结果赋值
        // 就够了。
        entity->mName = makeUniqueName(entity->mName, entity);
        mEntities.emplace_back(entity);
        mEntityByGuid.emplace(entity->getGuid(), entity);
        markChanged();

        for (Component* const& component : entity->getAllComponents())
            registerComponent(component);
    }

    Entity* Scene::findEntity(Guid guid) const noexcept
    {
        auto it = mEntityByGuid.find(guid);
        return it != mEntityByGuid.end() ? it->second : nullptr;
    }

    Entity* Scene::findEntity(HString name) const noexcept
    {
        auto it = mEntityByName.find(name);
        return it != mEntityByName.end() ? it->second : nullptr;
    }

    size_t Scene::getRootEntityIndex(const Entity* entity) const noexcept
    {
        if (!entity || entity->getScene() != this || entity->getParent())
            return kInvalidIndex;

        if (auto filed = mFolderOfEntity.find(entity); filed != mFolderOfEntity.end())
        {
            const Folder* folder = findFolder(filed->second);
            assert(folder);
            auto position = std::find(folder->entities.begin(), folder->entities.end(), entity);
            return static_cast<size_t>(position - folder->entities.begin());
        }

        size_t rootIndex = 0;
        for (Entity* const& candidate : mEntities)
        {
            if (candidate == entity)
                return rootIndex;
            if (!candidate->getParent() && !mFolderOfEntity.contains(candidate))
                ++rootIndex;
        }
        return kInvalidIndex;
    }

    bool Scene::moveRootEntity(Entity* entity, size_t index)
    {
        if (!entity || entity->getScene() != this || entity->getParent())
            return false;

        if (auto filed = mFolderOfEntity.find(entity); filed != mFolderOfEntity.end())
        {
            Folder* folder = const_cast<Folder*>(findFolder(filed->second));
            assert(folder);
            folder->entities.erase(std::find(folder->entities.begin(), folder->entities.end(), entity));
            folder->entities.insert(folder->entities.begin() + std::min(index, folder->entities.size()), entity);
            return true;
        }

        auto from = std::find(mEntities.begin(), mEntities.end(), entity);
        if (from == mEntities.end())
            return false;

        Entity* keepAlive = *from;
        mEntities.erase(from);

        auto to = mEntities.end();
        size_t seenRoots = 0;
        for (auto it = mEntities.begin(); it != mEntities.end(); ++it)
        {
            if ((*it)->getParent() || mFolderOfEntity.contains(*it))
                continue;
            if (seenRoots == index)
            {
                to = it;
                break;
            }
            ++seenRoots;
        }
        mEntities.insert(to, keepAlive);
        return true;
    }

    const Scene::Folder* Scene::findFolder(HString name) const noexcept
    {
        for (const Folder& folder : mFolders)
        {
            if (folder.name == name)
                return &folder;
        }
        return nullptr;
    }

    HString Scene::getFolderOfEntity(const Entity* entity) const noexcept
    {
        auto it = mFolderOfEntity.find(entity);
        return it != mFolderOfEntity.end() ? it->second : HString();
    }

    HString Scene::getParentFolder(HString folderName) const noexcept
    {
        for (const Folder& folder : mFolders)
        {
            if (std::find(folder.childFolders.begin(), folder.childFolders.end(), folderName) != folder.childFolders.end())
                return folder.name;
        }
        return HString();
    }

    size_t Scene::getFolderIndex(HString name) const noexcept
    {
        auto rootEntry = std::find(mRootFolders.begin(), mRootFolders.end(), name);
        if (rootEntry != mRootFolders.end())
            return static_cast<size_t>(rootEntry - mRootFolders.begin());

        for (const Folder& folder : mFolders)
        {
            auto entry = std::find(folder.childFolders.begin(), folder.childFolders.end(), name);
            if (entry != folder.childFolders.end())
                return static_cast<size_t>(entry - folder.childFolders.begin());
        }
        return kInvalidIndex;
    }

    HString Scene::makeUniqueFolderName(HString name) const
    {
        if (findFolder(name) == nullptr)
            return name;

        HString uniqueName = name;
        for (uint16_t counter = 2; ; ++counter)
        {
            uniqueName.setNumber(counter);
            if (findFolder(uniqueName) == nullptr)
                return uniqueName;
        }
    }

    std::vector<HString>& Scene::folderListOf(HString parentName)
    {
        if (parentName.empty())
            return mRootFolders;

        Folder* parent = const_cast<Folder*>(findFolder(parentName));
        assert(parent);
        return parent->childFolders;
    }

    bool Scene::isFolderInSubtree(HString ancestor, HString folder) const noexcept
    {
        if (ancestor == folder)
            return true;

        const Folder* root = findFolder(ancestor);
        if (!root)
            return false;

        for (const HString& child : root->childFolders)
        {
            if (isFolderInSubtree(child, folder))
                return true;
        }
        return false;
    }

    HString Scene::createFolder(HString name, HString parentName)
    {
        if (name.empty() || (!parentName.empty() && !findFolder(parentName)))
            return HString();

        HString finalName = makeUniqueFolderName(name);
        mFolders.push_back(Folder{ finalName, {}, {} });
        folderListOf(parentName).push_back(finalName);
        return finalName;
    }

    HString Scene::renameFolder(HString oldName, HString newName)
    {
        Folder* folder = const_cast<Folder*>(findFolder(oldName));
        if (!folder || newName.empty())
            return HString();
        if (newName == oldName)
            return oldName;

        HString finalName = makeUniqueFolderName(newName);

        std::vector<HString>& siblings = folderListOf(getParentFolder(oldName));
        auto entry = std::find(siblings.begin(), siblings.end(), oldName);
        assert(entry != siblings.end());
        *entry = finalName;

        folder->name = finalName;
        for (Entity* member : folder->entities)
            mFolderOfEntity[member] = finalName;
        return finalName;
    }

    bool Scene::moveFolderToFolder(HString name, HString parentName)
    {
        if (!findFolder(name))
            return false;
        if (!parentName.empty() && (!findFolder(parentName) || isFolderInSubtree(name, parentName)))
            return false;

        HString currentParent = getParentFolder(name);
        if (currentParent == parentName)
            return true;

        std::vector<HString>& source = folderListOf(currentParent);
        source.erase(std::find(source.begin(), source.end(), name));
        folderListOf(parentName).push_back(name);
        return true;
    }

    bool Scene::moveFolder(HString name, size_t index)
    {
        if (!findFolder(name))
            return false;

        std::vector<HString>& siblings = folderListOf(getParentFolder(name));
        siblings.erase(std::find(siblings.begin(), siblings.end(), name));
        siblings.insert(siblings.begin() + std::min(index, siblings.size()), name);
        return true;
    }

    bool Scene::removeFolder(HString name)
    {
        Folder* folder = const_cast<Folder*>(findFolder(name));
        if (!folder)
            return false;

        const HString parentName = getParentFolder(name);
        std::vector<HString> childFolders = std::move(folder->childFolders);
        std::vector<Entity*> members = std::move(folder->entities);

        std::vector<HString>& siblings = folderListOf(parentName);
        auto entry = std::find(siblings.begin(), siblings.end(), name);
        const size_t position = static_cast<size_t>(entry - siblings.begin());
        siblings.erase(entry);
        siblings.insert(siblings.begin() + position, childFolders.begin(), childFolders.end());

        Folder* parent = parentName.empty() ? nullptr : const_cast<Folder*>(findFolder(parentName));
        for (Entity* member : members)
        {
            if (parent)
            {
                parent->entities.push_back(member);
                mFolderOfEntity[member] = parentName;
            }
            else
            {
                mFolderOfEntity.erase(member);
            }
        }

        mFolders.erase(mFolders.begin() + (folder - mFolders.data()));
        return true;
    }

    bool Scene::moveEntityToFolder(Entity* entity, HString folderName)
    {
        if (folderName.empty())
        {
            if (!entity || !mFolderOfEntity.contains(entity))
                return false;

            unfileEntity(entity);
            if (!entity->getParent())
                moveRootEntity(entity, kInvalidIndex);
            return true;
        }

        if (!entity || findEntity(entity->getGuid()) != entity || entity->getParent())
            return false;

        Folder* folder = const_cast<Folder*>(findFolder(folderName));
        if (!folder)
            return false;

        if (auto filed = mFolderOfEntity.find(entity); filed != mFolderOfEntity.end())
        {
            if (filed->second == folderName)
                return true;

            Folder* previous = const_cast<Folder*>(findFolder(filed->second));
            assert(previous);
            previous->entities.erase(std::find(previous->entities.begin(), previous->entities.end(), entity));
        }

        folder->entities.push_back(entity);
        mFolderOfEntity[entity] = folderName;
        return true;
    }

    void Scene::unfileEntity(const Entity* entity)
    {
        auto filed = mFolderOfEntity.find(entity);
        if (filed == mFolderOfEntity.end())
            return;

        Folder* folder = const_cast<Folder*>(findFolder(filed->second));
        assert(folder);
        folder->entities.erase(std::find(folder->entities.begin(), folder->entities.end(), entity));
        mFolderOfEntity.erase(filed);
    }

    void Scene::onEntityReparented(Entity* entity)
    {
        if (entity->getParent())
            unfileEntity(entity);
    }

    void Scene::normalizeFolders()
    {
        // 丢弃空名字; 重名的后续项改成唯一名字(它们变成没人引用的孤儿, 下面会挂回根)
        std::vector<Folder> loaded = std::move(mFolders);
        mFolders.clear();
        for (Folder& folder : loaded)
        {
            if (folder.name.empty())
                continue;
            folder.name = makeUniqueFolderName(folder.name);
            mFolders.push_back(std::move(folder));
        }

        // 从根开始遍历: 引用了不存在的 Folder、或者被重复引用(包括环)的条目一律摘掉
        std::unordered_set<HString> visited;
        std::function<void(std::vector<HString>&)> visitList = [&](std::vector<HString>& list)
        {
            for (size_t i = 0; i < list.size();)
            {
                Folder* child = const_cast<Folder*>(findFolder(list[i]));
                if (!child || !visited.insert(list[i]).second)
                {
                    list.erase(list.begin() + i);
                    continue;
                }
                visitList(child->childFolders);
                ++i;
            }
        };
        visitList(mRootFolders);

        // 没有被任何地方引用的 Folder 挂回根
        for (const Folder& folder : mFolders)
        {
            if (!visited.insert(folder.name).second)
                continue;
            mRootFolders.push_back(folder.name);
            visitList(const_cast<Folder*>(findFolder(folder.name))->childFolders);
        }

        mFolderOfEntity.clear();
        for (Folder& folder : mFolders)
        {
            for (size_t i = 0; i < folder.entities.size();)
            {
                Entity* member = folder.entities[i];
                if (!member || findEntity(member->getGuid()) != member || member->getParent() ||
                    !mFolderOfEntity.emplace(member, folder.name).second)
                {
                    folder.entities.erase(folder.entities.begin() + i);
                    continue;
                }
                ++i;
            }
        }
    }

    Component* Scene::findComponent(Guid guid) const noexcept
    {
        auto it = mComponentByGuid.find(guid);
        return it != mComponentByGuid.end() ? it->second : nullptr;
    }

    void Scene::setEntityName(Entity* entity, HString name)
    {
        if (entity->mName == name)
            return;

        // 已经销毁(只剩待销毁列表在持有)的 Entity 不在名字集合里, 不能去动别人的名字
        if (std::find(mPendingDestroyEntities.begin(), mPendingDestroyEntities.end(), entity) != mPendingDestroyEntities.end())
        {
            entity->mName = name;
            return;
        }

        releaseName(entity);
        entity->mName = makeUniqueName(name, entity);
    }

    bool Scene::destroyEntity(Entity* entity, bool destroyChildren)
    {
        if (!entity || entity->getScene() != this)
            return false;

        // 防止重复入队: 已经在待销毁列表里的不在 mEntities 里
        if (std::find(mEntities.begin(), mEntities.end(), entity) == mEntities.end())
        {
            return std::find(mPendingDestroyEntities.begin(), mPendingDestroyEntities.end(), entity)
                != mPendingDestroyEntities.end();
        }

        size_t childCount = entity->getChildCount();
        if (childCount > 0)
        {
            if (destroyChildren)
            {
                while (childCount--)
                    destroyEntity(entity->getChild(0), true);
            }
            else
            {
                while (childCount--)
                    entity->getChild(0)->setParent(entity->getParent(), ReparentMode::Keep_World);
            }
        }

        entity->setParent(nullptr, ReparentMode::Keep_Local);

        // 上面递归销毁子节点会改动 mEntities, 迭代器必须在这里重新找
        auto it = std::find(mEntities.begin(), mEntities.end(), entity);
        assert(it != mEntities.end());
        mPendingDestroyEntities.push_back(std::move(*it));
        mEntities.erase(it);
        mEntityByGuid.erase(entity->getGuid());
        releaseName(entity);
        unfileEntity(entity);
        markChanged();
        return true;
    }

    void Scene::tickComponentGroup(TickGroup group, float deltaTime)
    {
        for (auto component : mComponentTickGroups[static_cast<size_t>(group)])
        {
            component->onTick(deltaTime);
        }
    }

    void Scene::fixedTickComponents(float fixedDeltaTime)
    {
        for (auto& tickGroup : mComponentTickGroups)
        {
            for (auto component : tickGroup)
            {
                component->onFixedTick(fixedDeltaTime);
            }
        }
    }

    void Scene::registerComponent(Component* component)
    {
        if (component->getState() == Component::State::Initial)
        {
            mPendingRegisterComponents.emplace_back(component);
            component->setState(Component::State::Pending_Register);
        }
    }

    namespace
    {
        bool eraseOrNullPending(std::vector<Component*>& queue, Component* component)
        {
            auto it = std::find(queue.begin(), queue.end(), component);
            assert(it != queue.end());
            if (it == queue.end())
                return false;

            *it = nullptr;
            return true;
        }
    }

    void Scene::unregisterComponent(Component* component)
    {
        if (component->getState() == Component::State::Registered)
        {
            mRetiringComponents.emplace_back(component);
            mPendingUnregisterComponents.emplace_back(component);
            component->setState(Component::State::Pending_Unregister);
        }
        else if (component->getState() == Component::State::Pending_Register)
        {
            if (eraseOrNullPending(mPendingRegisterComponents, component))
            {
                mRetiringComponents.emplace_back(component);
                component->setState(Component::State::Initial);
            }
        }
    }

    void Scene::executeComponentUnregister(Component* component, bool callEndPlay)
    {
        if (callEndPlay && mPlayState != PlayState::Stopped)
            component->onEndPlay();
        component->doUnregister();
        component->getEntity()->markChanged();
        mComponentByGuid.erase(component->getGuid());
        auto& components = mComponentTickGroups[static_cast<size_t>(component->getTickGroup())];
        auto it = std::find(components.begin(), components.end(), component);
        assert(it != components.end());
        if (it != components.end())
            components.erase(it);
    }

    void Scene::unregisterComponentImmediate(Component* component)
    {
        if (!component)
            return;

        Component* keepAlive = component;
        std::erase_if(mRetiringComponents, [component](Component* const& pending) { return pending == component; });

        switch (component->getState())
        {
        case Component::State::Pending_Register:
            if (eraseOrNullPending(mPendingRegisterComponents, component))
                component->setState(Component::State::Initial);
            break;

        case Component::State::Registered:
            executeComponentUnregister(component, true);
            break;

        case Component::State::Pending_Unregister:
            if (eraseOrNullPending(mPendingUnregisterComponents, component))
                executeComponentUnregister(component, true);
            break;

        case Component::State::Initial:
        case Component::State::Unregistered:
            break;
        }
    }

    void Scene::moveComponentTickGroup(Component* component, TickGroup oldGroup, TickGroup newGroup)
    {
        auto& oldGroupComponents = mComponentTickGroups[static_cast<size_t>(oldGroup)];
        auto it = std::find(oldGroupComponents.begin(), oldGroupComponents.end(), component);
        assert(it != oldGroupComponents.end());
        oldGroupComponents.erase(it);

        auto& newGroupComponents = mComponentTickGroups[static_cast<size_t>(newGroup)];
        newGroupComponents.emplace_back(component);
        std::sort(newGroupComponents.begin(), newGroupComponents.end(), compareComponentByClass);
    }

    void Scene::tick(float deltaTime)
    {
        processPending();

        if (isPlaying() || mStepRequested)
        {
            mScriptSystem.beginTick();

            tickComponentGroup(TickGroup::Pre_Physics, deltaTime);
            mScriptSystem.tick(TickGroup::Pre_Physics, deltaTime);
            tickComponentGroup(TickGroup::Physics, deltaTime);
            mScriptSystem.tick(TickGroup::Physics, deltaTime);

            // Jolt 官方示例的标准做法: 固定步长(1/60s)推进, 用累加器吸收真实帧时间的抖动。
            static constexpr float kFixedTimestep = 1.0f / 60.0f;

            // 卡顿/断点等极端情况下真实 deltaTime 可能远超一步的量——不设上限的话下一帧要追的
            // 步数只会越滚越多, 陷入"死亡螺旋"。这里牺牲精度换稳定: 超过上限的部分直接丢弃。
            static constexpr int kMaxStepsPerFrame = 4;

            mFixedAccumulator += deltaTime;

            if (mPhysicsScene)
                mPhysicsScene->integratePendingForces(deltaTime);

            // 固定子步循环不是 Component::onTick(), 是插在 Physics/Post_Physics 两个 tick group
            // 之间的引擎内部步骤, 让 Post_Physics 组的组件(比如 Dynamic Collider 读回位姿)能
            // 看到这一帧的最新模拟结果。
            int steps = 0;
            while (mFixedAccumulator >= kFixedTimestep && steps < kMaxStepsPerFrame)
            {
                fixedTickComponents(kFixedTimestep);
                mScriptSystem.fixedTick(kFixedTimestep);

                if (mPhysicsScene)
                    mPhysicsScene->step(kFixedTimestep);

                mFixedAccumulator -= kFixedTimestep;
                ++steps;
            }

            if (steps == kMaxStepsPerFrame)
                mFixedAccumulator = 0.0f;

            if (steps > 0 && mPhysicsScene)
                mPhysicsScene->collectOverlapEvents();

            tickComponentGroup(TickGroup::Post_Physics, deltaTime);
            mScriptSystem.tick(TickGroup::Post_Physics, deltaTime);

            mScriptSystem.endTick();

            if (mPhysicsScene)
                dispatchOverlapEvents(mPhysicsScene->takeOverlapEvents());

            mStepRequested = false;
        }

        for (auto& dependency : mTransformDependencies)
        {
            dependency.notifyIfUpdated();
        }

        SceneProxyHandle proxyHandle = getOrCreateSceneProxy();
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(proxyHandle);
                auto& rendererContext = Context::get().getRendererContext();
                SceneRenderer sceneRenderer(rendererContext);

                for (CameraProxy* cameraProxy : sceneProxy->getCameraProxies())
                {
                    TextureProxy* rt = cameraProxy->getRenderTarget();
                    if (rt)
                    {
                        // import render target textures
                        auto& rg = context.getRenderGraph();
                        rg::TextureHandle rtTextureHandle = rg.importTexture(cameraProxy->getRenderTargetName(), &rt->getTextureView(), rhi::ResourceState::Shader_Sampled);
                        rg.getBlackboard().put(cameraProxy->getRenderTargetName(), rtTextureHandle);
                    }
                    else
                    {
                        if (!Context::get().isEditor())
                        {
                            // 非编辑器模式下, 每帧为无 RenderTarget 的 Camera 设置 swapchain extent
                            cameraProxy->setRenderTargetExtent(context.getSwapchainExtent());
                        }
                    }
                }

                auto sceneViewGroups = sceneProxy->gatherSceneViewGroups(rendererContext.getViewDataManager());
                sceneRenderer.render(*sceneProxy, sceneViewGroups, context.getRenderGraph());
            }
        );
    }

    void Scene::registerTransformListener(Transform* transform, ITransformListener* listener)
    {
        mTransformDependencies.emplace_back(transform, transform->getChangeVersion(), listener);
    }

    void Scene::unregisterTransformListener(Transform* transform, ITransformListener* listener)
    {
        auto it = std::find_if(
            mTransformDependencies.begin(),
            mTransformDependencies.end(),
            [transform, listener](const TransformDependency& dependency)
            {
                return dependency.transform == transform && dependency.listener == listener;
            }
        );
        assert(it != mTransformDependencies.end());
        mTransformDependencies.erase(it);
    }

    SceneProxyHandle Scene::getOrCreateSceneProxy()
    {
        if (!mProxyHandle.isValid())
        {
            mProxyHandle = Context::get().getRenderFrontend().allocateProxyHandle<ProxyType::Scene>();
            createSceneProxy(mProxyHandle);
        }
        return mProxyHandle;
    }

    void Scene::setPlayState(PlayState state)
    {
        bool wasActive = mPlayState != PlayState::Stopped;
        bool willBeActive = state != PlayState::Stopped;

        // PhysicsScene 只在会话期间存在, Stop 时整份丢弃, 场上所有 body 一起清掉, 不需要逐个 destroyBody()。
        if (!wasActive && willBeActive)
        {
            mPlayState = state;
            mPhysicsScene = Context::get().getPhysicsSystem().createScene();
            applyInputMapping();

            for (size_t i = 0; i < kTickGroupCount; i++)
                for (Component*& component : mComponentTickGroups[i])
                    component->onBeginPlay();

            mFixedAccumulator = 0.0f;

            mScriptSystem.onBeginPlay();
        }
        else
        {
            if (wasActive && !willBeActive)
            {
                mScriptSystem.onEndPlay();

                for (size_t i = 0; i < kTickGroupCount; i++)
                    for (Component*& component : mComponentTickGroups[i])
                        component->onEndPlay();

                releaseInputMapping();

                Context::get().getPhysicsSystem().destroyScene(mPhysicsScene);
                mPhysicsScene = nullptr;
            }

            mPlayState = state;
        }
    }

    void Scene::setInputMapping(InputMapping* mapping)
    {
        mInputMapping = mapping;
        if (mPlayState != PlayState::Stopped)
            applyInputMapping();
    }

    void Scene::applyInputMapping()
    {
        if (!mInputMapping)
        {
            releaseInputMapping();
            return;
        }

        Context::get().getInputSystem().getPlayerInput().setMapping(mInputMapping);
        mInputMappingApplied = true;
    }

    void Scene::releaseInputMapping()
    {
        if (!mInputMappingApplied)
            return;

        mInputMappingApplied = false;
        Context::get().getInputSystem().getPlayerInput().setMapping(nullptr);
    }

    void Scene::requestStep()
    {
        assert(mPlayState == PlayState::Paused);
        mStepRequested = true;
    }

    void Scene::endColliderOverlaps(Collider* collider)
    {
        if (!mPhysicsScene)
            return;

        dispatchOverlapEvents(mPhysicsScene->releaseOverlaps(collider->getBodyHandle()));
    }

    namespace
    {
        PhysicsQueryParams makePhysicsQueryParams(const SceneQueryParams& params)
        {
            PhysicsQueryParams result;
            result.layerMask = params.layerMask;
            result.includeTriggers = params.includeTriggers;

            for (Collider* collider : params.ignoredColliders)
            {
                if (collider && collider->getBodyHandle().isValid())
                    result.ignoredBodies.push_back(collider->getBodyHandle());
            }

            for (Entity* entity : params.ignoredEntities)
            {
                if (!entity)
                    continue;

                for (Component* const& component : entity->getAllComponents())
                {
                    if (!component->getClass()->isDerivedFrom(Collider::staticClass()))
                        continue;

                    PhysicsBodyHandle bodyHandle = static_cast<Collider*>(component)->getBodyHandle();
                    if (bodyHandle.isValid())
                        result.ignoredBodies.push_back(bodyHandle);
                }
            }
            return result;
        }
    }

    bool Scene::raycast(double3 start, double3 end, SceneRaycastHit& outHit, const SceneQueryParams& params) const
    {
        if (!mPhysicsScene)
            return false;

        PhysicsRaycastHit hit;
        if (!mPhysicsScene->raycast(start, end, makePhysicsQueryParams(params), hit))
            return false;

        Collider* collider = static_cast<Collider*>(findComponent(hit.owner));
        if (!collider)
            return false;

        outHit.collider = collider;
        outHit.position = hit.position;
        outHit.normal = hit.normal;
        outHit.distance = hit.distance;
        return true;
    }

    std::vector<Collider*> Scene::overlapSphere(double3 center, float radius, const SceneQueryParams& params) const
    {
        std::vector<Collider*> colliders;
        if (!mPhysicsScene)
            return colliders;

        for (Guid owner : mPhysicsScene->overlapSphere(center, radius, makePhysicsQueryParams(params)))
        {
            if (Collider* collider = static_cast<Collider*>(findComponent(owner)))
                colliders.push_back(collider);
        }
        return colliders;
    }

    namespace
    {
        void appendScriptTriggerEvents(Collider& self, Collider& other, bool begin, std::vector<ScriptTriggerEvent>& outEvents)
        {
            const size_t first = outEvents.size();
            for (Component* const& component : self.getEntity()->getAllComponents())
            {
                if (component->getClass()->isDerivedFrom(ScriptExecutor::staticClass()))
                    outEvents.push_back({ static_cast<ScriptExecutor*>(component), &self, &other, begin });
            }

            std::stable_sort(outEvents.begin() + first, outEvents.end(),
                [](const ScriptTriggerEvent& a, const ScriptTriggerEvent& b)
                {
                    if (a.executor->getScriptTickGroup() != b.executor->getScriptTickGroup())
                        return a.executor->getScriptTickGroup() < b.executor->getScriptTickGroup();
                    return a.executor->getExecutionOrder() < b.executor->getExecutionOrder();
                }
            );
        }
    }

    void Scene::dispatchOverlapEvents(std::span<const PhysicsOverlapEvent> events)
    {
        std::vector<ScriptTriggerEvent> scriptEvents;
        for (const PhysicsOverlapEvent& event : events)
        {
            Collider* trigger = static_cast<Collider*>(findComponent(event.trigger));
            Collider* other = static_cast<Collider*>(findComponent(event.other));
            if (!trigger || !other)
                continue;

            trigger->notifyOverlap(*other, event.begin);
            other->notifyOverlap(*trigger, event.begin);

            appendScriptTriggerEvents(*trigger, *other, event.begin, scriptEvents);
            appendScriptTriggerEvents(*other, *trigger, event.begin, scriptEvents);
        }

        mScriptSystem.onTriggerEvents(scriptEvents);
    }

    void Scene::setLumenEnabled(bool enabled)
    {
        if (mLumenEnabled == enabled)
            return;

        mLumenEnabled = enabled;

        SceneProxyHandle proxyHandle = getOrCreateSceneProxy();
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle, enabled](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(proxyHandle);
                sceneProxy->setLumenEnabled(enabled);
            }
        );

        // 通知所有已注册的监听方(比如 StaticMeshRenderer)重新检查/建立各自的 Lumen 相关
        // 状态——在 Lumen 关闭期间 onRegister() 过的实例, 当时懒加载判据没满足会直接跳过,
        // 没有别的时机能让它们补上这一步
        for (ILumenStateListener* listener : mLumenStateListeners)
            listener->onLumenEnabledChanged(enabled);
    }

    void Scene::registerLumenStateListener(ILumenStateListener* listener)
    {
        mLumenStateListeners.push_back(listener);
    }

    void Scene::unregisterLumenStateListener(ILumenStateListener* listener)
    {
        auto it = std::find(mLumenStateListeners.begin(), mLumenStateListeners.end(), listener);
        assert(it != mLumenStateListeners.end());
        mLumenStateListeners.erase(it);
    }

    void Scene::setSceneVisualizeMode(SceneVisualizeMode mode)
    {
        mSceneVisualizeMode = mode;

        SceneProxyHandle proxyHandle = getOrCreateSceneProxy();
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle, mode](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(proxyHandle);
                sceneProxy->setSceneVisualizeMode(mode);
            }
        );
    }

    void Scene::setUseMeshDistanceField(bool useMeshDistanceField)
    {
        mUseMeshDistanceField = useMeshDistanceField;

        SceneProxyHandle proxyHandle = getOrCreateSceneProxy();
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle, useMeshDistanceField](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(proxyHandle);
                sceneProxy->setUseMeshDistanceField(useMeshDistanceField);
            }
        );
    }

    void Scene::setDisableScreenTrace(bool disableScreenTrace)
    {
        mDisableScreenTrace = disableScreenTrace;

        SceneProxyHandle proxyHandle = getOrCreateSceneProxy();
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle, disableScreenTrace](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(proxyHandle);
                sceneProxy->setDisableScreenTrace(disableScreenTrace);
            }
        );
    }

    void Scene::releaseName(const Entity* entity)
    {
        auto it = mEntityByName.find(entity->getName());
        if (it != mEntityByName.end() && it->second == entity)
            mEntityByName.erase(it);
    }

    HString Scene::makeUniqueName(HString name, Entity* entity)
    {
        // 如果名字不冲突，直接返回并插入
        if (!mEntityByName.contains(name))
        {
            mEntityByName.emplace(name, entity);
            return name;
        }

        // 发生冲突, 从后缀 1 开始递增寻找可用名字
        // (Number 编码 = 后缀数字 + 1, 故后缀 1 对应 Number 2)
        HString uniqueName = name;
        uint16_t counter = 2;

        while (true)
        {
            uniqueName.setNumber(counter);
            if (!mEntityByName.contains(uniqueName))
            {
                mEntityByName.emplace(uniqueName, entity);
                break;
            }

            counter++;
        }

        return uniqueName;
    }

    void Scene::processPending()
    {
        NoGCGuard guard(GarbageCollector::get());
        // onEndPlay() 里的 handler 可能再调 destroyEntity(), 新入队的留到下一次 processPending()。
        std::vector<Entity*> destroyingEntities = std::move(mPendingDestroyEntities);
        mPendingDestroyEntities.clear();

        for (Entity*& entity : destroyingEntities)
        {
            entity->removeAllComponents();
        }

        std::vector<Component*> retiringComponents = std::move(mRetiringComponents);
        mRetiringComponents.clear();

        if (!mPendingUnregisterComponents.empty())
        {
            const size_t unregisterCount = mPendingUnregisterComponents.size();

            // 先把这一批的 onEndPlay() 全部跑完, 再统一 onUnregister(), 避免 A 的 onEndPlay()
            // 读到已经被同一批次里 B 的 onUnregister() 拆掉的状态。
            if (mPlayState != PlayState::Stopped)
            {
                for (size_t i = 0; i < unregisterCount; ++i)
                {
                    if (Component* component = mPendingUnregisterComponents[i])
                        component->onEndPlay();
                }
            }

            for (size_t i = 0; i < unregisterCount; ++i)
            {
                if (Component* component = mPendingUnregisterComponents[i])
                    executeComponentUnregister(component, false);
            }
            mPendingUnregisterComponents.erase(
                mPendingUnregisterComponents.begin(),
                mPendingUnregisterComponents.begin() + static_cast<ptrdiff_t>(unregisterCount));
        }

        if (!destroyingEntities.empty())
        {
            std::unordered_set<const Transform*> dyingTransforms;
            dyingTransforms.reserve(destroyingEntities.size());
            for (Entity* const& entity : destroyingEntities)
                dyingTransforms.insert(&entity->getTransform());

            std::erase_if(mTransformDependencies, [&dyingTransforms](const TransformDependency& dependency)
            {
                return dyingTransforms.contains(dependency.transform);
            });
        }

        std::vector<Object*> retiringObjects;
        retiringObjects.reserve(destroyingEntities.size() * 2 + retiringComponents.size());
        for (Entity* const& entity : destroyingEntities)
        {
            retiringObjects.push_back(entity);
            retiringObjects.push_back(&entity->getTransform());
        }
        for (Component* const& component : retiringComponents)
            retiringObjects.push_back(component);
        if (!retiringObjects.empty())
            Object::retireObjects(retiringObjects);
        for (Entity* const& entity : destroyingEntities)
            entity->detachFromOwner();
        for (Component* const& component : retiringComponents)
            component->detachFromOwner();
        destroyingEntities.clear();

        if (!mPendingRegisterComponents.empty())
        {
            const size_t registerCount = mPendingRegisterComponents.size();
            bool needSorts[kTickGroupCount] = { false };
            for (size_t i = 0; i < registerCount; ++i)
            {
                Component* component = mPendingRegisterComponents[i];
                if (!component)
                    continue;
                component->doRegister();
                component->getEntity()->markChanged();
                mComponentByGuid.emplace(component->getGuid(), component);

                size_t tickGroupIndex = static_cast<size_t>(component->getTickGroup());
                mComponentTickGroups[tickGroupIndex].emplace_back(component);
                needSorts[tickGroupIndex] = true;
            }

            for (size_t i = 0; i < kTickGroupCount; i++)
            {
                if (!needSorts[i])
                    continue;
                std::sort(mComponentTickGroups[i].begin(), mComponentTickGroups[i].end(), compareComponentByClass);
            }

            // 这一批 onRegister() 全部跑完之后再统一 onBeginPlay(), 避免 A 的 onBeginPlay()
            // 读到同一批次里还没 onRegister() 的 B 的半成品状态(比如同一帧生成的两个 Entity
            // 互相引用)。
            if (mPlayState != PlayState::Stopped)
            {
                for (size_t i = 0; i < registerCount; ++i)
                {
                    if (Component* component = mPendingRegisterComponents[i])
                    {
                        if (component->getState() == Component::State::Registered)
                            component->onBeginPlay();
                    }
                }
            }

            mPendingRegisterComponents.erase(
                mPendingRegisterComponents.begin(),
                mPendingRegisterComponents.begin() + static_cast<ptrdiff_t>(registerCount));
        }

    }

    void Scene::flushPendingDestroy()
    {
        while (!mPendingDestroyEntities.empty() || !mPendingUnregisterComponents.empty() ||
            !mRetiringComponents.empty() || !mPendingRegisterComponents.empty())
            processPending();
    }

    void Scene::createSceneProxy(SceneProxyHandle handle)
    {
        Context::get().getRenderFrontend().enqueueLambda(
            [handle](FrameContext& context)
            {
                auto& rendererContext = Context::get().getRendererContext();
                context.getProxyManager().createProxy(handle, handle.getIndex(), rendererContext.getIndicesBuffer().getBuffer());
            }
        );
    }

    void Scene::destroySceneProxy(SceneProxyHandle handle)
    {
        assert(handle.isValid());

        Context::get().getRenderFrontend().enqueueLambda(
            [handle](FrameContext& context)
            {
                context.getProxyManager().destroyProxy(handle);
            }
        );
    }

    template <> Type* Reflection::createType<Scene::Folder>()
    {
        auto s = new TStructure<Scene::Folder>("Scene.Folder");
        s->addProperty("Name", &Scene::Folder::name);
        s->addProperty("Child Folders", &Scene::Folder::childFolders);
        s->addProperty("Entities", &Scene::Folder::entities, CopyPolicy::Shallow, PropertyFlags::Non_Owning);
        return s;
    }

    template <> Type* Reflection::createType<Scene>()
    {
        auto c = new TClass<Scene, Object, AllocateFrequency::Low>("Scene");
        c->addProperty("Entities", &Scene::mEntities)->addAttribute(attr::Hidden{});
        c->addProperty("Folders", &Scene::mFolders)->addAttribute(attr::Hidden{});
        c->addProperty("Root Folders", &Scene::mRootFolders)->addAttribute(attr::Hidden{});
        c->addProperty("Input Mapping", &Scene::mInputMapping)->addAttribute(attr::AssetPicker{})->setCustomSetter(&Scene::setInputMapping);
        return c;
    }
}
