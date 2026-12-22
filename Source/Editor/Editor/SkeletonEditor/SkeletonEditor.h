#pragma once
#include "../AssetEditorWindow.h"

#include <Core/Common/HString.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector.h>
#include <Engine/Skeleton/Skeleton.h>

#include <vector>

namespace hyp::ed
{
    class SkeletonEditor final : public AssetEditorWindow
    {
    public:
        SkeletonEditor(Asset& asset, UndoStack& undoStack);

    protected:
        void onDraw() override;

    private:
        enum class SelectionKind
        {
            None,
            Bone,
            Socket
        };

        struct BoneTree
        {
            std::vector<uint32_t> rootBones;
            std::vector<std::vector<uint32_t>> childBones;
            std::vector<std::vector<uint32_t>> socketsOfBone;
            std::vector<uint32_t> detachedSockets;
        };

        struct TreeActions
        {
            int32_t boneToAddSocketTo = -1;
            HString socketToRemove;
        };

        void drawTree();
        void drawBoneNode(const BoneTree& tree, uint32_t boneIndex, TreeActions& actions);
        void drawSocketNode(uint32_t socketIndex, TreeActions& actions);
        void drawDetails();
        void drawBoneDetails(uint32_t boneIndex);
        void drawSocketDetails(uint32_t socketIndex);
        void drawSave();

        template <typename Apply>
        void drawVectorRow(const char* label, const char* widgetId, const char* undoName, const float3& current, const float3& resetValue, Apply apply);

        void selectBone(uint32_t boneIndex);
        void selectSocket(HString name);

        void addSocket(uint32_t boneIndex);
        void removeSocket(HString name);
        void insertSocket(const Skeleton::Socket& socket);
        void eraseSocket(HString name);
        void renameSocket(HString oldName, HString newName);
        HString makeUniqueSocketName() const;

        void applySocketPosition(HString name, const float3& position);
        void applySocketRotation(HString name, const Quaternion& rotation);
        void applySocketScale(HString name, const float3& scale);

    private:
        Skeleton* mSkeleton = nullptr;
        SelectionKind mSelectionKind = SelectionKind::None;
        int32_t mSelectedBone = -1;
        HString mSelectedSocket;
        float3 mRotationCache = float3(0.0f);
        float mRowHeight = 0.0f;
    };
}
