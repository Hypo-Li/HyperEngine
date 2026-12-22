#pragma once
#include <type_traits>
#include "../Common/EnumBitwise.h"

namespace hyp
{
    class Object;
    class Class;
    // 轻量非拥有访问器接口，仅在当次遍历期间使用，不持有跨遍历状态。
    class ObjectReferenceVisitor
    {
    public:
        virtual ~ObjectReferenceVisitor() = default;
        virtual void visit(Object* object) = 0;
    };

    template <typename T>
    concept ObjectType = std::is_base_of_v<Object, T>;

    enum class ObjectFlags : uint32_t
    {
        None = 0,
        Default_Object = 1 << 0,
        Load = 1 << 1,
        Retired = 1 << 2,
        Pre_Destroyed = 1 << 3,
    };
    ENABLE_ENUM_CLASS_BITWISE(ObjectFlags)

    struct ObjectHandle
    {
        Class* clazz;
        uint32_t slot;
        uint32_t generation;
    };

    // generation 在每次 free() 时递增(见 ObjectMemoryPool::free()), 所以哪怕 slot/clazz 因为
    // slot 复用而撞了, 只要背后是析构重建过的不同对象, generation 就一定不同——用来判断"这是不是
    // 我之前附着的那个还活着的对象", 比裸指针比较更可靠。
    inline bool operator==(const ObjectHandle& lhs, const ObjectHandle& rhs) noexcept
    {
        return lhs.clazz == rhs.clazz && lhs.slot == rhs.slot && lhs.generation == rhs.generation;
    }

    inline bool operator!=(const ObjectHandle& lhs, const ObjectHandle& rhs) noexcept
    {
        return !(lhs == rhs);
    }
}
