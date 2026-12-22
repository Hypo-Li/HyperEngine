#include "JsonSaver.h"
#include "../Common/Guid.h"

#include <cassert>
#include <charconv>
#include <cmath>
#include <type_traits>

namespace hyp
{
    namespace
    {
        using Json = nlohmann::ordered_json;

        constexpr const char* kRefKey = "$ref";

        template <typename T>
        Json makeFloatingPoint(T value)
        {
            if (std::isnan(value))
                return "NaN";
            if (std::isinf(value))
                return value > 0 ? "Infinity" : "-Infinity";
            if constexpr (std::is_same_v<T, float>)
            {
                // 先取 float 的最短十进制表示再按 double 解析, 避免 0.1f 被打印成 0.10000000149011612
                char buffer[64];
                const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
                double parsed = 0.0;
                std::from_chars(buffer, result.ptr, parsed);
                return parsed;
            }
            else
            {
                return value;
            }
        }

        template <typename T>
        Json toJson(T value)
        {
            if constexpr (std::is_same_v<T, bool>)
                return value;
            else if constexpr (std::is_floating_point_v<T>)
                return makeFloatingPoint(value);
            else if constexpr (std::is_signed_v<T>)
                return static_cast<int64_t>(value);
            else
                return static_cast<uint64_t>(value);
        }

        Json makeGuidString(const Json& structure)
        {
            Guid guid;
            for (const Json& property : structure.at("Properties"))
            {
                const std::string& name = property.at("Name").get_ref<const std::string&>();
                const uint32_t value = property.at("Value").get<uint32_t>();
                if (name == "A")
                    guid.A = value;
                else if (name == "B")
                    guid.B = value;
                else if (name == "C")
                    guid.C = value;
                else if (name == "D")
                    guid.D = value;
            }
            return guid.toString();
        }

        Json resolveRef(int32_t ref, std::span<const AssetExportEntry> exportEntries, std::span<const AssetImportEntry> importEntries)
        {
            if (ref == 0)
                return nullptr;
            if (ref > 0)
            {
                assert(static_cast<size_t>(ref) <= importEntries.size());
                return importEntries[ref - 1].guid.toString();
            }
            assert(static_cast<size_t>(-ref) <= exportEntries.size());
            return exportEntries[-ref - 1].guid.toString();
        }

        void resolveRefs(Json& node, std::span<const AssetExportEntry> exportEntries, std::span<const AssetImportEntry> importEntries)
        {
            if (node.is_object())
            {
                if (node.size() == 1 && node.contains(kRefKey))
                {
                    node = resolveRef(node[kRefKey].get<int32_t>(), exportEntries, importEntries);
                    return;
                }
                for (auto& item : node.items())
                    resolveRefs(item.value(), exportEntries, importEntries);
            }
            else if (node.is_array())
            {
                for (Json& element : node)
                    resolveRefs(element, exportEntries, importEntries);
            }
        }
    }

    JsonSaver::JsonSaver() :
        Archive(false, false)
    {
    }

    template <typename T>
    void JsonSaver::writeNumbers(const T* values, size_t count)
    {
        for (size_t i = 0; i < count; ++i)
            appendValue(toJson(values[i]));
    }

    void JsonSaver::serialize(bool* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(char* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(wchar_t* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(int8_t* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(int16_t* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(int32_t* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(int64_t* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(uint8_t* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(uint16_t* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(uint32_t* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(uint64_t* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(float* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(double* value, size_t count)
    {
        writeNumbers(value, count);
    }

    void JsonSaver::serialize(std::string* value, size_t count)
    {
        for (size_t i = 0; i < count; ++i)
            appendValue(value[i]);
    }

    void JsonSaver::serialize(HString* value, size_t count)
    {
        for (size_t i = 0; i < count; ++i)
            appendValue(std::string(value[i].toStringView()));
    }

    // 引用先写成占位符, pack() 拿到导出/导入表后才能换成 Guid
    void JsonSaver::serializeObjectRef(int32_t& ref)
    {
        if (mObjectStack.empty())
            return;

        Json placeholder = Json::object();
        placeholder[kRefKey] = ref;
        appendValue(std::move(placeholder));
    }

    void JsonSaver::beginStructure(HString& typeName, uint32_t& version, uint32_t& propCount)
    {
        Json structure = Json::object();
        structure["Type"] = std::string(typeName.toStringView());
        structure["Properties"] = Json::array();
        getCurrentObject().scopes.push_back(Scope{ Scope::Kind::Structure, std::move(structure), std::string(typeName.toStringView()), std::string() });
    }

    void JsonSaver::endStructure()
    {
        std::vector<Scope>& scopes = getCurrentObject().scopes;
        Scope scope = std::move(scopes.back());
        scopes.pop_back();
        assert(scope.kind == Scope::Kind::Structure);

        if (scope.name == "Guid")
            appendValue(makeGuidString(scope.value));
        else
            appendValue(std::move(scope.value));
    }

    void JsonSaver::beginObject(HString& typeName, uint32_t& version, uint32_t& propCount)
    {
        mObjectStack.push_back(static_cast<uint32_t>(mObjects.size()));
        mObjects.emplace_back().className = std::string(typeName.toStringView());
    }

    void JsonSaver::endObject()
    {
        mObjectStack.pop_back();
    }

    void JsonSaver::beginProperty(HString& name, HString& typeName)
    {
        getCurrentObject().scopes.push_back(Scope{ Scope::Kind::Property, Json::array(), std::string(name.toStringView()), std::string(typeName.toStringView()) });
    }

    // BulkData、SoftRef 会在同一个属性里连续写多个值, 多于一个时收成数组
    void JsonSaver::endProperty()
    {
        ObjectBuilder& object = getCurrentObject();
        Scope scope = std::move(object.scopes.back());
        object.scopes.pop_back();
        assert(scope.kind == Scope::Kind::Property);

        Json value;
        if (scope.value.size() == 1)
            value = std::move(scope.value[0]);
        else if (scope.value.empty())
            value = nullptr;
        else
            value = std::move(scope.value);

        Json entry = Json::object();
        entry["Name"] = std::move(scope.name);
        entry["Type"] = std::move(scope.typeName);
        entry["Value"] = std::move(value);

        if (object.scopes.empty())
        {
            object.properties.push_back(std::move(entry));
        }
        else
        {
            Scope& parent = object.scopes.back();
            assert(parent.kind == Scope::Kind::Structure);
            parent.value["Properties"].push_back(std::move(entry));
        }
    }

    void JsonSaver::beginArray(uint32_t& count)
    {
        getCurrentObject().scopes.push_back(Scope{ Scope::Kind::Array, Json::array(), std::string(), std::string() });
    }

    void JsonSaver::endArray()
    {
        std::vector<Scope>& scopes = getCurrentObject().scopes;
        Scope scope = std::move(scopes.back());
        scopes.pop_back();
        assert(scope.kind == Scope::Kind::Array);
        appendValue(std::move(scope.value));
    }

    void JsonSaver::beginPair()
    {
        getCurrentObject().scopes.push_back(Scope{ Scope::Kind::Pair, Json::array(), std::string(), std::string() });
    }

    void JsonSaver::endPair()
    {
        std::vector<Scope>& scopes = getCurrentObject().scopes;
        Scope scope = std::move(scopes.back());
        scopes.pop_back();
        assert(scope.kind == Scope::Kind::Pair);
        appendValue(std::move(scope.value));
    }

    void JsonSaver::appendValue(Json value)
    {
        std::vector<Scope>& scopes = getCurrentObject().scopes;
        assert(!scopes.empty() && scopes.back().kind != Scope::Kind::Structure);
        scopes.back().value.push_back(std::move(value));
    }

    JsonSaver::ObjectBuilder& JsonSaver::getCurrentObject()
    {
        assert(!mObjectStack.empty());
        return mObjects[mObjectStack.back()];
    }

    std::string JsonSaver::pack(std::span<const AssetExportEntry> exportEntries, std::span<const AssetImportEntry> importEntries, int indent) const
    {
        assert(exportEntries.size() == mObjects.size());

        Json objects = Json::array();
        for (size_t i = 0; i < mObjects.size(); ++i)
        {
            Json properties = mObjects[i].properties;
            resolveRefs(properties, exportEntries, importEntries);

            Json object = Json::object();
            object["Guid"] = exportEntries[i].guid.toString();
            object["Class"] = mObjects[i].className;
            object["Owner"] = resolveRef(exportEntries[i].ownerId, exportEntries, importEntries);
            object["Properties"] = std::move(properties);
            objects.push_back(std::move(object));
        }

        Json imports = Json::array();
        for (const AssetImportEntry& importEntry : importEntries)
        {
            Json item = Json::object();
            item["Guid"] = importEntry.guid.toString();
            item["Class"] = std::string(importEntry.className.toStringView());
            if (!importEntry.assetPath.empty())
                item["Path"] = importEntry.assetPath;
            imports.push_back(std::move(item));
        }

        Json root = Json::object();
        root["Imports"] = std::move(imports);
        root["Objects"] = std::move(objects);
        return root.dump(indent, ' ', false, Json::error_handler_t::replace);
    }
}
