#include "PyEngineRefs.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Engine/Context.h>
#include <Engine/Mesh/StaticMesh.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <system_error>
#include <vector>

namespace hyp::py
{

    namespace
    {
        void requireIndex(int64_t index, uint32_t count, const char* what)
        {
            if (index < 0 || static_cast<uint64_t>(index) >= count)
                throw pybind11::index_error(std::string(what) + " " + std::to_string(index) + " is out of range.");
        }

        AssetManager& assetManager()
        {
            return hyp::Context::get().getAssetManager();
        }

        bool saveAsset(Asset& asset)
        {
            std::error_code error;
            std::filesystem::create_directories(asset.getPhysicalPath().parent_path(), error);
            return !error && asset.save();
        }

        struct AssetRef
        {
            Guid guid;

            Asset* resolve() const
            {
                return assetManager().getAsset(guid);
            }

            Asset& get() const
            {
                Asset* asset = resolve();
                if (!asset)
                    throw StaleHandleError("The asset no longer exists.");
                return *asset;
            }
        };

        std::optional<AssetRef> makeAssetRef(Asset* asset)
        {
            return asset ? std::optional<AssetRef>(AssetRef{asset->getRootGuid()}) : std::nullopt;
        }

        std::string validateDirectory(std::string directory)
        {
            while (!directory.empty() && directory.back() == '/')
                directory.pop_back();
            if (directory != "Engine" && directory != "Project" &&
                !directory.starts_with("Engine/") && !directory.starts_with("Project/"))
                throw pybind11::value_error("Directory must be under Engine or Project.");
            if (directory.find('\\') != std::string::npos)
                throw pybind11::value_error("Virtual paths must use forward slashes.");

            size_t start = 0;
            while (start < directory.size())
            {
                size_t end = directory.find('/', start);
                std::string_view part(directory.data() + start,
                    (end == std::string::npos ? directory.size() : end) - start);
                if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ' ||
                    part.find_first_of(":*?\"<>|") != std::string_view::npos ||
                    std::any_of(part.begin(), part.end(), [](unsigned char c) { return c < 32; }))
                    throw pybind11::value_error("Invalid virtual directory path.");
                if (end == std::string::npos)
                    break;
                start = end + 1;
            }
            return directory;
        }

        std::filesystem::path requireDirectory(const std::string& directory)
        {
            std::filesystem::path physical = assetManager().convertAssetDirectoryToPhysicalPath(directory);
            std::error_code error;
            bool exists = std::filesystem::is_directory(physical, error);
            if (error && error != std::errc::no_such_file_or_directory)
                throw std::filesystem::filesystem_error("Cannot inspect asset directory", physical, error);
            if (!exists)
            {
                PyErr_SetString(PyExc_FileNotFoundError, ("Asset directory not found: " + directory).c_str());
                throw pybind11::error_already_set();
            }
            return physical;
        }

        bool isInDirectory(const std::string& path, const std::string& directory, bool recursive)
        {
            const std::string prefix = directory + '/';
            if (!path.starts_with(prefix))
                return false;
            return recursive || path.find('/', prefix.size()) == std::string::npos;
        }

        std::optional<std::string> rootClassName(const Asset& asset)
        {
            if (const Class* clazz = asset.getRootClass())
                return std::string(clazz->getName().toStringView());
            auto exports = asset.getExportEntries();
            if (!exports.empty())
                return std::string(exports.front().className.toStringView());
            return std::nullopt;
        }

        std::string pathToUtf8(const std::filesystem::path& path)
        {
            std::u8string utf8 = path.u8string();
            return std::string(utf8.begin(), utf8.end());
        }
    }

    void bindAssets(pybind11::module_& m)
    {
        bindObjectClass<Material>(m, "Material");
        bindMaterials(m);
        auto mesh = bindObjectClass<Mesh>(m, "Mesh");
        auto staticMesh = bindObjectClass<StaticMesh, MeshRef>(m, "StaticMesh");

        staticMesh.def_property("virtual_geometry",
            [](const StaticMeshRef& self) { return self.get().isVirtualGeometry(); },
            [](const StaticMeshRef& self, bool enabled) { self.get().setVirtualGeometry(enabled); });
        staticMesh.def("set_material_slot", [](const StaticMeshRef& self, int64_t index, const MaterialRef& material)
        {
            StaticMesh& target = self.get();
            requireIndex(index, target.getMaterialCount(), "Material index");
            target.setMaterialSlot(static_cast<uint32_t>(index), &material.get());
        }, pybind11::arg("index"), pybind11::arg("material"));

        mesh
            .def_property_readonly("lod_count", [](const MeshRef& self) { return self.get().getLODCount(); })
            .def_property_readonly("material_count", [](const MeshRef& self) { return self.get().getMaterialCount(); })
            .def_property_readonly("bounds", [](const MeshRef& self) { return self.get().getOrUpdateBounds(); })
            .def("get_material", [](const MeshRef& self, int64_t index) -> pybind11::object
            {
                Mesh& target = self.get();
                requireIndex(index, target.getMaterialCount(), "Material index");
                return wrapObject(target.getMaterial(static_cast<uint32_t>(index)));
            }, pybind11::arg("index"))
            .def("get_section_count", [](const MeshRef& self, int64_t lodLevel)
            {
                Mesh& target = self.get();
                requireIndex(lodLevel, target.getLODCount(), "LOD level");
                return target.getLOD(static_cast<uint32_t>(lodLevel)).sections.size();
            }, pybind11::arg("lod_level"));

        pybind11::class_<AssetRef>(m, "Asset")
            .def_property_readonly("guid", [](const AssetRef& self) { return self.guid; })
            .def_property_readonly("is_valid", [](const AssetRef& self) { return self.resolve() != nullptr; })
            .def_property_readonly("path", [](const AssetRef& self) { return self.get().getPath(); })
            .def_property_readonly("name", [](const AssetRef& self) { return self.get().getName(); })
            .def_property_readonly("class_name", [](const AssetRef& self) { return rootClassName(self.get()); })
            .def_property_readonly("is_loaded", [](const AssetRef& self) { return self.get().getState() == AssetState::Loaded; })
            .def_property_readonly("is_dirty", [](const AssetRef& self) { return self.get().isDirty(); })
            .def("set_dirty", [](const AssetRef& self, bool dirty) { self.get().setDirty(dirty); })
            .def("save", [](const AssetRef& self) {
                return saveAsset(self.get());
            })
            .def("get_root_object", [](const AssetRef& self)
            {
                Object* root = self.get().getRootObject();
                return wrapObject(root);
            })
            .def("get_or_load_root_object", [](const AssetRef& self)
            {
                Asset& asset = self.get();
                if (!asset.getRootClass())
                    throw std::runtime_error("Cannot resolve the root type of asset '" + asset.getPath() + "'.");
                Object* root = asset.getOrLoadRootObject();
                if (!root)
                    throw std::runtime_error("Failed to load asset '" + asset.getPath() + "'.");
                return wrapObject(root);
            });

        pybind11::module_ assets = m.def_submodule("assets");
        assets.def("create_directory", [](const std::string& path, bool existOk)
        {
            const std::string directory = validateDirectory(path);
            AssetManager& manager = assetManager();
            const bool engineDirectory = directory == "Engine" || directory.starts_with("Engine/");
            if ((engineDirectory ? manager.getEngineAssetRoot() : manager.getProjectAssetRoot()).empty())
                throw std::runtime_error("Asset directory root is unavailable: " + directory);
            const std::filesystem::path physical = manager.convertAssetDirectoryToPhysicalPath(directory);
            if (physical.empty())
                throw std::runtime_error("Asset directory root is unavailable: " + directory);
            std::error_code error;
            const std::filesystem::file_status status = std::filesystem::status(physical, error);
            if (error && error != std::errc::no_such_file_or_directory)
                throw std::filesystem::filesystem_error("Cannot inspect asset directory", physical, error);
            if (std::filesystem::exists(status))
            {
                if (!std::filesystem::is_directory(status) || !existOk)
                {
                    PyErr_SetString(PyExc_FileExistsError, ("Path already exists: " + directory).c_str());
                    throw pybind11::error_already_set();
                }
                return directory;
            }
            for (std::filesystem::path parent = physical.parent_path(); !parent.empty(); )
            {
                const std::filesystem::file_status parentStatus = std::filesystem::status(parent, error);
                if (error && error != std::errc::no_such_file_or_directory)
                    throw std::filesystem::filesystem_error("Cannot inspect asset directory", parent, error);
                if (std::filesystem::exists(parentStatus))
                {
                    if (!std::filesystem::is_directory(parentStatus))
                    {
                        PyErr_SetString(PyExc_FileExistsError, ("A parent path is not a directory: " + directory).c_str());
                        throw pybind11::error_already_set();
                    }
                    break;
                }
                const std::filesystem::path next = parent.parent_path();
                if (next == parent)
                    break;
                parent = next;
            }
            if (!manager.createDirectory(directory))
                throw std::runtime_error("Failed to create asset directory: " + directory);
            return directory;
        }, pybind11::arg("path"), pybind11::arg("exist_ok") = true);
        assets.def("create", [](const std::string& path, pybind11::object rootClass, bool save) {
            size_t slash = path.find_last_of('/');
            if (slash == std::string::npos || slash + 1 == path.size())
                throw pybind11::value_error("Asset path must include a directory and name.");
            const std::string dir = path.substr(0, slash);
            if (validateDirectory(dir) != dir)
                throw pybind11::value_error("Invalid asset path.");
            std::string_view name(path.data() + slash + 1, path.size() - slash - 1);
            if (name == "." || name == ".." || name.back() == '.' || name.back() == ' ' ||
                name.find_first_of("\\:*?\"<>|") != std::string_view::npos ||
                std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32; }))
                throw pybind11::value_error("Invalid asset path.");
            auto& manager = assetManager();
            if (manager.getAsset(path) || std::filesystem::exists(manager.convertAssetPathToPhysicalPath(path)))
                throw pybind11::value_error("Asset path already exists.");
            Class* clazz = resolveClassArgument(rootClass);
            if (!clazz->isDerivedFrom(Object::staticClass()) || clazz->isAbstract())
                throw pybind11::value_error("Root class must be a concrete Object subclass.");
            Object* object = createObject(clazz, nullptr);
            if (!object) throw std::runtime_error("Failed to create asset root object.");
            Asset* asset = manager.createAsset(path, object);
            if (!asset) throw std::runtime_error("Failed to create asset.");
            asset->setDirty(true);
            if (save) {
                if (!saveAsset(*asset)) throw std::runtime_error("Asset was created but saving failed.");
            }
            return AssetRef{asset->getRootGuid()};
        }, pybind11::arg("path"), pybind11::arg("root_class"), pybind11::arg("save") = false);
        assets.def("get", [](const std::string& path)
        {
            size_t slash = path.find_last_of('/');
            if (slash == std::string::npos || slash + 1 == path.size())
                throw pybind11::value_error("Asset path must include a directory and name.");
            validateDirectory(path.substr(0, slash));
            std::string_view name(path.data() + slash + 1, path.size() - slash - 1);
            if (name == "." || name == ".." || name.find('\\') != std::string_view::npos)
                throw pybind11::value_error("Invalid asset path.");
            return makeAssetRef(assetManager().getAsset(path));
        }, pybind11::arg("path"));
        assets.def("get", [](Guid guid) { return makeAssetRef(assetManager().getAsset(guid)); }, pybind11::arg("guid"));

        assets.def("find", [](const std::string& keyword, std::optional<std::string> directory,
                              bool recursive, pybind11::object rootClass, bool includeDerived)
        {
            if (directory)
            {
                *directory = validateDirectory(*directory);
                requireDirectory(*directory);
            }
            Class* filter = rootClass.is_none() ? nullptr : resolveClassArgument(rootClass);
            std::vector<AssetRef> result;
            assetManager().forEachAsset([&](Asset* asset)
            {
                if (directory && !isInDirectory(asset->getPath(), *directory, recursive))
                    return;
                if (asset->getName().toStringView().find(keyword) == std::string_view::npos)
                    return;
                if (filter)
                {
                    Class* clazz = asset->getRootClass();
                    if (!clazz)
                        throw std::runtime_error("Cannot resolve the root type of asset '" + asset->getPath() + "'.");
                    if (includeDerived ? !clazz->isDerivedFrom(filter) : clazz != filter)
                        return;
                }
                result.push_back(AssetRef{asset->getRootGuid()});
            });
            return result;
        }, pybind11::arg("keyword") = "", pybind11::arg("directory") = pybind11::none(),
           pybind11::arg("recursive") = true, pybind11::arg("root_class") = pybind11::none(),
           pybind11::arg("include_derived") = true);

        assets.def("list_directory", [](const std::string& path)
        {
            const std::string directory = validateDirectory(path);
            const std::filesystem::path physical = requireDirectory(directory);
            std::vector<std::string> directories;
            std::error_code error;
            std::filesystem::directory_iterator iterator(physical, error), end;
            if (error)
                throw std::filesystem::filesystem_error("Cannot list asset directory", physical, error);
            for (; iterator != end; iterator.increment(error))
            {
                if (error)
                    throw std::filesystem::filesystem_error("Cannot list asset directory", physical, error);
                bool isDirectory = iterator->is_directory(error);
                if (error)
                    throw std::filesystem::filesystem_error("Cannot inspect asset directory entry", iterator->path(), error);
                if (isDirectory)
                    directories.push_back(directory + '/' + pathToUtf8(iterator->path().filename()));
            }
            if (error)
                throw std::filesystem::filesystem_error("Cannot list asset directory", physical, error);
            std::sort(directories.begin(), directories.end());

            std::vector<AssetRef> result;
            assetManager().forEachAsset([&](Asset* asset)
            {
                if (isInDirectory(asset->getPath(), directory, false))
                    result.push_back(AssetRef{asset->getRootGuid()});
            });
            pybind11::dict listing;
            listing["directories"] = pybind11::cast(directories);
            listing["assets"] = pybind11::cast(result);
            return listing;
        }, pybind11::arg("path"));
    }
}
