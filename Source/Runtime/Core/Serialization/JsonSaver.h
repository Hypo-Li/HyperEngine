#pragma once
#include "Archive.h"
#include "../Asset/Asset.h"

#include <nlohmann/json.hpp>

#include <span>
#include <string>
#include <vector>

namespace hyp
{
    class JsonSaver : public Archive
    {
    public:
        JsonSaver();

        void serialize(bool* value, size_t count = 1) override;
        void serialize(char* value, size_t count = 1) override;
        void serialize(wchar_t* value, size_t count = 1) override;
        void serialize(int8_t* value, size_t count = 1) override;
        void serialize(int16_t* value, size_t count = 1) override;
        void serialize(int32_t* value, size_t count = 1) override;
        void serialize(int64_t* value, size_t count = 1) override;
        void serialize(uint8_t* value, size_t count = 1) override;
        void serialize(uint16_t* value, size_t count = 1) override;
        void serialize(uint32_t* value, size_t count = 1) override;
        void serialize(uint64_t* value, size_t count = 1) override;
        void serialize(float* value, size_t count = 1) override;
        void serialize(double* value, size_t count = 1) override;
        void serialize(std::string* value, size_t count = 1) override;
        void serialize(HString* value, size_t count = 1) override;
        void serializeObjectRef(int32_t& ref) override;

        void beginStructure(HString& typeName, uint32_t& version, uint32_t& propCount) override;
        void endStructure() override;
        void beginObject(HString& typeName, uint32_t& version, uint32_t& propCount) override;
        void endObject() override;
        void beginProperty(HString& name, HString& typeName) override;
        void endProperty() override;
        void beginArray(uint32_t& count) override;
        void endArray() override;
        void beginPair() override;
        void endPair() override;

        // exportEntries 的下标必须与 beginObject 的调用顺序一致
        std::string pack(std::span<const AssetExportEntry> exportEntries, std::span<const AssetImportEntry> importEntries, int indent = 4) const;

    private:
        struct Scope
        {
            enum class Kind
            {
                Property,
                Structure,
                Array,
                Pair,
            };

            Kind kind;
            nlohmann::ordered_json value;
            std::string name;
            std::string typeName;
        };

        struct ObjectBuilder
        {
            std::string className;
            nlohmann::ordered_json properties = nlohmann::ordered_json::array();
            std::vector<Scope> scopes;
        };

        template <typename T>
        void writeNumbers(const T* values, size_t count);

        void appendValue(nlohmann::ordered_json value);

        ObjectBuilder& getCurrentObject();

    private:
        std::vector<ObjectBuilder> mObjects;
        std::vector<uint32_t> mObjectStack;
    };
}
