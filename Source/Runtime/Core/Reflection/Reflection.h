#pragma once
#include <Core/Common/Api.h>
#include <unordered_map>
#include <string>
#include <string_view>

#include "Type.h"
#include "Class.h"
#include "Fundamental.h"
#include "Enumeration.h"
#include "Structure.h"
#include "Special.h"

namespace hyp
{
    template <typename T>
    using remove_cvrp_t = std::remove_cv_t<std::remove_reference_t<std::remove_pointer_t<T>>>;

    class Reflection
    {
    public:
        template <typename T>
        static Type* getType();

        HYP_API static Type* getType(HString typeName);

        template <typename T>
        static Fundamental* getFundamental();

        template <typename T>
        static Enumeration* getEnumeration();

        template <typename T>
        static Structure* getStructure();

        template <typename T>
        static Class* getClass();

        HYP_API static Class* getClass(HString className);

        template <typename T>
        static Special* getSpecial();

        HYP_API static void collectTypes();

        HYP_API static const std::vector<Class*>& getClasses();

    private:
        template <typename T>
        static Type* getOrCreateType();

        HYP_API static Type* getOrRegisterType(std::string_view typeSignature, Type* (*factory)());

        template <typename T>
        static Type* getTypeImpl();

        template <typename T>
        static Type* createType();

        static std::vector<Class*>& getMutableClasses();

        using TypeSignatureMap = std::unordered_map<std::string_view, Type*>;
        static TypeSignatureMap& getTypeSignatureMap();

        using TypeNameMap = std::unordered_map<HString, Type*>;
        static TypeNameMap& getTypeNameMap();

    };
}

#include "Reflection.inl"
