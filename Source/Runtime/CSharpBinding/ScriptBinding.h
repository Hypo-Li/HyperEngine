#pragma once

#include "ScriptBindingRegistry.h"

#include <Core/Asset/AssetManager.h>
#include <Core/Object/Object.h>
#include <Core/Reflection/Class.h>
#include <Engine/Context.h>

#include <cassert>
#include <string>
#include <string_view>
#include <type_traits>

namespace hyp::cs
{
    // bool marshals as a 4-byte BOOL through unmanaged function pointers, so it is not blittable.
    template <typename T>
    concept ScriptInteropType = std::is_trivially_copyable_v<T> && !std::is_same_v<std::remove_cv_t<T>, bool>;

    template <typename T>
    concept ScriptReturnType = std::is_void_v<T> || ScriptInteropType<T>;

    inline ObjectHandle toScriptHandle(const Object* object) noexcept
    {
        return object ? object->getHandle() : ObjectHandle{};
    }

    inline const char* toScriptString(std::string_view value)
    {
        thread_local std::string scratch;
        scratch.assign(value);
        return scratch.c_str();
    }

    template <typename T>
    struct ScriptTargetTraits;

    template <ObjectType T>
    struct ScriptTargetTraits<T>
    {
        using Handle = ObjectHandle;

        static T* resolve(ObjectHandle handle) noexcept
        {
            Class* clazz = handle.clazz;
            if (!clazz)
                return nullptr;
            assert(clazz->isDerivedFrom(T::staticClass()));
            return static_cast<T*>(clazz->resolve(handle));
        }
    };

    template <>
    struct ScriptTargetTraits<Asset>
    {
        using Handle = Guid;

        static Asset* resolve(Guid guid) noexcept
        {
            return Context::get().getAssetManager().getAsset(guid);
        }
    };

    namespace script_binding_detail
    {
        template <typename F, typename Signature, bool ReportInvalid>
        struct MethodThunk;

        template <typename F, bool ReportInvalid, typename C, typename R, typename Target, typename... Args>
        struct MethodThunk<F, R (C::*)(Target&, Args...) const, ReportInvalid>
        {
            using Traits = ScriptTargetTraits<std::remove_cv_t<Target>>;

            static_assert(requires { typename Traits::Handle; },
                "A script method must take an Object-derived or Asset reference as its first parameter.");
            static_assert(ScriptReturnType<R>, "Script binding return type is not blittable.");
            static_assert((ScriptInteropType<Args> && ...), "Script binding parameter type is not blittable.");

            static R invoke(typename Traits::Handle handle, Args... args) noexcept
            {
                Target* target = Traits::resolve(handle);
                if (!target)
                {
                    if constexpr (ReportInvalid)
                        ScriptBindingRegistry::get().reportFailure(reinterpret_cast<void*>(&invoke));
                    return R();
                }
                return F{}(*target, args...);
            }
        };

        template <typename F, typename Signature>
        struct FunctionThunk;

        template <typename F, typename C, typename R, typename... Args>
        struct FunctionThunk<F, R (C::*)(Args...) const>
        {
            static_assert(ScriptReturnType<R>, "Script binding return type is not blittable.");
            static_assert((ScriptInteropType<Args> && ...), "Script binding parameter type is not blittable.");

            static R invoke(Args... args) noexcept
            {
                return F{}(args...);
            }
        };
    }

    class ScriptBindingBuilder final
    {
    public:
        explicit ScriptBindingBuilder(std::string_view moduleName)
            : mModuleName(moduleName)
        {
        }

        template <typename F>
        void method(std::string_view name, F)
        {
            using Thunk = script_binding_detail::MethodThunk<F, decltype(&F::operator()), true>;
            add(name, reinterpret_cast<void*>(&Thunk::invoke));
        }

        template <typename F>
        void probe(std::string_view name, F)
        {
            using Thunk = script_binding_detail::MethodThunk<F, decltype(&F::operator()), false>;
            add(name, reinterpret_cast<void*>(&Thunk::invoke));
        }

        template <typename F>
        void function(std::string_view name, F)
        {
            using Thunk = script_binding_detail::FunctionThunk<F, decltype(&F::operator())>;
            add(name, reinterpret_cast<void*>(&Thunk::invoke));
        }

    private:
        void add(std::string_view name, void* function)
        {
            ScriptBindingRegistry::get().add(std::string(mModuleName) + "." + std::string(name), function);
        }

        std::string_view mModuleName;
    };

    class ScriptBindingModule final
    {
    public:
        ScriptBindingModule(std::string_view name, void (*define)(ScriptBindingBuilder&))
        {
            ScriptBindingBuilder builder(name);
            define(builder);
        }
    };
}
