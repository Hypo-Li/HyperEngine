#include "SkeletonEditor.h"
#include "SkeletonEditorTab.h"
#include "../AssetEditorRegistry.h"
#include "../UndoStack.h"

#include <Core/Asset/Asset.h>
#include <Engine/Context.h>
#include <Engine/Framework/Transform.h>
#include <Engine/Input/InputSystem.h>

#include <HypImGui/IconsMaterialSymbols.h>
#include <HypImGui/ImGuiDragCapture.h>
#include <HypImGui/ImGuiFrontend.h>
#include <HypImGui/ImGuiPropertyWidgets.h>
#include <HypImGui/ImGuiWidgets.h>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <string>
#include <string_view>

namespace hyp::ed
{
    namespace
    {
        AssetEditorRegistrar<Skeleton, SkeletonEditorTab> gRegistrar;

        constexpr float kTreeWidthRatio = 0.5f;
        constexpr ImGuiTableFlags kTreeTableFlags =
            ImGuiTableFlags_BordersInnerH |
            ImGuiTableFlags_RowBg |
            ImGuiTableFlags_ScrollY |
            ImGuiTableFlags_SizingStretchProp |
            ImGuiTableFlags_NoSavedSettings;
        constexpr ImGuiTreeNodeFlags kTreeNodeFlags =
            ImGuiTreeNodeFlags_OpenOnArrow |
            ImGuiTreeNodeFlags_SpanFullWidth |
            ImGuiTreeNodeFlags_SpanAllColumns |
            ImGuiTreeNodeFlags_NavLeftJumpsToParent |
            ImGuiTreeNodeFlags_FramePadding |
            ImGuiTreeNodeFlags_AllowOverlap |
            ImGuiTreeNodeFlags_DefaultOpen;
        constexpr float kVectorDragSpeed = 0.01f;
        constexpr char kVectorFormat[] = "%.3f";

        HString makeHString(const std::string& text)
        {
            return HString(std::string_view(text));
        }
    }

    SkeletonEditor::SkeletonEditor(Asset& asset, UndoStack& undoStack) :
        AssetEditorWindow(asset, undoStack),
        mSkeleton(asset.getOrLoadRootObject<Skeleton>())
    {
    }

    void SkeletonEditor::onDraw()
    {
        if (!mSkeleton)
        {
            ImGui::TextDisabled("Skeleton failed to load.");
            return;
        }

        ImVec2 availSize = ImGui::GetContentRegionAvail();
        if (availSize.x <= 0.0f || availSize.y <= 0.0f)
            return;

        ImGui::BeginChild("##Tree", ImVec2(availSize.x * kTreeWidthRatio, availSize.y), ImGuiChildFlags_Borders);
        drawTree();
        ImGui::EndChild();

        ImGui::SameLine();

        ImGui::BeginChild("##Details", ImVec2(0.0f, availSize.y), ImGuiChildFlags_Borders);
        drawDetails();
        ImGui::EndChild();
    }

    void SkeletonEditor::drawTree()
    {
        const uint32_t boneCount = mSkeleton->getBoneCount();
        BoneTree tree;
        tree.childBones.resize(boneCount);
        tree.socketsOfBone.resize(boneCount);
        for (uint32_t i = 0; i < boneCount; ++i)
        {
            int32_t parentIndex = mSkeleton->getBone(i).parentIndex;
            if (parentIndex >= 0)
                tree.childBones[parentIndex].push_back(i);
            else
                tree.rootBones.push_back(i);
        }
        for (uint32_t i = 0; i < mSkeleton->getSocketCount(); ++i)
        {
            int32_t boneIndex = mSkeleton->getSocket(i).boneIndex;
            if (boneIndex >= 0)
                tree.socketsOfBone[boneIndex].push_back(i);
            else
                tree.detachedSockets.push_back(i);
        }

        const float dpiScale = ImGuiFrontend::getDpiScale();
        const float cellPaddingY = ImGui::GetStyle().CellPadding.y;
        mRowHeight = kTreeRowHeightBase * dpiScale + 2.0f * cellPaddingY;
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ImGui::GetStyle().CellPadding.x, 0.0f));
        if (!ImGui::BeginTable("SkeletonTree", 1, kTreeTableFlags, ImGui::GetContentRegionAvail()))
        {
            ImGui::PopStyleVar();
            return;
        }
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);

        if (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            mSelectionKind = SelectionKind::None;

        TreeActions actions;
        ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, kTreeIndentSpacingBase * dpiScale);
        for (uint32_t rootBone : tree.rootBones)
            drawBoneNode(tree, rootBone, actions);
        for (uint32_t socketIndex : tree.detachedSockets)
            drawSocketNode(socketIndex, actions);
        ImGui::PopStyleVar();

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        float remainingHeight = std::max(ImGui::GetContentRegionAvail().y, ImGui::GetTextLineHeightWithSpacing());
        ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, remainingHeight));
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
            mSelectionKind = SelectionKind::None;

        ImGui::EndTable();
        ImGui::PopStyleVar();

        if (actions.boneToAddSocketTo >= 0)
            addSocket(static_cast<uint32_t>(actions.boneToAddSocketTo));
        if (!actions.socketToRemove.empty())
            removeSocket(actions.socketToRemove);
    }

    void SkeletonEditor::drawBoneNode(const BoneTree& tree, uint32_t boneIndex, TreeActions& actions)
    {
        const Skeleton::Bone& bone = mSkeleton->getBone(boneIndex);
        const bool isLeaf = tree.childBones[boneIndex].empty() && tree.socketsOfBone[boneIndex].empty();

        ImGui::TableNextRow(ImGuiTableRowFlags_None, mRowHeight);
        ImGui::TableSetColumnIndex(0);

        ImGuiTreeNodeFlags flags = kTreeNodeFlags;
        if (isLeaf)
            flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (mSelectionKind == SelectionKind::Bone && mSelectedBone == static_cast<int32_t>(boneIndex))
            flags |= ImGuiTreeNodeFlags_Selected;

        std::string_view name = bone.name.toStringView();
        float framePadY = std::max(0.0f, (mRowHeight - ImGui::GetTextLineHeight()) * 0.5f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, framePadY));
        bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<intptr_t>(boneIndex)), flags, "%s %.*s",
            ICON_MS_PET_SUPPLIES, static_cast<int>(name.size()), name.data());
        ImGui::PopStyleVar();

        if ((ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) && !ImGui::IsItemToggledOpen())
            selectBone(boneIndex);

        if (ImGui::BeginPopupContextItem())
        {
            if (ImGui::MenuItem("Add Socket"))
                actions.boneToAddSocketTo = static_cast<int32_t>(boneIndex);
            ImGui::EndPopup();
        }

        if (open && !isLeaf)
        {
            for (uint32_t childBone : tree.childBones[boneIndex])
                drawBoneNode(tree, childBone, actions);
            for (uint32_t socketIndex : tree.socketsOfBone[boneIndex])
                drawSocketNode(socketIndex, actions);
            ImGui::TreePop();
        }
    }

    void SkeletonEditor::drawSocketNode(uint32_t socketIndex, TreeActions& actions)
    {
        const Skeleton::Socket& socket = mSkeleton->getSocket(socketIndex);

        ImGui::TableNextRow(ImGuiTableRowFlags_None, mRowHeight);
        ImGui::TableSetColumnIndex(0);

        ImGuiTreeNodeFlags flags = kTreeNodeFlags | ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (mSelectionKind == SelectionKind::Socket && mSelectedSocket == socket.name)
            flags |= ImGuiTreeNodeFlags_Selected;

        std::string_view name = socket.name.toStringView();
        std::string id(name);
        float framePadY = std::max(0.0f, (mRowHeight - ImGui::GetTextLineHeight()) * 0.5f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, framePadY));
        ImGui::TreeNodeEx(id.c_str(), flags, "%s %.*s", ICON_MS_PLUG_CONNECT, static_cast<int>(name.size()), name.data());
        ImGui::PopStyleVar();

        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right))
            selectSocket(socket.name);

        if (ImGui::BeginPopupContextItem())
        {
            if (ImGui::MenuItem("Remove"))
                actions.socketToRemove = socket.name;
            ImGui::EndPopup();
        }
    }

    void SkeletonEditor::drawDetails()
    {
        if (mSelectionKind == SelectionKind::Socket)
        {
            int32_t socketIndex = mSkeleton->findSocketIndex(mSelectedSocket);
            if (socketIndex >= 0)
                drawSocketDetails(static_cast<uint32_t>(socketIndex));
            else
                mSelectionKind = SelectionKind::None;
        }
        else if (mSelectionKind == SelectionKind::Bone && mSelectedBone >= 0 && mSelectedBone < static_cast<int32_t>(mSkeleton->getBoneCount()))
        {
            drawBoneDetails(static_cast<uint32_t>(mSelectedBone));
        }
        else
        {
            ImGui::TextDisabled("Select a bone or a socket.");
        }

        ImGui::Spacing();
        drawSave();
    }

    void SkeletonEditor::drawBoneDetails(uint32_t boneIndex)
    {
        const Skeleton::Bone& bone = mSkeleton->getBone(boneIndex);

        ImGui::SeparatorText("Bone");
        if (!BeginPropertyTable("SkeletonBoneProperties", ImGuiTableFlags_BordersInnerH))
            return;

        BeginPropertyRow("Name");
        ImGui::TextUnformatted(bone.name.toCString());

        BeginPropertyRow("Parent");
        if (bone.parentIndex >= 0)
            ImGui::TextUnformatted(mSkeleton->getBone(static_cast<uint32_t>(bone.parentIndex)).name.toCString());
        else
            ImGui::TextDisabled("None");

        ImGui::BeginDisabled();
        float3 position = bone.localPosition;
        BeginPropertyRow("Position");
        ImGui::DragFloat3("##Position", &position.x, kVectorDragSpeed, 0.0f, 0.0f, kVectorFormat);
        float3 rotation = Transform::quaternionToEulerAnglesZXY(bone.localRotation);
        BeginPropertyRow("Rotation");
        ImGui::DragFloat3("##Rotation", &rotation.x, kVectorDragSpeed, 0.0f, 0.0f, kVectorFormat);
        float3 scale = bone.localScale;
        BeginPropertyRow("Scale");
        ImGui::DragFloat3("##Scale", &scale.x, kVectorDragSpeed, 0.0f, 0.0f, kVectorFormat);
        ImGui::EndDisabled();

        EndPropertyTable();
    }

    void SkeletonEditor::drawSocketDetails(uint32_t socketIndex)
    {
        const Skeleton::Socket& socket = mSkeleton->getSocket(socketIndex);
        const HString name = socket.name;

        ImGui::SeparatorText("Socket");
        if (!BeginPropertyTable("SkeletonSocketProperties", ImGuiTableFlags_BordersInnerH))
            return;

        BeginPropertyRow("Name");
        std::string nameText(name.toStringView());
        ImGui::InputText("##Name", &nameText);
        if (ImGui::IsItemDeactivatedAfterEdit())
            renameSocket(name, makeHString(nameText));

        BeginPropertyRow("Bone");
        ImGui::TextUnformatted(socket.boneName.toCString());

        drawVectorRow("Position", "##Position", "Change Socket Position", socket.localPosition, float3(0.0f),
            [this, name](const float3& v) { applySocketPosition(name, v); });

        if (!(Transform::eulerAnglesZXYToQuaternion(mRotationCache) == socket.localRotation))
            mRotationCache = Transform::quaternionToEulerAnglesZXY(socket.localRotation);
        drawVectorRow("Rotation", "##Rotation", "Change Socket Rotation", mRotationCache, float3(0.0f),
            [this, name](const float3& v)
            {
                mRotationCache = v;
                applySocketRotation(name, Transform::eulerAnglesZXYToQuaternion(v));
            });

        drawVectorRow("Scale", "##Scale", "Change Socket Scale", socket.localScale, float3(1.0f),
            [this, name](const float3& v) { applySocketScale(name, v); });

        EndPropertyTable();
    }

    template <typename Apply>
    void SkeletonEditor::drawVectorRow(const char* label, const char* widgetId, const char* undoName, const float3& current, const float3& resetValue, Apply apply)
    {
        BeginPropertyRow(label);
        float3 value = current;
        const float3 before = value;
        bool changed = ImGui::DragFloat3(widgetId, &value.x, kVectorDragSpeed, 0.0f, 0.0f, kVectorFormat);
        CaptureCursorDuringDrag(Context::get().getInputSystem().getWindow());
        undoStack().trackGesture(undoName, before, value, apply);
        if (changed)
            apply(value);

        const float3 beforeReset = value;
        if (DrawPropertyReset(label, value, resetValue))
        {
            apply(value);
            undoStack().push(undoName,
                [apply, beforeReset]() mutable { apply(beforeReset); },
                [apply, value]() mutable { apply(value); });
        }
    }

    void SkeletonEditor::drawSave()
    {
        ImGui::BeginDisabled(!getAsset().isDirty());
        if (ImGui::Button("Save"))
            getAsset().save();
        ImGui::EndDisabled();
    }

    void SkeletonEditor::selectBone(uint32_t boneIndex)
    {
        mSelectionKind = SelectionKind::Bone;
        mSelectedBone = static_cast<int32_t>(boneIndex);
    }

    void SkeletonEditor::selectSocket(HString name)
    {
        mSelectionKind = SelectionKind::Socket;
        mSelectedSocket = name;
    }

    void SkeletonEditor::addSocket(uint32_t boneIndex)
    {
        Skeleton::Socket socket;
        socket.name = makeUniqueSocketName();
        socket.boneName = mSkeleton->getBone(boneIndex).name;

        insertSocket(socket);
        undoStack().push("Add Socket",
            [this, name = socket.name]() { eraseSocket(name); },
            [this, socket]() { insertSocket(socket); });
    }

    void SkeletonEditor::removeSocket(HString name)
    {
        int32_t index = mSkeleton->findSocketIndex(name);
        if (index < 0)
            return;

        Skeleton::Socket socket = mSkeleton->getSocket(static_cast<uint32_t>(index));
        eraseSocket(name);
        undoStack().push("Remove Socket",
            [this, socket]() { insertSocket(socket); },
            [this, name]() { eraseSocket(name); });
    }

    void SkeletonEditor::insertSocket(const Skeleton::Socket& socket)
    {
        mSkeleton->addSocket(socket.name, socket.boneName, socket.localPosition, socket.localRotation, socket.localScale);
        selectSocket(socket.name);
        getAsset().setDirty(true);
    }

    void SkeletonEditor::eraseSocket(HString name)
    {
        int32_t index = mSkeleton->findSocketIndex(name);
        if (index < 0)
            return;

        mSkeleton->removeSocket(static_cast<uint32_t>(index));
        if (mSelectionKind == SelectionKind::Socket && mSelectedSocket == name)
            mSelectionKind = SelectionKind::None;
        getAsset().setDirty(true);
    }

    void SkeletonEditor::renameSocket(HString oldName, HString newName)
    {
        int32_t index = mSkeleton->findSocketIndex(oldName);
        if (index < 0 || oldName == newName || !mSkeleton->setSocketName(static_cast<uint32_t>(index), newName))
            return;

        selectSocket(newName);
        getAsset().setDirty(true);
        undoStack().push("Rename Socket",
            [this, oldName, newName]() { renameSocket(newName, oldName); },
            [this, oldName, newName]() { renameSocket(oldName, newName); });
    }

    HString SkeletonEditor::makeUniqueSocketName() const
    {
        constexpr const char* kBaseName = "Socket";
        for (uint32_t suffix = 0;; ++suffix)
        {
            std::string candidate = suffix == 0 ? std::string(kBaseName) : std::string(kBaseName) + "_" + std::to_string(suffix);
            HString name = makeHString(candidate);
            if (mSkeleton->findSocketIndex(name) < 0)
                return name;
        }
    }

    void SkeletonEditor::applySocketPosition(HString name, const float3& position)
    {
        int32_t index = mSkeleton->findSocketIndex(name);
        if (index < 0)
            return;

        mSkeleton->setSocketLocalPosition(static_cast<uint32_t>(index), position);
        getAsset().setDirty(true);
    }

    void SkeletonEditor::applySocketRotation(HString name, const Quaternion& rotation)
    {
        int32_t index = mSkeleton->findSocketIndex(name);
        if (index < 0)
            return;

        mSkeleton->setSocketLocalRotation(static_cast<uint32_t>(index), rotation);
        getAsset().setDirty(true);
    }

    void SkeletonEditor::applySocketScale(HString name, const float3& scale)
    {
        int32_t index = mSkeleton->findSocketIndex(name);
        if (index < 0)
            return;

        mSkeleton->setSocketLocalScale(static_cast<uint32_t>(index), scale);
        getAsset().setDirty(true);
    }
}
