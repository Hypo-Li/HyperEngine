#pragma once
#include <Core/Common/Api.h>
#include <cstdlib>
#include <functional>
#include "../Common/EnumBitwise.h"
#include "../Common/Guid.h"
#include "../Common/LogSystem.h"
#include "ObjectDefines.h"
#include "../Reflection/Reflection.h"

#define REFLECT_CLASS(ClassName) \
    friend class Reflection; \
    static Class* sClass; \
public: \
    static Class* staticClass(); \
    virtual Class* getClass() const;

#define REGISTER_CLASS(ClassName) \
    Class* ClassName::sClass = Reflection::getClass<ClassName>(); \
    Class* ClassName::staticClass() { return sClass ? sClass : Reflection::getClass<ClassName>(); } \
    Class* ClassName::getClass() const { return staticClass(); }

namespace hyp
{
    class Object;

    // Guid 自己的反射注册声明放在这里, 不放 Guid.h(会导致 Guid.h 反过来 include Reflection.h,
    // 形成循环), 也不放 Reflection.h(反射系统自己的通用文件不该认识 Guid 这种具体类型)。
    // Object.h 本来就有 Guid 类型的成员、也同时 include 了 Guid.h 和 Reflection.h, 是两者
    // 真正打交道的地方。
    template <> HYP_API Type* Reflection::createType<Guid>();

    template <ObjectType T>
    T* createObject(Object* owner, ObjectFlags flags);

    template <ObjectType T>
    T* createDefaultObject();

    HYP_API Object* createObject(Class* clazz, Object* owner, ObjectFlags flags = ObjectFlags::None);

    HYP_API Object* createObject(HString className, Object* owner, ObjectFlags flags = ObjectFlags::None);

    // Only for reconstructing a previously-serialized Object during deserialization,
    // where the guid must match what was originally exported. Not for general use.
    HYP_API Object* restoreObject(Class* clazz, Object* owner, Guid guid, ObjectFlags flags = ObjectFlags::Load);

    HYP_API void destroyObject(Object* object) noexcept;

    // Destructs and reconstructs an existing Object at the same address, preserving its
    // guid/owner/handle. Only for Prefab instance sync where external
    // raw pointers to this exact object must keep working. Not for general use.
    HYP_API void rebuildObject(Object* object) noexcept;

    class HYP_API Object
    {
        friend class GarbageCollector;
        template <ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ> friend class TClass;
        template <ObjectType T>
        friend T* createDefaultObject();

        friend HYP_API Object* createObject(Class* clazz, Object* owner, ObjectFlags flags);

        friend HYP_API Object* restoreObject(Class* clazz, Object* owner, Guid guid, ObjectFlags flags);

        friend HYP_API void destroyObject(Object* object) noexcept;

        friend HYP_API void rebuildObject(Object* object) noexcept;

        friend class Reflection;
        static Class* sClass;
    public:
        static Class* staticClass();
        virtual Class* getClass() const;
        Object() noexcept;

        Object(const Object&) = delete;

        virtual ~Object() noexcept;

        Object& operator=(const Object&) = delete;

        Guid getGuid() const noexcept
        {
            return mGuid;
        }

        Object* getOwner() const noexcept
        {
            return mOwner;
        }

        void detachFromOwner() noexcept { mOwner = nullptr; }

        const Object* getRoot() const noexcept;

        Object* getRoot() noexcept;

        ObjectFlags getFlags() const noexcept
        {
            return mFlags;
        }

        ObjectHandle getHandle() const noexcept
        {
            return mHandle;
        }

        virtual void preDestroy();
        virtual void visitObjectReferences(ObjectReferenceVisitor& visitor) const;
        // 生命周期入口使用此函数，确保虚函数最多调用一次。
        void invokePreDestroy();

        void retire();
        static void retireObjects(std::span<Object* const> roots);

        virtual void preSave();

        virtual void postSave();

        virtual void postLoad();

        virtual void finalizeLoad();

        virtual void postCopy();

        virtual void finalizeCopy();

    private:
        Guid mGuid;
        Object* mOwner;
        ObjectFlags mFlags;
        // 0 表示尚未在任何 GC 轮次中被标记；放在 mFlags 后以填充对齐空隙。
        uint32_t mGCMarkEpoch = 0;
        ObjectHandle mHandle;

        static void pushConstructionContext(Object* owner, ObjectFlags flags, ObjectHandle handle, Guid guid);
        static void popConstructionContext();
    };

    template <ObjectType T>
    T* createObject(Object* owner, ObjectFlags flags)
    {
        if constexpr (std::is_abstract_v<T>)
            return nullptr;
        else
            return static_cast<T*>(createObject(T::staticClass(), owner, flags));
    }

    template <ObjectType T>
    T* createDefaultObject()
    {
        if constexpr (std::is_abstract_v<T>)
        {
            return nullptr;
        }
        else
        {
            T* object = static_cast<T*>(std::malloc(sizeof(T)));
            Object::pushConstructionContext(nullptr, ObjectFlags::Default_Object, {}, Guid::newGuid());
            std::construct_at(object);
            Object::popConstructionContext();
            return object;
        }
    }

    template <> HYP_API Type* Reflection::createType<Object>();
}
