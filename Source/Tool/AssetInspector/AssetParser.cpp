#include "AssetParser.h"

#include <Core/Reflection/Class.h>
#include <Core/Reflection/Enumeration.h>
#include <Core/Reflection/Fundamental.h>
#include <Core/Reflection/Property.h>
#include <Core/Reflection/Reflection.h>
#include <Core/Reflection/Special.h>
#include <Core/Reflection/Structure.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace hyp::inspector
{
    namespace
    {
        std::string normalizeSlashes(std::string s)
        {
            std::replace(s.begin(), s.end(), '\\', '/');
            return s;
        }

        std::string makeVirtualAssetPath(const std::filesystem::path& filePath, const std::filesystem::path& root, AssetSourceKind kind)
        {
            std::error_code ec;
            std::filesystem::path rel = std::filesystem::relative(filePath, root, ec);
            if (ec || rel.empty())
                return filePath.string();
            rel.replace_extension();
            std::string prefix = (kind == AssetSourceKind::Engine) ? "Engine/" : "Project/";
            return prefix + normalizeSlashes(rel.generic_string());
        }

        bool tryReadFileHeader(const std::filesystem::path& path, AssetHeader& outHeader, uint64_t& outFileSize, std::string& outError)
        {
            std::error_code ec;
            outFileSize = std::filesystem::file_size(path, ec);
            if (ec)
            {
                outError = "Failed to stat file: " + ec.message();
                return false;
            }

            std::ifstream file(path, std::ios::binary);
            if (!file.is_open())
            {
                outError = "Failed to open file";
                return false;
            }

            uint32_t prefix[3] = {};
            file.read(reinterpret_cast<char*>(prefix), sizeof(prefix));
            if (!file)
            {
                outError = "File smaller than 12-byte header prefix";
                return false;
            }
            if (prefix[0] != AssetHeader::kMagic)
            {
                outError = "Invalid magic (expected HYPA)";
                return false;
            }
            if (prefix[1] != AssetHeader::kVersion)
            {
                outError = "Unsupported asset header version: " + std::to_string(prefix[1]);
                return false;
            }

            const uint32_t headerLen = prefix[2];
            if (headerLen < sizeof(prefix) + sizeof(uint64_t) || headerLen > outFileSize)
            {
                outError = "Invalid headerByteLength: " + std::to_string(headerLen);
                return false;
            }

            std::vector<uint8_t> headerBytes(headerLen);
            std::memcpy(headerBytes.data(), prefix, sizeof(prefix));
            file.read(reinterpret_cast<char*>(headerBytes.data() + sizeof(prefix)), headerLen - sizeof(prefix));
            if (!file)
            {
                outError = "Failed to read full header";
                return false;
            }

            outHeader = AssetHeader::unpack(headerBytes);
            if (outHeader.exports.empty())
            {
                outError = "Header has no exports";
                return false;
            }
            return true;
        }

        struct ObjectBufferSlice
        {
            std::vector<uint8_t> bytes;
            uint64_t offset = 0;
        };

        class BodyStream
        {
        public:
            bool unpack(std::span<const uint8_t> data, std::string& outError)
            {
                size_t cursor = 0;
                auto readBytes = [&](void* dst, size_t size) -> bool
                {
                    if (cursor + size > data.size())
                    {
                        outError = "Unexpected EOF while unpacking body tables";
                        return false;
                    }
                    std::memcpy(dst, data.data() + cursor, size);
                    cursor += size;
                    return true;
                };
                auto readString = [&](std::string& outStr) -> bool
                {
                    uint32_t len = 0;
                    if (!readBytes(&len, sizeof(len)))
                        return false;
                    if (cursor + len > data.size())
                    {
                        outError = "String length exceeds body size";
                        return false;
                    }
                    outStr.assign(reinterpret_cast<const char*>(data.data() + cursor), len);
                    cursor += len;
                    return true;
                };

                uint32_t strCount = 0;
                if (!readBytes(&strCount, sizeof(strCount)))
                    return false;
                mStrings.resize(strCount);
                for (uint32_t i = 0; i < strCount; ++i)
                {
                    if (!readString(mStrings[i]))
                        return false;
                }

                uint32_t hstrCount = 0;
                if (!readBytes(&hstrCount, sizeof(hstrCount)))
                    return false;
                mHStrings.resize(hstrCount);
                for (uint32_t i = 0; i < hstrCount; ++i)
                {
                    if (!readString(mHStrings[i]))
                        return false;
                }

                uint32_t objCount = 0;
                if (!readBytes(&objCount, sizeof(objCount)))
                    return false;
                mObjects.resize(objCount);
                for (uint32_t i = 0; i < objCount; ++i)
                {
                    uint64_t len = 0;
                    if (!readBytes(&len, sizeof(len)))
                        return false;
                    if (cursor + len > data.size())
                    {
                        outError = "ObjectBuffer length exceeds body size";
                        return false;
                    }
                    mObjects[i].offset = 0;
                    mObjects[i].bytes.resize(static_cast<size_t>(len));
                    if (len > 0)
                        std::memcpy(mObjects[i].bytes.data(), data.data() + cursor, static_cast<size_t>(len));
                    cursor += static_cast<size_t>(len);
                }
                return true;
            }

            size_t objectCount() const noexcept { return mObjects.size(); }
            const ObjectBufferSlice& objectSlice(size_t idx) const { return mObjects[idx]; }

            bool readRaw(size_t objIdx, uint64_t& cursor, void* dst, size_t size) const
            {
                const auto& buf = mObjects[objIdx].bytes;
                if (cursor + size > buf.size())
                    return false;
                std::memcpy(dst, buf.data() + cursor, size);
                cursor += size;
                return true;
            }

            template <typename T>
            bool readPod(size_t objIdx, uint64_t& cursor, T& outVal) const
            {
                return readRaw(objIdx, cursor, &outVal, sizeof(T));
            }

            bool readString(size_t objIdx, uint64_t& cursor, std::string& outVal) const
            {
                uint32_t id = 0;
                if (!readPod(objIdx, cursor, id) || id >= mStrings.size())
                    return false;
                outVal = mStrings[id];
                return true;
            }

            bool readHString(size_t objIdx, uint64_t& cursor, std::string& outVal) const
            {
                uint32_t id = 0;
                if (!readPod(objIdx, cursor, id) || id >= mHStrings.size())
                    return false;
                outVal = mHStrings[id];
                return true;
            }

        private:
            std::vector<std::string> mStrings;
            std::vector<std::string> mHStrings;
            std::vector<ObjectBufferSlice> mObjects;
        };

        std::string formatBytesPreview(std::span<const uint8_t> bytes, size_t maxBytes = 16)
        {
            std::ostringstream oss;
            const size_t n = std::min(bytes.size(), maxBytes);
            for (size_t i = 0; i < n; ++i)
            {
                if (i > 0)
                    oss << ' ';
                char buf[4];
                std::snprintf(buf, sizeof(buf), "%02X", bytes[i]);
                oss << buf;
            }
            if (bytes.size() > maxBytes)
                oss << " ...";
            return oss.str();
        }

        std::shared_ptr<ParsedValue> makeRefValue(int32_t refId, const ParsedAsset& asset, const AssetIndex& index)
        {
            auto val = std::make_shared<ParsedValue>();
            val->kind = ValueKind::ObjectRef;
            val->objectRefId = refId;
            if (refId == 0)
            {
                val->kind = ValueKind::Null;
                val->refResolved = true;
                return val;
            }
            if (refId > 0)
            {
                val->isImportRef = true;
                uint32_t idx = static_cast<uint32_t>(refId - 1);
                val->refTableIndex = idx;
                if (idx < asset.importResolutions.size())
                {
                    const auto& res = asset.importResolutions[idx];
                    val->guidVal = res.entry.guid;
                    val->refClassName = std::string(res.entry.className.toStringView());
                    val->refAssetPath = res.entry.assetPath;
                    val->refResolved = res.resolved;
                    if (res.resolved && !res.resolvedPath.empty())
                        val->refAssetPath = res.resolvedPath;
                }
                else
                {
                    val->refResolved = false;
                }
            }
            else
            {
                val->isImportRef = false;
                uint32_t idx = static_cast<uint32_t>(-refId - 1);
                val->refTableIndex = idx;
                if (idx < asset.header.exports.size())
                {
                    const auto& exp = asset.header.exports[idx];
                    val->guidVal = exp.guid;
                    val->refClassName = std::string(exp.className.toStringView());
                    val->refResolved = true;
                }
                else
                {
                    val->refResolved = false;
                }
            }
            (void)index;
            return val;
        }

        std::shared_ptr<ParsedValue> decodeByTypeNameOrReflection(
            const BodyStream& body,
            size_t objIdx,
            uint64_t& cursor,
            uint64_t limitEnd,
            const std::string& typeName,
            Type* knownType,
            const ParsedAsset& asset,
            const AssetIndex& index,
            std::vector<DiagnosticEntry>& diagnostics,
            bool& outOk
        );

        std::shared_ptr<ParsedValue> decodeStructure(
            const BodyStream& body,
            size_t objIdx,
            uint64_t& cursor,
            uint64_t limitEnd,
            Structure* structure,
            const std::string& fallbackTypeName,
            const ParsedAsset& asset,
            const AssetIndex& index,
            std::vector<DiagnosticEntry>& diagnostics,
            bool& outOk
        )
        {
            auto val = std::make_shared<ParsedValue>();
            std::string recordedStructName;
            uint32_t version = 0;
            uint32_t propCount = 0;
            if (!body.readHString(objIdx, cursor, recordedStructName) ||
                !body.readPod(objIdx, cursor, version) ||
                !body.readPod(objIdx, cursor, propCount))
            {
                outOk = false;
                return nullptr;
            }

            val->kind = ValueKind::Structure;
            val->typeName = recordedStructName.empty() ? fallbackTypeName : recordedStructName;
            val->structVersion = version;

            for (uint32_t p = 0; p < propCount; ++p)
            {
                std::string propName;
                std::string propTypeName;
                uint32_t propSize = 0;
                if (!body.readHString(objIdx, cursor, propName) ||
                    !body.readHString(objIdx, cursor, propTypeName) ||
                    !body.readPod(objIdx, cursor, propSize))
                {
                    outOk = false;
                    return nullptr;
                }

                uint64_t propStart = cursor;
                uint64_t propEnd = propStart + propSize;
                if (propEnd > limitEnd)
                {
                    outOk = false;
                    return nullptr;
                }

                ParsedProperty prop;
                prop.name = propName;
                prop.recordedTypeName = propTypeName;
                prop.offset = propStart;
                prop.size = propSize;
                prop.rawBytes.assign(
                    body.objectSlice(objIdx).bytes.begin() + static_cast<ptrdiff_t>(propStart),
                    body.objectSlice(objIdx).bytes.begin() + static_cast<ptrdiff_t>(propEnd)
                );

                Property* reflProp = structure ? structure->getProperty(HString(propName)) : nullptr;
                Type* reflType = reflProp ? reflProp->getDeclaredType() : nullptr;
                if (!structure)
                    prop.status = SchemaStatus::MissingClass;
                else if (!reflProp)
                    prop.status = SchemaStatus::MissingProperty;
                else if (!reflType || std::string(reflType->getName().toStringView()) != propTypeName)
                {
                    prop.status = SchemaStatus::TypeMismatch;
                    if (reflType)
                        prop.expectedTypeName = std::string(reflType->getName().toStringView());
                }
                else
                {
                    prop.status = SchemaStatus::Matched;
                    prop.expectedTypeName = std::string(reflType->getName().toStringView());
                }

                Type* decodeType = (prop.status == SchemaStatus::Matched)
                    ? reflType
                    : Reflection::getType(HString(propTypeName));

                bool propOk = true;
                prop.value = decodeByTypeNameOrReflection(
                    body, objIdx, cursor, propEnd, propTypeName, decodeType, asset, index, diagnostics, propOk
                );
                if (!propOk || !prop.value)
                {
                    prop.status = SchemaStatus::ReadError;
                    prop.value = std::make_shared<ParsedValue>();
                    prop.value->kind = ValueKind::UnknownBytes;
                    prop.value->typeName = propTypeName;
                    prop.value->rawBytes = prop.rawBytes;
                }
                else if (prop.value->kind == ValueKind::UnknownBytes && prop.status == SchemaStatus::Matched)
                {
                    prop.status = SchemaStatus::UnknownType;
                }

                cursor = propEnd;
                val->structProperties.push_back(std::move(prop));
            }

            if (val->typeName == "hyp::Guid" && val->structProperties.size() == 4)
            {
                val->kind = ValueKind::Guid;
                val->guidVal.A = static_cast<uint32_t>(val->structProperties[0].value->uintVal);
                val->guidVal.B = static_cast<uint32_t>(val->structProperties[1].value->uintVal);
                val->guidVal.C = static_cast<uint32_t>(val->structProperties[2].value->uintVal);
                val->guidVal.D = static_cast<uint32_t>(val->structProperties[3].value->uintVal);
            }
            return val;
        }

        std::shared_ptr<ParsedValue> decodeFundamentalByName(
            const BodyStream& body,
            size_t objIdx,
            uint64_t& cursor,
            const std::string& typeName
        )
        {
            auto v = std::make_shared<ParsedValue>();
            v->typeName = typeName;
            if (typeName == "bool")
            {
                uint8_t b = 0;
                if (!body.readPod(objIdx, cursor, b)) return nullptr;
                v->kind = ValueKind::Bool;
                v->boolVal = (b != 0);
                return v;
            }
            if (typeName == "char" || typeName == "int8_t" || typeName == "signed char")
            {
                int8_t x = 0;
                if (!body.readPod(objIdx, cursor, x)) return nullptr;
                v->kind = ValueKind::Int64;
                v->intVal = x;
                return v;
            }
            if (typeName == "int16_t" || typeName == "short")
            {
                int16_t x = 0;
                if (!body.readPod(objIdx, cursor, x)) return nullptr;
                v->kind = ValueKind::Int64;
                v->intVal = x;
                return v;
            }
            if (typeName == "int32_t" || typeName == "int")
            {
                int32_t x = 0;
                if (!body.readPod(objIdx, cursor, x)) return nullptr;
                v->kind = ValueKind::Int64;
                v->intVal = x;
                return v;
            }
            if (typeName == "int64_t" || typeName == "long long")
            {
                int64_t x = 0;
                if (!body.readPod(objIdx, cursor, x)) return nullptr;
                v->kind = ValueKind::Int64;
                v->intVal = x;
                return v;
            }
            if (typeName == "uint8_t" || typeName == "unsigned char")
            {
                uint8_t x = 0;
                if (!body.readPod(objIdx, cursor, x)) return nullptr;
                v->kind = ValueKind::UInt64;
                v->uintVal = x;
                return v;
            }
            if (typeName == "uint16_t" || typeName == "unsigned short")
            {
                uint16_t x = 0;
                if (!body.readPod(objIdx, cursor, x)) return nullptr;
                v->kind = ValueKind::UInt64;
                v->uintVal = x;
                return v;
            }
            if (typeName == "uint32_t" || typeName == "unsigned int")
            {
                uint32_t x = 0;
                if (!body.readPod(objIdx, cursor, x)) return nullptr;
                v->kind = ValueKind::UInt64;
                v->uintVal = x;
                return v;
            }
            if (typeName == "uint64_t" || typeName == "unsigned long long")
            {
                uint64_t x = 0;
                if (!body.readPod(objIdx, cursor, x)) return nullptr;
                v->kind = ValueKind::UInt64;
                v->uintVal = x;
                return v;
            }
            if (typeName == "float")
            {
                float x = 0.0f;
                if (!body.readPod(objIdx, cursor, x)) return nullptr;
                v->kind = ValueKind::Double;
                v->doubleVal = x;
                return v;
            }
            if (typeName == "double")
            {
                double x = 0.0;
                if (!body.readPod(objIdx, cursor, x)) return nullptr;
                v->kind = ValueKind::Double;
                v->doubleVal = x;
                return v;
            }
            if (typeName == "wchar_t")
            {
                wchar_t x = 0;
                if (!body.readPod(objIdx, cursor, x)) return nullptr;
                v->kind = ValueKind::UInt64;
                v->uintVal = static_cast<uint64_t>(x);
                return v;
            }
            return nullptr;
        }

        std::shared_ptr<ParsedValue> decodeByTypeNameOrReflection(
            const BodyStream& body,
            size_t objIdx,
            uint64_t& cursor,
            uint64_t limitEnd,
            const std::string& typeName,
            Type* knownType,
            const ParsedAsset& asset,
            const AssetIndex& index,
            std::vector<DiagnosticEntry>& diagnostics,
            bool& outOk
        )
        {
            Type* type = knownType ? knownType : Reflection::getType(HString(typeName));

            if (type)
            {
                switch (type->getKind())
                {
                case Type::Kind::Fundamental:
                {
                    auto v = decodeFundamentalByName(body, objIdx, cursor, std::string(type->getName().toStringView()));
                    if (!v) outOk = false;
                    return v;
                }
                case Type::Kind::Enumeration:
                {
                    auto* enumeration = static_cast<Enumeration*>(type);
                    auto v = std::make_shared<ParsedValue>();
                    v->typeName = typeName;
                    if (enumeration->isBitMask())
                    {
                        uint32_t count = 0;
                        if (!body.readPod(objIdx, cursor, count)) { outOk = false; return nullptr; }
                        v->kind = ValueKind::EnumFlags;
                        v->enumFlags.resize(count);
                        for (uint32_t i = 0; i < count; ++i)
                        {
                            if (!body.readHString(objIdx, cursor, v->enumFlags[i])) { outOk = false; return nullptr; }
                        }
                    }
                    else
                    {
                        v->kind = ValueKind::Enum;
                        if (!body.readHString(objIdx, cursor, v->strVal)) { outOk = false; return nullptr; }
                    }
                    return v;
                }
                case Type::Kind::Structure:
                {
                    return decodeStructure(
                        body, objIdx, cursor, limitEnd,
                        static_cast<Structure*>(type), typeName, asset, index, diagnostics, outOk
                    );
                }
                case Type::Kind::Class:
                {
                    int32_t refId = 0;
                    if (!body.readPod(objIdx, cursor, refId)) { outOk = false; return nullptr; }
                    return makeRefValue(refId, asset, index);
                }
                case Type::Kind::Special:
                {
                    auto* special = static_cast<Special*>(type);
                    switch (special->getCase())
                    {
                    case Special::Case::StdString:
                    {
                        auto v = std::make_shared<ParsedValue>();
                        v->kind = ValueKind::String;
                        v->typeName = typeName;
                        if (!body.readString(objIdx, cursor, v->strVal)) { outOk = false; return nullptr; }
                        return v;
                    }
                    case Special::Case::HypHString:
                    {
                        auto v = std::make_shared<ParsedValue>();
                        v->kind = ValueKind::HString;
                        v->typeName = typeName;
                        if (!body.readHString(objIdx, cursor, v->strVal)) { outOk = false; return nullptr; }
                        return v;
                    }
                    case Special::Case::HypBulkData:
                    {
                        auto v = std::make_shared<ParsedValue>();
                        v->kind = ValueKind::BulkData;
                        v->typeName = typeName;
                        if (!body.readPod(objIdx, cursor, v->bulkSize)) { outOk = false; return nullptr; }
                        if (v->bulkSize > 0 && !body.readPod(objIdx, cursor, v->bulkOffset)) { outOk = false; return nullptr; }
                        return v;
                    }
                    case Special::Case::HypObjSoftRef:
                    {
                        auto v = std::make_shared<ParsedValue>();
                        v->kind = ValueKind::SoftRef;
                        v->typeName = typeName;
                        auto guidVal = decodeStructure(body, objIdx, cursor, limitEnd, Reflection::getStructure<Guid>(), "hyp::Guid", asset, index, diagnostics, outOk);
                        if (!outOk || !guidVal) return nullptr;
                        v->guidVal = guidVal->guidVal;
                        if (!body.readHString(objIdx, cursor, v->refClassName)) { outOk = false; return nullptr; }
                        return v;
                    }
                    case Special::Case::StdArray:
                    case Special::Case::StdVector:
                    case Special::Case::StdList:
                    case Special::Case::StdSet:
                    case Special::Case::StdUnorderedSet:
                    {
                        Type* elemType = nullptr;
                        if (special->getCase() == Special::Case::StdArray) elemType = static_cast<StdArray*>(special)->getElementType();
                        else if (special->getCase() == Special::Case::StdVector) elemType = static_cast<StdVector*>(special)->getElementType();
                        else if (special->getCase() == Special::Case::StdList) elemType = static_cast<StdList*>(special)->getElementType();
                        else if (special->getCase() == Special::Case::StdSet) elemType = static_cast<StdSet*>(special)->getElementType();
                        else elemType = static_cast<StdUnorderedSet*>(special)->getElementType();

                        uint32_t count = 0;
                        if (!body.readPod(objIdx, cursor, count)) { outOk = false; return nullptr; }
                        auto v = std::make_shared<ParsedValue>();
                        v->kind = ValueKind::Array;
                        v->typeName = typeName;
                        v->elements.reserve(count);
                        for (uint32_t i = 0; i < count; ++i)
                        {
                            auto elem = decodeByTypeNameOrReflection(
                                body, objIdx, cursor, limitEnd,
                                elemType ? std::string(elemType->getName().toStringView()) : std::string(),
                                elemType, asset, index, diagnostics, outOk
                            );
                            if (!outOk || !elem) return nullptr;
                            v->elements.push_back(std::move(elem));
                        }
                        return v;
                    }
                    case Special::Case::StdMap:
                    case Special::Case::StdUnorderedMap:
                    {
                        Type* keyType = (special->getCase() == Special::Case::StdMap)
                            ? static_cast<StdMap*>(special)->getKeyType()
                            : static_cast<StdUnorderedMap*>(special)->getKeyType();
                        Type* valType = (special->getCase() == Special::Case::StdMap)
                            ? static_cast<StdMap*>(special)->getValueType()
                            : static_cast<StdUnorderedMap*>(special)->getValueType();

                        uint32_t count = 0;
                        if (!body.readPod(objIdx, cursor, count)) { outOk = false; return nullptr; }
                        auto v = std::make_shared<ParsedValue>();
                        v->kind = ValueKind::Map;
                        v->typeName = typeName;
                        v->mapEntries.reserve(count);
                        for (uint32_t i = 0; i < count; ++i)
                        {
                            auto k = decodeByTypeNameOrReflection(
                                body, objIdx, cursor, limitEnd,
                                keyType ? std::string(keyType->getName().toStringView()) : std::string(),
                                keyType, asset, index, diagnostics, outOk
                            );
                            if (!outOk || !k) return nullptr;
                            auto mv = decodeByTypeNameOrReflection(
                                body, objIdx, cursor, limitEnd,
                                valType ? std::string(valType->getName().toStringView()) : std::string(),
                                valType, asset, index, diagnostics, outOk
                            );
                            if (!outOk || !mv) return nullptr;
                            v->mapEntries.emplace_back(std::move(k), std::move(mv));
                        }
                        return v;
                    }
                    case Special::Case::StdPair:
                    {
                        auto* p = static_cast<StdPair*>(special);
                        auto v = std::make_shared<ParsedValue>();
                        v->kind = ValueKind::Pair;
                        v->typeName = typeName;
                        auto f = decodeByTypeNameOrReflection(
                            body, objIdx, cursor, limitEnd,
                            p->getFirstType() ? std::string(p->getFirstType()->getName().toStringView()) : std::string(),
                            p->getFirstType(), asset, index, diagnostics, outOk
                        );
                        if (!outOk || !f) return nullptr;
                        auto s = decodeByTypeNameOrReflection(
                            body, objIdx, cursor, limitEnd,
                            p->getSecondType() ? std::string(p->getSecondType()->getName().toStringView()) : std::string(),
                            p->getSecondType(), asset, index, diagnostics, outOk
                        );
                        if (!outOk || !s) return nullptr;
                        v->elements.push_back(std::move(f));
                        v->elements.push_back(std::move(s));
                        return v;
                    }
                    case Special::Case::StdOptional:
                    {
                        auto* opt = static_cast<StdOptional*>(special);
                        uint32_t count = 0;
                        if (!body.readPod(objIdx, cursor, count)) { outOk = false; return nullptr; }
                        auto v = std::make_shared<ParsedValue>();
                        v->kind = ValueKind::Optional;
                        v->typeName = typeName;
                        v->hasOptionalValue = (count > 0);
                        if (count == 1)
                        {
                            auto inner = decodeByTypeNameOrReflection(
                                body, objIdx, cursor, limitEnd,
                                opt->getValueType() ? std::string(opt->getValueType()->getName().toStringView()) : std::string(),
                                opt->getValueType(), asset, index, diagnostics, outOk
                            );
                            if (!outOk || !inner) return nullptr;
                            v->elements.push_back(std::move(inner));
                        }
                        return v;
                    }
                    case Special::Case::StdVariant:
                    {
                        auto* var = static_cast<StdVariant*>(special);
                        uint32_t typeIndex = 0;
                        if (!body.readPod(objIdx, cursor, typeIndex)) { outOk = false; return nullptr; }
                        auto types = var->getTypes();
                        if (typeIndex >= types.size()) { outOk = false; return nullptr; }
                        Type* activeType = types[typeIndex];
                        auto v = std::make_shared<ParsedValue>();
                        v->kind = ValueKind::Variant;
                        v->typeName = typeName;
                        v->variantIndex = typeIndex;
                        auto inner = decodeByTypeNameOrReflection(
                            body, objIdx, cursor, limitEnd,
                            activeType ? std::string(activeType->getName().toStringView()) : std::string(),
                            activeType, asset, index, diagnostics, outOk
                        );
                        if (!outOk || !inner) return nullptr;
                        v->elements.push_back(std::move(inner));
                        return v;
                    }
                    default:
                        break;
                    }
                    break;
                }
                }
            }

            // Fallback when type is absent from Reflection
            if (auto f = decodeFundamentalByName(body, objIdx, cursor, typeName))
                return f;

            if (typeName == "std::string" || typeName == "std::basic_string<char>")
            {
                auto v = std::make_shared<ParsedValue>();
                v->kind = ValueKind::String;
                v->typeName = typeName;
                if (!body.readString(objIdx, cursor, v->strVal)) { outOk = false; return nullptr; }
                return v;
            }
            if (typeName == "hyp::HString")
            {
                auto v = std::make_shared<ParsedValue>();
                v->kind = ValueKind::HString;
                v->typeName = typeName;
                if (!body.readHString(objIdx, cursor, v->strVal)) { outOk = false; return nullptr; }
                return v;
            }

            auto v = std::make_shared<ParsedValue>();
            v->kind = ValueKind::UnknownBytes;
            v->typeName = typeName;
            const auto& fullBuf = body.objectSlice(objIdx).bytes;
            if (cursor <= limitEnd && limitEnd <= fullBuf.size())
            {
                v->rawBytes.assign(
                    fullBuf.begin() + static_cast<ptrdiff_t>(cursor),
                    fullBuf.begin() + static_cast<ptrdiff_t>(limitEnd)
                );
                cursor = limitEnd;
            }
            return v;
        }
    }

    std::string ParsedValue::summary() const
    {
        switch (kind)
        {
        case ValueKind::Null: return "null";
        case ValueKind::Bool: return boolVal ? "true" : "false";
        case ValueKind::Int64: return std::to_string(intVal);
        case ValueKind::UInt64: return std::to_string(uintVal);
        case ValueKind::Double:
        {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.6g", doubleVal);
            return buf;
        }
        case ValueKind::String: return "\"" + strVal + "\"";
        case ValueKind::HString: return strVal.empty() ? "<empty>" : strVal;
        case ValueKind::Guid: return guidVal.toString();
        case ValueKind::Enum: return strVal;
        case ValueKind::EnumFlags:
        {
            if (enumFlags.empty()) return "<none>";
            std::string out;
            for (size_t i = 0; i < enumFlags.size(); ++i)
            {
                if (i > 0) out += " | ";
                out += enumFlags[i];
            }
            return out;
        }
        case ValueKind::ObjectRef:
        {
            if (isImportRef)
            {
                std::string s = "Import[" + std::to_string(refTableIndex) + "] ";
                s += refAssetPath.empty() ? guidVal.toString() : refAssetPath;
                if (!refResolved) s += " [BROKEN]";
                return s;
            }
            return "Export[" + std::to_string(refTableIndex) + "] (" + refClassName + ")";
        }
        case ValueKind::SoftRef:
            return "SoftRef(" + guidVal.toString() + ", " + refClassName + ")";
        case ValueKind::BulkData:
            return "BulkData(size=" + std::to_string(bulkSize) + ", offset=" + std::to_string(bulkOffset) + ")";
        case ValueKind::Structure:
            return typeName + " (" + std::to_string(structProperties.size()) + " props)";
        case ValueKind::Array:
            return "[" + std::to_string(elements.size()) + " items]";
        case ValueKind::Map:
            return "{" + std::to_string(mapEntries.size()) + " entries}";
        case ValueKind::Pair:
            return elements.size() == 2 ? ("(" + elements[0]->summary() + ", " + elements[1]->summary() + ")") : "(pair)";
        case ValueKind::Optional:
            return hasOptionalValue && !elements.empty() ? elements[0]->summary() : "<empty>";
        case ValueKind::Variant:
            return !elements.empty() ? ("[" + std::to_string(variantIndex) + "] " + elements[0]->summary()) : "<variant>";
        case ValueKind::UnknownBytes:
            return "<" + std::to_string(rawBytes.size()) + " bytes: " + formatBytesPreview(rawBytes) + ">";
        }
        return {};
    }

    void AssetIndex::clear()
    {
        mEngineAssets.clear();
        mProjectAssets.clear();
        mGuidMap.clear();
        mPathMap.clear();
        mAllSorted.clear();
        mProjectBrokenAssetCount = 0;
        mEngineBrokenAssetCount = 0;
    }

    void AssetIndex::scanDirectory(const std::filesystem::path& root, AssetSourceKind sourceKind)
    {
        auto& targetList = (sourceKind == AssetSourceKind::Engine) ? mEngineAssets : mProjectAssets;
        targetList.clear();

        if (root.empty() || !std::filesystem::is_directory(root))
            return;

        std::error_code iterEc;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root, iterEc))
        {
            if (!entry.is_regular_file() || entry.path().extension() != ".asset")
                continue;

            ScannedAssetSummary summary;
            summary.physicalPath = entry.path();
            summary.virtualPath = makeVirtualAssetPath(entry.path(), root, sourceKind);
            summary.sourceKind = sourceKind;

            AssetHeader header;
            summary.headerValid = tryReadFileHeader(entry.path(), header, summary.fileSize, summary.error);
            if (summary.headerValid)
            {
                summary.rootGuid = header.exports[0].guid;
                summary.rootClassName = std::string(header.exports[0].className.toStringView());
                summary.imports = std::move(header.imports);
            }
            targetList.push_back(std::move(summary));
        }
    }

    void AssetIndex::validateImports()
    {
        mGuidMap.clear();
        mPathMap.clear();
        mAllSorted.clear();
        mProjectBrokenAssetCount = 0;
        mEngineBrokenAssetCount = 0;

        auto registerList = [&](std::vector<ScannedAssetSummary>& list)
        {
            for (const auto& item : list)
            {
                if (item.headerValid)
                {
                    mGuidMap[item.rootGuid] = &item;
                    mPathMap[item.virtualPath] = &item;
                }
                mAllSorted.push_back(&item);
            }
        };
        registerList(mEngineAssets);
        registerList(mProjectAssets);

        auto checkList = [&](std::vector<ScannedAssetSummary>& list, uint32_t& brokenCount)
        {
            for (auto& item : list)
            {
                item.brokenImportCount = 0;
                if (!item.headerValid)
                    continue;
                for (const auto& imp : item.imports)
                {
                    if (mGuidMap.find(imp.guid) == mGuidMap.end())
                        ++item.brokenImportCount;
                }
                if (item.brokenImportCount > 0)
                    ++brokenCount;
            }
        };
        checkList(mEngineAssets, mEngineBrokenAssetCount);
        checkList(mProjectAssets, mProjectBrokenAssetCount);

        std::sort(mAllSorted.begin(), mAllSorted.end(), [](const ScannedAssetSummary* a, const ScannedAssetSummary* b)
        {
            return a->virtualPath < b->virtualPath;
        });
    }

    const ScannedAssetSummary* AssetIndex::findByGuid(Guid guid) const
    {
        auto it = mGuidMap.find(guid);
        return it != mGuidMap.end() ? it->second : nullptr;
    }

    const ScannedAssetSummary* AssetIndex::findByVirtualPath(const std::string& virtualPath) const
    {
        auto it = mPathMap.find(virtualPath);
        return it != mPathMap.end() ? it->second : nullptr;
    }

    ParsedAsset AssetParser::parseFile(
        const std::filesystem::path& physicalPath,
        const std::string& virtualPath,
        AssetSourceKind sourceKind,
        const AssetIndex& index
    )
    {
        ParsedAsset result;
        result.physicalPath = physicalPath;
        result.virtualPath = virtualPath.empty() ? physicalPath.filename().string() : virtualPath;
        result.sourceKind = sourceKind;

        result.headerOk = tryReadFileHeader(physicalPath, result.header, result.fileSize, result.headerError);
        if (!result.headerOk)
        {
            result.diagnostics.push_back({ DiagnosticEntry::Severity::Error, "Header", result.headerError });
            return result;
        }

        result.bulkSectionOffset = static_cast<uint64_t>(result.header.headerByteLength) + result.header.bodyByteLength;

        result.importResolutions.reserve(result.header.imports.size());
        for (uint32_t i = 0; i < result.header.imports.size(); ++i)
        {
            const auto& imp = result.header.imports[i];
            ImportResolution res;
            res.importIndex = i;
            res.entry = imp;
            if (const ScannedAssetSummary* target = index.findByGuid(imp.guid))
            {
                res.resolved = true;
                res.resolvedSource = target->sourceKind;
                res.resolvedPath = target->virtualPath;
                res.resolvedClassName = target->rootClassName;
                res.classMatches = (res.resolvedClassName == imp.className.toStringView());
                if (!res.classMatches)
                {
                    result.diagnostics.push_back({
                        DiagnosticEntry::Severity::Warning,
                        "Import[" + std::to_string(i) + "]",
                        "Class mismatch: expected " + std::string(imp.className.toStringView()) + ", found " + res.resolvedClassName
                    });
                }
            }
            else
            {
                res.resolved = false;
                ++result.brokenImportCount;
                result.diagnostics.push_back({
                    DiagnosticEntry::Severity::Error,
                    "Import[" + std::to_string(i) + "]",
                    "Unresolved GUID " + imp.guid.toString() + " (" + std::string(imp.className.toStringView()) + " @ " + imp.assetPath + ")"
                });
            }
            result.importResolutions.push_back(std::move(res));
        }

        if (result.bulkSectionOffset > result.fileSize)
        {
            result.diagnostics.push_back({
                DiagnosticEntry::Severity::Error,
                "Body",
                "headerByteLength + bodyByteLength exceeds file size"
            });
            return result;
        }

        std::ifstream file(physicalPath, std::ios::binary);
        if (!file.is_open())
        {
            result.diagnostics.push_back({ DiagnosticEntry::Severity::Error, "Body", "Failed to reopen file for body" });
            return result;
        }
        std::vector<uint8_t> bodyBytes(static_cast<size_t>(result.header.bodyByteLength));
        file.seekg(result.header.headerByteLength, std::ios::beg);
        if (!bodyBytes.empty())
            file.read(reinterpret_cast<char*>(bodyBytes.data()), static_cast<std::streamsize>(bodyBytes.size()));
        if (!file)
        {
            result.diagnostics.push_back({ DiagnosticEntry::Severity::Error, "Body", "Failed to read body bytes" });
            return result;
        }

        BodyStream body;
        std::string bodyErr;
        if (!body.unpack(bodyBytes, bodyErr))
        {
            result.diagnostics.push_back({ DiagnosticEntry::Severity::Error, "Body", bodyErr });
            return result;
        }

        if (body.objectCount() != result.header.exports.size())
        {
            result.diagnostics.push_back({
                DiagnosticEntry::Severity::Warning,
                "Body",
                "Export count (" + std::to_string(result.header.exports.size()) + ") != ObjectBuffer count (" + std::to_string(body.objectCount()) + ")"
            });
        }

        const size_t objCount = std::min(body.objectCount(), result.header.exports.size());
        result.objects.reserve(objCount);
        for (size_t objIdx = 0; objIdx < objCount; ++objIdx)
        {
            const auto& exp = result.header.exports[objIdx];
            ParsedObject parsedObj;
            parsedObj.exportId = -static_cast<int32_t>(objIdx + 1);
            parsedObj.guid = exp.guid;
            parsedObj.exportClassName = std::string(exp.className.toStringView());
            parsedObj.ownerId = exp.ownerId;
            parsedObj.bodyByteLength = body.objectSlice(objIdx).bytes.size();

            Class* reflClass = Reflection::getClass(exp.className);
            parsedObj.classExistsInReflection = (reflClass != nullptr);
            if (!reflClass)
            {
                ++result.schemaWarningCount;
                result.diagnostics.push_back({
                    DiagnosticEntry::Severity::Warning,
                    "Export[" + std::to_string(objIdx) + "]",
                    "Class not found in current Engine reflection: " + parsedObj.exportClassName
                });
            }

            uint64_t cursor = 0;
            const uint64_t limitEnd = parsedObj.bodyByteLength;
            if (!body.readHString(objIdx, cursor, parsedObj.bodyClassName) ||
                !body.readPod(objIdx, cursor, parsedObj.bodyVersion) ||
                !body.readPod(objIdx, cursor, parsedObj.bodyPropCount))
            {
                parsedObj.bodyDecodeOk = false;
                parsedObj.bodyDecodeError = "Failed to read object header";
                result.diagnostics.push_back({ DiagnosticEntry::Severity::Error, "Export[" + std::to_string(objIdx) + "]", parsedObj.bodyDecodeError });
                result.objects.push_back(std::move(parsedObj));
                continue;
            }

            for (uint32_t p = 0; p < parsedObj.bodyPropCount; ++p)
            {
                std::string propName;
                std::string propTypeName;
                uint32_t propSize = 0;
                if (!body.readHString(objIdx, cursor, propName) ||
                    !body.readHString(objIdx, cursor, propTypeName) ||
                    !body.readPod(objIdx, cursor, propSize))
                {
                    parsedObj.bodyDecodeOk = false;
                    parsedObj.bodyDecodeError = "Failed to read property header at index " + std::to_string(p);
                    result.diagnostics.push_back({ DiagnosticEntry::Severity::Error, "Export[" + std::to_string(objIdx) + "]", parsedObj.bodyDecodeError });
                    break;
                }

                uint64_t propStart = cursor;
                uint64_t propEnd = propStart + propSize;
                if (propEnd > limitEnd)
                {
                    parsedObj.bodyDecodeOk = false;
                    parsedObj.bodyDecodeError = "Property '" + propName + "' size exceeds ObjectBuffer";
                    result.diagnostics.push_back({ DiagnosticEntry::Severity::Error, "Export[" + std::to_string(objIdx) + "]", parsedObj.bodyDecodeError });
                    break;
                }

                ParsedProperty prop;
                prop.name = propName;
                prop.recordedTypeName = propTypeName;
                prop.offset = propStart;
                prop.size = propSize;
                prop.rawBytes.assign(
                    body.objectSlice(objIdx).bytes.begin() + static_cast<ptrdiff_t>(propStart),
                    body.objectSlice(objIdx).bytes.begin() + static_cast<ptrdiff_t>(propEnd)
                );

                Property* reflProp = reflClass ? reflClass->getProperty(HString(propName)) : nullptr;
                Type* reflType = reflProp ? reflProp->getDeclaredType() : nullptr;
                if (!reflClass)
                    prop.status = SchemaStatus::MissingClass;
                else if (!reflProp)
                    prop.status = SchemaStatus::MissingProperty;
                else if (!reflType || std::string(reflType->getName().toStringView()) != propTypeName)
                {
                    prop.status = SchemaStatus::TypeMismatch;
                    if (reflType)
                        prop.expectedTypeName = std::string(reflType->getName().toStringView());
                }
                else
                {
                    prop.status = SchemaStatus::Matched;
                    prop.expectedTypeName = std::string(reflType->getName().toStringView());
                }

                if (prop.status != SchemaStatus::Matched)
                {
                    ++result.schemaWarningCount;
                    result.diagnostics.push_back({
                        DiagnosticEntry::Severity::Warning,
                        parsedObj.exportClassName + "." + propName,
                        prop.status == SchemaStatus::MissingProperty
                            ? "Property removed/renamed in current Engine (still decoded by recorded type " + propTypeName + ")"
                            : (prop.status == SchemaStatus::TypeMismatch
                                ? "Type mismatch: recorded " + propTypeName + ", current " + prop.expectedTypeName
                                : "Owner class missing in current Engine reflection")
                    });
                }

                Type* decodeType = (prop.status == SchemaStatus::Matched)
                    ? reflType
                    : Reflection::getType(HString(propTypeName));

                bool propOk = true;
                prop.value = decodeByTypeNameOrReflection(
                    body, objIdx, cursor, propEnd, propTypeName, decodeType, result, index, result.diagnostics, propOk
                );
                if (!propOk || !prop.value)
                {
                    prop.status = SchemaStatus::ReadError;
                    prop.value = std::make_shared<ParsedValue>();
                    prop.value->kind = ValueKind::UnknownBytes;
                    prop.value->typeName = propTypeName;
                    prop.value->rawBytes = prop.rawBytes;
                    ++result.schemaWarningCount;
                }
                else if (prop.value->kind == ValueKind::UnknownBytes && prop.status == SchemaStatus::Matched)
                {
                    prop.status = SchemaStatus::UnknownType;
                    ++result.schemaWarningCount;
                }

                cursor = propEnd;
                parsedObj.properties.push_back(std::move(prop));
            }

            result.objects.push_back(std::move(parsedObj));
        }

        return result;
    }

    bool AssetParser::patchHeaderImports(
        const std::filesystem::path& physicalPath,
        const std::vector<AssetImportEntry>& newImports,
        std::string& outError
    )
    {
        AssetHeader header;
        uint64_t fileSize = 0;
        if (!tryReadFileHeader(physicalPath, header, fileSize, outError))
            return false;

        const uint64_t oldHeaderLen = header.headerByteLength;
        header.imports = newImports;
        std::vector<uint8_t> newHeaderBytes = header.pack();

        std::ifstream inFile(physicalPath, std::ios::binary);
        if (!inFile.is_open())
        {
            outError = "Failed to open source file for reading tail";
            return false;
        }
        inFile.seekg(static_cast<std::streamoff>(oldHeaderLen), std::ios::beg);
        const uint64_t tailSize = fileSize - oldHeaderLen;
        std::vector<uint8_t> tailBytes(static_cast<size_t>(tailSize));
        if (tailSize > 0)
            inFile.read(reinterpret_cast<char*>(tailBytes.data()), static_cast<std::streamsize>(tailSize));
        if (!inFile)
        {
            outError = "Failed to read Body + BulkSection";
            return false;
        }
        inFile.close();

        std::filesystem::path tempPath = physicalPath;
        tempPath += ".tmp";
        {
            std::ofstream outFile(tempPath, std::ios::binary);
            if (!outFile.is_open())
            {
                outError = "Failed to open temp file for writing";
                return false;
            }
            outFile.write(reinterpret_cast<const char*>(newHeaderBytes.data()), static_cast<std::streamsize>(newHeaderBytes.size()));
            if (!tailBytes.empty())
                outFile.write(reinterpret_cast<const char*>(tailBytes.data()), static_cast<std::streamsize>(tailBytes.size()));
            if (!outFile)
            {
                outError = "Failed while writing temp file";
                return false;
            }
        }

        std::error_code ec;
        std::filesystem::rename(tempPath, physicalPath, ec);
        if (ec)
        {
            std::filesystem::remove(tempPath, ec);
            outError = "Failed to replace target file: " + ec.message();
            return false;
        }
        return true;
    }

    namespace
    {
        nlohmann::json valueToJson(const ParsedValue& v)
        {
            switch (v.kind)
            {
            case ValueKind::Null: return nullptr;
            case ValueKind::Bool: return v.boolVal;
            case ValueKind::Int64: return v.intVal;
            case ValueKind::UInt64: return v.uintVal;
            case ValueKind::Double: return v.doubleVal;
            case ValueKind::String:
            case ValueKind::HString:
            case ValueKind::Enum:
                return v.strVal;
            case ValueKind::Guid:
                return v.guidVal.toString();
            case ValueKind::EnumFlags:
                return v.enumFlags;
            case ValueKind::ObjectRef:
                return nlohmann::json{
                    { "refId", v.objectRefId },
                    { "isImport", v.isImportRef },
                    { "index", v.refTableIndex },
                    { "guid", v.guidVal.toString() },
                    { "className", v.refClassName },
                    { "assetPath", v.refAssetPath },
                    { "resolved", v.refResolved }
                };
            case ValueKind::SoftRef:
                return nlohmann::json{ { "guid", v.guidVal.toString() }, { "className", v.refClassName } };
            case ValueKind::BulkData:
                return nlohmann::json{ { "size", v.bulkSize }, { "offset", v.bulkOffset } };
            case ValueKind::Structure:
            {
                nlohmann::json obj = nlohmann::json::object();
                for (const auto& p : v.structProperties)
                {
                    if (p.value)
                        obj[p.name] = valueToJson(*p.value);
                }
                return obj;
            }
            case ValueKind::Array:
            {
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& e : v.elements)
                    arr.push_back(e ? valueToJson(*e) : nlohmann::json(nullptr));
                return arr;
            }
            case ValueKind::Map:
            {
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& [k, mv] : v.mapEntries)
                {
                    arr.push_back({
                        { "key", k ? valueToJson(*k) : nlohmann::json(nullptr) },
                        { "value", mv ? valueToJson(*mv) : nlohmann::json(nullptr) }
                    });
                }
                return arr;
            }
            case ValueKind::Pair:
            case ValueKind::Variant:
            {
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& e : v.elements)
                    arr.push_back(e ? valueToJson(*e) : nlohmann::json(nullptr));
                return arr;
            }
            case ValueKind::Optional:
                return (v.hasOptionalValue && !v.elements.empty() && v.elements[0]) ? valueToJson(*v.elements[0]) : nlohmann::json(nullptr);
            case ValueKind::UnknownBytes:
                return formatBytesPreview(v.rawBytes, 64);
            }
            return nullptr;
        }
    }

    nlohmann::json AssetParser::exportToJson(const ParsedAsset& asset)
    {
        nlohmann::json root;
        root["virtualPath"] = asset.virtualPath;
        root["physicalPath"] = asset.physicalPath.string();
        root["fileSize"] = asset.fileSize;
        root["headerByteLength"] = asset.header.headerByteLength;
        root["bodyByteLength"] = asset.header.bodyByteLength;

        nlohmann::json imports = nlohmann::json::array();
        for (const auto& res : asset.importResolutions)
        {
            imports.push_back({
                { "index", res.importIndex },
                { "guid", res.entry.guid.toString() },
                { "className", std::string(res.entry.className.toStringView()) },
                { "assetPath", res.entry.assetPath },
                { "resolved", res.resolved },
                { "resolvedPath", res.resolvedPath }
            });
        }
        root["imports"] = imports;

        nlohmann::json exports = nlohmann::json::array();
        for (const auto& obj : asset.objects)
        {
            nlohmann::json props = nlohmann::json::object();
            for (const auto& p : obj.properties)
            {
                if (p.value)
                    props[p.name] = valueToJson(*p.value);
            }
            exports.push_back({
                { "exportId", obj.exportId },
                { "guid", obj.guid.toString() },
                { "className", obj.exportClassName },
                { "ownerId", obj.ownerId },
                { "version", obj.bodyVersion },
                { "properties", props }
            });
        }
        root["exports"] = exports;
        return root;
    }
}
