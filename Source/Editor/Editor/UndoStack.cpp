#include "UndoStack.h"

namespace hyp::ed
{
    void UndoStack::push(std::string_view name, std::function<void()> undo, std::function<void()> redo)
    {
        // 全局递增, Play 期间被整体换掉的几个栈之间修订号不会撞。
        static uint64_t sNextRevision = 0;

        mUndoStack.push_back(Command{ std::string(name), std::move(undo), std::move(redo), ++sNextRevision });
        if (mUndoStack.size() > kMaxDepth)
        {
            mBaseRevision = mUndoStack.front().revision;
            mUndoStack.pop_front();
        }
        mRedoStack.clear();
    }

    void UndoStack::undo()
    {
        if (mUndoStack.empty())
            return;

        Command command = std::move(mUndoStack.back());
        mUndoStack.pop_back();
        command.undo();
        mRedoStack.push_back(std::move(command));
    }

    void UndoStack::redo()
    {
        if (mRedoStack.empty())
            return;

        Command command = std::move(mRedoStack.back());
        mRedoStack.pop_back();
        command.redo();
        mUndoStack.push_back(std::move(command));
    }

    std::string_view UndoStack::peekUndoName() const noexcept
    {
        return mUndoStack.empty() ? std::string_view() : std::string_view(mUndoStack.back().name);
    }

    std::string_view UndoStack::peekRedoName() const noexcept
    {
        return mRedoStack.empty() ? std::string_view() : std::string_view(mRedoStack.back().name);
    }

    void UndoStack::clear() noexcept
    {
        mBaseRevision = getRevision();
        mUndoStack.clear();
        mRedoStack.clear();
        mGestureSnapshots.clear();
    }
}
