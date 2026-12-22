#include "ScriptMetadataJson.h"

#include <nlohmann/json.hpp>

namespace hyp::ScriptMetadataJson
{
    namespace
    {
        using json = nlohmann::json;

        std::string toString(HString value)
        {
            return std::string(value.toStringView());
        }

        const char* kindToString(ScriptTypeKind kind)
        {
            switch (kind)
            {
            case ScriptTypeKind::Entity_Script: return "entityScript";
            default: return "enum";
            }
        }

        ScriptTypeKind kindFromString(const std::string& value)
        {
            if (value == "entityScript")
                return ScriptTypeKind::Entity_Script;
            return ScriptTypeKind::Enumeration;
        }

        json toJson(const std::vector<ScriptFileMetadata>& metadata)
        {
            json files = json::array();
            for (const ScriptFileMetadata& file : metadata)
            {
                json types = json::array();
                for (const ScriptTypeInfo& type : file.types)
                {
                    json fields = json::array();
                    for (const ScriptFieldInfo& field : type.fields)
                    {
                        fields.push_back({
                            { "name", toString(field.name) },
                            { "typeName", toString(field.typeName) },
                            { "defaultValue", field.defaultValue }
                        });
                    }

                    json enumMembers = json::array();
                    for (HString member : type.enumMembers)
                        enumMembers.push_back(toString(member));

                    types.push_back({
                        { "fullName", toString(type.fullName) },
                        { "kind", kindToString(type.kind) },
                        { "baseTypeName", toString(type.baseTypeName) },
                        { "isAbstract", type.isAbstract },
                        { "fields", std::move(fields) },
                        { "enumMembers", std::move(enumMembers) }
                    });
                }
                files.push_back({ { "path", file.path }, { "types", std::move(types) } });
            }
            return files;
        }
    }

    std::string toText(const std::vector<ScriptFileMetadata>& metadata)
    {
        return toJson(metadata).dump();
    }

    bool fromText(std::string_view text, std::vector<ScriptFileMetadata>& metadata)
    {
        const json document = json::parse(text, nullptr, false);
        if (document.is_discarded() || !document.is_array())
            return false;

        metadata = fromJson(document);
        return true;
    }

    std::vector<ScriptFileMetadata> fromJson(const json& document)
    {
        std::vector<ScriptFileMetadata> metadata;
        for (const json& fileItem : document)
        {
            ScriptFileMetadata& file = metadata.emplace_back();
            file.path = fileItem.value("path", std::string{});
            for (const json& typeItem : fileItem.value("types", json::array()))
            {
                ScriptTypeInfo& type = file.types.emplace_back();
                type.fullName = HString(typeItem.value("fullName", std::string{}));
                type.kind = kindFromString(typeItem.value("kind", std::string{}));
                type.baseTypeName = HString(typeItem.value("baseTypeName", std::string{}));
                type.isAbstract = typeItem.value("isAbstract", false);

                for (const json& fieldItem : typeItem.value("fields", json::array()))
                {
                    ScriptFieldInfo& field = type.fields.emplace_back();
                    field.name = HString(fieldItem.value("name", std::string{}));
                    field.typeName = HString(fieldItem.value("typeName", std::string{}));
                    field.defaultValue = fieldItem.value("defaultValue", std::string{});
                }

                for (const json& memberItem : typeItem.value("enumMembers", json::array()))
                    type.enumMembers.emplace_back(memberItem.get<std::string>());
            }
        }
        return metadata;
    }
}
