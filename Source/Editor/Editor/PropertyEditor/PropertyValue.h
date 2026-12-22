#pragma once
#include "PropertyPatch.h"

#include <Core/Common/Guid.h>
#include <Core/Reflection/Property.h>

#include <memory>
#include <span>
#include <vector>

namespace hyp
{
    class Class;
}

namespace hyp::ed
{
    class PropertyValue
    {
    public:
        PropertyValue() = default;

        static PropertyValue capture(const Property& property, const void* instance);

        static PropertyValue captureForUndo(const Property& property, const void* instance);

        bool isValid() const noexcept
        {
            return mData != nullptr;
        }

        void* data() const noexcept
        {
            return mData.get();
        }

        void refresh(const void* instance);

        void refreshIdentity();

        void apply(const Property& property, void* instance) const;

        void apply(void* instance) const;

        bool operator==(const PropertyValue& other) const;

    private:
        friend class PropertyDelta;

        enum class Mode : uint8_t
        {
            Value,
            Composite,
            Object_Ref,
        };

        const SnapshotNode& snapshot() const noexcept
        {
            return *static_cast<const SnapshotNode*>(mData.get());
        }

        const Property* mProperty = nullptr;
        Mode mMode = Mode::Value;
        std::shared_ptr<void> mData;
        // 仅 Mode::Object_Ref 使用
        Guid mGuid;
        Class* mClass = nullptr;
    };

    // 一次编辑涉及的多个属性(被编辑的属性和它的 setter 会连带修改的属性)作为一个撤销单元。
    class PropertyValueSet
    {
    public:
        static PropertyValueSet capture(std::span<const Property* const> properties, const void* instance);

        bool isValid() const noexcept;

        std::span<const PropertyValue> values() const noexcept
        {
            return mValues;
        }

        bool operator==(const PropertyValueSet& other) const;

    private:
        std::vector<PropertyValue> mValues;
    };

    // 复合类型的属性只保留变化的节点, 其余属性保留前后整值。
    class PropertyDelta
    {
    public:
        static PropertyDelta between(const PropertyValueSet& before, const PropertyValueSet& after);

        bool empty() const noexcept
        {
            return mItems.empty();
        }

        void apply(void* instance, bool forward) const;

    private:
        struct Item
        {
            const Property* property = nullptr;
            PropertyValue before;
            PropertyValue after;
            std::vector<PatchEntry> patches;
        };

        std::vector<Item> mItems;
    };
}
