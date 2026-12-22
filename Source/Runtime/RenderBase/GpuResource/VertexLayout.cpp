#include <RenderBase/GpuResource/VertexLayout.h>
#include <Core/Math/Vector.h>

namespace hyp
{
    template <> Type* Reflection::createType<VertexAttributeMask>()
    {
        auto e = new TEnumeration<VertexAttributeMask>("VertexAttributeMask", true);
        e->addValue("None", VertexAttributeMask::None);
        e->addValue("Position", VertexAttributeMask::Position);
        e->addValue("Normal", VertexAttributeMask::Normal);
        e->addValue("Tangent", VertexAttributeMask::Tangent);
        e->addValue("Color", VertexAttributeMask::Color);
        e->addValue("TexCoord0", VertexAttributeMask::TexCoord0);
        e->addValue("TexCoord1", VertexAttributeMask::TexCoord1);
        e->addValue("TexCoord2", VertexAttributeMask::TexCoord2);
        e->addValue("TexCoord3", VertexAttributeMask::TexCoord3);
        e->addValue("BoneWeight0", VertexAttributeMask::Bone_Weight0);
        e->addValue("BoneWeight1", VertexAttributeMask::Bone_Weight1);
        return e;
    }

    template <> Type* Reflection::createType<VertexEncoding>()
    {
        auto s = new TStructure<VertexEncoding>("VertexEncoding");
        s->addProperty("High Precision Tangent Basis", &VertexEncoding::highPrecisionTangentBasis);
        s->addProperty("Full Precision UV", &VertexEncoding::fullPrecisionUV);
        s->addProperty("High Precision Skin Weights", &VertexEncoding::highPrecisionSkinWeights);
        s->addProperty("Bone Index 16", &VertexEncoding::boneIndex16);
        return s;
    }

    VertexLayout::VertexLayoutTable VertexLayout::sVertexLayoutTable;

    std::vector<VertexStream> getVertexStreams(VertexAttributeMask attributeMask, VertexEncoding encoding)
    {
        std::vector<VertexStream> streams;
        streams.reserve(10);
        auto add = [&streams](VertexAttributeMask attribute, uint32_t streamIndex, rhi::VertexFormat format)
        {
            streams.push_back({ attribute, streamIndex, format, rhi::getVertexFormatSize(format) });
        };
        auto has = [attributeMask](VertexAttributeMask attribute)
        {
            return enumHasAnyFlags(attributeMask, attribute);
        };

        if (has(VertexAttributeMask::Position))
            add(VertexAttributeMask::Position, 0, rhi::VertexFormat::Float32x3);

        const rhi::VertexFormat tangentBasisFormat = encoding.highPrecisionTangentBasis ? rhi::VertexFormat::Snorm16x4 : rhi::VertexFormat::Snorm8x4;
        if (has(VertexAttributeMask::Normal))
            add(VertexAttributeMask::Normal, 0, tangentBasisFormat);
        if (has(VertexAttributeMask::Tangent))
            add(VertexAttributeMask::Tangent, 0, tangentBasisFormat);
        if (has(VertexAttributeMask::Color))
            add(VertexAttributeMask::Color, 0, rhi::VertexFormat::Unorm8x4);

        const rhi::VertexFormat texCoordFormat = encoding.fullPrecisionUV ? rhi::VertexFormat::Float32x2 : rhi::VertexFormat::Float16x2;
        for (uint32_t i = 0; i < kMaxTexCoordCount; ++i)
        {
            const VertexAttributeMask texCoordMask = VertexAttributeMask(uint32_t(VertexAttributeMask::TexCoord0) << i);
            if (has(texCoordMask))
                add(texCoordMask, 0, texCoordFormat);
        }

        for (uint32_t group = 0; group < 2; ++group)
        {
            const VertexAttributeMask groupMask = VertexAttributeMask(uint32_t(VertexAttributeMask::Bone_Weight0) << group);
            if (has(groupMask))
            {
                add(groupMask, 0, encoding.boneIndex16 ? rhi::VertexFormat::Uint16x4 : rhi::VertexFormat::Uint8x4);
                add(groupMask, 1, encoding.highPrecisionSkinWeights ? rhi::VertexFormat::Unorm16x4 : rhi::VertexFormat::Unorm8x4);
            }
        }
        return streams;
    }

    static VertexEncoding canonicalizeEncoding(VertexLayoutType type, VertexAttributeMask attributeMask, VertexEncoding encoding)
    {
        const bool isMeshLayout = type == VertexLayoutType::Static_Mesh || type == VertexLayoutType::Skeletal_Mesh || type == VertexLayoutType::Spline_Mesh;
        if (!isMeshLayout)
            return {};

        const VertexAttributeMask kTexCoordMasks = VertexAttributeMask::TexCoord0 | VertexAttributeMask::TexCoord1 | VertexAttributeMask::TexCoord2 | VertexAttributeMask::TexCoord3;
        const VertexAttributeMask kBoneWeightMasks = VertexAttributeMask::Bone_Weight0 | VertexAttributeMask::Bone_Weight1;
        if (!enumHasAnyFlags(attributeMask, VertexAttributeMask::Normal | VertexAttributeMask::Tangent))
            encoding.highPrecisionTangentBasis = false;
        if (!enumHasAnyFlags(attributeMask, kTexCoordMasks))
            encoding.fullPrecisionUV = false;
        if (type != VertexLayoutType::Skeletal_Mesh || !enumHasAnyFlags(attributeMask, kBoneWeightMasks))
        {
            encoding.boneIndex16 = false;
            encoding.highPrecisionSkinWeights = false;
        }
        return encoding;
    }

    VertexLayout::VertexLayout(VertexLayoutType type, VertexAttributeMask attributeMask, VertexEncoding encoding)
    {
        mKey = { type, attributeMask, canonicalizeEncoding(type, attributeMask, encoding) };
        auto it = sVertexLayoutTable.find(mKey);
        if (it == sVertexLayoutTable.end())
        {
            mId = static_cast<uint32_t>(sVertexLayoutTable.size());
            VertexLayoutInfo info;
            info.id = mId;
            sVertexLayoutTable.emplace(mKey, info);
        }
        else
        {
            mId = it->second.id;
        }
    }

    void VertexLayout::writeVertexLayoutBindingsAndAttributes(
        std::vector<rhi::VertexInputBinding>& bindings,
        std::vector<rhi::VertexInputAttribute>& attributes
    ) const
    {
        switch (mKey.type)
        {
        case VertexLayoutType::Skeletal_Mesh:
        case VertexLayoutType::Static_Mesh:
        case VertexLayoutType::Spline_Mesh:
        {
            const bool isSkeletalMesh = mKey.type == VertexLayoutType::Skeletal_Mesh;
            const std::vector<VertexStream> streams = getVertexStreams(mKey.attributeMask, mKey.encoding);
            bindings.reserve(streams.size());
            attributes.reserve(streams.size());
            uint32_t binding = 0;
            for (const VertexStream& stream : streams)
            {
                const bool isBoneWeightStream = enumHasAnyFlags(stream.attribute, VertexAttributeMask::Bone_Weight0 | VertexAttributeMask::Bone_Weight1);
                if (isBoneWeightStream && !isSkeletalMesh)
                    continue;

                bindings.push_back({ binding, stream.stride, rhi::VertexInputRate::Vertex });
                attributes.push_back({ binding, binding, stream.format, 0 });
                ++binding;
            }
            break;
        }
        default:
            break;
        }
    }

    const std::string& VertexLayout::getVertexAttributeImplementation() const
    {
        auto& entry = sVertexLayoutTable[mKey];
        if (!entry.vertexAttributeImplementation.empty())
        {
            return entry.vertexAttributeImplementation;
        }
        entry.vertexAttributeImplementation = makeVertexAttributeImplementation(mKey.type, mKey.attributeMask);
        return entry.vertexAttributeImplementation;
    }

    std::string VertexLayout::makeVertexAttributeImplementation(VertexLayoutType type, VertexAttributeMask attributeMask)
    {
        const bool isSkeletalMesh = type == VertexLayoutType::Skeletal_Mesh;
        const bool isQuad = type == VertexLayoutType::Quad;
        const bool isDecal = type == VertexLayoutType::Decal;
        const bool isSplineMesh = type == VertexLayoutType::Spline_Mesh;
        const bool isGlobe = type == VertexLayoutType::Globe;

        std::string implementation;
        auto defineFlag = [&implementation](const std::string& name, bool enabled)
        {
            implementation += "#define " + name + (enabled ? " 1\n" : " 0\n");
        };
        auto hasAttribute = [attributeMask](VertexAttributeMask attribute)
        {
            return enumHasAllFlags(attributeMask, attribute);
        };

        defineFlag("VERTEX_PROCEDURAL", isQuad || isDecal || isGlobe);
        defineFlag("VERTEX_HAS_POSITION", hasAttribute(VertexAttributeMask::Position));
        defineFlag("VERTEX_HAS_NORMAL", hasAttribute(VertexAttributeMask::Normal));
        defineFlag("VERTEX_HAS_TANGENT", hasAttribute(VertexAttributeMask::Tangent));
        defineFlag("VERTEX_HAS_COLOR", hasAttribute(VertexAttributeMask::Color));

        static constexpr VertexAttributeMask kTexCoordMasks[] = {
            VertexAttributeMask::TexCoord0, VertexAttributeMask::TexCoord1,
            VertexAttributeMask::TexCoord2, VertexAttributeMask::TexCoord3,
        };
        for (size_t i = 0; i < sizeof(kTexCoordMasks) / sizeof(kTexCoordMasks[0]); ++i)
        {
            defineFlag("VERTEX_HAS_TEXCOORD" + std::to_string(i), hasAttribute(kTexCoordMasks[i]));
        }

        static constexpr VertexAttributeMask kBoneWeightMasks[] = {
            VertexAttributeMask::Bone_Weight0, VertexAttributeMask::Bone_Weight1,
        };
        for (size_t i = 0; i < sizeof(kBoneWeightMasks) / sizeof(kBoneWeightMasks[0]); ++i)
        {
            defineFlag("VERTEX_HAS_BONE_WEIGHT" + std::to_string(i), isSkeletalMesh && hasAttribute(kBoneWeightMasks[i]));
        }

        if (isQuad)
            implementation += "#include <VertexLayout/Quad.slang>\n";
        else if (isDecal)
            implementation += "#include <VertexLayout/Decal.slang>\n";
        else if (isGlobe)
            implementation += "#include <VertexLayout/Globe.slang>\n";
        else if (isSkeletalMesh)
            implementation += "#include <VertexLayout/SkeletalMesh.slang>\n";
        else if (isSplineMesh)
            implementation += "#include <VertexLayout/SplineMesh.slang>\n";
        else
            implementation += "#include <VertexLayout/StaticMesh.slang>\n";

        return implementation;
    }

}

