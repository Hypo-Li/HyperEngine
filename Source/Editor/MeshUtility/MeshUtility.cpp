#include "MeshUtility.h"

#include "MeshletBuilder.h"
#include "MeshletEncoder.h"
#include "MeshletPageBuilder.h"
#include "MeshBVH.h"
#include "MeshCard.h"
#include "MeshDistanceField.h"

#include <Core/Common/LogSystem.h>

#include <algorithm>

namespace hyp
{
    MeshSDFBakeResult MeshUtility::bakeDistanceField(StaticMesh* mesh, const MeshSDFBakeParams& params)
    {
        std::unique_ptr<ed::MeshBVH> bvh = ed::createMeshBVH(mesh);
        return ed::bakeMeshDistanceFieldCore(mesh, *bvh, params);
    }

    MeshCardBakeResult MeshUtility::bakeCards(StaticMesh* mesh, const MeshCardBakeParams& params)
    {
        std::unique_ptr<ed::MeshBVH> bvh = ed::createMeshBVH(mesh);
        return ed::bakeMeshCardsCore(mesh, *bvh, params);
    }

    bool MeshUtility::buildMeshletData(StaticMesh* mesh, const MeshletBuildParams& params, vg::PagedGeometry& outGeometry)
    {
        bool built = false;
        mesh->accessLODData(0, [&](const Mesh::LODDataView& view)
        {
            const std::span<const float3> positions = view.getPositions();
            const std::span<const uint32_t> indices = view.getIndices();
            if (positions.empty() || indices.size() < 3)
            {
                LOG_ERROR("MeshUtility::buildMeshletData: mesh has no LOD0 geometry");
                return;
            }

            const size_t triangleCount = indices.size() / 3;
            std::vector<uint32_t> triangleMaterialSlots(triangleCount, 0u);
            for (const Mesh::Section& section : mesh->getLOD(0).sections)
            {
                const size_t firstTriangle = section.firstIndex / 3;
                const size_t lastTriangle = std::min(triangleCount, firstTriangle + section.indexCount / 3);
                for (size_t triangle = firstTriangle; triangle < lastTriangle; ++triangle)
                    triangleMaterialSlots[triangle] = section.materialIndex;
            }

            ed::MeshletBuildInput input;
            input.positions = positions;
            input.normals = view.getNormals();
            input.tangents = view.getTangents();
            input.colors = view.getColors();
            for (uint32_t texCoordIndex = 0; texCoordIndex < vg::kMaxTexCoordCount; ++texCoordIndex)
                input.texCoords[texCoordIndex] = view.getTexCoords(texCoordIndex);
            input.indices = indices;
            input.triangleMaterialSlots = triangleMaterialSlots;

            ed::MeshletDAG dag = ed::buildMeshletDAG(input);

            ed::MeshletEncodeSettings encodeSettings;
            encodeSettings.positionPrecision = params.positionPrecision;
            encodeSettings.normalPrecision = params.normalPrecision;
            encodeSettings.tangentPrecision = params.tangentPrecision;
            const ed::MeshletEncodeResult encoded = ed::encodeMeshlets(dag, encodeSettings);

            ed::PageBuildSettings pageSettings;
            pageSettings.targetResidencyKb = params.targetResidencyKb;
            built = ed::buildVirtualGeometryPages(dag, encoded, pageSettings, outGeometry);
        });
        return built;
    }
}
