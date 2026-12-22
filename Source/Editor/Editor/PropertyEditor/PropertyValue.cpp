#include "PropertyValue.h"

#include <Core/Common/LogSystem.h>
#include <Core/Object/Object.h>
#include <Core/Object/GarbageCollector.h>
#include <Core/Reflection/Class.h>
#include <Core/Reflection/Reflection.h>

#include <algorithm>

namespace hyp::ed
{
    namespace
    {
        Object* readObjectSlot(const void* slot) noexcept
        {
            return *static_cast<Object* const*>(slot);
        }

        bool applyElementwise(const Property& property, void* instance, const void* data)
        {
            Type* type = property.getDeclaredType();
            if (type->getKind() != Type::Kind::Special || static_cast<Special*>(type)->getCase() != Special::Case::StdVector)
                return false;

            auto* vector = static_cast<StdVector*>(type);
            const void* live = property.getValuePtr(static_cast<const void*>(instance));
            const size_t count = vector->getElementCount(live);
            if (count != vector->getElementCount(data))
                return false;

            Type* elementType = vector->getElementType();
            for (size_t i = 0; i < count; ++i)
            {
                const void* incoming = vector->getElementPtr(data, i);
                const void* existing = vector->getElementPtr(live, i);
                // Class 类型的元素槽位里放的是指针, 比指针身份。
                const bool same = elementType->getKind() == Type::Kind::Class
                    ? readObjectSlot(incoming) == readObjectSlot(existing)
                    : elementType->compare(incoming, existing);
                if (!same && !property.setElementValue(instance, i, incoming))
                    return false;
            }
            return true;
        }

        void commitValue(const Property& property, void* instance, const void* data)
        {
            if (applyElementwise(property, instance, data))
                return;

            property.setValue(instance, data);
        }
    }

    PropertyValue PropertyValue::capture(const Property& property, const void* instance)
    {
        PropertyValue value;
        value.mProperty = &property;
        value.mMode = property.getDeclaredType()->getKind() == Type::Kind::Class ? Mode::Object_Ref : Mode::Value;
        value.mData = property.snapshot(instance);
        value.refreshIdentity();
        return value;
    }

    PropertyValue PropertyValue::captureForUndo(const Property& property, const void* instance)
    {
        Type* type = property.getDeclaredType();
        if (property.getDeclaredType()->getKind() != Type::Kind::Class && isCompositeType(type))
        {
            PropertyValue value;
            value.mProperty = &property;
            value.mMode = Mode::Composite;
            value.mData = std::make_shared<SnapshotNode>(snapshotComposite(type, property.getValuePtr(instance)));
            return value;
        }

        return capture(property, instance);
    }

    void PropertyValue::refresh(const void* instance)
    {
        if (!mProperty || !mData)
            return;

        mProperty->getValue(instance, mData.get());
        refreshIdentity();
    }

    void PropertyValue::refreshIdentity()
    {
        if (!mProperty || !mData || mMode != Mode::Object_Ref)
            return;

        Object* object = readObjectSlot(mData.get());
        mGuid = object ? object->getGuid() : Guid();
        mClass = object ? object->getClass() : nullptr;
    }

    void PropertyValue::apply(const Property& property, void* instance) const
    {
        if (!mData || mMode == Mode::Composite)
            return;

        if (mMode == Mode::Object_Ref)
        {
            NoGCGuard guard(GarbageCollector::get());
            Object* object = nullptr;
            if (!resolveObjectReference(mGuid, mClass, object))
                return;

            property.setValue(instance, &object);
            return;
        }

        commitValue(property, instance, mData.get());
    }

    void PropertyValue::apply(void* instance) const
    {
        if (mProperty)
            apply(*mProperty, instance);
    }

    bool PropertyValue::operator==(const PropertyValue& other) const
    {
        if (mProperty != other.mProperty)
            return false;
        if (!mData || !other.mData)
            return !mData && !other.mData;

        if (mMode == Mode::Object_Ref)
            return mGuid == other.mGuid;

        if (mMode == Mode::Composite)
        {
            std::vector<PatchEntry> patches;
            diffSnapshots(snapshot(), other.snapshot(), patches);
            return patches.empty();
        }

        return mProperty->getDeclaredType()->compare(mData.get(), other.mData.get());
    }

    PropertyValueSet PropertyValueSet::capture(std::span<const Property* const> properties, const void* instance)
    {
        PropertyValueSet group;
        group.mValues.reserve(properties.size());
        for (const Property* property : properties)
            group.mValues.push_back(PropertyValue::captureForUndo(*property, instance));
        return group;
    }

    bool PropertyValueSet::isValid() const noexcept
    {
        return !mValues.empty() && std::all_of(mValues.begin(), mValues.end(), [](const PropertyValue& value) { return value.isValid(); });
    }

    bool PropertyValueSet::operator==(const PropertyValueSet& other) const
    {
        return mValues == other.mValues;
    }

    PropertyDelta PropertyDelta::between(const PropertyValueSet& before, const PropertyValueSet& after)
    {
        PropertyDelta delta;
        const std::span<const PropertyValue> beforeValues = before.values();
        const std::span<const PropertyValue> afterValues = after.values();
        const size_t count = std::min(beforeValues.size(), afterValues.size());
        for (size_t i = 0; i < count; ++i)
        {
            const PropertyValue& beforeValue = beforeValues[i];
            const PropertyValue& afterValue = afterValues[i];

            Item item;
            item.property = beforeValue.mProperty;
            if (beforeValue.mMode == PropertyValue::Mode::Composite && afterValue.mMode == PropertyValue::Mode::Composite)
            {
                diffSnapshots(beforeValue.snapshot(), afterValue.snapshot(), item.patches);
                if (item.patches.empty())
                    continue;
            }
            else
            {
                if (beforeValue == afterValue)
                    continue;

                item.before = beforeValue;
                item.after = afterValue;
            }
            delta.mItems.push_back(std::move(item));
        }
        return delta;
    }

    void PropertyDelta::apply(void* instance, bool forward) const
    {
        for (const Item& item : mItems)
        {
            if (item.patches.empty())
            {
                (forward ? item.after : item.before).apply(*item.property, instance);
                continue;
            }

            std::shared_ptr<void> value = buildPatchedValue(*item.property, instance, item.patches, forward);
            if (!value)
            {
                LOG_WARN("Property undo/redo skipped: the edited element no longer exists or its asset is missing");
                continue;
            }
            commitValue(*item.property, instance, value.get());
        }
    }
}
