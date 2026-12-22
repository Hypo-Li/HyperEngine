namespace hyp
{
    HYP_API void visitStructureObjectReferences(const Structure* structure, const void* instance, ObjectReferenceVisitor& visitor);

    template <typename T>
    void visitObjectReferenceValue(const T& value, ObjectReferenceVisitor& visitor)
    {
        using V = std::remove_cv_t<T>;
        if constexpr (std::is_pointer_v<V>)
        {
            if constexpr (std::is_convertible_v<V, Object*>)
                if (value) visitor.visit(value);
        }
        else if constexpr (is_instance_of_v<V, TObjSoftRef>)
        {
        }
        else if constexpr (is_instance_of_v<V, std::optional>)
        {
            if (value) visitObjectReferenceValue(*value, visitor);
        }
        else if constexpr (is_instance_of_v<V, std::variant>)
        {
            if (!value.valueless_by_exception())
                std::visit([&](const auto& item) { visitObjectReferenceValue(item, visitor); }, value);
        }
        else if constexpr (is_instance_of_v<V, std::pair>)
        {
            visitObjectReferenceValue(value.first, visitor);
            visitObjectReferenceValue(value.second, visitor);
        }
        else if constexpr (is_std_array_v<V> || is_instance_of_v<V, std::vector> ||
            is_instance_of_v<V, std::list> || is_instance_of_v<V, std::set> ||
            is_instance_of_v<V, std::unordered_set> || is_instance_of_v<V, std::map> ||
            is_instance_of_v<V, std::unordered_map>)
        {
            if constexpr (!std::is_same_v<V, std::vector<bool>>)
                for (const auto& item : value) visitObjectReferenceValue(item, visitor);
        }
        else if constexpr (!std::is_arithmetic_v<V> && !std::is_enum_v<V>)
        {
            Type* type = Reflection::getType<V>();
            if (type->getKind() == Type::Kind::Structure)
                visitStructureObjectReferences(static_cast<Structure*>(type), &value, visitor);
        }
    }

    template <typename Declared, typename Owner>
    TProperty<Declared, Owner>::TProperty(HString name, MemberPtr memberPtr, CopyPolicy copyPolicy, PropertyFlags flags)
        : Property(name, copyPolicy, flags), mMemberPtr(memberPtr) {
        // 对象系统约定 Object 仅以指针存在、非 Object 类型仅以值存在，GC 依赖此前提裁剪遍历。
        static_assert(!std::is_pointer_v<Declared> || std::is_convertible_v<Declared, Object*>,
            "Reflected pointer properties must point to Object");
        static_assert(!std::is_base_of_v<Object, Declared>, "Object properties must be pointers");
    }

    template <typename Declared, typename Owner>
    Type* TProperty<Declared, Owner>::getDeclaredType() const
    {
        return Reflection::getType<Declared>();
    }

    template <typename Declared, typename Owner>
    void TProperty<Declared, Owner>::setRawValue(void* instance, const void* value) const
    {
        static_cast<Owner*>(instance)->*mMemberPtr = *static_cast<const Declared*>(value);
    }

    template <typename Declared, typename Owner>
    void TProperty<Declared, Owner>::setValue(void* instance, const void* value) const
    {
        if (mSetter)
            mSetter(*static_cast<Owner*>(instance), *static_cast<const Declared*>(value));
        else
            setRawValue(instance, value);
    }

    template <typename Declared, typename Owner>
    void TProperty<Declared, Owner>::getValue(const void* instance, void* value) const
    {
        *static_cast<Declared*>(value) = static_cast<const Owner*>(instance)->*mMemberPtr;
    }

    template <typename Declared, typename Owner>
    void* TProperty<Declared, Owner>::getValuePtr(void* instance) const
    {
        return &(static_cast<Owner*>(instance)->*mMemberPtr);
    }

    template <typename Declared, typename Owner>
    const void* TProperty<Declared, Owner>::getValuePtr(const void* instance) const
    {
        return &(static_cast<const Owner*>(instance)->*mMemberPtr);
    }

    template <typename Declared, typename Owner>
    bool TProperty<Declared, Owner>::compare(const void* instance1, const void* instance2) const
    {
        if constexpr (Comparable<Declared, Declared> && !IsSpecialType<Declared>)
            return *static_cast<const Declared*>(getValuePtr(instance1)) == *static_cast<const Declared*>(getValuePtr(instance2));
        else
            return Reflection::getType<Declared>()->compare(getValuePtr(instance1), getValuePtr(instance2));
    }

    template <typename Declared, typename Owner>
    void TProperty<Declared, Owner>::visitObjectReferences(const void* instance, ObjectReferenceVisitor& visitor) const
    {
        const Owner* owner = nullptr;
        if constexpr (std::is_base_of_v<Object, Owner>)
            owner = static_cast<const Owner*>(static_cast<const Object*>(instance));
        else
            owner = static_cast<const Owner*>(instance);
        visitObjectReferenceValue(owner->*mMemberPtr, visitor);
    }

    template <typename Declared, typename Owner>
    std::shared_ptr<void> TProperty<Declared, Owner>::snapshot(const void* instance) const
    {
        if constexpr (std::is_copy_constructible_v<Declared>)
            return std::make_shared<Declared>(static_cast<const Owner*>(instance)->*mMemberPtr);
        else
            return nullptr;
    }

}
