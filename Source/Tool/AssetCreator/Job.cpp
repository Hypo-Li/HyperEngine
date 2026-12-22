#include "Job.h"

#include "MaterialBuilder.h"
#include "MeshImporter.h"
#include "SceneBuilder.h"
#include "TextureImporter.h"

#include <Core/Asset/AssetManager.h>
#include <Core/Object/GarbageCollector.h>
#include <Engine/Context.h>

#include <filesystem>
#include <iostream>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace hyp::tool
{
    AssetManager& getAssetManager()
    {
        return Context::get().getAssetManager();
    }

    namespace
    {
        AssetManager& assetManager()
        {
            return getAssetManager();
        }

        // Returns true when the asset has to be written; collects assets that must be deleted first.
        bool needsWrite(const std::string& assetPath, ExistingPolicy policy, const std::string& label, std::set<std::string>& replaced, std::vector<std::string>& errors)
        {
            if (!assetManager().getAsset(assetPath))
                return true;

            switch (policy)
            {
            case ExistingPolicy::Skip:
                return false;
            case ExistingPolicy::Replace:
                replaced.insert(assetPath);
                return true;
            case ExistingPolicy::Update:
                return true;
            default:
                errors.push_back(label + ": asset '" + assetPath + "' already exists (set onExists to skip or replace)");
                return false;
            }
        }

        void checkTextureReference(const std::string& texture, const std::string& label, const std::set<std::string>& jobTextures, std::vector<std::string>& errors)
        {
            if (!jobTextures.contains(texture) && !isTexture2DAsset(texture) && !isTexture3DAsset(texture))
                errors.push_back(label + ": '" + texture + "' is neither a texture asset nor a texture created by this spec");
        }

        std::string joinNames(const std::vector<std::string>& names)
        {
            std::string result;
            for (const std::string& name : names)
                result += (result.empty() ? "" : ", ") + name;
            return result;
        }

        // Checks an instance's overrides against the parent's parameters, whether the parent is created by this spec or already exists.
        void checkInstanceParameters(const InstanceSpec& instance, const std::string& label, const MaterialSpec* createdParent, std::vector<std::string>& errors)
        {
            MaterialTemplate* existingParent = createdParent ? nullptr : loadMaterialTemplate(instance.parent);

            std::vector<std::string> available;
            if (createdParent)
            {
                for (const ParameterSpec& parameter : createdParent->parameters)
                    available.push_back(parameter.name);
            }
            else
            {
                for (const MaterialParameter& parameter : existingParent->getParameters())
                    available.push_back(std::string(parameter.name.toStringView()));
            }

            for (const ParameterSpec& parameter : instance.parameters)
            {
                const std::string parameterLabel = label + " parameter '" + parameter.name + "'";
                bool found = false;
                bool typeMatches = false;
                if (createdParent)
                {
                    for (const ParameterSpec& candidate : createdParent->parameters)
                    {
                        if (candidate.name == parameter.name)
                        {
                            found = true;
                            typeMatches = candidate.kind == parameter.kind;
                        }
                    }
                }
                else
                {
                    const uint32_t index = existingParent->getParameterIndex(HString(std::string_view(parameter.name)));
                    found = index < existingParent->getParameterCount();
                    typeMatches = found && existingParent->getParameters()[index].value.getType() == toMaterialParameterType(parameter.kind);
                }

                if (!found)
                    errors.push_back(parameterLabel + ": the parent has no such parameter (it has: " + joinNames(available) + ")");
                else if (!typeMatches)
                    errors.push_back(parameterLabel + ": the type does not match the parent's parameter");
            }
        }

        bool precheck(const JobSpec& job, std::set<std::string>& replaced,
                      std::unordered_map<std::string, StaticMesh*>& preparedMeshes,
                      std::vector<std::string>& errors)
        {
            const size_t errorCountBefore = errors.size();
            std::set<std::string> jobTextures;
            std::set<std::string> writtenMaterials;
            std::set<std::string> writtenInstances;
            std::set<std::string> jobMeshes;
            std::set<std::string> jobFonts;
            std::set<std::string> jobConvexHulls;
            std::set<std::string> jobCompounds;

            for (const TextureSpec& texture : job.textures)
            {
                const std::string label = "texture '" + texture.asset + "'";
                if (texture.onExists == ExistingPolicy::Update && assetManager().getAsset(texture.asset) &&
                    (!isTexture2DAsset(texture.asset) || texture.source.extension() == ".dds"))
                    errors.push_back(label + ": onExists update requires an existing Texture2D and a 2D source");
                std::error_code ec;
                if (!std::filesystem::is_regular_file(texture.source, ec))
                    errors.push_back(label + ": source file '" + texture.source.string() + "' does not exist");
                needsWrite(texture.asset, texture.onExists, label, replaced, errors);
                jobTextures.insert(texture.asset);
            }

            for (const MaterialSpec& material : job.materials)
            {
                const std::string label = "material '" + material.asset + "'";
                if (material.onExists == ExistingPolicy::Update && assetManager().getAsset(material.asset) && !isMaterialTemplateAsset(material.asset))
                    errors.push_back(label + ": onExists update requires an existing MaterialTemplate");
                if (needsWrite(material.asset, material.onExists, label, replaced, errors))
                    writtenMaterials.insert(material.asset);
                for (const ParameterSpec& parameter : material.parameters)
                {
                    if (parameter.kind == ParameterKind::Texture2D || parameter.kind == ParameterKind::Texture3D)
                        checkTextureReference(parameter.texture, label + " parameter '" + parameter.name + "'", jobTextures, errors);
                }
                for (const PrivateTextureSpec& privateTexture : material.privateTextures)
                    checkTextureReference(privateTexture.texture, label + " private texture '" + privateTexture.name + "'", jobTextures, errors);
            }

            for (const InstanceSpec& instance : job.instances)
            {
                const std::string label = "instance '" + instance.asset + "'";
                if (instance.onExists == ExistingPolicy::Update && assetManager().getAsset(instance.asset) && !isMaterialInstanceAsset(instance.asset))
                    errors.push_back(label + ": onExists update requires an existing MaterialInstance");
                if (instance.onExists == ExistingPolicy::Update && isMaterialInstanceAsset(instance.asset))
                {
                    MaterialInstance* existing = loadMaterialInstance(instance.asset);
                    MaterialTemplate* parent = loadMaterialTemplate(instance.parent);
                    if (!existing || !parent || existing->getTemplate() != parent)
                        errors.push_back(label + ": existing instance has a different parent than '" + instance.parent + "'");
                }
                if (needsWrite(instance.asset, instance.onExists, label, replaced, errors))
                    writtenInstances.insert(instance.asset);

                const MaterialSpec* createdParent = nullptr;
                for (const MaterialSpec& material : job.materials)
                {
                    if (material.asset == instance.parent && writtenMaterials.contains(material.asset))
                        createdParent = &material;
                }
                if (!createdParent && !isMaterialTemplateAsset(instance.parent))
                {
                    errors.push_back(label + ": parent '" + instance.parent + "' is neither a MaterialTemplate asset nor a material created by this spec");
                    continue;
                }

                checkInstanceParameters(instance, label, createdParent, errors);
                for (const ParameterSpec& parameter : instance.parameters)
                {
                    if (parameter.kind == ParameterKind::Texture2D || parameter.kind == ParameterKind::Texture3D)
                        checkTextureReference(parameter.texture, label + " parameter '" + parameter.name + "'", jobTextures, errors);
                }
            }

            for (const MeshSpec& mesh : job.meshes)
            {
                jobMeshes.insert(mesh.asset);
                const std::string label = "mesh '" + mesh.asset + "'";
                if (!needsWrite(mesh.asset, mesh.onExists, label, replaced, errors))
                    continue;
                std::error_code ec;
                if (!std::filesystem::is_regular_file(mesh.source, ec))
                {
                    errors.push_back(label + ": source file does not exist");
                    continue;
                }
                std::string error;
                StaticMesh* imported = importMesh(mesh, error);
                if (!imported)
                    errors.push_back(label + ": " + error);
                else
                    preparedMeshes.emplace(mesh.asset, std::move(imported));
            }

            for (const FontSpec& font : job.fonts)
            {
                jobFonts.insert(font.asset);
                const std::string label = "font '" + font.asset + "'";
                needsWrite(font.asset, font.onExists, label, replaced, errors);
                std::error_code ec;
                if (!std::filesystem::is_regular_file(font.source, ec))
                    errors.push_back(label + ": source file '" + font.source.string() + "' does not exist");
            }

            for (const ConvexHullSpec& hull : job.convexHulls)
            {
                jobConvexHulls.insert(hull.asset);
                needsWrite(hull.asset, hull.onExists, "convexHull '" + hull.asset + "'", replaced, errors);
            }

            for (const CompoundCollisionSpec& compound : job.compoundCollisions)
            {
                jobCompounds.insert(compound.asset);
                const std::string label = "compoundCollision '" + compound.asset + "'";
                needsWrite(compound.asset, compound.onExists, label, replaced, errors);
                for (size_t i = 0; i < compound.convexHulls.size(); ++i)
                {
                    const std::string& hullPath = compound.convexHulls[i].convexHull;
                    if (!jobConvexHulls.contains(hullPath) && !isConvexHullAsset(hullPath))
                        errors.push_back(label + " convexHulls[" + std::to_string(i) + "]: '" + hullPath +
                                         "' is neither a ConvexHull asset nor created by this spec");
                }
            }

            for (const SceneSpec& scene : job.scenes)
            {
                const std::string label = "scene '" + scene.asset + "'";
                needsWrite(scene.asset, scene.onExists, label, replaced, errors);

                const size_t entityCount = scene.entities.size();
                for (size_t i = 0; i < entityCount; ++i)
                {
                    const SceneEntitySpec& entity = scene.entities[i];
                    const std::string entityLabel = label + " entity[" + std::to_string(i) + "] ('" + entity.name + "')";

                    if (entity.parent)
                    {
                        if (*entity.parent >= entityCount)
                        {
                            errors.push_back(entityLabel + ": parent index " + std::to_string(*entity.parent) + " is out of range");
                        }
                        else
                        {
                            std::optional<size_t> cursor = i;
                            size_t steps = 0;
                            while (cursor && steps <= entityCount)
                            {
                                cursor = scene.entities[*cursor].parent;
                                if (cursor && *cursor >= entityCount)
                                    break;
                                if (cursor && *cursor == i)
                                {
                                    errors.push_back(entityLabel + ": parent hierarchy contains a cycle");
                                    break;
                                }
                                ++steps;
                            }
                        }
                    }

                    if (!entity.mesh.empty())
                    {
                        const bool inJob = jobMeshes.contains(entity.mesh);
                        if (!inJob && !isStaticMeshAsset(entity.mesh))
                            errors.push_back(entityLabel + ": mesh '" + entity.mesh + "' is neither a StaticMesh asset nor a mesh created by this spec");
                    }

                    for (size_t slot = 0; slot < entity.overrideMaterials.size(); ++slot)
                    {
                        if (!entity.overrideMaterials[slot].has_value())
                            continue;
                        const std::string& matPath = *entity.overrideMaterials[slot];
                        const bool inJob = writtenMaterials.contains(matPath) || writtenInstances.contains(matPath);
                        if (!inJob && !isMaterialTemplateAsset(matPath) && !isMaterialInstanceAsset(matPath))
                        {
                            errors.push_back(entityLabel + " overrideMaterials[" + std::to_string(slot) + "]: '" + matPath +
                                             "' is neither a Material asset nor created by this spec");
                        }
                    }

                    if (entity.textRenderer)
                    {
                        const TextRendererSpec& tr = *entity.textRenderer;
                        if (!jobFonts.contains(tr.font) && !isFontAsset(tr.font))
                            errors.push_back(entityLabel + " textRenderer.font: '" + tr.font + "' is neither a Font asset nor created by this spec");
                        if (!tr.material.empty())
                        {
                            const bool inJob = writtenMaterials.contains(tr.material) || writtenInstances.contains(tr.material);
                            if (!inJob && !isMaterialTemplateAsset(tr.material) && !isMaterialInstanceAsset(tr.material))
                                errors.push_back(entityLabel + " textRenderer.material: '" + tr.material + "' is neither a Material asset nor created by this spec");
                        }
                    }

                    for (size_t c = 0; c < entity.colliders.size(); ++c)
                    {
                        const ColliderSpec& col = entity.colliders[c];
                        if (col.kind == ColliderKind::Mesh && !col.mesh.empty())
                        {
                            const bool inJob = jobMeshes.contains(col.mesh);
                            if (!inJob && !isStaticMeshAsset(col.mesh))
                                errors.push_back(entityLabel + " colliders[" + std::to_string(c) + "]: mesh '" + col.mesh +
                                                 "' is neither a StaticMesh asset nor a mesh created by this spec");
                        }
                        else if (col.kind == ColliderKind::ConvexHull && !col.convexHull.empty())
                        {
                            const bool inJob = jobConvexHulls.contains(col.convexHull);
                            if (!inJob && !isConvexHullAsset(col.convexHull))
                                errors.push_back(entityLabel + " colliders[" + std::to_string(c) + "]: convexHull '" + col.convexHull +
                                                 "' is neither a ConvexHull asset nor created by this spec");
                        }
                        else if (col.kind == ColliderKind::Compound && !col.compoundCollision.empty())
                        {
                            const bool inJob = jobCompounds.contains(col.compoundCollision);
                            if (!inJob && !isCompoundCollisionAsset(col.compoundCollision))
                                errors.push_back(entityLabel + " colliders[" + std::to_string(c) + "]: compoundCollision '" + col.compoundCollision +
                                                 "' is neither a CompoundCollision asset nor created by this spec");
                        }
                    }
                }
            }

            for (const std::string& path : replaced)
            {
                Asset* asset = assetManager().getAsset(path);
                for (Asset* referencing : assetManager().findAssetsReferencing(asset->getRootGuid()))
                {
                    if (!replaced.contains(referencing->getPath()))
                        errors.push_back("asset '" + path + "' cannot be replaced: it is referenced by '" + referencing->getPath() + "'");
                }
            }

            return errors.size() == errorCountBefore;
        }

        bool deleteExisting(const std::string& path, const std::string& label)
        {
            Asset* asset = assetManager().getAsset(path);
            if (!asset)
                return true;
            if (assetManager().tryDeleteAsset(asset))
                return true;
            std::cerr << label << ": cannot delete the existing asset '" << path << "'\n";
            return false;
        }

        bool writeAsset(const std::string& path, Object* root, const std::string& label)
        {
            std::error_code ec;
            std::filesystem::create_directories(assetManager().convertAssetPathToPhysicalPath(path).parent_path(), ec);
            if (ec)
            {
                std::cerr << label << ": cannot create the directory for '" << path << "': " << ec.message() << '\n';
                return false;
            }

            Asset* asset = assetManager().createAsset(path, root);
            if (!asset)
            {
                std::cerr << label << ": AssetManager refused to create '" << path << "'\n";
                return false;
            }
            if (!asset->save())
            {
                std::cerr << label << ": failed to save '" << path << "'\n";
                return false;
            }
            return true;
        }
    }

    int runJob(const JobSpec& job, bool validateOnly)
    {
        NoGCGuard guard(GarbageCollector::get());
        std::set<std::string> replaced;
        std::unordered_map<std::string, StaticMesh*> preparedMeshes;
        std::vector<std::string> errors;
        if (!precheck(job, replaced, preparedMeshes, errors))
        {
            for (const std::string& error : errors)
                std::cerr << error << '\n';
            return 2;
        }
        if (validateOnly)
        {
            std::cout << "validation passed: " << job.textures.size() << " texture(s), " << job.materials.size()
                      << " material(s), " << job.instances.size() << " instance(s), "
                      << job.meshes.size() << " mesh(es), " << job.fonts.size() << " font(s), "
                      << job.convexHulls.size() << " convexHull(s), "
                      << job.compoundCollisions.size() << " compoundCollision(s), " << job.scenes.size() << " scene(s)\n";
            return 0;
        }

        for (const SceneSpec& scene : job.scenes)
        {
            if (replaced.contains(scene.asset) && !deleteExisting(scene.asset, "scene '" + scene.asset + "'"))
                return 1;
        }
        for (const FontSpec& font : job.fonts)
        {
            if (replaced.contains(font.asset) && !deleteExisting(font.asset, "font '" + font.asset + "'"))
                return 1;
        }
        for (const CompoundCollisionSpec& compound : job.compoundCollisions)
        {
            if (replaced.contains(compound.asset) && !deleteExisting(compound.asset, "compoundCollision '" + compound.asset + "'"))
                return 1;
        }
        for (const ConvexHullSpec& hull : job.convexHulls)
        {
            if (replaced.contains(hull.asset) && !deleteExisting(hull.asset, "convexHull '" + hull.asset + "'"))
                return 1;
        }

        for (const InstanceSpec& instance : job.instances)
        {
            if (replaced.contains(instance.asset) && !deleteExisting(instance.asset, "instance '" + instance.asset + "'"))
                return 1;
        }
        for (const MaterialSpec& material : job.materials)
        {
            if (replaced.contains(material.asset) && !deleteExisting(material.asset, "material '" + material.asset + "'"))
                return 1;
        }
        for (const TextureSpec& texture : job.textures)
        {
            if (replaced.contains(texture.asset) && !deleteExisting(texture.asset, "texture '" + texture.asset + "'"))
                return 1;
        }

        for (const TextureSpec& spec : job.textures)
        {
            const std::string label = "texture '" + spec.asset + "'";
            if (Asset* existing = assetManager().getAsset(spec.asset))
            {
                if (spec.onExists == ExistingPolicy::Update)
                {
                    Texture2D* texture = loadTexture2D(spec.asset);
                    std::string error;
                    if (!texture || !importTexture(spec, error, texture))
                    {
                        std::cerr << label << ": " << (error.empty() ? "cannot load Texture2D" : error) << '\n';
                        return 1;
                    }
                    if (!existing->save())
                    {
                        std::cerr << label << ": failed to save '" << spec.asset << "'\n";
                        return 1;
                    }
                    std::cout << label << ": updated in place\n";
                    continue;
                }
                std::cout << label << ": skipped, already exists\n";
                continue;
            }

            std::string error;
            Texture* texture;
            if (spec.source.extension() == ".dds")
                texture = importTexture3D(spec, error);
            else
                texture = importTexture(spec, error);
            if (!texture)
            {
                std::cerr << label << ": " << error << '\n';
                return 1;
            }
            if (!writeAsset(spec.asset, texture, label))
                return 1;
            const Texture::Description& description = texture->getDescription();
            std::cout << label << ": created " << description.width << "x" << description.height << "x" << description.depth << '\n';
        }

        for (const MaterialSpec& spec : job.materials)
        {
            const std::string label = "material '" + spec.asset + "'";
            if (Asset* existing = assetManager().getAsset(spec.asset))
            {
                if (spec.onExists == ExistingPolicy::Update)
                {
                    MaterialTemplate* materialTemplate = loadMaterialTemplate(spec.asset);
                    std::string error;
                    if (!materialTemplate || !updateMaterialTemplate(*materialTemplate, spec, error))
                    {
                        std::cerr << label << ": " << (error.empty() ? "cannot load MaterialTemplate" : error) << '\n';
                        return 1;
                    }
                    if (!existing->save())
                    {
                        std::cerr << label << ": failed to save '" << spec.asset << "'\n";
                        return 1;
                    }
                    std::cout << label << ": updated in place with " << spec.parameters.size() << " parameter(s)\n";
                    continue;
                }
                std::cout << label << ": skipped, already exists\n";
                continue;
            }

            std::string error;
            MaterialTemplate* materialTemplate = buildMaterialTemplate(spec, error);
            if (!materialTemplate)
            {
                std::cerr << label << ": " << error << '\n';
                return 1;
            }
            if (!writeAsset(spec.asset, materialTemplate, label))
                return 1;
            std::cout << label << ": created with " << spec.parameters.size() << " parameter(s), "
                      << spec.privateTextures.size() << " private texture(s)\n";
        }

        for (const InstanceSpec& spec : job.instances)
        {
            const std::string label = "instance '" + spec.asset + "'";
            if (Asset* existing = assetManager().getAsset(spec.asset))
            {
                if (spec.onExists == ExistingPolicy::Update)
                {
                    MaterialInstance* instance = loadMaterialInstance(spec.asset);
                    std::string error;
                    if (!instance || !updateMaterialInstance(*instance, spec, error))
                    {
                        std::cerr << label << ": " << (error.empty() ? "cannot load MaterialInstance" : error) << '\n';
                        return 1;
                    }
                    if (!existing->save())
                    {
                        std::cerr << label << ": failed to save '" << spec.asset << "'\n";
                        return 1;
                    }
                    std::cout << label << ": updated in place with " << spec.parameters.size() << " override(s)\n";
                    continue;
                }
                std::cout << label << ": skipped, already exists\n";
                continue;
            }

            std::string error;
            MaterialInstance* instance = buildMaterialInstance(spec, error);
            if (!instance)
            {
                std::cerr << label << ": " << error << '\n';
                return 1;
            }
            if (!writeAsset(spec.asset, instance, label))
                return 1;
            std::cout << label << ": created with " << spec.parameters.size() << " override(s) of '" << spec.parent << "'\n";
        }
        for (const MeshSpec& spec : job.meshes)
        {
            const std::string label = "mesh '" + spec.asset + "'";
            if (assetManager().getAsset(spec.asset))
            {
                std::cout << label << ": skipped, already exists\n";
                continue;
            }
            auto prepared = preparedMeshes.find(spec.asset);
            if (prepared == preparedMeshes.end())
            {
                std::cerr << label << ": prechecked mesh is unavailable\n";
                return 1;
            }
            if (!writeAsset(spec.asset, prepared->second, label))
                return 1;
            std::cout << label << ": created\n";
        }
        std::unordered_map<std::string, Font*> preparedFonts;
        for (const FontSpec& spec : job.fonts)
        {
            const std::string label = "font '" + spec.asset + "'";
            if (assetManager().getAsset(spec.asset))
            {
                std::cout << label << ": skipped, already exists\n";
                continue;
            }
            std::string error;
            Font* font = buildFont(spec, error);
            if (!font)
            {
                std::cerr << label << ": " << error << '\n';
                return 1;
            }
            if (!writeAsset(spec.asset, font, label))
                return 1;
            preparedFonts.emplace(spec.asset, font);
            std::cout << label << ": created (" << font->getGlyphs().size() << " glyph(s))\n";
        }

        std::unordered_map<std::string, ConvexHull*> preparedConvexHulls;
        for (const ConvexHullSpec& spec : job.convexHulls)
        {
            const std::string label = "convexHull '" + spec.asset + "'";
            if (assetManager().getAsset(spec.asset))
            {
                std::cout << label << ": skipped, already exists\n";
                continue;
            }
            ConvexHull* hull = buildConvexHull(spec);
            if (!writeAsset(spec.asset, hull, label))
                return 1;
            preparedConvexHulls.emplace(spec.asset, hull);
            std::cout << label << ": created (" << spec.points.size() << " points)\n";
        }

        std::unordered_map<std::string, CompoundCollision*> preparedCompoundCollisions;
        for (const CompoundCollisionSpec& spec : job.compoundCollisions)
        {
            const std::string label = "compoundCollision '" + spec.asset + "'";
            if (assetManager().getAsset(spec.asset))
            {
                std::cout << label << ": skipped, already exists\n";
                continue;
            }
            std::string error;
            CompoundCollision* compound = buildCompoundCollision(spec, preparedConvexHulls, error);
            if (!compound)
            {
                std::cerr << label << ": " << error << '\n';
                return 1;
            }
            if (!writeAsset(spec.asset, compound, label))
                return 1;
            preparedCompoundCollisions.emplace(spec.asset, compound);
            std::cout << label << ": created\n";
        }

        for (const SceneSpec& spec : job.scenes)
        {
            const std::string label = "scene '" + spec.asset + "'";
            if (assetManager().getAsset(spec.asset))
            {
                std::cout << label << ": skipped, already exists\n";
                continue;
            }
            std::string error;
            Scene* scene = buildScene(spec, preparedMeshes, preparedFonts, preparedConvexHulls, preparedCompoundCollisions, error);
            if (!scene)
            {
                std::cerr << label << ": " << error << '\n';
                return 1;
            }
            if (!writeAsset(spec.asset, scene, label))
                return 1;
            std::cout << label << ": created with " << spec.entities.size() << " entit(y/ies)\n";
        }
        return 0;
    }
}
