#include "DotNetRuntime.h"

#include <Platform/DynamicLibrary.h>

#include <coreclr_delegates.h>
#include <hostfxr.h>
#include <nethost.h>

#include <utility>
#include <vector>

namespace hyp
{
    namespace
    {
        void setError(DotNetError* error, DotNetErrorCode code, int32_t nativeCode, std::string message)
        {
            if (!error)
                return;
            error->code = code;
            error->nativeCode = nativeCode;
            error->message = std::move(message);
        }

        bool resolveHostFxrPath(std::filesystem::path& path, DotNetError* error)
        {
            size_t size = 0;
            int32_t result = get_hostfxr_path(nullptr, &size, nullptr);
            if (size == 0)
            {
                setError(error, DotNetErrorCode::Host_Fxr_Path_Resolution_Failed, result,
                    "nethost could not determine the required hostfxr path size.");
                return false;
            }

            std::vector<char_t> buffer(size);
            result = get_hostfxr_path(buffer.data(), &size, nullptr);
            if (result != 0)
            {
                setError(error, DotNetErrorCode::Host_Fxr_Path_Resolution_Failed, result,
                    "nethost could not locate hostfxr. Install a compatible .NET runtime or SDK.");
                return false;
            }

            path = buffer.data();
            return true;
        }
    }

    struct DotNetRuntime::Impl
    {
        DynamicLibrary hostFxr;
        load_assembly_and_get_function_pointer_fn loadAssembly = nullptr;
    };

    DotNetRuntime::DotNetRuntime()
        : mImpl(std::make_unique<Impl>())
    {
    }

    DotNetRuntime::~DotNetRuntime() = default;

    DotNetRuntime::DotNetRuntime(DotNetRuntime&&) noexcept = default;

    DotNetRuntime& DotNetRuntime::operator=(DotNetRuntime&&) noexcept = default;

    bool DotNetRuntime::initialize(const std::filesystem::path& runtimeConfigPath, DotNetError* error)
    {
        if (error)
            error->clear();
        if (isInitialized())
            return true;

        const std::filesystem::path configPath = std::filesystem::absolute(runtimeConfigPath);
        if (!std::filesystem::is_regular_file(configPath))
        {
            setError(error, DotNetErrorCode::Runtime_Config_Not_Found, 0,
                "The .NET runtime configuration does not exist: " + configPath.string());
            return false;
        }

        std::filesystem::path hostFxrPath;
        if (!resolveHostFxrPath(hostFxrPath, error))
            return false;

        std::string loadError;
        if (!mImpl->hostFxr.load(hostFxrPath, &loadError))
        {
            setError(error, DotNetErrorCode::Host_Fxr_Load_Failed, 0,
                "Failed to load hostfxr from '" + hostFxrPath.string() + "': " + loadError);
            return false;
        }

        auto initialize = reinterpret_cast<hostfxr_initialize_for_runtime_config_fn>(
            mImpl->hostFxr.findSymbol("hostfxr_initialize_for_runtime_config"));
        auto getDelegate = reinterpret_cast<hostfxr_get_runtime_delegate_fn>(
            mImpl->hostFxr.findSymbol("hostfxr_get_runtime_delegate"));
        auto close = reinterpret_cast<hostfxr_close_fn>(mImpl->hostFxr.findSymbol("hostfxr_close"));
        if (!initialize || !getDelegate || !close)
        {
            setError(error, DotNetErrorCode::Host_Fxr_Symbol_Missing, 0,
                "The loaded hostfxr library is missing a required hosting function.");
            mImpl->hostFxr.unload();
            return false;
        }

        hostfxr_handle context = nullptr;
        const int32_t initializeResult = initialize(configPath.c_str(), nullptr, &context);
        if (initializeResult < 0 || !context)
        {
            setError(error, DotNetErrorCode::Runtime_Initialization_Failed, initializeResult,
                "hostfxr failed to initialize the runtime from '" + configPath.string() + "'.");
            if (context)
                close(context);
            mImpl->hostFxr.unload();
            return false;
        }

        void* delegate = nullptr;
        const int32_t delegateResult = getDelegate(
            context, hdt_load_assembly_and_get_function_pointer, &delegate);
        close(context);
        if (delegateResult < 0 || !delegate)
        {
            setError(error, DotNetErrorCode::Runtime_Delegate_Load_Failed, delegateResult,
                "hostfxr could not provide load_assembly_and_get_function_pointer.");
            mImpl->hostFxr.unload();
            return false;
        }

        mImpl->loadAssembly = reinterpret_cast<load_assembly_and_get_function_pointer_fn>(delegate);
        return true;
    }

    bool DotNetRuntime::isInitialized() const noexcept
    {
        return mImpl && mImpl->loadAssembly != nullptr;
    }

    DotNetAssembly DotNetRuntime::loadAssembly(const std::filesystem::path& assemblyPath,
        DotNetError* error) const
    {
        if (error)
            error->clear();
        if (!isInitialized())
        {
            setError(error, DotNetErrorCode::Runtime_Not_Initialized, 0,
                "Initialize DotNetRuntime before loading an assembly.");
            return {};
        }

        const std::filesystem::path absolutePath = std::filesystem::absolute(assemblyPath);
        if (!std::filesystem::is_regular_file(absolutePath))
        {
            setError(error, DotNetErrorCode::Assembly_Not_Found, 0,
                "The managed assembly does not exist: " + absolutePath.string());
            return {};
        }

        return DotNetAssembly(absolutePath, reinterpret_cast<void*>(mImpl->loadAssembly));
    }
}
