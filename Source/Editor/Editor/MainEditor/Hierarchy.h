#pragma once
#include "../EditorWindow.h"
#include "../SceneSelection.h"
#include "SceneEditActions.h"

#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace hyp
{
    class PrefabInstance;
}

namespace hyp::ed
{
    class UndoStack;
    class ShortcutTable;
    struct EntityClipboard;

    class Hierarchy : public EditorWindow
    {
    public:
        Hierarchy(Scene* scene, SceneSelection& selection, UndoStack& undoStack, ShortcutTable& shortcuts, const EntityClipboard& clipboard, std::string windowId = "Hierarchy", Guid rootEntityId = Guid());

        ~Hierarchy();

        void setScene(Scene* scene) noexcept { mScene = scene; }
        void setRootEntityId(Guid entityId) noexcept;
        bool allowsFolders() const noexcept { return !mRootEntityId.isValid(); }

        void onDraw() override;

        void scrollToEntity(Guid entityId);
        void beginRenameSelected();

        void setFocusCallback(std::function<void(Guid)> callback) noexcept
        {
            mFocusCallback = std::move(callback);
        }

        // Hierarchy 自己没有独立的编辑历史——跟 Inspector/SceneView 编辑的是同一份场景,
        // 焦点停在这里时 Ctrl+Z/Ctrl+Y 也应该操作同一份共享 UndoStack。
        UndoStack* getUndoStack() noexcept override
        {
            return &mUndoStack;
        }

    private:
        // entityId 有效表示 Entity 行, 否则 folderName 非空表示 Folder 行。
        struct Row
        {
            Guid entityId;
            HString folderName;
        };

        // 实体被拖到某个位置: newParentId 无效表示成为根; 成为根时 folderName 是要放进的 Folder
        // (空 = 未归档)。index 是在目标容器(新父节点的子列表 / Folder 的成员列表 / 未归档根序列)
        // 里的位置, 取放下之前那一刻的列表状态, 被拖的实体自己还没摘出去; 追加到末尾用
        // kAppendIndex。
        using DropRequest = EntityMoveTarget;
        using FolderDropRequest = FolderMoveTarget;

        // 画树过程中收集的、要留到整棵树画完之后统一执行的操作——递归画树的过程中途改动
        // Scene 的 mEntities/mFolders 会让还没画完的那部分迭代失效, 跟 Inspector 删组件同样的
        // 道理。存 Guid/名字而不是指针: 执行时按 Guid/名字现查, 同一批里重复/已被前面一条连带
        // 删掉的条目会查不到而自动跳过, 不会拿着悬空指针重复处理。
        struct PendingRename { Row row; std::string newName; };

        struct FrameActions
        {
            std::vector<const char*> shortcutInvocations;
            std::optional<DropRequest> entityDrop;
            std::optional<FolderDropRequest> folderDrop;
            std::optional<HString> folderToCreateUnder; // 有值就新建一个 Folder, 值是父 Folder 名(空 = 根)
            std::optional<Guid> entityToFocus;
            std::vector<Guid> scrollEntityAncestors;
            std::vector<HString> scrollFolderAncestors;
            std::optional<PendingRename> pendingRenameCommit;
            bool renameFocusMoved = false;
            float rowHeight = 0.0f;
            float iconSlotWidth = 0.0f;
        };

        // 画一个 Folder 行, 然后递归画它的子 Folder 和成员 Entity
        void drawEntityNode(Entity* entity, FrameActions& actions, PrefabInstance* enclosingPrefabInstance);
        void drawFolderNode(Scene& scene, HString folderName, FrameActions& actions);
        void beginRowRename(Row row, std::string_view currentName);
        void drawRenameInput(FrameActions& actions);
        void drawDragSource(const Row& row, std::string_view name);
        void drawVisibilityButton(Scene& scene, Entity* entity, HString folderName, bool visible);
        void drawEditMenuItems(FrameActions& actions);
        void commitPendingRename(Scene& scene, FrameActions& actions);
        Entity* prepareScroll(Scene& scene, FrameActions& actions);
        bool isInRootSubtree(const Entity* entity) const;
        bool invokeScopedShortcut(Scene& scene, std::string_view name);

        // 被拖的实体里没有任何一个是 newParent 自己或它的祖先(否则会形成环), 并且满足
        // Mobility 规则: 拖的里面有 Static 时不能挂到 Dynamic 的父节点下。空父节点(根)总是允许。
        bool canDropUnder(const Entity* newParent) const;

        // 被拖的 Folder 里至少有一个能挂到 newParentName 下, 空(根)总是允许。
        bool canDropFoldersUnder(const Scene& scene, HString newParentName) const;

        // Entity 和 Folder 在同一对 undo/redo 闭包里处理, 一次拖放只占一条 undo 记录。
        void moveWithUndo(
            Scene& scene,
            std::span<const Guid> entityIds, const std::optional<DropRequest>& entityDrop,
            std::span<const HString> folderNames, const std::optional<FolderDropRequest>& folderDrop
        );


        // 被拖的行在选中集合里就拖整个选中集合, 否则只拖这一行; 随被拖 Folder 一起走的内容不再单独算。
        void beginRowDrag(const Row& draggedRow);

        // 被点击的行在选中集合里就作用于整个选中集合, 否则只作用于这一行; Folder 展开成它的全部递归成员。
        std::vector<Guid> gatherVisibilityTargets(const Scene& scene, Entity* clickedEntity, HString clickedFolder) const;

        // 新建一个空 Entity(根节点, 初始位置 (0, 0, 0)), 用序列化快照记录 undo/redo 以保证 redo 出来的还是同一个 Guid。
        void createEntityWithUndo(Scene& scene);


        void applySelectionRequests(
            ImGuiMultiSelectIO* multiSelect,
            std::span<const Row> visibleRows
        );

        // 选中集合里 Entity 和 Folder 加起来的数量
        size_t getSelectedItemCount() const;

    private:
        Scene* mScene = nullptr;
        Guid mRootEntityId;
        std::optional<Row> mScrollToRow;
        std::optional<Row> mRenamingRow;
        std::string mRenameBuffer;
        bool mRenameFocusPending = false;
        SceneSelection& mSelection;
        UndoStack& mUndoStack;
        ShortcutTable& mShortcuts;
        const EntityClipboard& mClipboard;
        std::function<void(Guid)> mFocusCallback;
        std::vector<Row> mVisibleRows;

        // 当前拖拽的 Entity / Folder 集合, payload 本身不携带数据(见 beginRowDrag)。
        std::vector<Guid> mDraggedEntityIds;
        std::vector<HString> mDraggedFolderNames;
        bool mDraggedContainsStatic = false;

    };
}
