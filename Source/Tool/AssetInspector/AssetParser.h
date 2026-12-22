#pragma once
#include <Core/Asset/Asset.h>
#include <Core/Common/Guid.h>
#include <Core/Common/HString.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace hyp::inspector
{
    enum class AssetSourceKind
    {
        Engine,
        Project,
        Standalone,
    };

    enum class SchemaStatus
    {
        Matched,
        MissingClass,
        MissingProperty,
        TypeMismatch,
        UnknownType,
        ReadError,
    };

    enum class ValueKind
    {
        Null,
        Bool,
        Int64,
        UInt64,
        Double,
        String,
        HString,
        Guid,
        Enum,
        EnumFlags,
        ObjectRef,
        SoftRef,
        BulkData,
        Structure,
        Array,
        Map,
        Pair,
        Optional,
        Variant,
        UnknownBytes,
    };

    struct DiagnosticEntry
    {
        enum class Severity
        {
            Info,
            Warning,
            Error,
        };

        Severity severity = Severity::Info;
        std::string location;
        std::string message;
    };

    struct ParsedValue;

    struct ParsedProperty
    {
        std::string name;
        std::string recordedTypeName;
        std::string expectedTypeName;
        SchemaStatus status = SchemaStatus::Matched;
        uint64_t offset = 0;
        uint64_t size = 0;
        std::vector<uint8_t> rawBytes;
        std::shared_ptr<ParsedValue> value;
    };

    struct ParsedValue
    {
        ValueKind kind = ValueKind::Null;
        std::string typeName;

        bool boolVal = false;
        int64_t intVal = 0;
        uint64_t uintVal = 0;
        double doubleVal = 0.0;
        std::string strVal;
        Guid guidVal{};

        // ObjectRef
        int32_t objectRefId = 0;
        bool isImportRef = false;
        uint32_t refTableIndex = 0;
        std::string refClassName;
        std::string refAssetPath;
        bool refResolved = true;

        // BulkData
        uint64_t bulkSize = 0;
        uint64_t bulkOffset = 0;

        // EnumFlags / Array / Map / Pair / Optional / Variant / Structure
        uint32_t structVersion = 0;
        uint32_t variantIndex = 0;
        bool hasOptionalValue = false;
        std::vector<std::string> enumFlags;
        std::vector<ParsedProperty> structProperties;
        std::vector<std::shared_ptr<ParsedValue>> elements;
        std::vector<std::pair<std::shared_ptr<ParsedValue>, std::shared_ptr<ParsedValue>>> mapEntries;
        std::vector<uint8_t> rawBytes;

        std::string summary() const;
    };

    struct ParsedObject
    {
        int32_t exportId = 0; // -1, -2, ...
        Guid guid{};
        std::string exportClassName;
        int32_t ownerId = 0;

        std::string bodyClassName;
        uint32_t bodyVersion = 0;
        uint32_t bodyPropCount = 0;
        uint64_t bodyByteLength = 0;
        bool classExistsInReflection = false;
        bool bodyDecodeOk = true;
        std::string bodyDecodeError;

        std::vector<ParsedProperty> properties;
    };

    struct ImportResolution
    {
        uint32_t importIndex = 0;
        AssetImportEntry entry;
        bool resolved = false;
        AssetSourceKind resolvedSource = AssetSourceKind::Engine;
        std::string resolvedPath;
        std::string resolvedClassName;
        bool classMatches = true;
    };

    struct ParsedAsset
    {
        std::filesystem::path physicalPath;
        std::string virtualPath;
        AssetSourceKind sourceKind = AssetSourceKind::Standalone;
        uint64_t fileSize = 0;

        bool headerOk = false;
        std::string headerError;
        AssetHeader header;
        uint64_t bulkSectionOffset = 0;

        std::vector<ImportResolution> importResolutions;
        std::vector<ParsedObject> objects;
        std::vector<DiagnosticEntry> diagnostics;

        uint32_t brokenImportCount = 0;
        uint32_t schemaWarningCount = 0;
    };

    struct ScannedAssetSummary
    {
        std::filesystem::path physicalPath;
        std::string virtualPath;
        AssetSourceKind sourceKind = AssetSourceKind::Engine;
        uint64_t fileSize = 0;
        Guid rootGuid{};
        std::string rootClassName;
        std::vector<AssetImportEntry> imports;
        uint32_t brokenImportCount = 0;
        bool headerValid = false;
        std::string error;
    };

    class AssetIndex
    {
    public:
        void clear();
        void scanDirectory(const std::filesystem::path& root, AssetSourceKind sourceKind);
        void validateImports();

        const ScannedAssetSummary* findByGuid(Guid guid) const;
        const ScannedAssetSummary* findByVirtualPath(const std::string& virtualPath) const;

        const std::vector<ScannedAssetSummary>& getEngineAssets() const noexcept { return mEngineAssets; }
        const std::vector<ScannedAssetSummary>& getProjectAssets() const noexcept { return mProjectAssets; }
        const std::vector<const ScannedAssetSummary*>& getAllAssetsSorted() const noexcept { return mAllSorted; }

        uint32_t getProjectBrokenAssetCount() const noexcept { return mProjectBrokenAssetCount; }
        uint32_t getEngineBrokenAssetCount() const noexcept { return mEngineBrokenAssetCount; }

    private:
        std::vector<ScannedAssetSummary> mEngineAssets;
        std::vector<ScannedAssetSummary> mProjectAssets;
        std::unordered_map<Guid, const ScannedAssetSummary*> mGuidMap;
        std::map<std::string, const ScannedAssetSummary*> mPathMap;
        std::vector<const ScannedAssetSummary*> mAllSorted;
        uint32_t mProjectBrokenAssetCount = 0;
        uint32_t mEngineBrokenAssetCount = 0;
    };

    class AssetParser
    {
    public:
        static ParsedAsset parseFile(
            const std::filesystem::path& physicalPath,
            const std::string& virtualPath,
            AssetSourceKind sourceKind,
            const AssetIndex& index
        );

        static bool patchHeaderImports(
            const std::filesystem::path& physicalPath,
            const std::vector<AssetImportEntry>& newImports,
            std::string& outError
        );

        static nlohmann::json exportToJson(const ParsedAsset& asset);
    };
}
