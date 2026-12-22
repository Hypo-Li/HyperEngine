#include "PlayingObjectTable.h"

#include <Core/Common/LogSystem.h>
#include <Core/Reflection/Class.h>
#include <Core/Object/GarbageCollector.h>

#include <map>
#include <string>
#include <vector>

namespace hyp
{
    namespace
    {
        std::string describe(const std::map<std::string, size_t>& countsByClass)
        {
            std::string text;
            for (const auto& [className, count] : countsByClass)
            {
                if (!text.empty())
                    text += ", ";
                text += className + " x" + std::to_string(count);
            }
            return text;
        }
    }

    PlayingObjectTable::~PlayingObjectTable()
    {
        for (const auto& [object, entry] : mEntries)
            GarbageCollector::get().removeRoot(object);
    }

    ObjectHandle PlayingObjectTable::create(Class* clazz, ObjectHandle scope)
    {
        if (!clazz || clazz->isAbstract())
        {
            LOG_WARN("Cannot create a playing object of a class that is null or abstract");
            return ObjectHandle{};
        }

        Object* object = createObject(clazz, nullptr);
        if (!object)
            return ObjectHandle{};

        Object* key = object;
        const ObjectHandle handle = object->getHandle();
        mEntries.emplace(key, Entry{ object, scope });
        GarbageCollector::get().addRoot(key);
        return handle;
    }

    bool PlayingObjectTable::release(ObjectHandle handle)
    {
        Object* object = handle.clazz ? handle.clazz->resolve(handle) : nullptr;
        const auto it = object ? mEntries.find(object) : mEntries.end();
        if (it == mEntries.end())
            return false;

        GarbageCollector::get().removeRoot(object);
        mEntries.erase(it);
        return true;
    }

    void PlayingObjectTable::releaseScope(ObjectHandle scope)
    {
        if (!scope.clazz)
            return;

        for (auto it = mEntries.begin(); it != mEntries.end();)
        {
            if (it->second.scope == scope)
            {
                GarbageCollector::get().removeRoot(it->first);
                it = mEntries.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    void PlayingObjectTable::releaseAll()
    {
        if (mEntries.empty())
            return;

        std::map<std::string, size_t> manual;
        for (const auto& [object, entry] : mEntries)
        {
            if (!entry.scope.clazz)
                ++manual[entry.object->getClass()->getName().toCString()];
        }

        if (!manual.empty())
            LOG_WARN("Playing objects were not released by their scripts: {}", describe(manual));

        for (auto& [object, entry] : mEntries)
        {
            GarbageCollector::get().removeRoot(object);
        }
        mEntries.clear();
    }
}
