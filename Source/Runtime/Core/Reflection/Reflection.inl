#include "Special/StdArray.h"
#include "Special/StdList.h"
#include "Special/StdMap.h"
#include "Special/StdOptional.h"
#include "Special/StdPair.h"
#include "Special/StdSet.h"
#include "Special/StdString.h"
#include "Special/StdUnorderedMap.h"
#include "Special/StdUnorderedSet.h"
#include "Special/StdVariant.h"
#include "Special/StdVector.h"
#include "Special/HypHString.h"
#include "Special/HypBulkData.h"
#include "Special/HypObjSoftRef.h"

#include "Property.inl"
#include "Class.inl"

#include "Reflection.h"

namespace hyp
{
    template <typename T>
    Type* Reflection::getType()
    {
        return getTypeImpl<remove_cvrp_t<T>>();
    }

    template<typename T>
    Type* Reflection::getOrCreateType()
    {
        return getOrRegisterType(canonicalTypeName<T>(), []() -> Type* { return createType<T>(); });
    }

    template <typename T>
    Type* Reflection::getTypeImpl()
    {
        static Type* type = getOrCreateType<T>();
        return type;
    }

    template <typename T>
    inline Type* Reflection::createType()
    {
        return TSpecialReflector<T>::create();
    }

#define GET_TYPE(kind) \
    template <typename T> \
    kind* Reflection::get##kind() \
    { \
        return static_cast<kind*>(getType<T>()); \
    }

    GET_TYPE(Fundamental)
    GET_TYPE(Enumeration)
    GET_TYPE(Structure)
    GET_TYPE(Class)
    GET_TYPE(Special)

#define CREATE_FUNDAMENTAL_TYPE(type) \
    template <> \
    inline Type* Reflection::createType<type>() \
    { \
        return new TFundamental<type>(#type); \
    }

    CREATE_FUNDAMENTAL_TYPE(void)
    CREATE_FUNDAMENTAL_TYPE(nullptr_t)
    CREATE_FUNDAMENTAL_TYPE(bool)
    CREATE_FUNDAMENTAL_TYPE(char)
    CREATE_FUNDAMENTAL_TYPE(wchar_t)
    CREATE_FUNDAMENTAL_TYPE(int8_t)
    CREATE_FUNDAMENTAL_TYPE(int16_t)
    CREATE_FUNDAMENTAL_TYPE(int32_t)
    CREATE_FUNDAMENTAL_TYPE(int64_t)
    CREATE_FUNDAMENTAL_TYPE(uint8_t)
    CREATE_FUNDAMENTAL_TYPE(uint16_t)
    CREATE_FUNDAMENTAL_TYPE(uint32_t)
    CREATE_FUNDAMENTAL_TYPE(uint64_t)
    CREATE_FUNDAMENTAL_TYPE(float)
    CREATE_FUNDAMENTAL_TYPE(double)
}
