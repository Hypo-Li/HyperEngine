#include "AssetPreviewWindow.h"
#include "Viewport/OrbitCameraController.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Core/Common/LogSystem.h>
#include <Engine/Component/Environment/SkyBackground.h>
#include <Engine/Component/Light/DirectionalLight.h>
#include <Engine/Component/Light/SkyLight.h>
#include <Engine/Component/Renderer/GlobeRenderer.h>
#include <Engine/Component/Renderer/SplineMeshRenderer.h>
#include <Engine/Component/Renderer/StaticMeshRenderer.h>
#include <Engine/Context.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Material/Material.h>
#include <Engine/Material/MaterialInstance.h>
#include <Engine/Material/MaterialTemplate.h>
#include <Engine/Mesh/StaticMesh.h>

#include <glm/glm.hpp>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace hyp::ed
{
    namespace
    {
        template <typename T>
        T* loadPreviewAsset(const char* path, const char* what)
        {
            if (path[0] == '\0')
            {
                LOG_WARN("Preview asset path for {} is empty, set it in PreviewAssets (AssetPreviewWindow.h)", what);
                return {};
            }

            Asset* asset = Context::get().getAssetManager().getAsset(path);
            T* object = asset ? asset->getOrLoadRootObject<T>() : nullptr;
            if (!object)
                LOG_WARN("Failed to load preview asset '{}' for {}", path, what);
            return object;
        }

        HString makeViewportName(Asset& asset)
        {
            std::string name = "Preview.Viewport." + asset.getRootGuid().toString();
            return HString(std::string_view(name));
        }
    }

    Scene* createPreviewScene()
    {
        Scene* scene = createObject<Scene>(nullptr);

        Entity* lightEntity = scene->createEntity("Light");
        lightEntity->getTransform().setWorldRotationEuler(float3(35.0f, 0.0f, 35.0f));
        lightEntity->addComponent<DirectionalLight>();

        if (Material* skyMaterial = loadPreviewAsset<Material>(PreviewAssets::kSkyMaterial, "sky material"))
        {
            Entity* skyBackgroundEntity = scene->createEntity("SkyBackground");
            skyBackgroundEntity->addComponent<SkyBackground>()->setMaterial(skyMaterial);
        }

        Entity* skyLightEntity = scene->createEntity("SkyLight");
        SkyLight* skyLight = skyLightEntity->addComponent<SkyLight>();
        skyLight->setLightSource(SkyLightSource::Captured_Sky);
        skyLight->setRealTimeCapture(false);

        return scene;
    }

    AssetPreviewWindow::AssetPreviewWindow(Asset& asset, UndoStack& undoStack, Scene* scene) :
        AssetEditorWindow(asset, undoStack, "Preview", ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse),
        mScene(std::move(scene)),
        mSceneRoot(GarbageCollector::get(), mScene),
        mViewport(makeViewportName(asset), CameraControllerType::Orbit)
    {
        setWindowPadding(ImVec2(0.0f, 0.0f));
    }

    void AssetPreviewWindow::frameBounds(const Boxf& bounds)
    {
        frameBounds(Sphered(double3(bounds.getCenter()), glm::length(double3(bounds.getExtent()))));
    }

    void AssetPreviewWindow::frameBounds(const Sphered& bounds)
    {
        double3 center = bounds.getCenter();
        double radius = std::max(bounds.getRadius(), 0.01);

        EditorCamera& camera = mViewport.getCamera();
        float halfFovRadians = glm::radians(camera.getFov()) * 0.5f;
        double distance = radius / std::sin(halfFovRadians) * 1.2;

        camera.setOrientation(float3(0.0f, 1.0f, 0.0f), float3(0.0f, 0.0f, 1.0f));
        camera.setPosition(double3(center.x, center.y - distance, center.z));
        if (auto* orbit = dynamic_cast<OrbitCameraController*>(mViewport.getController()))
            orbit->setTarget(double3(center), distance);
    }

    void AssetPreviewWindow::onVisibilityChanged()
    {
        if (!isVisible())
            mViewport.detachCamera();
    }

    void AssetPreviewWindow::onDraw()
    {
        if (mMaterialPreview)
            updateMaterialPreview();

        if (mMaterialPreview && !mPreviewMessage.empty())
            ImGui::TextUnformatted(mPreviewMessage.c_str());

        ImVec2 availSize = ImGui::GetContentRegionAvail();
        if (availSize.x <= 0.0f || availSize.y <= 0.0f)
            return;

        float deltaTime = ImGui::GetIO().DeltaTime;
        mViewport.draw(mScene, availSize, deltaTime);
        mScene->tick(deltaTime);
    }

    void AssetPreviewWindow::setMaterial(Material* material)
    {
        NoGCGuard guard(GarbageCollector::get());
        if (mMaterial != material && mPreviewEntity)
        {
            mPreviewEntity->setVisible(false);
            mScene->destroyEntity(mPreviewEntity);
            mPreviewEntity = nullptr;
            mPreviewDomain.reset();
            mPreviewUsage.reset();
            mPreviewTemplateRoot.reset();
            mPreviewTemplate = nullptr;
        }
        mMaterialRoot.reset();
        mMaterial = material;
        if (mMaterial)
            mMaterialRoot = std::make_unique<GCScopeRoot>(GarbageCollector::get(), mMaterial);
        mMaterialPreview = true;
    }

    void AssetPreviewWindow::updateMaterialPreview()
    {
        NoGCGuard guard(GarbageCollector::get());
        MaterialTemplate* materialTemplate = dynamic_cast<MaterialTemplate*>(mMaterial);
        if (auto* instance = dynamic_cast<MaterialInstance*>(mMaterial))
            materialTemplate = instance->getTemplate();

        const bool pending = materialTemplate && materialTemplate->getDirtyFlags() != MaterialTemplate::DirtyFlags::None;
        const MaterialDomain domain = materialTemplate ? materialTemplate->getMaterialDomain() : MaterialDomain::Surface;
        const MaterialUsage usage = materialTemplate && domain == MaterialDomain::Surface
            ? materialTemplate->getMaterialUsage() : MaterialUsage::Default;

        if (mPreviewDomain && *mPreviewDomain == domain && mPreviewUsage && *mPreviewUsage == usage && mPreviewTemplate == materialTemplate)
            return;

        if (mPreviewEntity)
        {
            mPreviewEntity->setVisible(false);
            mScene->destroyEntity(mPreviewEntity);
            mPreviewEntity = nullptr;
        }
        mPreviewDomain.reset();
        mPreviewUsage.reset();
        mPreviewTemplateRoot.reset();
        mPreviewTemplate = materialTemplate;
        if (mPreviewTemplate)
            mPreviewTemplateRoot = std::make_unique<GCScopeRoot>(GarbageCollector::get(), mPreviewTemplate);
        if (pending)
        {
            mPreviewMessage = "Apply material changes to update the preview.";
            return;
        }
        if (!mMaterial || !materialTemplate)
        {
            mPreviewMessage = "No material template is available for preview.";
            return;
        }
        if (domain != MaterialDomain::Surface)
        {
            mPreviewMessage = "Preview is not available for this material domain.";
            return;
        }

        mPreviewMessage.clear();
        if (usage == MaterialUsage::Globe)
        {
            mPreviewEntity = mScene->createEntity("Globe");
            GlobeRenderer* renderer = mPreviewEntity->addComponent<GlobeRenderer>();
            renderer->setMaterial(mMaterial);
            frameBounds(renderer->computeBounds().getSphere());
            mPreviewMessage = "Globe preview has no imagery or elevation source.";
        }
        else
        {
            StaticMesh* mesh = loadPreviewAsset<StaticMesh>(PreviewAssets::kMaterialPreviewMesh, "material preview mesh");
            if (!mesh)
            {
                mPreviewMessage = "The material preview mesh is unavailable.";
                return;
            }

            mPreviewEntity = mScene->createEntity("Mesh");
            MeshRenderer* renderer;
            if (usage == MaterialUsage::Spline_Mesh)
            {
                Spline* spline = mPreviewEntity->addComponent<Spline>();
                const Boxf& bounds = mesh->getOrUpdateBounds().getBox();
                spline->addPoint(float3(0.0f, bounds.getMin().y, 0.0f));
                spline->addPoint(float3(0.0f, bounds.getMax().y, 0.0f));
                SplineMeshRenderer* splineRenderer = mPreviewEntity->addComponent<SplineMeshRenderer>();
                splineRenderer->setMesh(mesh);
                splineRenderer->setSpline(spline);
                renderer = splineRenderer;
            }
            else
            {
                StaticMeshRenderer* staticRenderer = mPreviewEntity->addComponent<StaticMeshRenderer>();
                staticRenderer->setMesh(mesh);
                renderer = staticRenderer;
            }
            for (uint32_t slot = 0; slot < renderer->getOverrideMaterialCount(); ++slot)
                renderer->setOverrideMaterial(slot, mMaterial);
            frameBounds(renderer->computeBounds().getSphere());
        }
        mPreviewDomain = domain;
        mPreviewUsage = usage;
    }

    std::unique_ptr<AssetPreviewWindow> createMaterialPreviewWindow(Asset& materialAsset, UndoStack& undoStack)
    {
        Scene* scene = createPreviewScene();
        auto window = std::make_unique<AssetPreviewWindow>(materialAsset, undoStack, scene);

        Material* material = materialAsset.getOrLoadRootObject<Material>();
        window->setMaterial(material);
        return window;
    }
}
