#include "Class.h"
namespace hyp
{
    template<ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    inline void TClass<T, Base, ALLOC_FREQ>::construct(void* instance) const
    {
        if constexpr (!std::is_abstract_v<T>)
        {
            std::construct_at(static_cast<T*>(instance));
        }
    }

    template<ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    inline void TClass<T, Base, ALLOC_FREQ>::destruct(void* instance) const
    {
        if constexpr (!std::is_abstract_v<T>)
        {
            std::destroy_at(static_cast<T*>(instance));
        }
    }

    template <ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    bool TClass<T, Base, ALLOC_FREQ>::compare(const void* instance1, const void* instance2) const
    {
        if constexpr (Comparable<T, T>)
            return *static_cast<const T*>(instance1) == *static_cast<const T*>(instance2);
        else
        {
            Class* clazz = const_cast<Class*>(static_cast<const Class*>(this));
            while (clazz)
            {
                for (const Property* prop : clazz->getProperties())
                    if (!prop->compare(instance1, instance2))
                        return false;

                clazz = clazz->getBaseClass();
            }
            return true;
        }
    }

    // 仅在标记轮次回绕时清零轮次，以及按指定轮次收集未标记的活跃对象。
    template<ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    void TClass<T, Base, ALLOC_FREQ>::clearGCMarks() noexcept
    {
        mObjectMemoryPool.forEachActive([](T* value) { Object* object = value; object->mGCMarkEpoch = 0; });
    }

    template<ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    void TClass<T, Base, ALLOC_FREQ>::collectUnmarkedActive(std::vector<Object*>& out, uint32_t markEpoch) const
    {
        mObjectMemoryPool.forEachActive([&](T* value) { Object* object = value; if (object->mGCMarkEpoch != markEpoch) out.push_back(object); });
    }

    template<ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    inline T* TClass<T, Base, ALLOC_FREQ>::allocate(ObjectHandle& handle)
    {
        handle.clazz = this;
        return mObjectMemoryPool.allocate(handle);
    }

    template<ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    inline void TClass<T, Base, ALLOC_FREQ>::free(ObjectHandle handle)
    {
        assert(handle.clazz == this);
        mObjectMemoryPool.free(handle);
    }

    template<ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    inline bool TClass<T, Base, ALLOC_FREQ>::isValid(ObjectHandle handle) const noexcept
    {
        return handle.clazz == this && mObjectMemoryPool.isValid(handle);
    }

    template<ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    inline Object* TClass<T, Base, ALLOC_FREQ>::resolve(ObjectHandle handle) const noexcept
    {
        return handle.clazz == this ? filterRetired(mObjectMemoryPool.resolve(handle)) : nullptr;
    }

    template <ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    template <typename Declared>
    TProperty<Declared, T>* TClass<T, Base, ALLOC_FREQ>::addProperty(HString name, Declared T::* memberPtr, CopyPolicy copyPolicy, PropertyFlags flags)
    {
        TProperty<Declared, T>* property = new TProperty<Declared, T>(name, memberPtr, copyPolicy, flags);
        mProperties.emplace_back(property);
        return property;
    }

    template<ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    inline bool TClass<T, Base, ALLOC_FREQ>::isAbstract() const noexcept
    {
        return std::is_abstract_v<T>;
    }

    template <ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    TClass<T, Base, ALLOC_FREQ>::TClass(HString name)
        : Class(name, sizeof(T), findBaseClass(), createDefaultObject<T>())
    {
        if constexpr (!std::is_same_v<T, Object>)
            addDerivedToBase(getBaseClass(), this);
    }

    template <ObjectType T, ObjectType Base, AllocateFrequency ALLOC_FREQ>
    Class* TClass<T, Base, ALLOC_FREQ>::findBaseClass()
    {
        if constexpr (std::is_same_v<T, Object>)
            return nullptr;
        else
            return static_cast<Class*>(Reflection::getType<Base>());
    }
}
