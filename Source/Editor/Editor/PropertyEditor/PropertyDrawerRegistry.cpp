#include "PropertyDrawer.h"

namespace hyp::ed
{
    PropertyDrawerRegistry& PropertyDrawerRegistry::get()
    {
        static PropertyDrawerRegistry instance;
        return instance;
    }

    void PropertyDrawerRegistry::registerPropertyDrawer(Class* declaringClass, HString propertyName, PropertyDrawFn drawer)
    {
        mPropertyDrawers[declaringClass][propertyName] = std::move(drawer);
    }

    void PropertyDrawerRegistry::registerTypeDrawer(Type* type, PropertyDrawFn drawer)
    {
        mTypeDrawers[type] = std::move(drawer);
    }

    void PropertyDrawerRegistry::registerGroupDrawer(Class* declaringClass, HString propertyName, GroupDrawFn drawer)
    {
        mGroupDrawers[declaringClass][propertyName] = std::move(drawer);
    }

    const GroupDrawFn* PropertyDrawerRegistry::findGroupDrawer(const Class* declaringClass, HString propertyName) const
    {
        auto classIt = mGroupDrawers.find(declaringClass);
        if (classIt == mGroupDrawers.end())
            return nullptr;

        auto it = classIt->second.find(propertyName);
        return it != classIt->second.end() ? &it->second : nullptr;
    }

    const PropertyDrawFn* PropertyDrawerRegistry::findPropertyDrawer(const Class* declaringClass, HString propertyName) const
    {
        auto classIt = mPropertyDrawers.find(declaringClass);
        if (classIt == mPropertyDrawers.end())
            return nullptr;

        auto it = classIt->second.find(propertyName);
        return it != classIt->second.end() ? &it->second : nullptr;
    }

    const PropertyDrawFn* PropertyDrawerRegistry::findTypeDrawer(const Type* type) const
    {
        auto it = mTypeDrawers.find(type);
        return it != mTypeDrawers.end() ? &it->second : nullptr;
    }
}
