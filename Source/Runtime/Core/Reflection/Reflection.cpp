#include "Reflection.h"

#include <mutex>
#include <cstdio>
#include <cstdlib>

namespace hyp
{
    Type* Reflection::getType(HString typeName)
    {
        TypeNameMap& typeNameMap = getTypeNameMap();
        auto findResult = typeNameMap.find(typeName);
        if (findResult == typeNameMap.end())
            return nullptr;
        return findResult->second;
    }

    Class* Reflection::getClass(HString className)
    {
        Type* type = getType(className);
        if (type && type->getKind() == Type::Kind::Class)
            return static_cast<Class*>(type);
        return nullptr;
    }

    const std::vector<Class*>& Reflection::getClasses()
    {
        return getMutableClasses();
    }

    std::vector<Class*>& Reflection::getMutableClasses()
    {
        static std::vector<Class*> classes;
        return classes;
    }

    Reflection::TypeSignatureMap& Reflection::getTypeSignatureMap()
    {
        static TypeSignatureMap typeSignatureMap;
        return typeSignatureMap;
    }

    Reflection::TypeNameMap& Reflection::getTypeNameMap()
    {
        static TypeNameMap typeNameMap;
        return typeNameMap;
    }

    Type* Reflection::getOrRegisterType(std::string_view typeSignature, Type* (*factory)())
    {
        // 使用递归锁: factory() 内部(例如 TStdVector)可能再次调用 Reflection::getType<Element>()
        static std::recursive_mutex sTypeMutex;
        std::lock_guard<std::recursive_mutex> lock(sTypeMutex);

        TypeSignatureMap& typeSignatureMap = getTypeSignatureMap();
        if (auto findResult = typeSignatureMap.find(typeSignature); findResult != typeSignatureMap.end())
            return findResult->second;

        Type* type = factory();
        TypeNameMap& typeNameMap = getTypeNameMap();
        if (auto existing = typeNameMap.find(type->getName()); existing != typeNameMap.end())
        {
            std::string_view previousSignature;
            for (const auto& [signature, registeredType] : typeSignatureMap)
                if (registeredType == existing->second)
                    previousSignature = signature;
            std::fprintf(stderr, "Reflection type name collision: %s\n", type->getName().toCString());
            std::fwrite(previousSignature.data(), 1, previousSignature.size(), stderr);
            std::fputc('\n', stderr);
            std::fwrite(typeSignature.data(), 1, typeSignature.size(), stderr);
            std::fputc('\n', stderr);
            std::abort();
        }
        typeSignatureMap[typeSignature] = type;
        if (type->getKind() == Type::Kind::Class)
            getMutableClasses().push_back(static_cast<Class*>(type));
        typeNameMap[type->getName()] = type;
        assert(typeSignatureMap.size() == typeNameMap.size());
        return type;
    }

    void collectPropertyTypes(std::unordered_set<Type*>& collectedTypes, std::span<Property* const> properties)
    {
        for (Property* property : properties)
        {
            Type* propertyType = property->getDeclaredType();
            if (!collectedTypes.contains(propertyType))
            {
                collectedTypes.emplace(propertyType);
                if (propertyType->getKind() == Type::Kind::Class)
                {
                    Class* clazz = static_cast<Class*>(propertyType);
                    collectPropertyTypes(collectedTypes, clazz->getProperties());
                }
                else if (propertyType->getKind() == Type::Kind::Structure)
                {
                    Structure* structure = static_cast<Structure*>(propertyType);
                    collectPropertyTypes(collectedTypes, structure->getProperties());
                }
            }
        }
    }

    void Reflection::collectTypes()
    {
        static bool collected = false;
        if (collected)
            return;

        std::unordered_set<Type*> collectedTypes;
        std::unordered_set<Class*> collectedClasses;
        TypeSignatureMap& typeSignatureMap = getTypeSignatureMap();

        // collect class types
        for (auto& [signature, type] : typeSignatureMap)
        {
            assert(type->getKind() == Type::Kind::Class);
            Class* clazz = static_cast<Class*>(type);
            collectedClasses.emplace(clazz);
            collectedTypes.emplace(type);
        }

        for (Class* clazz : collectedClasses)
        {
            collectPropertyTypes(collectedTypes, clazz->getProperties());
        }

        collected = true;
    }

}
