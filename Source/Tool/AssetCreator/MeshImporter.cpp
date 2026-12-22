#include "MeshImporter.h"
#include "MaterialBuilder.h"

#include <AssetInterchange/GLTFLoader.h>
#include <nlohmann/json.hpp>

#include <fstream>
#include <stdexcept>
#include <vector>

namespace hyp::tool
{
    namespace
    {
        bool readPrimitiveMaterials(const std::filesystem::path& path, std::vector<int>& materials, std::string& error)
        {
            std::ifstream file(path, std::ios::binary);
            if (!file)
            {
                error = "cannot open GLB";
                return false;
            }
            uint32_t header[5]{};
            file.read(reinterpret_cast<char*>(header), sizeof(header));
            if (!file || header[0] != 0x46546c67 || header[1] != 2 || header[4] != 0x4e4f534a ||
                header[2] < 20 || header[3] > header[2] - 20 || header[3] > 64 * 1024 * 1024)
            {
                error = "invalid GLB JSON header";
                return false;
            }
            std::string jsonText(header[3], '\0');
            file.read(jsonText.data(), jsonText.size());
            if (!file)
            {
                error = "truncated GLB JSON";
                return false;
            }
            try
            {
                const auto root = nlohmann::json::parse(jsonText);
                const auto& meshes = root.at("meshes");
                if (!meshes.is_array() || meshes.size() != 1)
                    throw std::runtime_error("expected exactly one glTF mesh");
                const auto& primitives = meshes.at(0).at("primitives");
                if (!primitives.is_array() || primitives.empty())
                    throw std::runtime_error("mesh has no primitives");
                for (const auto& primitive : primitives)
                {
                    if (!primitive.contains("material") || !primitive.at("material").is_number_integer())
                        throw std::runtime_error("primitive has no material index");
                    materials.push_back(primitive.at("material").get<int>());
                }
            }
            catch (const std::exception& ex)
            {
                error = std::string("invalid GLB metadata: ") + ex.what();
                return false;
            }
            return true;
        }
    }

    StaticMesh* importMesh(const MeshSpec& spec, std::string& error)
    {
        std::vector<int> primitiveMaterials;
        if (!readPrimitiveMaterials(spec.source, primitiveMaterials, error))
            return nullptr;

        ed::GLTFLoader loader;
        auto result = loader.loadMesh(spec.source, false, false, false);
        if (!result || result->meshes.size() != 1)
        {
            error = "GLTFLoader did not produce exactly one static mesh";
            return nullptr;
        }
        StaticMesh* mesh = result->meshes.front();
        if (mesh->getLODCount() != 1 || mesh->getLOD(0).sections.size() != primitiveMaterials.size())
        {
            error = "GLTFLoader skipped a primitive; material mapping is ambiguous";
            return nullptr;
        }

        std::vector<std::string> slotMaterials(mesh->getMaterialCount());
        const auto& sections = mesh->getLOD(0).sections;
        for (size_t i = 0; i < sections.size(); ++i)
        {
            const int index = primitiveMaterials[i];
            if (index < 0 || static_cast<size_t>(index) >= spec.materials.size())
            {
                error = "missing material mapping for primitive " + std::to_string(i);
                return nullptr;
            }
            const uint32_t slot = sections[i].materialIndex;
            if (slot >= slotMaterials.size())
            {
                error = "invalid material slot in imported mesh";
                return nullptr;
            }
            const std::string& path = spec.materials[index];
            if (!slotMaterials[slot].empty() && slotMaterials[slot] != path)
            {
                error = "conflicting material mapping for slot " + std::to_string(slot);
                return nullptr;
            }
            slotMaterials[slot] = path;
        }
        for (size_t slot = 0; slot < slotMaterials.size(); ++slot)
        {
            const std::string& path = slotMaterials[slot];
            MaterialInstance* instance = loadMaterialInstance(path);
            MaterialTemplate* materialTemplate;
            if (!instance)
                materialTemplate = loadMaterialTemplate(path);
            Material* material = instance ? static_cast<Material*>(instance) : materialTemplate;
            if (!material)
            {
                error = "cannot load material '" + path + "'";
                return nullptr;
            }
            mesh->setMaterialSlot(static_cast<uint32_t>(slot), material);
        }
        // 双面占比统计读的是上面刚设好的材质槽, 所以烘焙必须放在材质绑定之后
        mesh->bakeCardData();
        return mesh;
    }
}
