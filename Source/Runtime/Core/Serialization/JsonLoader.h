#pragma once
#include "Archive.h"
#include "../Asset/Asset.h"
#include "../Common/Guid.h"

#include <nlohmann/json.hpp>

#include <deque>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace hyp
{
    class JsonLoader : public Archive
    {
    public:
        JsonLoader();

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

        bool parse(std::string_view text);

        std::vector<AssetExportEntry> getExportEntries() const;
        std::vector<AssetImportEntry> getImportEntries() const;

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
            const nlohmann::ordered_json* node;
            size_t index = 0;
            bool collapsed = false;
        };

        struct ObjectCursor
        {
            const nlohmann::ordered_json* object;
            size_t nextProperty = 0;
            std::vector<Scope> scopes;
        };

        enum class ValueKind
        {
            Scalar,
            Container,
        };

        template <typename T>
        void readNumbers(T* values, size_t count);

        const nlohmann::ordered_json* takeValue(ValueKind kind);

        ObjectCursor& getCurrentObject();

        int32_t findRef(const nlohmann::ordered_json& node) const;

        const nlohmann::ordered_json& makeGuidStructure(std::string_view guidString);

    private:
        nlohmann::ordered_json mRoot;
        std::unordered_map<Guid, int32_t> mGuidToRef;
        std::vector<ObjectCursor> mObjectStack;
        int32_t mCurrentObjectRef = 0;
        std::deque<nlohmann::ordered_json> mSyntheticNodes;
    };
}
