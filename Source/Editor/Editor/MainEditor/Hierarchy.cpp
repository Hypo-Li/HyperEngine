#include "Hierarchy.h"
#include "SceneEditActions.h"
#include "../ShortcutTable.h"
#include "../UndoStack.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Core/Serialization/BinaryLoader.h>
#include <Core/Serialization/BinarySaver.h>
#include <Core/Serialization/SerializeContext.h>
#include <Core/Serialization/Serializer.h>
#include <Engine/Component/Camera/Camera.h>
#include <Engine/Component/Collider/Collider.h>
#include <Engine/Component/Environment/Atmosphere.h>
#include <Engine/Component/Environment/SkyBackground.h>
#include <Engine/Component/Joint/Joint.h>
#include <Engine/Component/Light/DirectionalLight.h>
#include <Engine/Component/Light/PointLight.h>
#include <Engine/Component/Light/SkyLight.h>
#include <Engine/Component/Light/SpotLight.h>
#include <Engine/Component/Prefab/PrefabInstance.h>
#include <Engine/Component/Renderer/DecalRenderer.h>
#include <Engine/Component/Renderer/GSplatRenderer.h>
#include <Engine/Component/Renderer/SkeletalMeshRenderer.h>
#include <Engine/Component/Renderer/SplineMeshRenderer.h>
#include <Engine/Component/Renderer/SpriteRenderer.h>
#include <Engine/Component/Renderer/StaticMeshRenderer.h>
#include <Engine/Component/Renderer/TextRenderer.h>
#include <Engine/Component/Renderer/GlobeRenderer.h>
#include <Engine/Component/Spline/Spline.h>
#include <Engine/Context.h>
#include <Engine/Framework/Scene.h>

#include <HypImGui/IconsMaterialSymbols.h>
#include <HypImGui/ImGuiFrontend.h>
#include <HypImGui/ImGuiWidgets.h>

#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <unordered_set>

namespace hyp::ed
{
    namespace
    {
        enum class DropZone { Before, Onto, After };
        struct AfterEdgeLevel { bool firstChild; int levelsUp; };
        constexpr float kDropEdgeFraction = 0.25f;

        DropZone classifyDropZone(const ImVec2& nodeMin, const ImVec2& nodeMax)
        {
            const float edgeHeight = (nodeMax.y - nodeMin.y) * kDropEdgeFraction;
            const float mouseY = ImGui::GetMousePos().y;
            if (mouseY < nodeMin.y + edgeHeight)
                return DropZone::Before;
            if (mouseY > nodeMax.y - edgeHeight)
                return DropZone::After;
            return DropZone::Onto;
        }

        AfterEdgeLevel classifyAfterEdge(float contentX, bool canBeFirstChild, int maxLevelsUp)
        {
            const float offsetInLevels = (ImGui::GetMousePos().x - contentX) / ImGui::GetStyle().IndentSpacing;
            if (canBeFirstChild && offsetInLevels >= 0.5f)
                return { true, 0 };
            const int levelsUp = static_cast<int>(std::round(-offsetInLevels));
            return { false, std::clamp(levelsUp, 0, maxLevelsUp) };
        }

        constexpr float kDropIndicatorThicknessBase = 2.0f;
        void drawDropIndicator(const ImVec2& min, const ImVec2& max, bool asRect)
        {
            ImDrawList* drawList = ImGui::GetForegroundDrawList();
            const ImVec2 windowMin = ImGui::GetWindowPos();
            const ImVec2 windowMax = ImVec2(windowMin.x + ImGui::GetWindowSize().x, windowMin.y + ImGui::GetWindowSize().y);
            const ImU32 dropIndicatorColor = ImGui::GetColorU32(ImGuiCol_DragDropTarget);
            const float thickness = kDropIndicatorThicknessBase * ImGuiFrontend::getDpiScale();
            drawList->PushClipRect(windowMin, windowMax, true);
            if (asRect)
                drawList->AddRect(min, max, dropIndicatorColor, 0.0f, 0, thickness);
            else
                drawList->AddLine(min, max, dropIndicatorColor, thickness);
            drawList->PopClipRect();
        }

        constexpr ImVec4 kPrefabTintColor = ImVec4(0.4f, 0.7f, 1.0f, 1.0f);
        bool isLastChildEntity(Entity* entity)
        {
            Entity* parent = entity->getParent();
            return parent && parent->getChild(parent->getChildCount() - 1) == entity;
        }

        const char* getEntityTypeIcon(const Entity* entity)
        {
            struct Entry
            {
                Class* clazz;
                const char* icon;
                int priority;
            };
            static const std::vector<Entry> entries = {
                { Camera::staticClass(), ICON_MS_VIDEOCAM, 100 },
                { GlobeRenderer::staticClass(), ICON_MS_GLOBE, 100 },
                { DirectionalLight::staticClass(), ICON_MS_SUNNY, 90 },
                { PointLight::staticClass(), ICON_MS_LIGHTBULB, 90 },
                { SpotLight::staticClass(), ICON_MS_FLASHLIGHT_ON, 90 },
                { SkyLight::staticClass(), ICON_MS_WB_TWILIGHT, 90 },
                { StaticMeshRenderer::staticClass(), ICON_MS_DEPLOYED_CODE, 80 },
                { SkeletalMeshRenderer::staticClass(), ICON_MS_SKULL, 80 },
                { SplineMeshRenderer::staticClass(), ICON_MS_ROUTE, 80 },
                { GSplatRenderer::staticClass(), ICON_MS_SCATTER_PLOT, 80 },
                { SpriteRenderer::staticClass(), ICON_MS_IMAGE, 80 },
                { TextRenderer::staticClass(), ICON_MS_TEXT_FIELDS, 80 },
                { DecalRenderer::staticClass(), ICON_MS_STICKER, 75 },
                { Atmosphere::staticClass(), ICON_MS_SUNNY_SNOWING, 70 },
                { SkyBackground::staticClass(), ICON_MS_VRPANO, 60 },
                { Spline::staticClass(), ICON_MS_POLYLINE, 50 },
                { Collider::staticClass(), ICON_MS_CATEGORY, 40 },
                { Joint::staticClass(), ICON_MS_LINK, 30 },
            };

            const char* bestIcon = nullptr;
            int bestPriority = -1;
            for (Component* const& component : entity->getAllComponents())
            {
                const Class* componentClass = component->getClass();
                for (const Entry& entry : entries)
                {
                    if (entry.priority > bestPriority && componentClass->isDerivedFrom(entry.clazz))
                    {
                        bestIcon = entry.icon;
                        bestPriority = entry.priority;
                    }
                }
            }
            return bestIcon ? bestIcon : ICON_MS_CIRCLE;
        }


        // drag/drop payload 只当类型标记用, 不传真正的数据(见 Hierarchy::beginRowDrag), 所以传
        // nullptr/0 字节就够。
        constexpr const char* kRowsDragDropType = "HIERARCHY_ROWS";

        constexpr size_t kAppendIndex = std::numeric_limits<size_t>::max();

        // 一行里上下各占这个比例的高度算"插到它之前/之后", 中间剩下的部分算"挂成它的子节点"。
        // Folder 先列子 Folder 再列成员 Entity, 所以只有没有成员时最后一个子 Folder 才是父级的最后一行
        bool isLastRowInParentFolder(const Scene& scene, HString folderName)
        {
            const Scene::Folder* parent = scene.findFolder(scene.getParentFolder(folderName));
            return parent && parent->entities.empty() && parent->childFolders.back() == folderName;
        }


    }

    Hierarchy::Hierarchy(Scene* scene, SceneSelection& selection, UndoStack& undoStack, ShortcutTable& shortcuts, const EntityClipboard& clipboard, std::string windowId, Guid rootEntityId) :
        EditorWindow("Hierarchy", std::move(windowId)),
        mScene(scene),
        mRootEntityId(rootEntityId),
        mSelection(selection),
        mUndoStack(undoStack),
        mShortcuts(shortcuts),
        mClipboard(clipboard)
    {
        setIcon(ICON_MS_ACCOUNT_TREE);
        setWindowPadding(ImVec2(0.0f, 0.0f));
    }

    Hierarchy::~Hierarchy()
    {
    }

    void Hierarchy::setRootEntityId(Guid entityId) noexcept
    {
        if (mRootEntityId == entityId)
            return;
        mRootEntityId = entityId;
        mVisibleRows.clear();
        mScrollToRow.reset();
        mRenamingRow.reset();
        mDraggedEntityIds.clear();
        mDraggedFolderNames.clear();
        mDraggedContainsStatic = false;
    }

    void Hierarchy::scrollToEntity(Guid entityId)
    {
        if (isOpen())
        {
            if (entityId.isValid())
                mScrollToRow = Row{ entityId, HString() };
            else
                mScrollToRow.reset();
        }
    }

    void Hierarchy::beginRenameSelected()
    {
        if (!isOpen() || mRenamingRow.has_value() || getSelectedItemCount() != 1)
            return;

        if (Entity* entity = mSelection.getSingleSelectedEntity())
        {
            if (!allowsFolders() && !isInRootSubtree(entity))
                return;
            scrollToEntity(entity->getGuid());
            beginRowRename(Row{ entity->getGuid(), HString() }, entity->getName().toStringView());
        }
        else
        {
            if (!allowsFolders() || mSelection.getSelectedFolders().empty())
                return;
            HString folderName = mSelection.getSelectedFolders().front();
            mScrollToRow = Row{ Guid(), folderName };
            beginRowRename(*mScrollToRow, folderName.toStringView());
        }
        if (!isFocused())
            requestFocus();
    }

    void Hierarchy::onDraw()
    {
        Scene* scene = mScene;
        if (!scene)
        {
            mVisibleRows.clear();
            ImGui::TextDisabled("No Scene");
            return;
        }

        if (allowsFolders())
            mShortcuts.update();
        else
            mShortcuts.update([this, scene](std::string_view name) { return invokeScopedShortcut(*scene, name); });

        FrameActions actions;
        HString folderName = mScrollToRow ? mScrollToRow->folderName : HString();
        const bool scrollingToEntity = mScrollToRow && mScrollToRow->entityId.isValid();
        Entity* scrollRoot = prepareScroll(*scene, actions);
        if (scrollRoot)
            folderName = scene->getFolderOfEntity(scrollRoot);
        else if (!scrollingToEntity && !folderName.empty())
        {
            if (!scene->findFolder(folderName) || !mSelection.isFolderSelected(folderName))
            {
                mScrollToRow.reset();
                folderName = HString();
            }
            else
                folderName = scene->getParentFolder(folderName);
        }
        for (; !folderName.empty(); folderName = scene->getParentFolder(folderName))
            actions.scrollFolderAncestors.push_back(folderName);

        // The navigation focus request takes effect on the next frame.
        ImGuiStorage* windowStorage = ImGui::GetStateStorage();
        const ImGuiID renameFocusId = ImGui::GetID("##HierarchyRenameFocusMoved");

        constexpr ImGuiTableFlags tableFlags =
            ImGuiTableFlags_BordersInnerH |
            ImGuiTableFlags_RowBg |
            ImGuiTableFlags_ScrollY |
            ImGuiTableFlags_SizingStretchProp |
            ImGuiTableFlags_NoSavedSettings;
        // 行间不留单元格内边距: 间隙不属于任何一行, 拖放落进去既没有目标也画不出指示线;
        // 原来的内边距折进行高, 行距不变。
        const float cellPaddingY = ImGui::GetStyle().CellPadding.y;
        actions.rowHeight = kTreeRowHeightBase * ImGuiFrontend::getDpiScale() + 2.0f * cellPaddingY;
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ImGui::GetStyle().CellPadding.x, 0.0f));

        // 让 table 撑满窗口剩余高度(而不是按内容高度收缩), 视觉上跟其它列表类窗口一致——
        // 空白处点击能不能清空选中, 实际取决于下面 selectionFlags 用的是 ScopeWindow 还是
        // ScopeRect, 跟这里的尺寸无关, 见那边的注释。
        if (!ImGui::BeginTable("EntityHierarchy", 2, tableFlags, ImGui::GetContentRegionAvail()))
        {
            ImGui::PopStyleVar();
            return;
        }

        ImGui::TableSetupColumn("Entity", ImGuiTableColumnFlags_WidthStretch);
        // 状态列并排两个图标槽: 左边 Prefab 标记, 右边可见性按钮
        actions.iconSlotWidth = ImGui::CalcTextSize(ICON_MS_VISIBILITY).x;
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 2.0f * actions.iconSlotWidth + 2.0f * ImGui::GetStyle().CellPadding.x);

        // 不要 ScopeRect: 看了 imgui_widgets.cpp::EndMultiSelect() 的实现, ClearOnClickVoid
        // 判断"点在空白处"时, 默认(ScopeWindow)是整个窗口范围, 但只要挂了 ScopeRect,
        // 判定范围就会被收窄成"紧贴所有已绘制行的最小包围盒", 最后一行下面的空白反而被排除在
        // "空白"之外, 点了没反应。ScopeRect 是给"同一个窗口里调了多次 BeginMultiSelect"的场景
        // 用来隔开各自空白判定范围的, 这里只调了一次, 用不上。
        ImGuiMultiSelectFlags selectionFlags =
            ImGuiMultiSelectFlags_ClearOnEscape |
            ImGuiMultiSelectFlags_ClearOnClickVoid;
        // SetKeyboardFocusHere 的导航请求在下一帧生效, 这一帧不能把它当作离开选择区域。
        if (windowStorage->GetBool(renameFocusId))
            selectionFlags |= ImGuiMultiSelectFlags_NoAutoClear;
        windowStorage->SetBool(renameFocusId, false);
        ImGuiMultiSelectIO* multiSelect = ImGui::BeginMultiSelect(
            selectionFlags,
            static_cast<int>(getSelectedItemCount()),
            -1
        );
        applySelectionRequests(multiSelect, mVisibleRows);

        mVisibleRows.clear();
        const Guid frameRootEntityId = mRootEntityId;
        // 先画根 Folder(带着各自的子 Folder 和成员), 再画未归档的根 Entity
        ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, kTreeIndentSpacingBase * ImGuiFrontend::getDpiScale());
        if (allowsFolders())
        {
            for (HString folderName : scene->getRootFolders())
                drawFolderNode(*scene, folderName, actions);
            for (Entity* const& entity : scene->getEntities())
                if (!entity->getParent() && scene->getFolderOfEntity(entity).empty())
                    drawEntityNode(entity, actions, nullptr);
        }
        else if (Entity* root = scene->findEntity(mRootEntityId))
        {
            drawEntityNode(root, actions, nullptr);
        }
        ImGui::PopStyleVar();
        windowStorage->SetBool(renameFocusId, actions.renameFocusMoved);

        // 树画完之后, 剩余空白区域整体接收 drop——拖到这里表示"变成最后一个根节点",
        // 不受下面 Mobility 规则限制(Static 对象总是能变成根节点)。table 是按
        // ImGui::GetContentRegionAvail() 固定尺寸建的(见上面 BeginTable 调用), 这里
        // GetContentRegionAvail().y 就是从当前行到 table 底部还剩多少——用它铺满剩余高度,
        // 不要只给一条固定高度的窄条(树很短时下面会露出一截跟这条窄条不搭的空白, 很难看);
        // 树本身已经比 table 还高、没有剩余空间的话, 退化成一行最小高度, 保证拖过去时还有
        // 地方接 drop。
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        float remainingHeight = std::max(ImGui::GetContentRegionAvail().y, ImGui::GetTextLineHeightWithSpacing());
        ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, remainingHeight));
        if (ImGui::BeginDragDropTarget())
        {
            if (ImGui::AcceptDragDropPayload(kRowsDragDropType))
            {
                if (!mDraggedEntityIds.empty() && (allowsFolders() || canDropUnder(scene->findEntity(mRootEntityId))))
                    actions.entityDrop = DropRequest{ mRootEntityId, HString(), kAppendIndex };
                if (allowsFolders() && !mDraggedFolderNames.empty())
                    actions.folderDrop = FolderDropRequest{ HString(), kAppendIndex };
            }
            ImGui::EndDragDropTarget();
        }

        // 挂在这个 Dummy(代表空白区域)上, 跟每一行 Entity 自己的 BeginPopupContextItem()
        // 是同一种做法——右键空白处新建 Entity 或 Folder。
        if (ImGui::BeginPopupContextItem("##HierarchyEmptyContext"))
        {
            if (ImGui::MenuItem("Create Entity"))
                createEntityWithUndo(*scene);
            if (allowsFolders() && ImGui::MenuItem("Create Folder"))
                actions.folderToCreateUnder = HString();
            if (ImGui::MenuItem("Paste", mShortcuts.getLabel(kShortcutPaste), false, !mClipboard.empty()))
                actions.shortcutInvocations.push_back(kShortcutPaste);
            ImGui::EndPopup();
        }

        multiSelect = ImGui::EndMultiSelect();
        applySelectionRequests(multiSelect, mVisibleRows);
        ImGui::EndTable();
        ImGui::PopStyleVar();

        // 菜单触发的快捷键动作会改动 Scene, 必须延迟到整棵树画完之后执行。
        for (const char* shortcutName : actions.shortcutInvocations)
            if (allowsFolders() || !invokeScopedShortcut(*scene, shortcutName))
                mShortcuts.invoke(shortcutName);

        if (actions.entityDrop || actions.folderDrop)
            moveWithUndo(*scene, mDraggedEntityIds, actions.entityDrop, mDraggedFolderNames, actions.folderDrop);

        if (actions.folderToCreateUnder)
        {
            HString name = hyp::ed::createFolderWithUndo(*scene, mUndoStack, *actions.folderToCreateUnder);
            if (!name.empty())
                beginRowRename(Row{ Guid(), name }, name.toStringView());
        }

        if (actions.entityToFocus && mFocusCallback)
            mFocusCallback(*actions.entityToFocus);

        if (mRootEntityId == frameRootEntityId)
            commitPendingRename(*scene, actions);
    }

    bool Hierarchy::isInRootSubtree(const Entity* entity) const
    {
        if (!entity || entity->getScene() != mScene)
            return false;
        if (allowsFolders())
            return true;
        for (const Entity* current = entity; current; current = current->getParent())
            if (current->getGuid() == mRootEntityId)
                return true;
        return false;
    }

    bool Hierarchy::invokeScopedShortcut(Scene& scene, std::string_view name)
    {
        if (name != kShortcutDelete && name != kShortcutPaste)
            return false;
        if (scene.getPlayState() != PlayState::Stopped)
            return true;
        Entity* root = scene.findEntity(mRootEntityId);
        if (!root)
            return true;
        if (name == kShortcutDelete)
        {
            if (mSelection.isSelected(mRootEntityId))
                return true;
            std::vector<Guid> ids;
            for (Guid id : mSelection.getSelectedEntityIds())
                if (isInRootSubtree(scene.findEntity(id)))
                    ids.push_back(id);
            deleteWithUndo(scene, mSelection, mUndoStack, ids);
        }
        else
        {
            EntityClipboard clipboard = mClipboard;
            clipboard.folders.clear();
            for (auto& entry : clipboard.roots)
            {
                entry.parentId = mRootEntityId;
                entry.folderName = HString();
            }
            pasteWithUndo(scene, mSelection, mUndoStack, clipboard, "Paste", root);
        }
        return true;
    }

    void Hierarchy::createEntityWithUndo(Scene& scene)
    {
        Entity* root = mRootEntityId.isValid() ? scene.findEntity(mRootEntityId) : nullptr;
        if (mRootEntityId.isValid() && !root)
            return;
        createSceneEntityWithUndo(scene, mSelection, mUndoStack, root);
    }

    void Hierarchy::moveWithUndo(
        Scene& scene,
        std::span<const Guid> entityIds, const std::optional<DropRequest>& entityDrop,
        std::span<const HString> folderNames, const std::optional<FolderDropRequest>& folderDrop
    )
    {
        if (!allowsFolders())
        {
            Entity* parent = entityDrop ? scene.findEntity(entityDrop->newParentId) : nullptr;
            if (!folderNames.empty() || folderDrop || !parent || !isInRootSubtree(parent))
                return;
            for (Guid id : entityIds)
                if (id == mRootEntityId || !isInRootSubtree(scene.findEntity(id)))
                    return;
        }
        std::vector<Guid> sortedEntities;
        std::vector<HString> sortedFolders;

        auto rowOrder = [this](auto matches)
        {
            return static_cast<size_t>(std::find_if(mVisibleRows.begin(), mVisibleRows.end(), matches) - mVisibleRows.begin());
        };

        if (entityDrop)
        {
            // 多选里如果某个 entity 的祖先也在这批被拖的集合里, 就把它跳过——祖先重新挂到新父节点
            // 时会带着它一起过去, 不跳过的话会把它从祖先底下拽出来直接挂到新父节点, 打散子树结构
            // (比如同时选中一个 Entity 和它的子节点一起拖, 子节点不应该被拽出来跟父节点平级)。
            std::vector<Guid> topLevelIds;
            topLevelIds.reserve(entityIds.size());
            for (Guid entityId : entityIds)
            {
                Entity* entity = scene.findEntity(entityId);
                if (!entity)
                    continue;

                bool hasSelectedAncestor = false;
                for (Entity* ancestor = entity->getParent(); ancestor; ancestor = ancestor->getParent())
                {
                    if (std::find(entityIds.begin(), entityIds.end(), ancestor->getGuid()) != entityIds.end())
                    {
                        hasSelectedAncestor = true;
                        break;
                    }
                }
                if (!hasSelectedAncestor)
                    topLevelIds.push_back(entityId);
            }

            // 按画面上的先后顺序整块插入, 不按选中集合里的点击顺序; 不在画面上的排最后
            std::stable_sort(topLevelIds.begin(), topLevelIds.end(),
                [&](Guid lhs, Guid rhs)
                {
                    return rowOrder([lhs](const Row& row) { return row.entityId == lhs; }) <
                        rowOrder([rhs](const Row& row) { return row.entityId == rhs; });
                });

            sortedEntities = std::move(topLevelIds);
        }

        if (folderDrop)
        {
            std::vector<HString> topLevelNames;
            topLevelNames.reserve(folderNames.size());
            for (HString name : folderNames)
            {
                if (!scene.findFolder(name))
                    continue;

                bool hasDraggedAncestor = false;
                for (HString ancestor = scene.getParentFolder(name); !ancestor.empty(); ancestor = scene.getParentFolder(ancestor))
                {
                    if (std::find(folderNames.begin(), folderNames.end(), ancestor) != folderNames.end())
                    {
                        hasDraggedAncestor = true;
                        break;
                    }
                }
                if (!hasDraggedAncestor)
                    topLevelNames.push_back(name);
            }

            std::stable_sort(topLevelNames.begin(), topLevelNames.end(),
                [&](HString lhs, HString rhs)
                {
                    return rowOrder([lhs](const Row& row) { return row.folderName == lhs; }) <
                        rowOrder([rhs](const Row& row) { return row.folderName == rhs; });
                });

            sortedFolders = std::move(topLevelNames);
        }

        hyp::ed::moveWithUndo(scene, mUndoStack, sortedEntities, entityDrop, sortedFolders, folderDrop);
    }

    void Hierarchy::beginRowDrag(const Row& draggedRow)
    {
        // 每一帧 BeginDragDropSource() 为真时都会重新算一遍(不是只在拖拽开始那一帧算一次)——
        // 拖拽期间鼠标一直按着, 选中集合实际不会变, 重新算一遍的开销可以忽略, 换来的是不用
        // 单独维护"拖拽是否刚开始"这个状态机。
        Scene* scene = mScene;
        std::vector<Guid> entityIds;
        std::vector<HString> folderNames;
        const bool draggedIsSelected = draggedRow.entityId.isValid()
            ? mSelection.isSelected(draggedRow.entityId)
            : mSelection.isFolderSelected(draggedRow.folderName);
        if (draggedIsSelected)
        {
            const auto& selectedEntities = mSelection.getSelectedEntityIds();
            entityIds.assign(selectedEntities.begin(), selectedEntities.end());
            if (allowsFolders())
            {
                std::span<const HString> selectedFolders = mSelection.getSelectedFolders();
                folderNames.assign(selectedFolders.begin(), selectedFolders.end());
            }
        }
        else if (draggedRow.entityId.isValid())
        {
            entityIds.push_back(draggedRow.entityId);
        }
        else
        {
            folderNames.push_back(draggedRow.folderName);
        }

        auto isInsideDraggedFolder = [&](HString folderName)
        {
            for (HString current = folderName; !current.empty(); current = scene->getParentFolder(current))
            {
                if (std::find(folderNames.begin(), folderNames.end(), current) != folderNames.end())
                    return true;
            }
            return false;
        };

        mDraggedFolderNames.clear();
        for (HString folderName : folderNames)
        {
            if (!isInsideDraggedFolder(scene->getParentFolder(folderName)))
                mDraggedFolderNames.push_back(folderName);
        }

        mDraggedEntityIds.clear();
        mDraggedContainsStatic = false;
        for (Guid entityId : entityIds)
        {
            if (!allowsFolders() && (entityId == mRootEntityId || !isInRootSubtree(scene->findEntity(entityId))))
                continue;
            Entity* entity = scene->findEntity(entityId);
            if (!entity)
                continue;

            Entity* rootAncestor = entity;
            while (rootAncestor->getParent())
                rootAncestor = rootAncestor->getParent();
            if (isInsideDraggedFolder(scene->getFolderOfEntity(rootAncestor)))
                continue;

            mDraggedEntityIds.push_back(entityId);
            if (entity->getMobility() == Mobility::Static)
                mDraggedContainsStatic = true;
        }
    }

    std::vector<Guid> Hierarchy::gatherVisibilityTargets(const Scene& scene, Entity* clickedEntity, HString clickedFolder) const
    {
        std::vector<Guid> targets;
        const bool clickedIsSelected = clickedEntity
            ? mSelection.isSelected(clickedEntity->getGuid())
            : mSelection.isFolderSelected(clickedFolder);
        if (!clickedIsSelected)
        {
            if (clickedEntity)
                targets.push_back(clickedEntity->getGuid());
            else
                appendFolderEntityIds(scene, clickedFolder, targets);
            return targets;
        }

        const auto& selectedEntities = mSelection.getSelectedEntityIds();
        if (allowsFolders())
        {
            targets.assign(selectedEntities.begin(), selectedEntities.end());
            for (HString folderName : mSelection.getSelectedFolders())
                appendFolderEntityIds(scene, folderName, targets);
        }
        else
        {
            for (Guid id : selectedEntities)
                if (isInRootSubtree(scene.findEntity(id)))
                    targets.push_back(id);
        }
        return targets;
    }

    bool Hierarchy::canDropUnder(const Entity* newParent) const
    {
        if (!allowsFolders() && (!newParent || !isInRootSubtree(newParent)))
            return false;
        for (const Entity* ancestor = newParent; ancestor; ancestor = ancestor->getParent())
        {
            if (std::find(mDraggedEntityIds.begin(), mDraggedEntityIds.end(), ancestor->getGuid()) != mDraggedEntityIds.end())
                return false;
        }
        return !(newParent && mDraggedContainsStatic && newParent->getMobility() == Mobility::Dynamic);
    }

    bool Hierarchy::canDropFoldersUnder(const Scene& scene, HString newParentName) const
    {
        if (newParentName.empty())
            return true;

        for (HString dragged : mDraggedFolderNames)
        {
            bool isLegal = true;
            for (HString current = newParentName; !current.empty(); current = scene.getParentFolder(current))
            {
                if (current == dragged)
                {
                    isLegal = false;
                    break;
                }
            }
            if (isLegal)
                return true;
        }
        return false;
    }

    Entity* Hierarchy::prepareScroll(Scene& scene, FrameActions& actions)
    {
        if (!mScrollToRow || !mScrollToRow->entityId.isValid())
            return nullptr;
        Entity* root = scene.findEntity(mScrollToRow->entityId);
        if (!root || !mSelection.isSelected(mScrollToRow->entityId))
        {
            mScrollToRow.reset();
            return nullptr;
        }
        while (Entity* parent = root->getParent())
        {
            actions.scrollEntityAncestors.push_back(parent->getGuid());
            root = parent;
        }
        return root;
    }

    void Hierarchy::commitPendingRename(Scene& scene, FrameActions& actions)
    {
        if (!actions.pendingRenameCommit)
            return;
        const Row& row = actions.pendingRenameCommit->row;
        if (row.entityId.isValid())
            renameEntityWithUndo(scene, mUndoStack, row.entityId, actions.pendingRenameCommit->newName);
        else
            renameFolderWithUndo(scene, mSelection, mUndoStack, row.folderName, actions.pendingRenameCommit->newName);
        if (mRenamingRow && mRenamingRow->entityId.isValid() == row.entityId.isValid())
            mRenamingRow.reset();
        actions.pendingRenameCommit.reset();
    }

    void Hierarchy::beginRowRename(Row row, std::string_view currentName)
    {
        mRenamingRow = row;
        mRenameBuffer = currentName;
        mRenameFocusPending = true;
    }

    void Hierarchy::drawRenameInput(FrameActions& actions)
    {
        ImGui::SameLine(0.0f, 0.0f);
        if (mRenameFocusPending)
        {
            ImGui::SetKeyboardFocusHere();
            mRenameFocusPending = false;
            actions.renameFocusMoved = true;
        }
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        constexpr ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll;
        const char* id = mRenamingRow->entityId.isValid() ? "##rename" : "##folderrename";
        const bool enterPressed = ImGui::InputText(id, &mRenameBuffer, flags);
        if (enterPressed || ImGui::IsItemDeactivated())
        {
            actions.pendingRenameCommit = PendingRename{ *mRenamingRow, mRenameBuffer };
            mRenamingRow.reset();
        }
    }

    void Hierarchy::drawDragSource(const Row& row, std::string_view name)
    {
        if (!ImGui::BeginDragDropSource())
            return;
        beginRowDrag(row);
        ImGui::SetDragDropPayload(kRowsDragDropType, nullptr, 0);
        const bool single = row.entityId.isValid()
            ? mDraggedEntityIds.size() == 1 && mDraggedFolderNames.empty()
            : mDraggedFolderNames.size() == 1 && mDraggedEntityIds.empty();
        if (single)
            ImGui::Text("%.*s", static_cast<int>(name.size()), name.data());
        else
            ImGui::Text("%d Items", static_cast<int>(mDraggedEntityIds.size() + mDraggedFolderNames.size()));
        ImGui::EndDragDropSource();
    }

    void Hierarchy::drawVisibilityButton(Scene& scene, Entity* entity, HString folderName, bool visible)
    {
        if (TextOnlyButton(visible ? ICON_MS_VISIBILITY : ICON_MS_VISIBILITY_OFF))
            setVisibleInEditor(scene, mUndoStack, gatherVisibilityTargets(scene, entity, folderName), !visible);
    }

    void Hierarchy::drawEditMenuItems(FrameActions& actions)
    {
        if (ImGui::MenuItem("Copy", mShortcuts.getLabel(kShortcutCopy)))
            actions.shortcutInvocations.push_back(kShortcutCopy);
        if (ImGui::MenuItem("Paste", mShortcuts.getLabel(kShortcutPaste), false, !mClipboard.empty()))
            actions.shortcutInvocations.push_back(kShortcutPaste);
        if (ImGui::MenuItem("Delete", mShortcuts.getLabel(kShortcutDelete), false, allowsFolders() || !mSelection.isSelected(mRootEntityId)))
            actions.shortcutInvocations.push_back(kShortcutDelete);
    }

    void Hierarchy::drawEntityNode(Entity* entity, FrameActions& actions, PrefabInstance* enclosingPrefabInstance)
    {
        const Guid entityId = entity->getGuid();
        const int visibleIndex = static_cast<int>(mVisibleRows.size());
        mVisibleRows.push_back(Row{ entityId, HString() });

        // thisInstance 非空说明这一行本身就是某个 Prefab 实例的根; effectivePrefabInstance
        // 非空说明这一行真正被那个 Prefab 实例追踪(mNodeMap 里查得到, 或者被 markNodeAdded()
        // 标记过), 决定要不要染色。只挂在 Transform 子树里、没被追踪的普通 Entity(比如用户
        // 手动拖过去的)不算——这里一旦判定"不追踪", 往下传的也是 nullptr, 它自己的子孙
        // 同样不会被误染色, 不需要每一层各自重新判断。
        PrefabInstance* thisInstance = entity->getComponent<PrefabInstance>();
        PrefabInstance* effectivePrefabInstance = thisInstance
            ? thisInstance
            : (enclosingPrefabInstance &&
                (enclosingPrefabInstance->findTemplateNodeId(entity) || enclosingPrefabInstance->isNodeAdded(entity))
                    ? enclosingPrefabInstance
                    : nullptr);

        const float rowHeight = actions.rowHeight;
        ImGui::TableNextRow(ImGuiTableRowFlags_None, rowHeight);
        ImGui::TableSetColumnIndex(0);

        // 当前有拖拽在进行、拖的实体里包含 Static, 且这一行是 Dynamic——整行 disable:
        // 拖拽期间没法展开/选中/接收 drop, 文字也跟着变灰。只包住这一行自己的控件,
        // 不能连子节点的递归一起包进来, 否则会连带把子节点也 disable 掉, 但子节点的
        // Mobility 跟父节点无关, 应该各自独立判断。
        bool isDisabledTarget = false;
        if (const ImGuiPayload* payload = ImGui::GetDragDropPayload())
        {
            if (payload->IsDataType(kRowsDragDropType) &&
                mDraggedContainsStatic &&
                entity->getMobility() == Mobility::Dynamic)
            {
                isDisabledTarget = true;
            }
        }
        if (isDisabledTarget)
            ImGui::BeginDisabled();

        const bool hasChildren = entity->getChildCount() > 0;
        ImGuiTreeNodeFlags nodeFlags =
            ImGuiTreeNodeFlags_OpenOnArrow |
            ImGuiTreeNodeFlags_SpanFullWidth |
            ImGuiTreeNodeFlags_SpanAllColumns |
            ImGuiTreeNodeFlags_NavLeftJumpsToParent |
            // 没有这个 flag, TreeNode 的高度(连带文字位置、SpanFullWidth 高亮框)不看
            // style.FramePadding.y, 下面临时调大的 FramePadding.y 不会生效。
            ImGuiTreeNodeFlags_FramePadding |
            ImGuiTreeNodeFlags_AllowOverlap;
        if (!hasChildren)
            nodeFlags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (mSelection.isSelected(entityId))
            nodeFlags |= ImGuiTreeNodeFlags_Selected;

        bool isRenaming = (mRenamingRow && entityId == mRenamingRow->entityId);
        std::string_view name = entity->getName().toStringView();
        ImGui::SetNextItemSelectionUserData(visibleIndex);
        if (std::find(actions.scrollEntityAncestors.begin(), actions.scrollEntityAncestors.end(), entityId) != actions.scrollEntityAncestors.end())
            ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        // ImGuiTreeNodeFlags_FramePadding 让 TreeNode 用 style.FramePadding 算高度并垂直
        // 居中文字——把 y 方向的 padding 临时改成"能撑到 rowHeight"的值, x 方向沿用原来的。
        float framePadY = std::max(0.0f, (rowHeight - ImGui::GetTextLineHeight()) * 0.5f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, framePadY));
        if (effectivePrefabInstance)
            ImGui::PushStyleColor(ImGuiCol_Text, kPrefabTintColor);
        // 正在被重命名的这一行传空 label——身份(选中/展开状态)靠 entity 指针这个 id 维持,
        // 跟文字内容无关; TreeNodeEx 内部为箭头/缩进留出的宽度已经计入它自己的 ItemSize(),
        // 紧跟的 SameLine() 会正确接到文字本该开始的位置, 不需要手动算偏移。
        const char* typeIcon = getEntityTypeIcon(entity);
        const float contentX = ImGui::GetCursorScreenPos().x + ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.x * 2.0f;
        bool open;
        if (isRenaming)
            open = ImGui::TreeNodeEx(entity, nodeFlags, "%s", typeIcon);
        else
            open = ImGui::TreeNodeEx(entity, nodeFlags, "%s %.*s", typeIcon, static_cast<int>(name.size()), name.data());
        if (effectivePrefabInstance)
            ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        if (mScrollToRow && entityId == mScrollToRow->entityId)
        {
            ImGui::SetScrollHereY(0.5f);
            mScrollToRow.reset();
        }

        const ImVec2 nodeMin = ImGui::GetItemRectMin();
        const ImVec2 nodeMax = ImGui::GetItemRectMax();

        if (!isRenaming && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
            actions.entityToFocus = entityId;

        if (isRenaming)
            drawRenameInput(actions);

        const bool canDrag = allowsFolders() || (entityId != mRootEntityId &&
            !(mSelection.isSelected(entityId) && mSelection.isSelected(mRootEntityId)));
        if (canDrag)
            drawDragSource(Row{ entityId, HString() }, name);

        // 一行分三个落点: 上沿 = 插到这一行之前, 下沿 = 插到之后, 中间 = 挂成它的子节点。
        // 每一种落点各自判断新父节点是否合法(isDisabledTarget 的整行置灰只代表"不能挂到这一行
        // 下面", 上下沿的新父节点是这一行的父节点, 不受它影响)。AcceptDragDropPayload() 不看
        // disabled 状态, 所以不合法的落点要自己不画指示、不接收。
        if (ImGui::BeginDragDropTarget())
        {
            // AcceptBeforeDelivery 让悬停期间每帧都能拿到 payload 用来画指示线, 松开鼠标那一帧
            // IsDelivery() 才为真; NoDrawDefaultRect 是因为高亮框/插入线自己画。
            const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
                kRowsDragDropType,
                ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
            if (payload && mDraggedEntityIds.size() != 0)
            {
                const DropZone zone = classifyDropZone(nodeMin, nodeMax);

                Entity* targetParent = nullptr;
                Entity* targetAnchor = nullptr;
                size_t targetIndex = kAppendIndex;
                float lineStartX = contentX;
                if (zone == DropZone::Onto)
                {
                    targetParent = entity;
                }
                else
                {
                    bool isFirstChild = false;
                    Entity* anchor = entity;
                    if (zone == DropZone::After)
                    {
                        // 这一行是父级里最后一个子节点时, 它的下沿同时也是父级子树的下沿, 可以选更高的层级
                        int maxLevelsUp = 0;
                        for (Entity* current = entity; isLastChildEntity(current); current = current->getParent())
                            ++maxLevelsUp;

                        const AfterEdgeLevel level = classifyAfterEdge(contentX, hasChildren && open, maxLevelsUp);
                        isFirstChild = level.firstChild;
                        for (int i = 0; i < level.levelsUp; ++i)
                            anchor = anchor->getParent();
                        lineStartX = isFirstChild
                            ? contentX + ImGui::GetStyle().IndentSpacing
                            : contentX - static_cast<float>(level.levelsUp) * ImGui::GetStyle().IndentSpacing;
                    }

                    if (isFirstChild)
                    {
                        targetParent = entity;
                        targetIndex = 0;
                    }
                    else
                    {
                        targetParent = anchor->getParent();
                        targetAnchor = anchor;
                        targetIndex = anchor->getSiblingIndex() + (zone == DropZone::After ? 1 : 0);
                    }
                }

                if (canDropUnder(targetParent))
                {
                    if (zone == DropZone::Onto)
                    {
                        drawDropIndicator(nodeMin, nodeMax, true);
                    }
                    else
                    {
                        const float lineY = (zone == DropZone::Before) ? nodeMin.y : nodeMax.y;
                        drawDropIndicator(ImVec2(lineStartX, lineY), ImVec2(nodeMax.x, lineY), false);
                    }

                    if (payload->IsDelivery())
                    {
                        HString folder;
                        if (!targetParent && targetAnchor)
                            folder = entity->getScene()->getFolderOfEntity(targetAnchor);
                        actions.entityDrop = DropRequest{ targetParent ? targetParent->getGuid() : Guid(), folder, targetIndex };
                        const Entity* top = entity;
                        while (top->getParent())
                            top = top->getParent();
                        const HString container = entity->getScene()->getFolderOfEntity(top);
                        if (allowsFolders() && !mDraggedFolderNames.empty() && canDropFoldersUnder(*entity->getScene(), container))
                            actions.folderDrop = FolderDropRequest{ container, kAppendIndex };
                    }
                }
            }
            ImGui::EndDragDropTarget();
        }

        if (!isRenaming && ImGui::BeginPopupContextItem())
        {
            // Rename 只能作用于单个对象: 只有恰好选中一项时才可点, 多选时置灰。
            // 菜单操作一律作用于当前选中集合, 跟 Delete 快捷键、拖拽的规则保持一致。
            const bool canRename = getSelectedItemCount() == 1;

            if (mSelection.isSelected(entityId) && !thisInstance)
            {
                Scene* scene = entity->getScene();
                PrefabInstance* ancestorInstance = nullptr;
                std::vector<Entity*> selected;
                bool sameInstance = scene && getSelectedItemCount() == mSelection.getSelectedEntityIds().size();
                for (Guid selectedId : mSelection.getSelectedEntityIds())
                {
                    Entity* selectedEntity = scene ? scene->findEntity(selectedId) : nullptr;
                    PrefabInstance* current = nullptr;
                    if (selectedEntity && !selectedEntity->getComponent<PrefabInstance>())
                    {
                        for (Entity* ancestor = selectedEntity->getParent(); ancestor; ancestor = ancestor->getParent())
                        {
                            if ((current = ancestor->getComponent<PrefabInstance>()))
                                break;
                        }
                    }
                    if (!selectedEntity || !current || (ancestorInstance && ancestorInstance != current))
                    {
                        sameInstance = false;
                        break;
                    }
                    ancestorInstance = current;
                    selected.push_back(selectedEntity);
                }
                auto depth = [](Entity* node)
                {
                    size_t result = 0;
                    for (; node; node = node->getParent())
                        ++result;
                    return result;
                };
                std::sort(selected.begin(), selected.end(),
                    [&](Entity* a, Entity* b) { return depth(a) < depth(b); });
                bool canAdd = sameInstance && ancestorInstance && !selected.empty();
                bool canRemove = canAdd;
                std::unordered_set<Entity*> accepted;
                for (Entity* selectedEntity : selected)
                {
                    const bool tracked = ancestorInstance->findTemplateNodeId(selectedEntity).has_value();
                    const bool added = ancestorInstance->isNodeAdded(selectedEntity);
                    Entity* parent = selectedEntity->getParent();
                    if (tracked || added || !parent ||
                        (!ancestorInstance->findTemplateNodeId(parent) &&
                            !ancestorInstance->isNodeAdded(parent) && !accepted.contains(parent)))
                        canAdd = false;
                    if (!tracked && !added)
                        canRemove = false;
                    accepted.insert(selectedEntity);
                }

                if (canAdd && ImGui::MenuItem("Add to Prefab"))
                {
                    addToPrefabWithUndo(*scene, *ancestorInstance, selected, mUndoStack);
                }
                if (canRemove && ImGui::MenuItem("Remove from Prefab"))
                {
                    removeFromPrefabWithUndo(*scene, *ancestorInstance, selected, mUndoStack);
                }
            }
            if (ImGui::MenuItem("Rename", "F2", false, canRename))
                beginRowRename(Row{ entityId, HString() }, name);
            drawEditMenuItems(actions);
            ImGui::EndPopup();
        }

        if (isDisabledTarget)
            ImGui::EndDisabled();

        // 状态列: 两个图标槽并排, 都用 AddText 在光标处直接画, 垂直基准完全一致
        ImGui::TableSetColumnIndex(1);
        const ImVec2 statusOrigin = ImGui::GetCursorPos();
        const float iconOffsetY = std::max(0.0f, (rowHeight - ImGui::CalcTextSize(ICON_MS_VISIBILITY).y) * 0.5f);

        if (thisInstance)
        {
            ImGui::SetCursorPos(ImVec2(statusOrigin.x, statusOrigin.y + iconOffsetY));
            const ImVec2 iconOrigin = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddText(iconOrigin, ImGui::GetColorU32(kPrefabTintColor), ICON_MS_PACKAGE_2);
            if (thisInstance->hasAnyDifferences())
            {
                const ImVec2 iconSize = ImGui::CalcTextSize(ICON_MS_PACKAGE_2);
                ImGui::GetWindowDrawList()->AddCircleFilled(
                    ImVec2(iconOrigin.x + iconSize.x - 2.0f, iconOrigin.y + 2.0f),
                    3.0f, ImGui::GetColorU32(kPrefabTintColor));
            }
        }
        else if (effectivePrefabInstance &&
            ((effectivePrefabInstance->findTemplateNodeId(entity) && effectivePrefabInstance->hasOverridesForEntity(entity)) ||
                effectivePrefabInstance->isNodeAdded(entity)))
        {
            ImGui::SetCursorPos(ImVec2(statusOrigin.x, statusOrigin.y + iconOffsetY));
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddCircleFilled(
                ImVec2(origin.x + actions.iconSlotWidth * 0.5f, origin.y + ImGui::GetTextLineHeight() * 0.5f),
                3.0f, ImGui::GetColorU32(kPrefabTintColor));
        }

        if (Scene* scene = entity->getScene())
        {
            ImGui::PushID(entity);

            ImGui::SetCursorPos(ImVec2(statusOrigin.x + actions.iconSlotWidth, statusOrigin.y + iconOffsetY));
            drawVisibilityButton(*scene, entity, HString(), entity->isVisibleInEditor());

            ImGui::PopID();
        }

        if (hasChildren && open)
        {
            for (size_t childIndex = 0; childIndex < entity->getChildCount(); ++childIndex)
                drawEntityNode(entity->getChild(childIndex), actions, effectivePrefabInstance);
            ImGui::TreePop();
        }
    }

    void Hierarchy::drawFolderNode(Scene& scene, HString folderName, FrameActions& actions)
    {
        const Scene::Folder* folder = scene.findFolder(folderName);
        if (!folder)
            return;

        const float rowHeight = actions.rowHeight;
        ImGui::TableNextRow(ImGuiTableRowFlags_None, rowHeight);
        ImGui::TableSetColumnIndex(0);

        const std::string_view name = folderName.toStringView();
        const bool isRenaming = (mRenamingRow && !mRenamingRow->entityId.isValid() && folderName == mRenamingRow->folderName);
        const bool hasContent = !folder->childFolders.empty() || !folder->entities.empty();

        // 节点的展开状态靠这个字符串 ID 维持——改名之后 ID 变了, 展开状态会重置回默认展开。
        const std::string treeId = "##Folder:" + std::string(name);

        const int visibleIndex = static_cast<int>(mVisibleRows.size());
        mVisibleRows.push_back(Row{ Guid(), folderName });

        ImGuiTreeNodeFlags nodeFlags =
            ImGuiTreeNodeFlags_OpenOnArrow |
            ImGuiTreeNodeFlags_OpenOnDoubleClick |
            ImGuiTreeNodeFlags_SpanFullWidth |
            ImGuiTreeNodeFlags_SpanAllColumns |
            ImGuiTreeNodeFlags_NavLeftJumpsToParent |
            ImGuiTreeNodeFlags_FramePadding |
            ImGuiTreeNodeFlags_AllowOverlap;
        if (!hasContent)
            nodeFlags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (mSelection.isFolderSelected(folderName))
            nodeFlags |= ImGuiTreeNodeFlags_Selected;

        const float framePadY = std::max(0.0f, (rowHeight - ImGui::GetTextLineHeight()) * 0.5f);
        ImGui::SetNextItemSelectionUserData(visibleIndex);
        if (std::find(actions.scrollFolderAncestors.begin(), actions.scrollFolderAncestors.end(), folderName) != actions.scrollFolderAncestors.end())
            ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, framePadY));
        const float contentX = ImGui::GetCursorScreenPos().x + ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.x * 2.0f;
        bool open;
        if (isRenaming)
            open = ImGui::TreeNodeEx(treeId.c_str(), nodeFlags, "%s", ICON_MS_FOLDER);
        else
            open = ImGui::TreeNodeEx(treeId.c_str(), nodeFlags, "%s %.*s", ICON_MS_FOLDER, static_cast<int>(name.size()), name.data());
        ImGui::PopStyleVar();

        if (mScrollToRow && !mScrollToRow->entityId.isValid() && folderName == mScrollToRow->folderName)
        {
            ImGui::SetScrollHereY(0.5f);
            mScrollToRow.reset();
        }

        const ImVec2 nodeMin = ImGui::GetItemRectMin();
        const ImVec2 nodeMax = ImGui::GetItemRectMax();

        if (isRenaming)
            drawRenameInput(actions);

        drawDragSource(Row{ Guid(), folderName }, name);

        // 一起拖的 Entity 放进 Folder 这部分选定的父级。
        if (ImGui::BeginDragDropTarget())
        {
            constexpr ImGuiDragDropFlags acceptFlags = ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect;
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kRowsDragDropType, acceptFlags))
            {
                const bool hasEntities = !mDraggedEntityIds.empty();
                const bool hasFolders = !mDraggedFolderNames.empty();
                const DropZone zone = hasFolders ? classifyDropZone(nodeMin, nodeMax) : DropZone::Onto;

                HString targetParent;
                size_t targetIndex = kAppendIndex;
                float lineStartX = contentX;
                if (zone == DropZone::Onto)
                {
                    targetParent = folderName;
                }
                else
                {
                    bool isFirstChild = false;
                    HString anchor = folderName;
                    if (zone == DropZone::After)
                    {
                        int maxLevelsUp = 0;
                        for (HString current = folderName; isLastRowInParentFolder(scene, current); current = scene.getParentFolder(current))
                            ++maxLevelsUp;

                        const AfterEdgeLevel level = classifyAfterEdge(contentX, open && hasContent, maxLevelsUp);
                        isFirstChild = level.firstChild;
                        for (int i = 0; i < level.levelsUp; ++i)
                            anchor = scene.getParentFolder(anchor);
                        lineStartX = isFirstChild
                            ? contentX + ImGui::GetStyle().IndentSpacing
                            : contentX - static_cast<float>(level.levelsUp) * ImGui::GetStyle().IndentSpacing;
                    }

                    if (isFirstChild)
                    {
                        targetParent = folderName;
                        targetIndex = 0;
                    }
                    else
                    {
                        targetParent = scene.getParentFolder(anchor);
                        targetIndex = scene.getFolderIndex(anchor) + (zone == DropZone::After ? 1 : 0);
                    }
                }

                const bool folderLegal = hasFolders && canDropFoldersUnder(scene, targetParent);
                if (hasEntities || folderLegal)
                {
                    if (zone == DropZone::Onto)
                    {
                        drawDropIndicator(nodeMin, nodeMax, true);
                    }
                    else
                    {
                        const float lineY = (zone == DropZone::Before) ? nodeMin.y : nodeMax.y;
                        drawDropIndicator(ImVec2(lineStartX, lineY), ImVec2(nodeMax.x, lineY), false);
                    }

                    if (payload->IsDelivery())
                    {
                        if (hasEntities)
                            actions.entityDrop = DropRequest{ Guid(), targetParent, kAppendIndex };
                        if (folderLegal)
                            actions.folderDrop = FolderDropRequest{ targetParent, targetIndex };
                    }
                }
            }
            ImGui::EndDragDropTarget();
        }

        if (!isRenaming && ImGui::BeginPopupContextItem())
        {
            if (ImGui::MenuItem("New Folder"))
                actions.folderToCreateUnder = folderName;
            if (ImGui::MenuItem("Rename", "F2", false, getSelectedItemCount() == 1))
                beginRowRename(Row{ Guid(), folderName }, folderName.toStringView());
            drawEditMenuItems(actions);
            ImGui::EndPopup();
        }

        // 状态列: Folder 只有可见性按钮, 放在跟 Entity 行同一个槽位上。显示状态只看它自己
        // 直接归档的根 Entity, 不递归子 Folder; 没有直接成员时不画。
        const std::vector<Entity*>& members = folder->entities;
        if (!members.empty())
        {
            ImGui::TableSetColumnIndex(1);
            const ImVec2 statusOrigin = ImGui::GetCursorPos();
            const float iconOffsetY = std::max(0.0f, (rowHeight - ImGui::CalcTextSize(ICON_MS_VISIBILITY).y) * 0.5f);

            const bool anyVisible = std::any_of(members.begin(), members.end(), [](const Entity* member) { return member->isVisibleInEditor(); });
            ImGui::PushID(treeId.c_str());
            ImGui::SetCursorPos(ImVec2(statusOrigin.x + actions.iconSlotWidth, statusOrigin.y + iconOffsetY));
            drawVisibilityButton(scene, nullptr, folderName, anyVisible);
            ImGui::PopID();
        }

        if (hasContent && open)
        {
            for (HString childFolder : folder->childFolders)
                drawFolderNode(scene, childFolder, actions);
            for (Entity* member : folder->entities)
            {
                if (!member->getParent())
                    drawEntityNode(member, actions, nullptr);
            }
            ImGui::TreePop();
        }
    }

    void Hierarchy::applySelectionRequests(
        ImGuiMultiSelectIO* multiSelect,
        std::span<const Row> visibleRows
    )
    {
        if (!multiSelect)
            return;

        auto setRowSelected = [this](const Row& row, bool selected)
        {
            if (row.entityId.isValid())
                mSelection.setSelected(row.entityId, selected);
            else
                mSelection.setFolderSelected(row.folderName, selected);
        };

        for (const ImGuiSelectionRequest& request : multiSelect->Requests)
        {
            if (request.Type == ImGuiSelectionRequestType_SetAll)
            {
                if (!request.Selected)
                {
                    mSelection.clear();
                }
                else
                {
                    for (const Row& row : visibleRows)
                        setRowSelected(row, true);
                }
                continue;
            }

            if (request.Type != ImGuiSelectionRequestType_SetRange ||
                request.RangeFirstItem < 0 ||
                request.RangeLastItem < 0)
                continue;

            size_t first = static_cast<size_t>(request.RangeFirstItem);
            size_t last = static_cast<size_t>(request.RangeLastItem);
            if (first >= visibleRows.size() || last >= visibleRows.size())
                continue;
            if (first > last)
                std::swap(first, last);

            // 向上 Shift+点击时被点的那一行是 first, 逆序处理才能让它成为最后一个选中的
            if (request.RangeDirection < 0)
            {
                for (size_t index = last + 1; index-- > first;)
                    setRowSelected(visibleRows[index], request.Selected);
            }
            else
            {
                for (size_t index = first; index <= last; ++index)
                    setRowSelected(visibleRows[index], request.Selected);
            }
        }
    }

    size_t Hierarchy::getSelectedItemCount() const
    {
        if (allowsFolders())
            return mSelection.getSelectedCount() + mSelection.getSelectedFolders().size();
        if (!mScene)
            return 0;
        size_t count = 0;
        for (Guid id : mSelection.getSelectedEntityIds())
            if (isInRootSubtree(mScene->findEntity(id)))
                ++count;
        return count;
    }
}
