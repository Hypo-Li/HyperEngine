#pragma once
#include <Core/Common/Api.h>
#include "../Special.h"
#include "../../Common/ObjSoftRef.h"

namespace hyp
{
    template <typename T>
    struct container_traits<TObjSoftRef<T>> {
        using type = T;
    };

    // 跟 StdOptional/TStdOptional<T> 一个套路: HypObjSoftRef 是不依赖 T 的抽象基类, 给 Serializer
    // 之类只知道 Case::HypObjSoftRef、不知道具体 T 的调用方用; THypObjSoftRef<T> 才是每个 T 各自的实现。
    class HYP_TYPE_API HypObjSoftRef : public Special
    {
    public:
        virtual Guid getGuid(const void* instance) const = 0;
        virtual Class* getClass(const void* instance) const = 0;
        virtual Class* getDeclaredClass() const = 0;
        virtual void set(void* instance, Guid guid, Class* clazz) const = 0;
        virtual Object* resolve(const void* instance) const = 0;

    protected:
        HypObjSoftRef(HString name, size_t size) : Special(name, size, Case::HypObjSoftRef) {}
    };

    template <ObjectType T>
    class THypObjSoftRef : public HypObjSoftRef
    {
        friend struct TSpecialReflector<TObjSoftRef<T>>;
    public:
        virtual void construct(void* instance) const override
        {
            std::construct_at(static_cast<TObjSoftRef<T>*>(instance));
        }

        virtual void destruct(void* instance) const override
        {
            std::destroy_at(static_cast<TObjSoftRef<T>*>(instance));
        }

        virtual bool compare(const void* lhs, const void* rhs) const override
        {
            return *static_cast<const TObjSoftRef<T>*>(lhs) == *static_cast<const TObjSoftRef<T>*>(rhs);
        }

        virtual Guid getGuid(const void* instance) const override
        {
            return static_cast<const TObjSoftRef<T>*>(instance)->getGuid();
        }

        virtual Class* getClass(const void* instance) const override
        {
            return static_cast<const TObjSoftRef<T>*>(instance)->getClass();
        }

        virtual Class* getDeclaredClass() const override
        {
            return Reflection::getClass<T>();
        }

        virtual void set(void* instance, Guid guid, Class* clazz) const override
        {
            static_cast<TObjSoftRef<T>*>(instance)->set(guid, clazz);
        }

        virtual Object* resolve(const void* instance) const override
        {
            return static_cast<const TObjSoftRef<T>*>(instance)->resolve();
        }

    private:
        THypObjSoftRef() : HypObjSoftRef(getName(), sizeof(TObjSoftRef<T>)) {}

        static HString getName()
        {
            std::string name = "TObjSoftRef<" + std::string(Reflection::getType<T>()->getName().toStringView()) + ">";
            return HString(name);
        }
    };

    template <typename T> requires is_instance_of_v<T, TObjSoftRef>
    struct TSpecialReflector<T>
    {
        static Type* create() { return new THypObjSoftRef<container_traits_t<T>>(); }
    };
}
