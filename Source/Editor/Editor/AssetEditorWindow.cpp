#include "AssetEditorWindow.h"

#include <Core/Asset/Asset.h>

namespace hyp::ed
{
    namespace
    {
        std::string makeTitle(Asset& asset, const std::string& role, bool dirty)
        {
            if (!role.empty())
                return role;

            std::string title(asset.getName().toStringView());
            if (dirty)
                title += " *";
            return title;
        }

        std::string makeId(Asset& asset, const std::string& role)
        {
            std::string id = asset.getRootGuid().toString();
            if (!role.empty())
                id += "." + role;
            return id;
        }
    }

    AssetEditorWindow::AssetEditorWindow(Asset& asset, UndoStack& undoStack, std::string role, ImGuiWindowFlags flags) :
        EditorWindow(makeTitle(asset, role, false), makeId(asset, role), flags),
        mAsset(asset),
        mUndoStack(undoStack),
        mRole(std::move(role))
    {
    }

    void AssetEditorWindow::draw()
    {
        bool dirty = mAsset.isDirty();
        if (dirty != mLastKnownDirty)
        {
            mLastKnownDirty = dirty;
            setTitle(makeTitle(mAsset, mRole, dirty));
        }
        EditorWindow::draw();
    }
}
