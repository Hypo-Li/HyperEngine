#pragma once
#include <Core/Common/Api.h>
#include "Type.h"
#include "../Object/ObjectDefines.h"
#include "PropertyAttribute.h"
#include "../Common/EnumBitwise.h"

#include <functional>
#include <memory>
#include <type_traits>
#include <vector>

namespace hyp
{
    enum class CopyPolicy
    {
        Ignore,
        Shallow,
        Deep,
    };

    enum class PropertyFlags : uint32_t
    {
        None        = 0,
        // 只在 Archive::isCooking() 为真时才写——cook 阶段才产出的派生数据(平时编辑期
        // 这个字段是空的/用不上, 不需要出现在编辑资产里)
        Cook_Only   = 1 << 0,
        // 只在 Archive::isCooking() 为假时才写——只供编辑期使用的数据, 不进 cook 产物
        Edit_Only = 1 << 1,
        Non_Owning = 1 << 2,
    };
    ENABLE_ENUM_CLASS_BITWISE(PropertyFlags)

    class HYP_TYPE_API Property
    {
    public:
        HString getName() const noexcept
        {
            return mName;
        }

        CopyPolicy getCopyPolicy() const noexcept
        {
            return mCopyPolicy;
        }

        PropertyFlags getFlags() const noexcept
        {
            return mFlags;
        }

        virtual Type* getDeclaredType() const = 0;

        // 纯字节写入, 不触发这个属性可能挂着的真正 setter 的任何副作用——Copier/Serializer/
        // PrefabInstance 同步这些地方要的就是这个保证(对象这时候往往还没准备好被"正常调用"),
        // 必须显式调这个, 不能用下面的 setValue()。
        virtual void setRawValue(void* instance, const void* value) const = 0;

        // 交互式编辑场景用: 这个属性如果通过 TProperty::setCustomSetter() 挂了真正的 setter,
        // 就调它(该起的副作用照起); 没挂就是 setRawValue() 的同义词。基类默认就是退化成
        // setRawValue(), 只有 TProperty 在挂了自定义 setter 时才会覆盖出不一样的行为。
        virtual void setValue(void* instance, const void* value) const
        {
            setRawValue(instance, value);
        }

        // 没有挂元素 setter 时返回 false, 什么都不做。
        virtual bool setElementValue(void* instance, size_t index, const void* element) const
        {
            return false;
        }

        virtual void getValue(const void* instance, void* value) const = 0;
        virtual void* getValuePtr(void* instance) const = 0;
        virtual const void* getValuePtr(const void* instance) const = 0;
        virtual bool compare(const void* instance1, const void* instance2) const = 0;

        virtual void visitObjectReferences(const void* instance, ObjectReferenceVisitor& visitor) const = 0;

        // Declared 不可拷贝构造时返回空。
        virtual std::shared_ptr<void> snapshot(const void* instance) const = 0;

        template <typename A>
        const A* findAttribute() const noexcept
        {
            for (const attr::Attribute& attribute : mAttributes)
            {
                if (const A* found = std::get_if<A>(&attribute))
                    return found;
            }
            return nullptr;
        }

        template <typename A>
        bool hasAttribute() const noexcept
        {
            return findAttribute<A>() != nullptr;
        }

    protected:
        Property(HString name, CopyPolicy copyPolicy, PropertyFlags flags = PropertyFlags::None) :
            mName(name), mCopyPolicy(copyPolicy), mFlags(flags) {}

        std::vector<attr::Attribute> mAttributes;

    private:
        HString mName;
        CopyPolicy mCopyPolicy;
        PropertyFlags mFlags;
    };

    template <typename Declared, typename Owner>
    class TProperty : public Property
    {
        using MemberPtr = Declared Owner::*;
    public:
        // 真正的 setter, 类型已经是具体的(Owner/Declared 都是这个类自己的模板参数), 不需要
        // 再擦除一层——存成这个固定签名的 std::function 就够, 跟存 MemberPtr 没有本质区别。
        using SetterFn = std::function<void(Owner&, const Declared&)>;

        TProperty(HString name, MemberPtr memberPtr, CopyPolicy copyPolicy, PropertyFlags flags = PropertyFlags::None);

        template <typename Fn> requires std::is_member_function_pointer_v<Fn> || std::is_invocable_v<Fn, Owner&, const Declared&>
        TProperty* setCustomSetter(Fn fn)
        {
            if constexpr (std::is_member_function_pointer_v<Fn>)
                mSetter = [fn](Owner& owner, const Declared& value) { (owner.*fn)(value); };
            else
                mSetter = std::move(fn);
            return this;
        }

        template <typename Fn> requires std::is_same_v<Declared, std::vector<typename Declared::value_type>> && std::is_invocable_v<Fn, Owner&, size_t, const typename Declared::value_type&>
        TProperty* setCustomElementSetter(Fn setter)
        {
            using Element = typename Declared::value_type;
            mElementSetter = [setter = std::move(setter)](Owner& owner, size_t index, const void* element)
            {
                setter(owner, index, *static_cast<const Element*>(element));
            };
            return this;
        }

        template <typename A>
        TProperty* addAttribute(A&& attribute)
        {
            mAttributes.emplace_back(std::in_place_type<std::decay_t<A>>, std::forward<A>(attribute));
            return this;
        }

        virtual Type* getDeclaredType() const override;

        virtual void setRawValue(void* instance, const void* value) const override;

        virtual void setValue(void* instance, const void* value) const override;

        virtual void getValue(const void* instance, void* value) const override;

        virtual void* getValuePtr(void* instance) const override;

        virtual const void* getValuePtr(const void* instance) const override;

        virtual bool compare(const void* instance1, const void* instance2) const override;

        virtual void visitObjectReferences(const void* instance, ObjectReferenceVisitor& visitor) const override;

        virtual std::shared_ptr<void> snapshot(const void* instance) const override;

        virtual bool setElementValue(void* instance, size_t index, const void* element) const override
        {
            if (!mElementSetter)
                return false;

            mElementSetter(*static_cast<Owner*>(instance), index, element);
            return true;
        }

    private:
        MemberPtr mMemberPtr;
        SetterFn mSetter;
        std::function<void(Owner&, size_t, const void*)> mElementSetter;
    };
}
