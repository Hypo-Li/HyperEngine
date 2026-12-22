#pragma once
#include <Core/Common/Api.h>
#include "../Special.h"

namespace hyp
{
    template <typename T>
    struct container_traits<std::unordered_set<T>> {
        using type = T;
    };

    class HYP_TYPE_API StdUnorderedSet : public Special
    {
    public:
        virtual Type* getElementType() const = 0;
        virtual size_t getElementCount(const void* instance) const = 0;
        virtual std::vector<const void*> getElementPtrs(const void* instance) const = 0;
        virtual void insertElement(void* instance, const void* element) const = 0;
        virtual void removeElement(void* instance, const void* element) const = 0;
        virtual bool hasObjectReferences() const override
        {
            Type* elementType = getElementType();
            return elementType->getKind() == Type::Kind::Class || elementType->hasObjectReferences();
        }

    protected:
        StdUnorderedSet(HString name, size_t size) : Special(name, size, Case::StdUnorderedSet) {}
    };

    template <typename T> requires is_instance_of_v<T, std::unordered_set>
    class TStdUnorderedSet : public StdUnorderedSet
    {
        friend struct TSpecialReflector<T>;
        using Element = container_traits_t<T>;
    public:
        virtual void construct(void* instance) const override
        {
            std::construct_at(static_cast<std::unordered_set<Element>*>(instance));
        }

        virtual void destruct(void* instance) const override
        {
            std::destroy_at(static_cast<std::unordered_set<Element>*>(instance));
        }

        virtual bool compare(const void* instance1, const void* instance2) const override
        {
            if (static_cast<const std::unordered_set<Element>*>(instance1)->size() == 0 &&
                static_cast<const std::unordered_set<Element>*>(instance2)->size() == 0)
                return true;
            return false;
        }

        virtual Type* getElementType() const override
        {
            return Reflection::getType<Element>();
        }

        virtual size_t getElementCount(const void* instance) const override
        {
            return static_cast<const std::unordered_set<Element>*>(instance)->size();
        }

        virtual std::vector<const void*> getElementPtrs(const void* instance) const override
        {
            const std::unordered_set<Element>* set = static_cast<const std::unordered_set<Element>*>(instance);
            std::vector<const void*> result(set->size());
            size_t i = 0;
            for (const Element& element : *set)
                result[i++] = &element;
            return result;
        }

        virtual void insertElement(void* instance, const void* element) const override
        {
            static_cast<std::unordered_set<Element>*>(instance)->insert(*static_cast<const Element*>(element));
        }

        virtual void removeElement(void* instance, const void* element) const override
        {
            std::unordered_set<Element>* set = static_cast<std::unordered_set<Element>*>(instance);
            auto findResult = set->find(*static_cast<const Element*>(element));
            if (findResult != set->end())
                set->erase(findResult);
        }

    private:
        static HString getName()
        {
            std::string name = "std::unordered_set<" + std::string(Reflection::getType<Element>()->getName().toStringView()) + ">";
            return HString(name);
        }

        TStdUnorderedSet() : StdUnorderedSet(getName(), sizeof(std::unordered_set<Element>)) {}
    };

    template <typename T> requires is_instance_of_v<T, std::unordered_set>
    struct TSpecialReflector<T>
    {
        static Type* create() { return new TStdUnorderedSet<T>; }
    };
}
