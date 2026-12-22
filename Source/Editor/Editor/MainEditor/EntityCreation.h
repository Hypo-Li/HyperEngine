#pragma once
#include <Core/Common/HString.h>

#include <functional>

namespace hyp
{
    class Entity;
    class Scene;
}

namespace hyp::ed
{
    class SceneSelection;
    class UndoStack;

    // setup 配置完成之后才做快照, 撤销再重做恢复出来的是配置好的完整实体
    Entity* createEntityWithUndo(
        Scene& scene,
        SceneSelection& selection,
        UndoStack& undoStack,
        HString name,
        const std::function<void(Entity&)>& setup
    );
}
