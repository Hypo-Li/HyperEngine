#pragma once
#include "AssetEditorWindow.h"
#include "Viewport/SceneViewport.h"

#include <Core/Math/Box.h>
#include <Core/Math/Sphere.h>
#include <Core/Object/GarbageCollector.h>
#include <Engine/Framework/Scene.h>
#include <Engine/Material/Material.h>
#include <Engine/Material/MaterialTemplate.h>
#include <RenderBase/MaterialTypes.h>

#include <memory>
#include <optional>

namespace hyp::ed
{
    class UndoStack;

    // 所有预览场景需要用户指定的资产路径, 留空表示不创建对应的实体。
    namespace PreviewAssets
    {
        inline constexpr const char* kSkyMaterial = "Engine/Editor/Materials/PreviewSky";
        inline constexpr const char* kMaterialPreviewMesh = "Engine/Editor/Meshes/Sphere";
        inline constexpr const char* kSkyEnvironmentMap = "Engine/Editor/Textures/HDRI_Paul_Lobe_Haus";
    }

    inline constexpr float kMeshDetailsPaneRatio = 0.25f;
    inline constexpr float kMaterialDetailsPaneRatio = 0.6f;

    Scene* createPreviewScene();

    class AssetPreviewWindow final : public AssetEditorWindow
    {
    public:
        AssetPreviewWindow(Asset& asset, UndoStack& undoStack, Scene* scene);

        Scene& getScene() noexcept
        {
            return *mScene;
        }

        void frameBounds(const Boxf& bounds);
        void frameBounds(const Sphered& bounds);

        void setMaterial(Material* material);

    protected:
        void onDraw() override;
        void onVisibilityChanged() override;

    private:
        void updateMaterialPreview();

        Scene* mScene = nullptr;
        GCScopeRoot mSceneRoot;
        SceneViewport mViewport;
        Material* mMaterial = nullptr;
        MaterialTemplate* mPreviewTemplate = nullptr;
        std::unique_ptr<GCScopeRoot> mMaterialRoot;
        std::unique_ptr<GCScopeRoot> mPreviewTemplateRoot;
        Entity* mPreviewEntity = nullptr;
        std::optional<MaterialDomain> mPreviewDomain;
        std::optional<MaterialUsage> mPreviewUsage;
        std::string mPreviewMessage;
        bool mMaterialPreview = false;
    };

    std::unique_ptr<AssetPreviewWindow> createMaterialPreviewWindow(Asset& materialAsset, UndoStack& undoStack);
}
