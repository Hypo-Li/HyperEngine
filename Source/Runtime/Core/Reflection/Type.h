#pragma once
#include <Core/Common/Api.h>
#include <cstdint>
#include <type_traits>
#include "../Common/HString.h"

namespace hyp
{
    template<typename T, typename U>
    concept Comparable = requires(T a, U b) {
        { a == b } -> std::convertible_to<bool>;
    };

    class HYP_TYPE_API Type
    {
    public:
        enum class Kind
        {
            Fundamental,
            Enumeration,
            Structure,
            Class,
            Special,
        };

        HString getName() const
        {
            return mName;
        }

        size_t getSize() const
        {
            return mSize;
        }

        Kind getKind() const
        {
            return mKind;
        }

        // 判断值类型内部是否可能包含 Object 强引用；判断字段自身是否为引用时应先检查 Kind::Class。
        // 不得用于判断 Object 实例是否需要展开，Object 实例始终通过 visitObjectReferences() 枚举。
        virtual bool hasObjectReferences() const { return false; }

        virtual void construct(void* instance) const = 0;

        virtual void destruct(void* instance) const = 0;

        virtual bool compare(const void* instance1, const void* instance2) const = 0;

    protected:
        Type(HString name, size_t size, Kind kind) :
            mName(name), mSize(size), mKind(kind) {}

        virtual ~Type() = default;

    private:
        HString mName;
        size_t mSize;
        Kind mKind;
    };
}
