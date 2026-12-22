#include "SceneSelection.h"

#include <Engine/Framework/Scene.h>

#include <algorithm>

namespace hyp::ed
{
    void SceneSelection::syncScene(Scene* scene)
    {
        if (mScene != scene)
        {
            mScene = scene;
            clear();
            return;
        }

        if (!mScene)
        {
            clear();
            return;
        }

        std::erase_if(
            mSelectedEntityIds,
            [this](Guid entityId)
            {
                return mScene->findEntity(entityId) == nullptr;
            }
        );
        refreshLastSelected();
        std::erase_if(
            mSelectedFolders,
            [this](HString folderName)
            {
                return mScene->findFolder(folderName) == nullptr;
            }
        );
    }

    void SceneSelection::clear() noexcept
    {
        mSelectedEntityIds.clear();
        mSelectedFolders.clear();
        mLastSelectedEntityId = Guid{};
    }

    void SceneSelection::refreshLastSelected() noexcept
    {
        if (mSelectedEntityIds.contains(mLastSelectedEntityId))
            return;

        mLastSelectedEntityId = mSelectedEntityIds.empty() ? Guid{} : *mSelectedEntityIds.begin();
    }

    void SceneSelection::selectOnly(Guid entityId)
    {
        clear();
        setSelected(entityId, true);
    }

    void SceneSelection::setSelected(Guid entityId, bool selected)
    {
        if (!selected)
        {
            mSelectedEntityIds.erase(entityId);
            refreshLastSelected();
            return;
        }

        if (mSelectedEntityIds.contains(entityId))
        {
            mLastSelectedEntityId = entityId;
            return;
        }
        if (!entityId.isValid() || !mScene || !mScene->findEntity(entityId))
            return;

        mSelectedEntityIds.insert(entityId);
        mLastSelectedEntityId = entityId;
    }

    bool SceneSelection::isSelected(Guid entityId) const noexcept
    {
        return mSelectedEntityIds.contains(entityId);
    }

    void SceneSelection::setFolderSelected(HString folderName, bool selected)
    {
        auto it = std::find(mSelectedFolders.begin(), mSelectedFolders.end(), folderName);
        if (!selected)
        {
            if (it != mSelectedFolders.end())
                mSelectedFolders.erase(it);
            return;
        }

        if (it != mSelectedFolders.end())
            return;
        if (!mScene || !mScene->findFolder(folderName))
            return;

        mSelectedFolders.emplace_back(folderName);
    }

    bool SceneSelection::isFolderSelected(HString folderName) const noexcept
    {
        return std::find(mSelectedFolders.begin(), mSelectedFolders.end(), folderName) != mSelectedFolders.end();
    }

    void SceneSelection::replaceSelectedFolder(HString oldName, HString newName)
    {
        auto it = std::find(mSelectedFolders.begin(), mSelectedFolders.end(), oldName);
        if (it != mSelectedFolders.end())
            *it = newName;
    }

    Entity* SceneSelection::getSingleSelectedEntity() const noexcept
    {
        if (!mScene || mSelectedEntityIds.size() != 1)
            return nullptr;
        return mScene->findEntity(*mSelectedEntityIds.begin());
    }

    Entity* SceneSelection::getLastSelectedEntity() const noexcept
    {
        if (!mScene || !mLastSelectedEntityId.isValid())
            return nullptr;
        return mScene->findEntity(mLastSelectedEntityId);
    }
}
