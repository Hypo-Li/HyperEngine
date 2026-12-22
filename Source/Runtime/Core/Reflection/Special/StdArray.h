#pragma once
#include <Core/Common/Api.h>
#include "../Special.h"

namespace hyp
{
    template <typename T, size_t N>
    struct container_traits<std::array<T, N>> {
        using type = T;
        static constexpr size_t Count = N;
    };

    class HYP_TYPE_API StdArray : public Special
    {
    public:
        virtual Type* getElementType() const = 0;
        virtual size_t getElementCount() const = 0;
        virtual void setElement(void* instance, size_t index, const void* data) const = 0;
        virtual void getElement(const void* instance, size_t index, void* data) const = 0;
        virtual void* getElementPtr(void* instance, size_t index) const = 0;
        virtual const void* getElementPtr(const void* instance, size_t index) const = 0;
        virtual bool hasObjectReferences() const override
        {
            Type* elementType = getElementType();
            return elementType->getKind() == Type::Kind::Class || elementType->hasObjectReferences();
        }

    protected:
        StdArray(HString name, size_t size) : Special(name, size, Case::StdArray) {}
    };

    template <typename T> requires is_std_array_v<T>
    class TStdArray : public StdArray
    {
        friend struct TSpecialReflector<T>;
        using Element = container_traits_t<T>;
        static constexpr size_t Count = container_traits<T>::Count;
    public:
        virtual void construct(void* instance) const override
        {
            std::construct_at(static_cast<std::array<Element, Count>*>(instance));
        }

        virtual void destruct(void* instance) const override
        {
            std::destroy_at(static_cast<std::array<Element, Count>*>(instance));
        }

        virtual bool compare(const void* instance1, const void* instance2) const override
        {
            const auto& array1 = *static_cast<const std::array<Element, Count>*>(instance1);
            const auto& array2 = *static_cast<const std::array<Element, Count>*>(instance2);

            if constexpr (Comparable<Element, Element> && !IsSpecialType<Element>)
            {
                return array1 == array2;
            }
            else
            {
                Type* elementType = Reflection::getType<Element>();
                for (size_t i = 0; i < Count; ++i)
                {
                    if (!elementType->compare(&array1[i], &array2[i]))
                        return false;
                }
                return true;
            }
        }

        virtual Type* getElementType() const override
        {
            return Reflection::getType<Element>();
        }

        virtual size_t getElementCount() const override
        {
            return Count;
        }

        virtual void setElement(void* instance, size_t index, const void* data) const override
        {
            static_cast<std::array<Element, Count>*>(instance)->at(index) = *(const Element*)(data);
        }

        virtual void getElement(const void* instance, size_t index, void* data) const override
        {
            *(Element*)(data) = static_cast<const std::array<Element, Count>*>(instance)->at(index);
        }

        virtual void* getElementPtr(void* instance, size_t index) const override
        {
            return &static_cast<std::array<Element, Count>*>(instance)->at(index);
        }

        virtual const void* getElementPtr(const void* instance, size_t index) const override
        {
            return &static_cast<const std::array<Element, Count>*>(instance)->at(index);
        }

    private:
        static HString getName()
        {
            std::string name = "std::array<" + std::string(Reflection::getType<Element>()->getName().toStringView()) + ", " + std::to_string(Count) + ">";
            return HString(name);
        }

        TStdArray() : StdArray(getName(), sizeof(std::array<Element, Count>)) {}
    };

    template <typename T> requires is_std_array_v<T>
    struct TSpecialReflector<T>
    {
        static Type* create() { return new TStdArray<T>; }
    };
}
