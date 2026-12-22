#include "SkeletalMeshEditor.h"
#include "SkeletalMeshEditorTab.h"
#include "../AssetComboEd.h"
#include "../AssetEditorRegistry.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Engine/Animation/Animation.h>
#include <Engine/Component/Renderer/SkeletalMeshRenderer.h>
#include <Engine/Context.h>
#include <Engine/Mesh/SkeletalMesh.h>

#include <imgui.h>

namespace hyp::ed
{
    namespace
    {
        AssetEditorRegistrar<SkeletalMesh, SkeletalMeshEditorTab> gRegistrar;
    }

    SkeletalMeshEditor::SkeletalMeshEditor(Asset& asset, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser, SkeletalMeshRenderer* previewRenderer) :
        MeshEditorWindow(asset, undoStack, iconProvider, assetBrowser),
        mPreviewRenderer(previewRenderer)
    {
    }

    void SkeletalMeshEditor::onDraw()
    {
        if (!getMesh() || !mPreviewRenderer)
        {
            ImGui::TextDisabled("Skeletal mesh failed to load.");
            return;
        }

        drawMaterialSlots();
        ImGui::Spacing();
        drawAnimation();
        ImGui::Spacing();
        drawSave();
    }

    void SkeletalMeshEditor::drawAnimation()
    {
        ImGui::SeparatorText("Animation Preview");

        AssetManager& assetManager = Context::get().getAssetManager();
        Animation* current = mPreviewRenderer->getAnimation();
        Guid guid = current ? current->getGuid() : Guid();
        if (AssetComboEd("##Animation", assetManager, Animation::staticClass(), true, guid, getAssetBrowser(), getIconProvider()) && guid.isValid())
        {
            Asset* animationAsset = assetManager.getAsset(guid);
            Animation* animation = animationAsset ? animationAsset->getOrLoadRootObject<Animation>() : nullptr;
            if (animation)
                mPreviewRenderer->setAnimation(animation);
        }

        Animation* animation = mPreviewRenderer->getAnimation();
        if (!animation)
        {
            ImGui::TextDisabled("No animation selected.");
            return;
        }

        bool playing = mPreviewRenderer->isPlaying();
        if (ImGui::Checkbox("Playing", &playing))
            mPreviewRenderer->setPlaying(playing);

        float speed = mPreviewRenderer->getPlaybackSpeed();
        if (ImGui::DragFloat("Speed", &speed, 0.01f))
            mPreviewRenderer->setPlaybackSpeed(speed);

        float duration = animation->getDuration();
        float time = mPreviewRenderer->getCurrentTime();
        if (duration > 0.0f && ImGui::SliderFloat("Time", &time, 0.0f, duration, "%.2f s"))
            mPreviewRenderer->setCurrentTime(time);
    }
}
