#pragma once
#include <Core/Common/Guid.h>
#include <Core/Common/HString.h>
#include <Core/Object/GarbageCollector.h>
#include <Engine/Framework/Entity.h>

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace hyp
{
    class Scene;
    class PrefabInstance;
    class Prefab;
}

namespace hyp::ed
{
    class SceneSelection;
    class UndoStack;

    inline constexpr const char* kShortcutDelete = "Delete";
    inline constexpr const char* kShortcutCopy = "Copy";
    inline constexpr const char* kShortcutPaste = "Paste";

    // entities 平铺存放每个被复制的 Entity(含全部子孙), 子孙只靠 Transform 的裸指针挂在父节点上,
    // 不在这里持有就会被释放。
    struct EntityClipboard
    {
        struct EntityRoot
        {
            explicit EntityRoot(Entity* value) : entity(value), root(GarbageCollector::get(), value) {}
            Entity* entity = nullptr;
            GCScopeRoot root;
        };

        struct Root
        {
            Entity* entity = nullptr;
            Guid parentId;
            HString folderName;
        };

        struct FolderNode
        {
            HString name;
            std::vector<FolderNode> children;
        };

        struct FolderRoot
        {
            FolderNode node;
            HString parentName;
        };

        std::vector<Entity*> entities;
        std::vector<std::shared_ptr<EntityRoot>> entityRoots;
        std::vector<Root> roots;
        // 复制时最后选中的实体所属的根, 粘贴后它的副本最后一个被选中, Gizmo 才会停在对应的物体上。
        size_t lastSelectedRoot = 0;
        std::vector<FolderRoot> folders;

        bool empty() const noexcept
        {
            return entities.empty() && folders.empty();
        }
    };

    struct EntityMoveTarget { Guid newParentId; HString folderName; size_t index; };
    struct FolderMoveTarget { HString newParentName; size_t index; };
    void createSceneEntityWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack, Entity* parent);
    Entity* instantiatePrefabWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack,
        Prefab& prefab, const double3& worldPosition);
    void moveWithUndo(Scene& scene, UndoStack& undoStack, std::span<const Guid> entityIds,
        const std::optional<EntityMoveTarget>& entityDrop, std::span<const HString> folderNames,
        const std::optional<FolderMoveTarget>& folderDrop);
    HString createFolderWithUndo(Scene& scene, UndoStack& undoStack, HString parentName);
    HString renameEntityWithUndo(Scene& scene, UndoStack& undoStack, Guid entityId, const std::string& newName);
    HString renameFolderWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack, HString oldName, const std::string& newName);
    void addToPrefabWithUndo(Scene& scene, PrefabInstance& instance, std::span<Entity* const> selected, UndoStack& undoStack);
    void removeFromPrefabWithUndo(Scene& scene, PrefabInstance& instance, std::span<Entity* const> selected, UndoStack& undoStack);

    Scene* findScene(Guid sceneGuid);

    void appendFolderEntityIds(const Scene& scene, HString folderName, std::vector<Guid>& out);

    void deleteWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack, std::span<const Guid> entityIds, std::span<const HString> folderNames = {});

    void deleteSelectionWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack);

    void setVisibleInEditor(Scene& scene, UndoStack& undoStack, std::span<const Guid> rootIds, bool visible);

    void hideSelectionInEditor(Scene& scene, const SceneSelection& selection, UndoStack& undoStack);

    void showAllInEditor(Scene& scene, UndoStack& undoStack);

    // 选中集合里什么都没有时保留原剪贴板不动
    void copySelection(const Scene& scene, const SceneSelection& selection, EntityClipboard& clipboard);

    void pasteWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack, const EntityClipboard& clipboard, const char* undoName, Entity* defaultParent = nullptr);

    void duplicateSelectionWithUndo(Scene& scene, SceneSelection& selection, UndoStack& undoStack, Entity* defaultParent = nullptr);

    void recordObjectEditWithUndo(
        Object& target,
        std::string_view undoName,
        std::span<const HString> propertyNames,
        UndoStack& undoStack,
        const std::function<void()>& editAction);

    void recordObjectEditWithUndo(
        Object& target,
        std::string_view undoName,
        HString propertyName,
        UndoStack& undoStack,
        const std::function<void()>& editAction);
}
