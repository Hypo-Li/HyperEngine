#pragma once
#include <Core/Common/Api.h>
#include "../Material/Material.h"
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Common/BulkData.h>
#include <Core/Common/EnumBitwise.h>
#include <Core/Common/Hash.h>
#include <RenderBase/Proxy/ProxyHandle.h>
#include <RenderBase/GpuResource/VertexLayout.h>

#include <array>

namespace hyp
{
    enum class VertexAttributeType
    {
        Position,
        Normal,
        Tangent,
        Color,
        TexCoord,
        Bone,
        Weight,
    };
    template <> HYP_API Type* Reflection::createType<VertexAttributeType>();

    struct VertexAttribute
    {
        VertexAttributeType type;
        uint32_t stride;
    };
    template <> HYP_API Type* Reflection::createType<VertexAttribute>();

    enum class IndexType
    {
        Uint16,
        Uint32,
    };
    template <> HYP_API Type* Reflection::createType<IndexType>();

    class IMeshMaterialListener
    {
    public:
        virtual void onMeshMaterialsChanged() = 0;

    protected:
        ~IMeshMaterialListener() = default;
    };

    enum class GeometryChangeFlags : uint8_t
    {
        None = 0,
        Geometry = 1 << 0,
        VirtualGeometry = 1 << 1,
        All = Geometry | VirtualGeometry,
    };
    ENABLE_ENUM_CLASS_BITWISE(GeometryChangeFlags)

    class IMeshGeometryListener
    {
    public:
        virtual void onMeshGeometryChanged(GeometryChangeFlags flags) = 0;

    protected:
        ~IMeshGeometryListener() = default;
    };

    class HYP_API Mesh : public Object
    {
        REFLECT_CLASS(Mesh)
    public:
        Mesh() = default;

        ~Mesh() noexcept override;

        size_t getResidentBulkBytes() const noexcept
        {
            size_t bytes = 0;
            for (const auto& lod : mLODs)
            {
                if (lod.source.data.isLoaded())
                    bytes += lod.source.data.getData().size();
                if (lod.baked.data.isLoaded())
                    bytes += lod.baked.data.getData().size();
            }
            return bytes;
        }

        void postLoad() override;

        void preSave() override;

        struct Section
        {
            uint32_t firstIndex = 0;
            uint32_t indexCount = 0;
            uint32_t materialIndex = 0;
        };

        struct VertexPrecision
        {
            bool highPrecisionTangentBasis = false;
            bool fullPrecisionUV = false;
            bool highPrecisionSkinWeights = false;
        };

        // vertexData 按 vertexAttributes 的顺序把各属性首尾拼接, 每个属性覆盖全部顶点, 元素格式是 float32/uint32;
        // indices 是整个顶点池的全局下标, sections 只是 indices 里的范围
        struct LODDesc
        {
            uint32_t vertexCount = 0;
            std::vector<uint8_t> vertexData;
            std::vector<VertexAttribute> vertexAttributes;
            std::vector<uint32_t> indices;
            std::vector<Section> sections;
            VertexPrecision vertexPrecision;
            float minScreenPercentage = 0.1f;
        };

        // SourceData 和 BakedData 的 data 里都是先全部顶点字节, 紧接着索引字节
        struct SourceData
        {
            std::vector<VertexAttribute> vertexAttributes;
            VertexPrecision vertexPrecision;
            BulkData data;
            uint128_t contentHash;

            VertexAttributeMask getAttributeMask() const noexcept;
        };

        struct BakedData
        {
            VertexAttributeMask vertexAttributeMask = VertexAttributeMask::None;
            VertexEncoding vertexEncoding;
            IndexType indexType = IndexType::Uint16;
            BulkData data;
        };

        struct LOD
        {
            uint32_t vertexCount = 0;
            uint32_t indexCount = 0;
            std::vector<Section> sections;
            float minScreenPercentage = 0.1f;
            SourceData source;
            BakedData baked;
        };

        uint32_t addLOD(LODDesc&& desc);

        bool setLOD(uint32_t lodLevel, LODDesc&& desc);

        GeometryProxyHandle getOrCreateGeometryProxy(uint32_t lodLevel);

        uint32_t addMaterialSlot(Material* material);

        void setMaterialSlot(uint32_t slotIndex, Material* material);

        void addMaterialListener(IMeshMaterialListener* listener);

        void removeMaterialListener(IMeshMaterialListener* listener);

        void addGeometryListener(IMeshGeometryListener* listener);

        void removeGeometryListener(IMeshGeometryListener* listener);

        uint32_t getLODCount() const noexcept
        {
            return static_cast<uint32_t>(mLODs.size());
        }

        const LOD& getLOD(uint32_t lodLevel) const noexcept
        {
            assert(lodLevel < mLODs.size());
            return mLODs[lodLevel];
        }

        // 非 const: 首次调用或 dirty 之后会临时让 LOD 常驻
        const BoxSphereBoundsf& getOrUpdateBounds() noexcept;

        uint32_t getMaterialCount() const noexcept
        {
            return static_cast<uint32_t>(mMaterials.size());
        }

        Material* getMaterial(uint32_t index) noexcept
        {
            assert(index < mMaterials.size());
            return mMaterials[index];
        }

        // 所有 span 只在 accessLODData() 本次回调期间有效
        class HYP_API LODDataView
        {
        public:
            std::span<const float3> getPositions() const noexcept;

            std::span<const uint32_t> getIndices() const;

            // 以下属性有 source 时读源精度, 没有 source 时读 baked 的解码值
            std::span<const float3> getNormals() const;

            std::span<const float4> getTangents() const;

            std::span<const float4> getColors() const;

            // texCoordIndex 按 TexCoord 属性在资产里出现的顺序编号
            std::span<const float2> getTexCoords(uint32_t texCoordIndex = 0) const;

        private:
            friend class Mesh;
            LODDataView(Mesh* mesh, uint32_t lodLevel) noexcept
                : mMesh(mesh), mLODLevel(lodLevel)
            {
            }

            std::span<const uint8_t> getSourceBytes() const;

            Mesh* mMesh;
            uint32_t mLODLevel;
            mutable std::vector<uint32_t> mIndicesCache;
            mutable std::vector<uint8_t> mSourceBytes;
            mutable bool mSourceResolved = false;
            mutable std::vector<float3> mNormalsCache;
            mutable std::vector<float4> mTangentsCache;
            mutable std::vector<float4> mColorsCache;
            mutable std::array<std::vector<float2>, kMaxTexCoordCount> mTexCoordsCache;
        };

        template <typename F>
        void accessLODData(uint32_t lodLevel, F&& fn)
        {
            assert(lodLevel < mLODs.size());
            const bool wasResident = areLODsResident();
            ensureLODs();
            fn(LODDataView(this, lodLevel));
            if (!wasResident)
                releaseLODs();
        }

        bool areLODsResident() const noexcept;

        void ensureLODs();

        void releaseLODs();

    protected:
        void dirtyBound() noexcept
        {
            mBoundDirty = true;
        }

        void updateBound() noexcept;

        void createGeometryProxy(GeometryProxyHandle handle, uint32_t lodLevel);

        void destroyGeometryProxy(GeometryProxyHandle handle) noexcept;

        void notifyGeometryChanged(GeometryChangeFlags flags = GeometryChangeFlags::All);

        std::vector<LOD> mLODs;
        std::vector<Material*> mMaterials;

    private:
        void notifyMaterialsChanged();

        void assignLOD(LOD& lod, LODDesc&& desc);

        bool hasSourceData() const noexcept;

        void invalidateGeometryProxies() noexcept;

    private:
        BoxSphereBoundsf mBounds;
        bool mBoundDirty = true;
        std::vector<GeometryProxyHandle> mLODGeometryProxies;
        std::vector<IMeshMaterialListener*> mMaterialListeners;
        std::vector<IMeshGeometryListener*> mGeometryListeners;
    };

    template <> HYP_API Type* Reflection::createType<Mesh::VertexPrecision>();

    template <> HYP_API Type* Reflection::createType<Mesh::Section>();

    template <> HYP_API Type* Reflection::createType<Mesh::SourceData>();

    template <> HYP_API Type* Reflection::createType<Mesh::BakedData>();

    template <> HYP_API Type* Reflection::createType<Mesh::LOD>();

    template <> HYP_API Type* Reflection::createType<Mesh>();
}
