#pragma once

#include <string>
#include <unordered_map>

namespace hyp::cs
{
    class ScriptBindingRegistry final
    {
    public:
        static ScriptBindingRegistry& get() noexcept;

        static void* resolve(const char* name) noexcept;

        static const char* nameOf(void* function) noexcept;

        void add(std::string name, void* function);

        void reportFailure(void* function) noexcept
        {
            if (!mFailedFunction)
                mFailedFunction = function;
        }

        void** getFailureSlot() noexcept
        {
            return &mFailedFunction;
        }

    private:
        std::unordered_map<std::string, void*> mFunctions;
        void* mFailedFunction = nullptr;
    };
}
