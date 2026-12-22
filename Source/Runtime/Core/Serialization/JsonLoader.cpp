#include "JsonLoader.h"
#include "../Reflection/Reflection.h"

#include <Core/Common/LogSystem.h>

#include <cassert>
#include <limits>
#include <type_traits>

namespace hyp
{
    namespace
    {
        using Json = nlohmann::ordered_json;

        const Json kNullNode = nullptr;
        const Json kEmptyArray = Json::array();
        const Json kEmptyStructure = Json{ { "Type", "" }, { "Properties", Json::array() } };

        const Json& getMember(const Json& node, const char* key)
        {
            const auto it = node.find(key);
            return it != node.end() ? *it : kNullNode;
        }

        std::string_view getStringMember(const Json& node, const char* key)
        {
            const Json& member = getMember(node, key);
            return member.is_string() ? std::string_view(member.get_ref<const std::string&>()) : std::string_view();
        }

        const Json& getElement(const Json& array, size_t index)
        {
            return array.is_array() && index < array.size() ? array[index] : kNullNode;
        }

        uint32_t getArraySize(const Json& node)
        {
            return node.is_array() ? static_cast<uint32_t>(node.size()) : 0;
        }

        template <typename T>
        T readNumber(const Json& node)
        {
            if constexpr (std::is_same_v<T, bool>)
            {
                if (node.is_boolean())
                    return node.get<bool>();
            }
            else if constexpr (std::is_floating_point_v<T>)
            {
                if (node.is_number())
                    return static_cast<T>(node.get<double>());
                if (node.is_string())
                {
                    const std::string& text = node.get_ref<const std::string&>();
                    if (text == "NaN")
                        return std::numeric_limits<T>::quiet_NaN();
                    if (text == "Infinity")
                        return std::numeric_limits<T>::infinity();
                    if (text == "-Infinity")
                        return -std::numeric_limits<T>::infinity();
                }
            }
            else
            {
                if (node.is_number_unsigned())
                    return static_cast<T>(node.get<uint64_t>());
                if (node.is_number_integer())
                    return static_cast<T>(node.get<int64_t>());
                if (node.is_number_float())
                    return static_cast<T>(node.get<double>());
            }

            LOG_WARN("JsonLoader: unexpected value {}", node.dump());
            return T{};
        }

        std::string readString(const Json& node)
        {
            if (node.is_string())
                return node.get<std::string>();

            LOG_WARN("JsonLoader: expected a string but got {}", node.dump());
            return std::string();
        }

        bool hasStringMember(const Json& node, const char* key)
        {
            return getMember(node, key).is_string();
        }
    }

    JsonLoader::JsonLoader() :
        Archive(true, false)
    {
    }

    template <typename T>
    void JsonLoader::readNumbers(T* values, size_t count)
    {
        for (size_t i = 0; i < count; ++i)
            values[i] = readNumber<T>(*takeValue(ValueKind::Scalar));
    }

    void JsonLoader::serialize(bool* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(char* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(wchar_t* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(int8_t* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(int16_t* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(int32_t* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(int64_t* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(uint8_t* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(uint16_t* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(uint32_t* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(uint64_t* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(float* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(double* value, size_t count)
    {
        readNumbers(value, count);
    }

    void JsonLoader::serialize(std::string* value, size_t count)
    {
        for (size_t i = 0; i < count; ++i)
            value[i] = readString(*takeValue(ValueKind::Scalar));
    }

    void JsonLoader::serialize(HString* value, size_t count)
    {
        for (size_t i = 0; i < count; ++i)
            value[i] = HString(std::string_view(readString(*takeValue(ValueKind::Scalar))));
    }

    void JsonLoader::serializeObjectRef(int32_t& ref)
    {
        if (mObjectStack.empty())
            ref = -1;
        else
            ref = findRef(*takeValue(ValueKind::Scalar));

        if (ref < 0)
            mCurrentObjectRef = ref;
    }

    void JsonLoader::beginStructure(HString& typeName, uint32_t& version, uint32_t& propCount)
    {
        const Json* node = takeValue(ValueKind::Scalar);
        if (node->is_string())
        {
            node = &makeGuidStructure(node->get_ref<const std::string&>());
        }
        else if (!node->is_object())
        {
            LOG_WARN("JsonLoader: expected a structure but got {}", node->dump());
            node = &kEmptyStructure;
        }

        typeName = HString(getStringMember(*node, "Type"));
        version = 0;
        propCount = getArraySize(getMember(*node, "Properties"));
        getCurrentObject().scopes.push_back(Scope{ Scope::Kind::Structure, node });
    }

    void JsonLoader::endStructure()
    {
        std::vector<Scope>& scopes = getCurrentObject().scopes;
        assert(scopes.back().kind == Scope::Kind::Structure);
        scopes.pop_back();
    }

    void JsonLoader::beginObject(HString& typeName, uint32_t& version, uint32_t& propCount)
    {
        const Json& objects = mRoot.at("Objects");
        assert(mCurrentObjectRef < 0);
        const Json& object = getElement(objects, static_cast<size_t>(-mCurrentObjectRef - 1));
        mObjectStack.push_back(ObjectCursor{ &object });

        typeName = HString(getStringMember(object, "Class"));
        version = 0;
        propCount = getArraySize(getMember(object, "Properties"));
    }

    void JsonLoader::endObject()
    {
        mObjectStack.pop_back();
    }

    void JsonLoader::beginProperty(HString& name, HString& typeName)
    {
        ObjectCursor& object = getCurrentObject();

        const Json* properties = nullptr;
        size_t* cursor = nullptr;
        if (object.scopes.empty())
        {
            properties = &getMember(*object.object, "Properties");
            cursor = &object.nextProperty;
        }
        else
        {
            Scope& parent = object.scopes.back();
            assert(parent.kind == Scope::Kind::Structure);
            properties = &getMember(*parent.node, "Properties");
            cursor = &parent.index;
        }

        const Json& entry = getElement(*properties, (*cursor)++);
        name = HString(getStringMember(entry, "Name"));
        typeName = HString(getStringMember(entry, "Type"));
        object.scopes.push_back(Scope{ Scope::Kind::Property, &getMember(entry, "Value") });
    }

    void JsonLoader::endProperty()
    {
        std::vector<Scope>& scopes = getCurrentObject().scopes;
        assert(scopes.back().kind == Scope::Kind::Property);
        scopes.pop_back();
    }

    void JsonLoader::beginArray(uint32_t& count)
    {
        const Json* node = takeValue(ValueKind::Container);
        if (!node->is_array())
        {
            LOG_WARN("JsonLoader: expected an array but got {}", node->dump());
            node = &kEmptyArray;
        }
        count = getArraySize(*node);
        getCurrentObject().scopes.push_back(Scope{ Scope::Kind::Array, node });
    }

    void JsonLoader::endArray()
    {
        std::vector<Scope>& scopes = getCurrentObject().scopes;
        assert(scopes.back().kind == Scope::Kind::Array);
        scopes.pop_back();
    }

    void JsonLoader::beginPair()
    {
        const Json* node = takeValue(ValueKind::Container);
        if (!node->is_array())
        {
            LOG_WARN("JsonLoader: expected a pair but got {}", node->dump());
            node = &kEmptyArray;
        }
        getCurrentObject().scopes.push_back(Scope{ Scope::Kind::Pair, node });
    }

    void JsonLoader::endPair()
    {
        std::vector<Scope>& scopes = getCurrentObject().scopes;
        assert(scopes.back().kind == Scope::Kind::Pair);
        scopes.pop_back();
    }

    // 保存端会把同一个属性里连续写的多个值收成数组, 所以属性值是数组且第一个调用是标量读取时按多个值依次读
    const nlohmann::ordered_json* JsonLoader::takeValue(ValueKind kind)
    {
        ObjectCursor& object = getCurrentObject();
        assert(!object.scopes.empty());
        Scope& scope = object.scopes.back();

        switch (scope.kind)
        {
        case Scope::Kind::Property:
        {
            const Json& value = *scope.node;
            if (scope.index == 0)
            {
                ++scope.index;
                scope.collapsed = kind == ValueKind::Scalar && value.is_array();
                return scope.collapsed ? &getElement(value, 0) : &value;
            }
            if (scope.collapsed)
                return &getElement(value, scope.index++);

            LOG_WARN("JsonLoader: property holds fewer values than were requested");
            return &kNullNode;
        }
        case Scope::Kind::Array:
        case Scope::Kind::Pair:
            return &getElement(*scope.node, scope.index++);
        case Scope::Kind::Structure:
            break;
        }

        assert(false && "a structure only receives values through its properties");
        return &kNullNode;
    }

    JsonLoader::ObjectCursor& JsonLoader::getCurrentObject()
    {
        assert(!mObjectStack.empty());
        return mObjectStack.back();
    }

    int32_t JsonLoader::findRef(const Json& node) const
    {
        if (node.is_null())
            return 0;

        if (node.is_string())
        {
            const auto it = mGuidToRef.find(Guid::fromString(node.get_ref<const std::string&>()));
            if (it != mGuidToRef.end())
                return it->second;
        }

        LOG_WARN("JsonLoader: unresolved object reference {}", node.dump());
        return 0;
    }

    // 保存端把 Guid 结构体写成了字符串, 这里还原成 Serializer 期望的 A/B/C/D 四个属性
    const Json& JsonLoader::makeGuidStructure(std::string_view guidString)
    {
        const Guid guid = Guid::fromString(guidString);
        const std::string uintTypeName(Reflection::getType<uint32_t>()->getName().toStringView());

        Json properties = Json::array();
        auto addProperty = [&](const char* name, uint32_t value)
        {
            Json entry = Json::object();
            entry["Name"] = name;
            entry["Type"] = uintTypeName;
            entry["Value"] = value;
            properties.push_back(std::move(entry));
        };
        addProperty("A", guid.A);
        addProperty("B", guid.B);
        addProperty("C", guid.C);
        addProperty("D", guid.D);

        Json structure = Json::object();
        structure["Type"] = "Guid";
        structure["Properties"] = std::move(properties);
        mSyntheticNodes.push_back(std::move(structure));
        return mSyntheticNodes.back();
    }

    bool JsonLoader::parse(std::string_view text)
    {
        mGuidToRef.clear();
        mObjectStack.clear();
        mSyntheticNodes.clear();
        mCurrentObjectRef = 0;

        mRoot = Json::parse(text.begin(), text.end(), nullptr, false);
        if (mRoot.is_discarded() || !mRoot.is_object() || !getMember(mRoot, "Objects").is_array())
        {
            LOG_WARN("JsonLoader: the text is not a valid asset JSON");
            mRoot = Json::object();
            return false;
        }

        const Json& imports = getMember(mRoot, "Imports");
        for (size_t i = 0; i < getArraySize(imports); ++i)
        {
            const Json& item = imports[i];
            if (!hasStringMember(item, "Guid") || !hasStringMember(item, "Class"))
            {
                LOG_WARN("JsonLoader: import {} has no Guid or Class", i);
                mRoot = Json::object();
                return false;
            }
            mGuidToRef[Guid::fromString(getStringMember(item, "Guid"))] = static_cast<int32_t>(i) + 1;
        }

        const Json& objects = mRoot.at("Objects");
        for (size_t i = 0; i < objects.size(); ++i)
        {
            const Json& object = objects[i];
            if (!hasStringMember(object, "Guid") || !hasStringMember(object, "Class") || !getMember(object, "Properties").is_array())
            {
                LOG_WARN("JsonLoader: object {} has no Guid, Class or Properties", i);
                mRoot = Json::object();
                return false;
            }
            mGuidToRef[Guid::fromString(getStringMember(object, "Guid"))] = -(static_cast<int32_t>(i) + 1);
        }

        return true;
    }

    std::vector<AssetExportEntry> JsonLoader::getExportEntries() const
    {
        std::vector<AssetExportEntry> entries;
        const Json& objects = getMember(mRoot, "Objects");
        for (size_t i = 0; i < getArraySize(objects); ++i)
        {
            const Json& object = objects[i];
            entries.push_back(AssetExportEntry{
                Guid::fromString(getStringMember(object, "Guid")),
                HString(getStringMember(object, "Class")),
                findRef(getMember(object, "Owner")),
            });
        }
        return entries;
    }

    std::vector<AssetImportEntry> JsonLoader::getImportEntries() const
    {
        std::vector<AssetImportEntry> entries;
        const Json& imports = getMember(mRoot, "Imports");
        for (size_t i = 0; i < getArraySize(imports); ++i)
        {
            const Json& item = imports[i];
            entries.push_back(AssetImportEntry{
                Guid::fromString(getStringMember(item, "Guid")),
                HString(getStringMember(item, "Class")),
                std::string(getStringMember(item, "Path")),
            });
        }
        return entries;
    }
}
