#include "SceneSettings.h"
#include "../PropertyEditor/PropertyEditor.h"

#include <Engine/Engine.h>
#include <Engine/Framework/Scene.h>

#include <HypImGui/IconsMaterialSymbols.h>

#include <imgui.h>

namespace hyp::ed
{
    SceneSettings::SceneSettings(Engine& engine, UndoStack& undoStack, ThumbnailProvider& iconProvider, AssetBrowser& assetBrowser) :
        EditorWindow("Scene Settings", "SceneSettings"),
        mEngine(engine),
        mUndoStack(undoStack),
        mIconProvider(iconProvider),
        mAssetBrowser(assetBrowser)
    {
        setIcon(ICON_MS_SETTINGS);
    }

    void SceneSettings::onDraw()
    {
        Scene* scene = mEngine.getScene();
        if (!scene)
        {
            ImGui::TextDisabled("No Scene");
            return;
        }

        PropertyEditContext context{
            *scene,
            [this]() -> Object* { return mEngine.getScene(); },
            mUndoStack,
            mAssetBrowser,
            mIconProvider
        };
        if (drawObjectProperties(context, "SceneProperties") == 0)
            ImGui::TextDisabled("No editable properties.");
    }
}
