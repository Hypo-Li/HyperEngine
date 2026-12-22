#include "Spec.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <initializer_list>
#include <set>
#include <sstream>
#include <utility>

namespace hyp::tool
{
    namespace
    {
        using json = nlohmann::json;

        struct Context
        {
            std::vector<std::string>& errors;

            void error(const std::string& where, const std::string& message)
            {
                errors.push_back(where + ": " + message);
            }
        };

        std::string toLower(std::string text)
        {
            std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return text;
        }

        std::filesystem::path toPath(const std::string& text)
        {
            return std::filesystem::path(std::u8string(text.begin(), text.end()));
        }

        template <typename E>
        bool parseEnum(const std::string& where, const std::string& text, std::initializer_list<std::pair<const char*, E>> table, E& out, Context& ctx)
        {
            const std::string key = toLower(text);
            for (const auto& entry : table)
            {
                if (key == entry.first)
                {
                    out = entry.second;
                    return true;
                }
            }

            std::string accepted;
            for (const auto& entry : table)
            {
                if (!accepted.empty())
                    accepted += ", ";
                accepted += entry.first;
            }
            ctx.error(where, "unknown value '" + text + "', expected one of: " + accepted);
            return false;
        }

        const json* member(const json& object, const char* key)
        {
            auto it = object.find(key);
            return it == object.end() ? nullptr : &*it;
        }

        void checkKeys(const json& object, const std::string& where, std::initializer_list<const char*> allowed, Context& ctx)
        {
            for (auto it = object.begin(); it != object.end(); ++it)
            {
                const bool known = std::any_of(allowed.begin(), allowed.end(), [&](const char* key) { return it.key() == key; });
                if (!known)
                    ctx.error(where, "unknown field '" + it.key() + "'");
            }
        }

        bool readString(const json& object, const char* key, const std::string& where, bool required, std::string& out, Context& ctx)
        {
            const json* value = member(object, key);
            if (!value)
            {
                if (required)
                    ctx.error(where, std::string("missing required field '") + key + "'");
                return false;
            }
            if (!value->is_string())
            {
                ctx.error(where + "." + key, "expected a string");
                return false;
            }
            out = value->get<std::string>();
            return true;
        }

        bool readBool(const json& object, const char* key, const std::string& where, std::optional<bool>& out, Context& ctx)
        {
            const json* value = member(object, key);
            if (!value)
                return false;
            if (!value->is_boolean())
            {
                ctx.error(where + "." + key, "expected true or false");
                return false;
            }
            out = value->get<bool>();
            return true;
        }

        bool readFloat(const json& object, const char* key, const std::string& where, std::optional<float>& out, Context& ctx)
        {
            const json* value = member(object, key);
            if (!value)
                return false;
            if (!value->is_number())
            {
                ctx.error(where + "." + key, "expected a number");
                return false;
            }
            out = value->get<float>();
            return true;
        }

        bool validateAssetPath(const std::string& where, const std::string& path, Context& ctx)
        {
            const bool prefixed = path.rfind("Engine/", 0) == 0 || path.rfind("Project/", 0) == 0;
            if (!prefixed)
            {
                ctx.error(where, "asset path '" + path + "' must start with Engine/ or Project/");
                return false;
            }
            if (path.find('\\') != std::string::npos || path.find("//") != std::string::npos ||
                path.find("..") != std::string::npos || path.back() == '/' ||
                (path.size() > 6 && path.compare(path.size() - 6, 6, ".asset") == 0))
            {
                ctx.error(where, "asset path '" + path + "' must use '/' separators, no '..', no trailing '/', no .asset suffix");
                return false;
            }
            return true;
        }

        bool isIdentifier(const std::string& name)
        {
            if (name.empty() || !(std::isalpha(static_cast<unsigned char>(name[0])) || name[0] == '_'))
                return false;
            return std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; });
        }

        std::optional<SampleState> readSampler(const json& object, const std::string& where, Context& ctx)
        {
            const json* node = member(object, "sampler");
            if (!node)
                return std::nullopt;

            const std::string path = where + ".sampler";
            if (!node->is_object())
            {
                ctx.error(path, "expected an object");
                return std::nullopt;
            }
            checkKeys(*node, path, { "filter", "address", "addressU", "addressV", "addressW" }, ctx);

            SampleState state;
            std::string text;
            if (readString(*node, "filter", path, false, text, ctx))
            {
                parseEnum<Filter>(path + ".filter", text,
                    { { "point", Filter::Point }, { "bilinear", Filter::Bilinear }, { "trilinear", Filter::Trilinear },
                      { "anisotropic", Filter::Anisotropic }, { "global", Filter::Global } },
                    state.filter, ctx);
            }

            const auto readAddress = [&](const char* key, std::initializer_list<AddressMode*> targets)
            {
                std::string value;
                if (!readString(*node, key, path, false, value, ctx))
                    return;
                AddressMode mode = AddressMode::Repeat;
                if (parseEnum<AddressMode>(path + "." + key, value,
                        { { "repeat", AddressMode::Repeat }, { "clamp", AddressMode::Clamp }, { "mirror", AddressMode::Mirror } },
                        mode, ctx))
                {
                    for (AddressMode* target : targets)
                        *target = mode;
                }
            };
            readAddress("address", { &state.addressModeU, &state.addressModeV, &state.addressModeW });
            readAddress("addressU", { &state.addressModeU });
            readAddress("addressV", { &state.addressModeV });
            readAddress("addressW", { &state.addressModeW });
            return state;
        }

        bool readExistingPolicy(const json& object, const std::string& where, ExistingPolicy& out, Context& ctx)
        {
            std::string text;
            if (!readString(object, "onExists", where, false, text, ctx))
                return false;
            return parseEnum<ExistingPolicy>(where + ".onExists", text,
                { { "error", ExistingPolicy::Error }, { "skip", ExistingPolicy::Skip }, { "replace", ExistingPolicy::Replace }, { "update", ExistingPolicy::Update } },
                out, ctx);
        }

        bool readNumberArray(const json& value, size_t count, std::vector<float>& out)
        {
            if (!value.is_array() || value.size() != count)
                return false;
            out.clear();
            for (const json& item : value)
            {
                if (!item.is_number())
                    return false;
                out.push_back(item.get<float>());
            }
            return true;
        }

        // groups == nullptr parses an instance override: the value key is "value" and there is no group.
        void parseParameter(const json& node, const std::string& where, const std::vector<std::string>* groups, Context& ctx, ParameterSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            const char* valueKey = groups ? "default" : "value";
            if (groups)
                checkKeys(node, where, { "name", "type", "default", "texture", "sampler", "font", "group" }, ctx);
            else
                checkKeys(node, where, { "name", "type", "value", "texture", "sampler", "font" }, ctx);

            readString(node, "name", where, true, out.name, ctx);
            if (!out.name.empty() && !isIdentifier(out.name))
                ctx.error(where + ".name", "'" + out.name + "' is not a valid shader identifier");

            std::string typeText;
            if (!readString(node, "type", where, true, typeText, ctx))
                return;
            if (!parseEnum<ParameterKind>(where + ".type", typeText,
                    { { "bool", ParameterKind::Bool }, { "int", ParameterKind::Int }, { "float", ParameterKind::Float },
                      { "float2", ParameterKind::Float2 }, { "float3", ParameterKind::Float3 }, { "float4", ParameterKind::Float4 },
                      { "texture2d", ParameterKind::Texture2D }, { "texture3d", ParameterKind::Texture3D },
                      { "font", ParameterKind::Font } },
                    out.kind, ctx))
            {
                return;
            }

            if (groups && readString(node, "group", where, false, out.group, ctx) && !out.group.empty() &&
                std::find(groups->begin(), groups->end(), out.group) == groups->end())
            {
                ctx.error(where + ".group", "group '" + out.group + "' is not listed in the material's groups");
            }

            if (out.kind == ParameterKind::Texture2D || out.kind == ParameterKind::Texture3D)
            {
                if (readString(node, "texture", where, true, out.texture, ctx))
                    validateAssetPath(where + ".texture", out.texture, ctx);
                out.sampler = readSampler(node, where, ctx);
                if (member(node, "font"))
                    ctx.error(where, "'font' is only valid for font parameters");
                if (member(node, valueKey))
                    ctx.error(where + "." + valueKey, "texture2d parameters take 'texture', not '" + std::string(valueKey) + "'");
                return;
            }

            if (out.kind == ParameterKind::Font)
            {
                if (readString(node, "font", where, true, out.font, ctx))
                    validateAssetPath(where + ".font", out.font, ctx);
                if (member(node, "texture") || member(node, "sampler"))
                    ctx.error(where, "'texture' and 'sampler' are only valid for texture parameters");
                if (member(node, valueKey))
                    ctx.error(where + "." + valueKey, "font parameters take 'font', not '" + std::string(valueKey) + "'");
                return;
            }

            if (member(node, "texture") || member(node, "sampler"))
                ctx.error(where, "'texture' and 'sampler' are only valid for texture2d parameters");
            if (member(node, "font"))
                ctx.error(where, "'font' is only valid for font parameters");

            const json* value = member(node, valueKey);
            if (!value)
            {
                ctx.error(where, std::string("missing required field '") + valueKey + "'");
                return;
            }
            const std::string valueWhere = where + "." + valueKey;

            std::vector<float> components;
            switch (out.kind)
            {
            case ParameterKind::Bool:
                if (value->is_boolean())
                    out.value = value->get<bool>();
                else
                    ctx.error(valueWhere, "expected true or false");
                break;
            case ParameterKind::Int:
                if (value->is_number_integer())
                    out.value = value->get<int>();
                else
                    ctx.error(valueWhere, "expected an integer");
                break;
            case ParameterKind::Float:
                if (value->is_number())
                    out.value = value->get<float>();
                else
                    ctx.error(valueWhere, "expected a number");
                break;
            case ParameterKind::Float2:
                if (readNumberArray(*value, 2, components))
                    out.value = float2(components[0], components[1]);
                else
                    ctx.error(valueWhere, "expected an array of 2 numbers");
                break;
            case ParameterKind::Float3:
                if (readNumberArray(*value, 3, components))
                    out.value = float3(components[0], components[1], components[2]);
                else
                    ctx.error(valueWhere, "expected an array of 3 numbers");
                break;
            case ParameterKind::Float4:
                if (readNumberArray(*value, 4, components))
                    out.value = float4(components[0], components[1], components[2], components[3]);
                else
                    ctx.error(valueWhere, "expected an array of 4 numbers");
                break;
            default:
                break;
            }
        }

        void parsePrivateTexture(const json& node, const std::string& where, Context& ctx, PrivateTextureSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(node, where, { "name", "texture", "sampler" }, ctx);

            readString(node, "name", where, true, out.name, ctx);
            if (!out.name.empty() && !isIdentifier(out.name))
                ctx.error(where + ".name", "'" + out.name + "' is not a valid shader identifier");
            if (readString(node, "texture", where, true, out.texture, ctx))
                validateAssetPath(where + ".texture", out.texture, ctx);
            out.sampler = readSampler(node, where, ctx);
        }

        void parseTexture(const json& node, const std::string& where, const std::filesystem::path& baseDirectory, Context& ctx, TextureSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(node, where, { "asset", "source", "srgb", "compression", "discardAlpha", "flipGreen", "mips", "sampler", "onExists" }, ctx);

            if (readString(node, "asset", where, true, out.asset, ctx))
                validateAssetPath(where + ".asset", out.asset, ctx);

            std::string sourceText;
            if (readString(node, "source", where, true, sourceText, ctx))
            {
                out.source = toPath(sourceText);
                if (out.source.is_relative())
                    out.source = baseDirectory / out.source;
            }

            readBool(node, "srgb", where, out.srgb, ctx);

            std::string compressionText;
            if (readString(node, "compression", where, false, compressionText, ctx))
            {
                CompressionPreset preset = CompressionPreset::Default;
                if (compressionText == "hdr_uncompressed")
                {
                    out.compression = CompressionPreset::None;
                    out.uncompressedHDR = true;
                }
                else if (parseEnum<CompressionPreset>(where + ".compression", compressionText,
                        { { "none", CompressionPreset::None }, { "default", CompressionPreset::Default },
                          { "high_quality", CompressionPreset::High_Quality }, { "normal_map", CompressionPreset::Normal_Map },
                          { "grayscale", CompressionPreset::Grayscale }, { "hdr", CompressionPreset::HDR } },
                        preset, ctx))
                {
                    out.compression = preset;
                }
            }

            std::optional<bool> discardAlpha;
            if (readBool(node, "discardAlpha", where, discardAlpha, ctx))
                out.discardAlpha = *discardAlpha;
            std::optional<bool> flipGreen;
            if (readBool(node, "flipGreen", where, flipGreen, ctx))
                out.flipGreen = *flipGreen;
            std::optional<bool> generateMips;
            if (readBool(node, "mips", where, generateMips, ctx))
                out.generateMips = *generateMips;

            out.sampler = readSampler(node, where, ctx);
            readExistingPolicy(node, where, out.onExists, ctx);
        }

        void parseInstance(const json& node, const std::string& where, Context& ctx, InstanceSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(node, where, { "asset", "parent", "parameters", "alphaCutoff", "doubleSided", "onExists" }, ctx);

            if (readString(node, "asset", where, true, out.asset, ctx))
                validateAssetPath(where + ".asset", out.asset, ctx);
            if (readString(node, "parent", where, true, out.parent, ctx))
                validateAssetPath(where + ".parent", out.parent, ctx);

            readFloat(node, "alphaCutoff", where, out.alphaCutoff, ctx);
            readBool(node, "doubleSided", where, out.doubleSided, ctx);
            readExistingPolicy(node, where, out.onExists, ctx);

            if (const json* parameters = member(node, "parameters"))
            {
                if (!parameters->is_array())
                {
                    ctx.error(where + ".parameters", "expected an array");
                    return;
                }
                std::set<std::string> names;
                for (size_t i = 0; i < parameters->size(); ++i)
                {
                    const std::string itemWhere = where + ".parameters[" + std::to_string(i) + "]";
                    ParameterSpec parameter;
                    parseParameter((*parameters)[i], itemWhere, nullptr, ctx, parameter);
                    if (!parameter.name.empty() && !names.insert(parameter.name).second)
                        ctx.error(itemWhere + ".name", "name '" + parameter.name + "' is used more than once");
                    out.parameters.push_back(std::move(parameter));
                }
            }
        }

        bool readTextFile(const std::filesystem::path& path, std::string& out)
        {
            std::ifstream stream(path, std::ios::binary);
            if (!stream)
                return false;
            std::ostringstream buffer;
            buffer << stream.rdbuf();
            out = buffer.str();
            return true;
        }

        void parseMaterial(const json& node, const std::string& where, const std::filesystem::path& baseDirectory, Context& ctx, MaterialSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(node, where,
                { "asset", "domain", "usage", "blend", "shading", "alphaCutoff", "ditherOpacityMask", "doubleSided", "tangentSpaceNormal",
                  "anisotropic", "source", "sourceFile", "vertexPositionOffsetSource", "vertexPositionOffsetSourceFile",
                  "groups", "parameters", "privateTextures", "onExists" },
                ctx);

            if (readString(node, "asset", where, true, out.asset, ctx))
                validateAssetPath(where + ".asset", out.asset, ctx);

            std::string text;
            if (readString(node, "usage", where, false, text, ctx))
            {
                MaterialUsage usage = MaterialUsage::Default;
                if (parseEnum<MaterialUsage>(where + ".usage", text,
                        { { "default", MaterialUsage::Default }, { "spline_mesh", MaterialUsage::Spline_Mesh },
                          { "globe", MaterialUsage::Globe }, { "volumetric_cloud", MaterialUsage::Volumetric_Cloud } }, usage, ctx))
                    out.usage = usage;
            }
            if (readString(node, "domain", where, false, text, ctx))
            {
                MaterialDomain domain = MaterialDomain::Surface;
                if (parseEnum<MaterialDomain>(where + ".domain", text,
                        { { "surface", MaterialDomain::Surface }, { "decal", MaterialDomain::Decal }, { "volume", MaterialDomain::Volume },
                          { "post_process", MaterialDomain::Post_Process }, { "user_interface", MaterialDomain::User_Interface },
                          { "sky", MaterialDomain::Sky } },
                        domain, ctx))
                {
                    out.domain = domain;
                }
            }
            if (readString(node, "blend", where, false, text, ctx))
            {
                BlendMode blend = BlendMode::Opaque;
                if (parseEnum<BlendMode>(where + ".blend", text,
                        { { "opaque", BlendMode::Opaque }, { "masked", BlendMode::Masked }, { "translucent", BlendMode::Translucent },
                          { "additive", BlendMode::Additive }, { "multiply", BlendMode::Multiply } },
                        blend, ctx))
                {
                    out.blend = blend;
                }
            }
            if (readString(node, "shading", where, false, text, ctx))
            {
                ShadingModel shading = ShadingModel::Standard;
                if (parseEnum<ShadingModel>(where + ".shading", text,
                        { { "unlit", ShadingModel::Unlit }, { "standard", ShadingModel::Standard }, { "clear_coat", ShadingModel::Clear_Coat },
                          { "sheen", ShadingModel::Sheen }, { "from_material", ShadingModel::From_Material } },
                        shading, ctx))
                {
                    out.shading = shading;
                }
            }

            readFloat(node, "alphaCutoff", where, out.alphaCutoff, ctx);
            readBool(node, "ditherOpacityMask", where, out.ditherOpacityMask, ctx);
            readBool(node, "doubleSided", where, out.doubleSided, ctx);
            readBool(node, "tangentSpaceNormal", where, out.tangentSpaceNormal, ctx);
            readBool(node, "anisotropic", where, out.anisotropic, ctx);
            readExistingPolicy(node, where, out.onExists, ctx);

            std::string sourceFile;
            const bool hasInline = readString(node, "source", where, false, out.source, ctx);
            const bool hasFile = readString(node, "sourceFile", where, false, sourceFile, ctx);
            if (hasInline == hasFile)
            {
                ctx.error(where, "exactly one of 'source' and 'sourceFile' is required");
            }
            else if (hasFile)
            {
                std::filesystem::path sourcePath = toPath(sourceFile);
                if (sourcePath.is_relative())
                    sourcePath = baseDirectory / sourcePath;
                if (!readTextFile(sourcePath, out.source))
                    ctx.error(where + ".sourceFile", "cannot read '" + sourceFile + "'");
            }
            if ((hasInline || hasFile) && out.source.find_first_not_of(" \t\r\n") == std::string::npos)
                ctx.error(where, "material source is empty");

            std::string offsetSource;
            std::string offsetFile;
            const bool hasOffset = readString(node, "vertexPositionOffsetSource", where, false, offsetSource, ctx);
            const bool hasOffsetFile = readString(node, "vertexPositionOffsetSourceFile", where, false, offsetFile, ctx);
            if (hasOffset && hasOffsetFile)
                ctx.error(where, "specify only one vertex position offset source");
            else if (hasOffsetFile)
            {
                std::filesystem::path offsetPath = toPath(offsetFile);
                if (offsetPath.is_relative())
                    offsetPath = baseDirectory / offsetPath;
                if (!readTextFile(offsetPath, offsetSource))
                    ctx.error(where + ".vertexPositionOffsetSourceFile", "cannot read '" + offsetFile + "'");
                else
                    out.vertexPositionOffsetSource = std::move(offsetSource);
            }
            else if (hasOffset)
                out.vertexPositionOffsetSource = std::move(offsetSource);

            if (const json* groups = member(node, "groups"))
            {
                if (!groups->is_array())
                {
                    ctx.error(where + ".groups", "expected an array of strings");
                }
                else
                {
                    for (size_t i = 0; i < groups->size(); ++i)
                    {
                        const json& item = (*groups)[i];
                        const std::string itemWhere = where + ".groups[" + std::to_string(i) + "]";
                        if (!item.is_string() || item.get<std::string>().empty())
                        {
                            ctx.error(itemWhere, "expected a non-empty string");
                            continue;
                        }
                        std::string name = item.get<std::string>();
                        if (std::find(out.groups.begin(), out.groups.end(), name) != out.groups.end())
                            ctx.error(itemWhere, "duplicate group '" + name + "'");
                        else
                            out.groups.push_back(std::move(name));
                    }
                }
            }

            std::set<std::string> names;
            const auto claimName = [&](const std::string& name, const std::string& itemWhere)
            {
                if (!name.empty() && !names.insert(name).second)
                    ctx.error(itemWhere + ".name", "name '" + name + "' is used more than once");
            };

            if (const json* parameters = member(node, "parameters"))
            {
                if (!parameters->is_array())
                {
                    ctx.error(where + ".parameters", "expected an array");
                }
                else
                {
                    for (size_t i = 0; i < parameters->size(); ++i)
                    {
                        const std::string itemWhere = where + ".parameters[" + std::to_string(i) + "]";
                        ParameterSpec parameter;
                        parseParameter((*parameters)[i], itemWhere, &out.groups, ctx, parameter);
                        claimName(parameter.name, itemWhere);
                        out.parameters.push_back(std::move(parameter));
                    }
                }
            }

            if (const json* privateTextures = member(node, "privateTextures"))
            {
                if (!privateTextures->is_array())
                {
                    ctx.error(where + ".privateTextures", "expected an array");
                }
                else
                {
                    for (size_t i = 0; i < privateTextures->size(); ++i)
                    {
                        const std::string itemWhere = where + ".privateTextures[" + std::to_string(i) + "]";
                        PrivateTextureSpec privateTexture;
                        parsePrivateTexture((*privateTextures)[i], itemWhere, ctx, privateTexture);
                        claimName(privateTexture.name, itemWhere);
                        out.privateTextures.push_back(std::move(privateTexture));
                    }
                }
            }
        }
        void parseVec3Field(const json& node, const char* key, const std::string& where, float3& target, Context& ctx)
        {
            const json* arr = member(node, key);
            if (!arr)
                return;
            if (!arr->is_array() || arr->size() != 3 || !(*arr)[0].is_number() || !(*arr)[1].is_number() || !(*arr)[2].is_number())
            {
                ctx.error(where + "." + key, "expected an array of 3 numbers");
                return;
            }
            target.x = (*arr)[0].get<float>();
            target.y = (*arr)[1].get<float>();
            target.z = (*arr)[2].get<float>();
        }

        void parseDirectionalLight(const json& node, const std::string& where, Context& ctx, DirectionalLightSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(node, where,
                { "intensity", "color", "useTemperature", "temperature", "castShadows", "affectAtmosphere", "atmosphereSunLightIndex" },
                ctx);
            std::optional<float> f;
            if (readFloat(node, "intensity", where, f, ctx) && f) out.intensity = *f;
            parseVec3Field(node, "color", where, out.color, ctx);
            std::optional<bool> b;
            if (readBool(node, "useTemperature", where, b, ctx) && b) out.useTemperature = *b;
            if (readFloat(node, "temperature", where, f, ctx) && f) out.temperature = *f;
            if (readBool(node, "castShadows", where, b, ctx) && b) out.castShadows = *b;
            if (readBool(node, "affectAtmosphere", where, b, ctx) && b) out.affectAtmosphere = *b;
            if (const json* idx = member(node, "atmosphereSunLightIndex"))
            {
                if (!idx->is_number_unsigned() && !(idx->is_number_integer() && idx->get<int64_t>() >= 0))
                    ctx.error(where + ".atmosphereSunLightIndex", "expected a non-negative integer");
                else
                    out.atmosphereSunLightIndex = idx->get<uint32_t>();
            }
        }

        void parseSkyLight(const json& node, const std::string& where, Context& ctx, SkyLightSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(node, where, { "source", "realTimeCapture", "intensity", "color" }, ctx);
            std::string sourceText;
            if (readString(node, "source", where, false, sourceText, ctx))
            {
                parseEnum<SkyLightSource>(
                    where + ".source", sourceText,
                    { { "captured_sky", SkyLightSource::Captured_Sky }, { "environment_map", SkyLightSource::Environment_Map } },
                    out.source, ctx);
            }
            std::optional<bool> b;
            if (readBool(node, "realTimeCapture", where, b, ctx) && b) out.realTimeCapture = *b;
            std::optional<float> f;
            if (readFloat(node, "intensity", where, f, ctx) && f) out.intensity = *f;
            parseVec3Field(node, "color", where, out.color, ctx);
        }

        void parseAtmosphere(const json& node, const std::string& where, Context& ctx, AtmosphereSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(node, where,
                { "transformMode", "groundAlbedo", "groundRadiusKm", "flattening", "atmosphereHeightKm",
                  "multiScatteringFactor", "rayleighScatteringScale", "rayleighScattering", "rayleighScaleHeight",
                  "mieScatteringScale", "mieScattering", "mieAbsorptionScale", "mieAbsorption", "mieAnisotropy",
                  "mieScaleHeight", "ozoneAbsorptionScale", "ozoneAbsorption", "ozoneHeight", "ozoneThickness" },
                ctx);
            std::string modeText;
            if (readString(node, "transformMode", where, false, modeText, ctx))
            {
                parseEnum<SkyTransformMode>(
                    where + ".transformMode", modeText,
                    { { "origin_at_planet_top", SkyTransformMode::Origin_At_Planet_Top },
                      { "origin_at_planet_center", SkyTransformMode::Origin_At_Planet_Center } },
                    out.transformMode, ctx);
            }
            auto& p = out.parameters;
            parseVec3Field(node, "groundAlbedo", where, p.groundAlbedo, ctx);
            parseVec3Field(node, "rayleighScattering", where, p.rayleighScattering, ctx);
            parseVec3Field(node, "mieScattering", where, p.mieScattering, ctx);
            parseVec3Field(node, "mieAbsorption", where, p.mieAbsorption, ctx);
            parseVec3Field(node, "ozoneAbsorption", where, p.ozoneAbsorption, ctx);
            std::optional<float> f;
            if (readFloat(node, "groundRadiusKm", where, f, ctx) && f) p.groundRadiusKm = *f;
            if (readFloat(node, "flattening", where, f, ctx) && f) p.flattening = *f;
            if (readFloat(node, "atmosphereHeightKm", where, f, ctx) && f) p.atmosphereHeightKm = *f;
            if (readFloat(node, "multiScatteringFactor", where, f, ctx) && f) p.multiScatteringFactor = *f;
            if (readFloat(node, "rayleighScatteringScale", where, f, ctx) && f) p.rayleighScatteringScale = *f;
            if (readFloat(node, "rayleighScaleHeight", where, f, ctx) && f) p.rayleighScaleHeight = *f;
            if (readFloat(node, "mieScatteringScale", where, f, ctx) && f) p.mieScatteringScale = *f;
            if (readFloat(node, "mieAbsorptionScale", where, f, ctx) && f) p.mieAbsorptionScale = *f;
            if (readFloat(node, "mieAnisotropy", where, f, ctx) && f) p.mieAnisotropy = *f;
            if (readFloat(node, "mieScaleHeight", where, f, ctx) && f) p.mieScaleHeight = *f;
            if (readFloat(node, "ozoneAbsorptionScale", where, f, ctx) && f) p.ozoneAbsorptionScale = *f;
            if (readFloat(node, "ozoneHeight", where, f, ctx) && f) p.ozoneHeight = *f;
            if (readFloat(node, "ozoneThickness", where, f, ctx) && f) p.ozoneThickness = *f;
        }

        void parseCollider(const json& node, const std::string& where, Context& ctx, ColliderSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(
                node,
                where,
                { "kind", "center", "halfExtent", "radius", "halfHeight", "mesh", "convexHull", "compoundCollision", "motionType", "isTrigger" },
                ctx);
            std::string kindText;
            if (readString(node, "kind", where, true, kindText, ctx))
            {
                parseEnum<ColliderKind>(
                    where + ".kind", kindText,
                    { { "box", ColliderKind::Box }, { "sphere", ColliderKind::Sphere },
                      { "capsule", ColliderKind::Capsule }, { "mesh", ColliderKind::Mesh },
                      { "convex_hull", ColliderKind::ConvexHull }, { "compound", ColliderKind::Compound } },
                    out.kind, ctx);
            }
            parseVec3Field(node, "center", where, out.center, ctx);
            parseVec3Field(node, "halfExtent", where, out.halfExtent, ctx);
            std::optional<float> f;
            if (readFloat(node, "radius", where, f, ctx) && f) out.radius = *f;
            if (readFloat(node, "halfHeight", where, f, ctx) && f) out.halfHeight = *f;
            if (readString(node, "mesh", where, out.kind == ColliderKind::Mesh, out.mesh, ctx) && !out.mesh.empty())
                validateAssetPath(where + ".mesh", out.mesh, ctx);
            if (readString(node, "convexHull", where, out.kind == ColliderKind::ConvexHull, out.convexHull, ctx) && !out.convexHull.empty())
                validateAssetPath(where + ".convexHull", out.convexHull, ctx);
            if (readString(node, "compoundCollision", where, out.kind == ColliderKind::Compound, out.compoundCollision, ctx) && !out.compoundCollision.empty())
                validateAssetPath(where + ".compoundCollision", out.compoundCollision, ctx);
            std::string motionText;
            if (readString(node, "motionType", where, false, motionText, ctx))
            {
                parseEnum<MotionType>(
                    where + ".motionType", motionText,
                    { { "static", MotionType::Static }, { "dynamic", MotionType::Dynamic }, { "kinematic", MotionType::Kinematic } },
                    out.motionType, ctx);
            }
            std::optional<bool> b;
            if (readBool(node, "isTrigger", where, b, ctx) && b) out.isTrigger = *b;
        }

        void parseSubShapeTransform(const json& node, const std::string& where, Context& ctx, CompoundSubShapeTransformSpec& out)
        {
            parseVec3Field(node, "localPosition", where, out.localPosition, ctx);
            parseVec3Field(node, "localScale", where, out.localScale, ctx);
            if (const json* rot = member(node, "localRotation"))
            {
                if (!rot->is_array() || rot->size() != 4 ||
                    !(*rot)[0].is_number() || !(*rot)[1].is_number() || !(*rot)[2].is_number() || !(*rot)[3].is_number())
                {
                    ctx.error(where + ".localRotation", "expected [w, x, y, z] array of 4 numbers");
                }
                else
                {
                    out.localRotation = Quaternion(
                        (*rot)[0].get<float>(),
                        (*rot)[1].get<float>(),
                        (*rot)[2].get<float>(),
                        (*rot)[3].get<float>());
                }
            }
        }

        void parseConvexHull(const json& node, const std::string& where, Context& ctx, ConvexHullSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(node, where, { "asset", "points", "convexRadius", "onExists" }, ctx);
            if (readString(node, "asset", where, true, out.asset, ctx))
                validateAssetPath(where + ".asset", out.asset, ctx);

            const json* pts = member(node, "points");
            if (!pts || !pts->is_array() || pts->size() < 4)
            {
                ctx.error(where + ".points", "expected an array of at least 4 [x, y, z] points");
            }
            else
            {
                out.points.reserve(pts->size());
                for (size_t i = 0; i < pts->size(); ++i)
                {
                    const json& pt = (*pts)[i];
                    if (!pt.is_array() || pt.size() != 3 || !pt[0].is_number() || !pt[1].is_number() || !pt[2].is_number())
                    {
                        ctx.error(where + ".points[" + std::to_string(i) + "]", "expected [x, y, z]");
                        continue;
                    }
                    out.points.emplace_back(pt[0].get<float>(), pt[1].get<float>(), pt[2].get<float>());
                }
            }

            std::optional<float> radius;
            if (readFloat(node, "convexRadius", where, radius, ctx) && radius)
                out.convexRadius = *radius;
            readExistingPolicy(node, where, out.onExists, ctx);
            if (out.onExists == ExistingPolicy::Update)
                ctx.error(where + ".onExists", "convex hull creation supports error, skip, or replace");
        }

        void parseCompoundCollision(const json& node, const std::string& where, Context& ctx, CompoundCollisionSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(node, where, { "asset", "boxes", "spheres", "capsules", "convexHulls", "onExists" }, ctx);
            if (readString(node, "asset", where, true, out.asset, ctx))
                validateAssetPath(where + ".asset", out.asset, ctx);

            if (const json* boxes = member(node, "boxes"))
            {
                if (!boxes->is_array()) ctx.error(where + ".boxes", "expected an array");
                else for (size_t i = 0; i < boxes->size(); ++i)
                {
                    const json& item = (*boxes)[i];
                    const std::string iw = where + ".boxes[" + std::to_string(i) + "]";
                    if (!item.is_object()) { ctx.error(iw, "expected an object"); continue; }
                    checkKeys(item, iw, { "halfExtent", "localPosition", "localRotation", "localScale" }, ctx);
                    CompoundBoxSubShapeSpec e;
                    parseVec3Field(item, "halfExtent", iw, e.halfExtent, ctx);
                    parseSubShapeTransform(item, iw, ctx, e.transform);
                    out.boxes.push_back(std::move(e));
                }
            }
            if (const json* spheres = member(node, "spheres"))
            {
                if (!spheres->is_array()) ctx.error(where + ".spheres", "expected an array");
                else for (size_t i = 0; i < spheres->size(); ++i)
                {
                    const json& item = (*spheres)[i];
                    const std::string iw = where + ".spheres[" + std::to_string(i) + "]";
                    if (!item.is_object()) { ctx.error(iw, "expected an object"); continue; }
                    checkKeys(item, iw, { "radius", "localPosition", "localRotation", "localScale" }, ctx);
                    CompoundSphereSubShapeSpec e;
                    std::optional<float> r;
                    if (readFloat(item, "radius", iw, r, ctx) && r) e.radius = *r;
                    parseSubShapeTransform(item, iw, ctx, e.transform);
                    out.spheres.push_back(std::move(e));
                }
            }
            if (const json* capsules = member(node, "capsules"))
            {
                if (!capsules->is_array()) ctx.error(where + ".capsules", "expected an array");
                else for (size_t i = 0; i < capsules->size(); ++i)
                {
                    const json& item = (*capsules)[i];
                    const std::string iw = where + ".capsules[" + std::to_string(i) + "]";
                    if (!item.is_object()) { ctx.error(iw, "expected an object"); continue; }
                    checkKeys(item, iw, { "halfHeight", "radius", "localPosition", "localRotation", "localScale" }, ctx);
                    CompoundCapsuleSubShapeSpec e;
                    std::optional<float> f;
                    if (readFloat(item, "halfHeight", iw, f, ctx) && f) e.halfHeight = *f;
                    if (readFloat(item, "radius", iw, f, ctx) && f) e.radius = *f;
                    parseSubShapeTransform(item, iw, ctx, e.transform);
                    out.capsules.push_back(std::move(e));
                }
            }
            if (const json* hulls = member(node, "convexHulls"))
            {
                if (!hulls->is_array()) ctx.error(where + ".convexHulls", "expected an array");
                else for (size_t i = 0; i < hulls->size(); ++i)
                {
                    const json& item = (*hulls)[i];
                    const std::string iw = where + ".convexHulls[" + std::to_string(i) + "]";
                    if (!item.is_object()) { ctx.error(iw, "expected an object"); continue; }
                    checkKeys(item, iw, { "convexHull", "localPosition", "localRotation", "localScale" }, ctx);
                    CompoundConvexHullSubShapeSpec e;
                    if (readString(item, "convexHull", iw, true, e.convexHull, ctx))
                        validateAssetPath(iw + ".convexHull", e.convexHull, ctx);
                    parseSubShapeTransform(item, iw, ctx, e.transform);
                    out.convexHulls.push_back(std::move(e));
                }
            }

            readExistingPolicy(node, where, out.onExists, ctx);
            if (out.onExists == ExistingPolicy::Update)
                ctx.error(where + ".onExists", "compound collision creation supports error, skip, or replace");
        }

        void parseTextRenderer(const json& node, const std::string& where, Context& ctx, TextRendererSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(
                node,
                where,
                { "font", "material", "text", "fontSize", "lineSpacing", "letterSpacing", "horizontalAlignment", "maxWidth", "anchor" },
                ctx);
            if (readString(node, "font", where, true, out.font, ctx) && !out.font.empty())
                validateAssetPath(where + ".font", out.font, ctx);
            if (readString(node, "material", where, false, out.material, ctx) && !out.material.empty())
                validateAssetPath(where + ".material", out.material, ctx);
            readString(node, "text", where, false, out.text, ctx);
            std::optional<float> f;
            if (readFloat(node, "fontSize", where, f, ctx) && f) out.fontSize = *f;
            if (readFloat(node, "lineSpacing", where, f, ctx) && f) out.lineSpacing = *f;
            if (readFloat(node, "letterSpacing", where, f, ctx) && f) out.letterSpacing = *f;
            if (readFloat(node, "maxWidth", where, f, ctx) && f) out.maxWidth = *f;
            std::string alignText;
            if (readString(node, "horizontalAlignment", where, false, alignText, ctx))
            {
                parseEnum<TextHorizontalAlignment>(
                    where + ".horizontalAlignment",
                    alignText,
                    { { "left", TextHorizontalAlignment::Left },
                      { "center", TextHorizontalAlignment::Center },
                      { "right", TextHorizontalAlignment::Right } },
                    out.horizontalAlignment,
                    ctx);
            }
            if (const json* anchor = member(node, "anchor"))
            {
                if (!anchor->is_array() || anchor->size() != 2 || !(*anchor)[0].is_number() || !(*anchor)[1].is_number())
                    ctx.error(where + ".anchor", "expected [x, y] array of 2 numbers");
                else
                    out.anchor = float2((*anchor)[0].get<float>(), (*anchor)[1].get<float>());
            }
        }

        void parseFont(const json& node, const std::string& where, const std::filesystem::path& baseDirectory, Context& ctx, FontSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(
                node,
                where,
                { "asset", "source", "sdfType", "faceIndex", "bakePpem", "spreadTexels", "pageSize", "padding",
                  "bakeKerning", "includeAscii", "characters", "unicodeRanges", "charsDirectory", "charsExtensions", "onExists" },
                ctx);
            if (readString(node, "asset", where, true, out.asset, ctx))
                validateAssetPath(where + ".asset", out.asset, ctx);

            std::string source;
            if (readString(node, "source", where, true, source, ctx))
            {
                out.source = toPath(source);
                if (out.source.is_relative())
                    out.source = baseDirectory / out.source;
            }

            std::string sdfText;
            if (readString(node, "sdfType", where, false, sdfText, ctx))
            {
                parseEnum<FontSdfType>(
                    where + ".sdfType", sdfText,
                    { { "sdf", FontSdfType::Sdf }, { "msdf", FontSdfType::Msdf }, { "mtsdf", FontSdfType::Mtsdf } },
                    out.settings.sdfType, ctx);
            }

            const auto readU32 = [&](const char* key, uint32_t& target)
            {
                if (const json* v = member(node, key))
                {
                    if (!v->is_number_unsigned() && !(v->is_number_integer() && v->get<int64_t>() >= 0))
                        ctx.error(where + "." + key, "expected a non-negative integer");
                    else
                        target = v->get<uint32_t>();
                }
            };
            readU32("faceIndex", out.settings.faceIndex);
            readU32("bakePpem", out.settings.bakePpem);
            readU32("pageSize", out.settings.pageSize);
            readU32("padding", out.settings.padding);

            std::optional<float> f;
            if (readFloat(node, "spreadTexels", where, f, ctx) && f)
                out.settings.spreadTexels = *f;

            std::optional<bool> b;
            if (readBool(node, "bakeKerning", where, b, ctx) && b)
                out.settings.bakeKerning = *b;
            if (readBool(node, "includeAscii", where, b, ctx) && b)
                out.settings.includeAscii = *b;

            readString(node, "characters", where, false, out.settings.characters, ctx);
            readString(node, "charsExtensions", where, false, out.settings.charsExtensions, ctx);
            std::string charsDir;
            if (readString(node, "charsDirectory", where, false, charsDir, ctx) && !charsDir.empty())
            {
                std::filesystem::path dirPath = toPath(charsDir);
                if (dirPath.is_relative())
                    dirPath = baseDirectory / dirPath;
                out.settings.charsDirectory = dirPath.string();
            }

            if (const json* ranges = member(node, "unicodeRanges"))
            {
                if (!ranges->is_array())
                {
                    ctx.error(where + ".unicodeRanges", "expected an array of [first, last] pairs");
                }
                else
                {
                    for (size_t i = 0; i < ranges->size(); ++i)
                    {
                        const json& r = (*ranges)[i];
                        const std::string rw = where + ".unicodeRanges[" + std::to_string(i) + "]";
                        if (!r.is_array() || r.size() != 2 || !r[0].is_number_unsigned() || !r[1].is_number_unsigned())
                            ctx.error(rw, "expected [first, last] non-negative integers");
                        else
                            out.settings.unicodeRanges.push_back(FontCharsetRange{ r[0].get<uint32_t>(), r[1].get<uint32_t>() });
                    }
                }
            }

            readExistingPolicy(node, where, out.onExists, ctx);
            if (out.onExists == ExistingPolicy::Update)
                ctx.error(where + ".onExists", "font imports support error, skip, or replace");
        }

        void parseSceneEntity(const json& node, const std::string& where, Context& ctx, SceneEntitySpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(
                node,
                where,
                { "name", "parent", "position", "rotation", "scale", "mobility", "visible", "mesh", "overrideMaterials",
                  "castShadow", "receiveDecals", "directionalLight", "skyLight", "atmosphere", "textRenderer", "colliders" },
                ctx);

            if (readString(node, "name", where, true, out.name, ctx) && out.name.empty())
                ctx.error(where + ".name", "entity name must not be empty");

            if (const json* parent = member(node, "parent"))
            {
                if (!parent->is_number_unsigned() && !(parent->is_number_integer() && parent->get<int64_t>() >= 0))
                    ctx.error(where + ".parent", "expected a non-negative entity index");
                else
                    out.parent = static_cast<size_t>(parent->get<uint64_t>());
            }

            const auto readVec3 = [&](const char* key, auto& target)
            {
                const json* arr = member(node, key);
                if (!arr)
                    return;
                if (!arr->is_array() || arr->size() != 3 || !(*arr)[0].is_number() || !(*arr)[1].is_number() || !(*arr)[2].is_number())
                {
                    ctx.error(where + "." + key, "expected an array of 3 numbers");
                    return;
                }
                using Scalar = decltype(target.x + 0);
                target.x = (*arr)[0].get<Scalar>();
                target.y = (*arr)[1].get<Scalar>();
                target.z = (*arr)[2].get<Scalar>();
            };
            readVec3("position", out.position);
            readVec3("scale", out.scale);

            if (const json* rot = member(node, "rotation"))
            {
                if (!rot->is_array() || rot->size() != 4 ||
                    !(*rot)[0].is_number() || !(*rot)[1].is_number() || !(*rot)[2].is_number() || !(*rot)[3].is_number())
                {
                    ctx.error(where + ".rotation", "expected [w, x, y, z] array of 4 numbers");
                }
                else
                {
                    out.rotation = Quaternion(
                        (*rot)[0].get<float>(),
                        (*rot)[1].get<float>(),
                        (*rot)[2].get<float>(),
                        (*rot)[3].get<float>());
                }
            }

            std::string mobilityText;
            if (readString(node, "mobility", where, false, mobilityText, ctx))
            {
                parseEnum<Mobility>(
                    where + ".mobility",
                    mobilityText,
                    { { "static", Mobility::Static }, { "dynamic", Mobility::Dynamic } },
                    out.mobility,
                    ctx);
            }

            std::optional<bool> visible;
            if (readBool(node, "visible", where, visible, ctx) && visible)
                out.visible = *visible;

            if (readString(node, "mesh", where, false, out.mesh, ctx) && !out.mesh.empty())
                validateAssetPath(where + ".mesh", out.mesh, ctx);

            if (const json* overrides = member(node, "overrideMaterials"))
            {
                if (!overrides->is_array())
                {
                    ctx.error(where + ".overrideMaterials", "expected an array of material asset paths or null");
                }
                else
                {
                    for (size_t i = 0; i < overrides->size(); ++i)
                    {
                        const json& item = (*overrides)[i];
                        const std::string itemWhere = where + ".overrideMaterials[" + std::to_string(i) + "]";
                        if (item.is_null())
                        {
                            out.overrideMaterials.push_back(std::nullopt);
                        }
                        else if (item.is_string())
                        {
                            std::string path = item.get<std::string>();
                            if (path.empty())
                            {
                                out.overrideMaterials.push_back(std::nullopt);
                            }
                            else
                            {
                                validateAssetPath(itemWhere, path, ctx);
                                out.overrideMaterials.push_back(std::move(path));
                            }
                        }
                        else
                        {
                            ctx.error(itemWhere, "expected an asset path string or null");
                        }
                    }
                }
            }

            readBool(node, "castShadow", where, out.castShadow, ctx);
            readBool(node, "receiveDecals", where, out.receiveDecals, ctx);

            if (const json* dl = member(node, "directionalLight"))
            {
                DirectionalLightSpec spec;
                parseDirectionalLight(*dl, where + ".directionalLight", ctx, spec);
                out.directionalLight = std::move(spec);
            }
            if (const json* sl = member(node, "skyLight"))
            {
                SkyLightSpec spec;
                parseSkyLight(*sl, where + ".skyLight", ctx, spec);
                out.skyLight = std::move(spec);
            }
            if (const json* atmo = member(node, "atmosphere"))
            {
                AtmosphereSpec spec;
                parseAtmosphere(*atmo, where + ".atmosphere", ctx, spec);
                out.atmosphere = std::move(spec);
            }
            if (const json* tr = member(node, "textRenderer"))
            {
                TextRendererSpec spec;
                parseTextRenderer(*tr, where + ".textRenderer", ctx, spec);
                out.textRenderer = std::move(spec);
            }
            if (const json* cols = member(node, "colliders"))
            {
                if (!cols->is_array())
                {
                    ctx.error(where + ".colliders", "expected an array");
                }
                else
                {
                    for (size_t i = 0; i < cols->size(); ++i)
                    {
                        ColliderSpec c;
                        parseCollider((*cols)[i], where + ".colliders[" + std::to_string(i) + "]", ctx, c);
                        out.colliders.push_back(std::move(c));
                    }
                }
            }
        }

        void parseScene(const json& node, const std::string& where, Context& ctx, SceneSpec& out)
        {
            if (!node.is_object())
            {
                ctx.error(where, "expected an object");
                return;
            }
            checkKeys(node, where, { "asset", "entities", "onExists" }, ctx);

            if (readString(node, "asset", where, true, out.asset, ctx))
                validateAssetPath(where + ".asset", out.asset, ctx);

            const json* entities = member(node, "entities");
            if (!entities || !entities->is_array())
            {
                ctx.error(where + ".entities", "expected an array");
            }
            else
            {
                for (size_t i = 0; i < entities->size(); ++i)
                {
                    SceneEntitySpec entity;
                    parseSceneEntity((*entities)[i], where + ".entities[" + std::to_string(i) + "]", ctx, entity);
                    out.entities.push_back(std::move(entity));
                }
            }

            readExistingPolicy(node, where, out.onExists, ctx);
            if (out.onExists == ExistingPolicy::Update)
                ctx.error(where + ".onExists", "scene creation supports error, skip, or replace");
        }
    }

    bool parseJobSpec(const std::filesystem::path& specPath, JobSpec& outJob, std::vector<std::string>& outErrors)
    {
        Context ctx{ outErrors };
        const size_t errorCountBefore = outErrors.size();

        std::string text;
        if (!readTextFile(specPath, text))
        {
            ctx.error(specPath.string(), "cannot read the spec file");
            return false;
        }

        json root;
        try
        {
            root = json::parse(text);
        }
        catch (const json::parse_error& e)
        {
            ctx.error(specPath.string(), std::string("invalid JSON: ") + e.what());
            return false;
        }
        if (!root.is_object())
        {
            ctx.error(specPath.string(), "the top level must be an object");
            return false;
        }
        checkKeys(root, "spec", { "textures", "materials", "instances", "meshes", "fonts", "convexHulls", "compoundCollisions", "scenes" }, ctx);

        const std::filesystem::path baseDirectory = specPath.parent_path();
        std::set<std::string> assets;
        const auto claimAsset = [&](const std::string& asset, const std::string& where)
        {
            if (!asset.empty() && !assets.insert(asset).second)
                ctx.error(where + ".asset", "asset '" + asset + "' appears more than once in this spec");
        };

        if (const json* textures = member(root, "textures"))
        {
            if (!textures->is_array())
            {
                ctx.error("textures", "expected an array");
            }
            else
            {
                for (size_t i = 0; i < textures->size(); ++i)
                {
                    const std::string where = "textures[" + std::to_string(i) + "]";
                    TextureSpec texture;
                    parseTexture((*textures)[i], where, baseDirectory, ctx, texture);
                    claimAsset(texture.asset, where);
                    outJob.textures.push_back(std::move(texture));
                }
            }
        }

        if (const json* materials = member(root, "materials"))
        {
            if (!materials->is_array())
            {
                ctx.error("materials", "expected an array");
            }
            else
            {
                for (size_t i = 0; i < materials->size(); ++i)
                {
                    const std::string where = "materials[" + std::to_string(i) + "]";
                    MaterialSpec material;
                    parseMaterial((*materials)[i], where, baseDirectory, ctx, material);
                    claimAsset(material.asset, where);
                    outJob.materials.push_back(std::move(material));
                }
            }
        }

        if (const json* instances = member(root, "instances"))
        {
            if (!instances->is_array())
            {
                ctx.error("instances", "expected an array");
            }
            else
            {
                for (size_t i = 0; i < instances->size(); ++i)
                {
                    const std::string where = "instances[" + std::to_string(i) + "]";
                    InstanceSpec instance;
                    parseInstance((*instances)[i], where, ctx, instance);
                    claimAsset(instance.asset, where);
                    outJob.instances.push_back(std::move(instance));
                }
            }
        }

        if (const json* meshes = member(root, "meshes"))
        {
            if (!meshes->is_array())
                ctx.error("meshes", "expected an array");
            else
                for (size_t i = 0; i < meshes->size(); ++i)
                {
                    const std::string where = "meshes[" + std::to_string(i) + "]";
                    const json& node = (*meshes)[i];
                    if (!node.is_object())
                    {
                        ctx.error(where, "expected an object");
                        continue;
                    }
                    checkKeys(node, where, { "asset", "source", "materials", "onExists" }, ctx);
                    MeshSpec mesh;
                    if (readString(node, "asset", where, true, mesh.asset, ctx))
                        validateAssetPath(where + ".asset", mesh.asset, ctx);
                    std::string source;
                    if (readString(node, "source", where, true, source, ctx))
                    {
                        mesh.source = toPath(source);
                        if (mesh.source.is_relative())
                            mesh.source = baseDirectory / mesh.source;
                    }
                    const json* materials = member(node, "materials");
                    if (!materials || !materials->is_array())
                        ctx.error(where + ".materials", "expected an array indexed by glTF material index");
                    else
                        for (size_t j = 0; j < materials->size(); ++j)
                        {
                            const json& material = (*materials)[j];
                            if (!material.is_string())
                            {
                                ctx.error(where + ".materials[" + std::to_string(j) + "]", "expected an asset path");
                                continue;
                            }
                            std::string path = material.get<std::string>();
                            validateAssetPath(where + ".materials[" + std::to_string(j) + "]", path, ctx);
                            mesh.materials.push_back(std::move(path));
                        }
                    readExistingPolicy(node, where, mesh.onExists, ctx);
                    if (mesh.onExists == ExistingPolicy::Replace || mesh.onExists == ExistingPolicy::Update)
                        ctx.error(where + ".onExists", "mesh imports support error or skip");
                    claimAsset(mesh.asset, where);
                    outJob.meshes.push_back(std::move(mesh));
                }
        }

        if (const json* fonts = member(root, "fonts"))
        {
            if (!fonts->is_array())
            {
                ctx.error("fonts", "expected an array");
            }
            else
            {
                for (size_t i = 0; i < fonts->size(); ++i)
                {
                    const std::string where = "fonts[" + std::to_string(i) + "]";
                    FontSpec font;
                    parseFont((*fonts)[i], where, baseDirectory, ctx, font);
                    claimAsset(font.asset, where);
                    outJob.fonts.push_back(std::move(font));
                }
            }
        }

        if (const json* hulls = member(root, "convexHulls"))
        {
            if (!hulls->is_array())
            {
                ctx.error("convexHulls", "expected an array");
            }
            else
            {
                for (size_t i = 0; i < hulls->size(); ++i)
                {
                    const std::string where = "convexHulls[" + std::to_string(i) + "]";
                    ConvexHullSpec hull;
                    parseConvexHull((*hulls)[i], where, ctx, hull);
                    claimAsset(hull.asset, where);
                    outJob.convexHulls.push_back(std::move(hull));
                }
            }
        }

        if (const json* compounds = member(root, "compoundCollisions"))
        {
            if (!compounds->is_array())
            {
                ctx.error("compoundCollisions", "expected an array");
            }
            else
            {
                for (size_t i = 0; i < compounds->size(); ++i)
                {
                    const std::string where = "compoundCollisions[" + std::to_string(i) + "]";
                    CompoundCollisionSpec compound;
                    parseCompoundCollision((*compounds)[i], where, ctx, compound);
                    claimAsset(compound.asset, where);
                    outJob.compoundCollisions.push_back(std::move(compound));
                }
            }
        }

        if (const json* scenes = member(root, "scenes"))
        {
            if (!scenes->is_array())
            {
                ctx.error("scenes", "expected an array");
            }
            else
            {
                for (size_t i = 0; i < scenes->size(); ++i)
                {
                    const std::string where = "scenes[" + std::to_string(i) + "]";
                    SceneSpec scene;
                    parseScene((*scenes)[i], where, ctx, scene);
                    claimAsset(scene.asset, where);
                    outJob.scenes.push_back(std::move(scene));
                }
            }
        }

        if (outJob.textures.empty() && outJob.materials.empty() && outJob.instances.empty() && outJob.meshes.empty()
            && outJob.fonts.empty() && outJob.convexHulls.empty() && outJob.compoundCollisions.empty() && outJob.scenes.empty())
            ctx.error("spec", "nothing to do: define 'textures', 'materials', 'instances', 'meshes', 'fonts', 'convexHulls', 'compoundCollisions', and/or 'scenes'");

        return outErrors.size() == errorCountBefore;
    }
}
