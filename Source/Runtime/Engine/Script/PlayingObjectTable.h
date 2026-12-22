#pragma once
#include <Core/Common/Api.h>

#include <Core/Object/Object.h>

#include <unordered_map>

namespace hyp
{
    class HYP_API PlayingObjectTable
    {
    public:
        ~PlayingObjectTable();
        // scope 是创建者 ScriptExecutor 的句柄, 空则只能手动释放
        ObjectHandle create(Class* clazz, ObjectHandle scope);

        bool release(ObjectHandle handle);

        void releaseScope(ObjectHandle scope);

        void releaseAll();

        size_t size() const noexcept
        {
            return mEntries.size();
        }

    private:
        struct Entry
        {
            Object* object = nullptr;
            ObjectHandle scope;
        };

        std::unordered_map<Object*, Entry> mEntries;
    };
}
