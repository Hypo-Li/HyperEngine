#pragma once
#include <Core/Object/Object.h>
#include <Core/Reflection/Class.h>

#include <functional>

namespace hyp::ed
{
    class UndoStack;
    class AssetBrowser;
    class ThumbnailProvider;

    struct PropertyEditContext
    {
        Object& object;

        // undo 闭包借它按稳定身份现查对象, 对象不存在时返回空。
        std::function<Object*()> resolveObject;

        UndoStack& undoStack;
        AssetBrowser& assetBrowser;
        ThumbnailProvider& thumbnailProvider;

        std::function<bool(HString)> isOverridden;
        std::function<void(HString, bool)> setOverridden;
        std::function<bool(HString)> revertOverride;
        std::function<bool(HString)> applyOverride;
        std::function<void()> deferredAction;
    };

    // stopBefore 及其基类的属性不画; 布局按对象的类缓存, 同一个类传入的 stopBefore 必须一致。
    int drawObjectProperties(PropertyEditContext& context, const char* strId, const Class* stopBefore = nullptr);
}
