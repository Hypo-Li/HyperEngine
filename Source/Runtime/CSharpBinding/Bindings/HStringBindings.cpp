#include "../ScriptBinding.h"

#include <Core/Common/HString.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>

namespace hyp::cs
{
    namespace
    {
        struct HStringStore final
        {
            std::shared_mutex mutex;
            std::unordered_map<std::string, std::unique_ptr<HString>> values;
            std::unordered_map<uintptr_t, HString*> handles;
        };

        HStringStore& getHStringStore()
        {
            static HStringStore store;
            return store;
        }

        uintptr_t internHString(const char* value)
        {
            if (!value)
                return 0;

            HStringStore& store = getHStringStore();
            std::unique_lock lock(store.mutex);

            const std::string key(value);
            auto it = store.values.find(key);
            if (it != store.values.end())
                return reinterpret_cast<uintptr_t>(it->second.get());

            auto hstring = std::make_unique<HString>(key);
            HString* pointer = hstring.get();
            const uintptr_t handle = reinterpret_cast<uintptr_t>(pointer);
            store.values.emplace(key, std::move(hstring));
            store.handles.emplace(handle, pointer);
            return handle;
        }

    }

    HString* resolveHStringForInput(uintptr_t handle) noexcept
    {
        if (handle == 0)
            return nullptr;

        HStringStore& store = getHStringStore();
        std::shared_lock lock(store.mutex);
        auto it = store.handles.find(handle);
        return it != store.handles.end() ? it->second : nullptr;
    }

    const ScriptBindingModule sHStringBindings("HString", [](ScriptBindingBuilder& api)
    {
        api.function("Intern", [](const char* value) -> uintptr_t
        {
            return internHString(value);
        });
    });
}
