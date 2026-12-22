#pragma once
#include <Core/Common/Api.h>
#include <Core/Common/EnumBitwise.h>
#include <Core/Common/Hash.h>
#include <Core/Reflection/Reflection.h>
#include <RHI/Pipeline.h>

namespace hyp
{
    inline constexpr uint32_t kMaxTexCoordCount = 4;

    enum class VertexLayoutType : uint8_t
    {
        Unknown = static_cast<uint8_t>(-1),
        Static_Mesh = 0,
        Skeletal_Mesh = 1,
        Quad = 2,
        Decal = 3,
        Spline_Mesh = 4,
        Globe = 5,
    };

    enum class VertexAttributeMask : uint32_t
    {
        None            = 0,
        Position        = 1 << 0,
        Normal          = 1 << 1,
        Tangent         = 1 << 2,
        Color           = 1 << 3,
        TexCoord0       = 1 << 4,
        TexCoord1       = 1 << 5,
        TexCoord2       = 1 << 6,
        TexCoord3       = 1 << 7,
        Bone_Weight0    = 1 << 8,
        Bone_Weight1    = 1 << 9,
    };
    ENABLE_ENUM_CLASS_BITWISE(VertexAttributeMask)

    template <> HYP_API Type* Reflection::createType<VertexAttributeMask>();

    struct VertexEncoding
    {
        bool highPrecisionTangentBasis = false;
        bool fullPrecisionUV = false;
        bool highPrecisionSkinWeights = false;
        bool boneIndex16 = false;

        bool operator==(const VertexEncoding& other) const noexcept = default;

        uint32_t toBits() const noexcept
        {
            return (highPrecisionTangentBasis ? 1u : 0u)
                | (fullPrecisionUV ? 2u : 0u)
                | (highPrecisionSkinWeights ? 4u : 0u)
                | (boneIndex16 ? 8u : 0u);
        }

        static VertexEncoding fromBits(uint32_t bits) noexcept
        {
            return { (bits & 1u) != 0, (bits & 2u) != 0, (bits & 4u) != 0, (bits & 8u) != 0 };
        }
    };

    template <> HYP_API Type* Reflection::createType<VertexEncoding>();

    struct VertexStream
    {
        VertexAttributeMask attribute;
        uint32_t streamIndex;
        rhi::VertexFormat format;
        uint32_t stride;
    };

    std::vector<VertexStream> getVertexStreams(VertexAttributeMask attributeMask, VertexEncoding encoding);

    class HYP_API VertexLayout
    {
    public:
        VertexLayout() = default;

        VertexLayout(VertexLayoutType type, VertexAttributeMask attributeMask, VertexEncoding encoding = {});

        bool operator==(const VertexLayout& other) const noexcept
        {
            return mId == other.mId;
        }

        VertexLayoutType getType() const noexcept
        {
            return mKey.type;
        }

        VertexAttributeMask getAttributeMask() const noexcept
        {
            return mKey.attributeMask;
        }

        VertexEncoding getEncoding() const noexcept
        {
            return mKey.encoding;
        }

        uint32_t getId() const noexcept
        {
            return mId;
        }

        void writeVertexLayoutBindingsAndAttributes(
            std::vector<rhi::VertexInputBinding>& bindings,
            std::vector<rhi::VertexInputAttribute>& attributes
        ) const;

        const std::string& getVertexAttributeImplementation() const;

        static std::string makeVertexAttributeImplementation(VertexLayoutType type, VertexAttributeMask attributeMask);

    private:
        struct VertexLayoutKey
        {
            VertexLayoutType type = VertexLayoutType::Unknown;
            VertexAttributeMask attributeMask = VertexAttributeMask::None;
            VertexEncoding encoding;

            bool operator==(const VertexLayoutKey& other) const noexcept
            {
                return type == other.type && attributeMask == other.attributeMask && encoding == other.encoding;
            }
        };

        VertexLayoutKey mKey;
        uint32_t mId = ~0u;

        struct VertexLayoutKeyHash
        {
            std::size_t operator()(const VertexLayoutKey& key) const noexcept
            {
                size_t seed = 0;
                Hash::combine(seed, key.type);
                Hash::combine(seed, key.attributeMask);
                Hash::combine(seed, key.encoding.toBits());
                return seed;
            }
        };

        struct VertexLayoutInfo
        {
            uint32_t id;
            std::string vertexAttributeImplementation;
        };

        using VertexLayoutTable = std::unordered_map<VertexLayoutKey, VertexLayoutInfo, VertexLayoutKeyHash>;
        static VertexLayoutTable sVertexLayoutTable;
    };
}

namespace std
{
    template<>
    struct hash<hyp::VertexLayout>
    {
        std::size_t operator()(const hyp::VertexLayout& vertexLayout) const noexcept
        {
            return std::hash<uint32_t>{}(vertexLayout.getId());
        }
    };
}
