#pragma once

#include <cstdint>
#include <string>

namespace hyp
{
    enum class DotNetErrorCode
    {
        None,
        Host_Fxr_Path_Resolution_Failed,
        Host_Fxr_Load_Failed,
        Host_Fxr_Symbol_Missing,
        Runtime_Config_Not_Found,
        Runtime_Initialization_Failed,
        Runtime_Delegate_Load_Failed,
        Runtime_Not_Initialized,
        Assembly_Not_Found,
        Managed_Function_Load_Failed,
    };

    struct DotNetError
    {
        DotNetErrorCode code = DotNetErrorCode::None;
        int32_t nativeCode = 0;
        std::string message;

        explicit operator bool() const noexcept
        {
            return code != DotNetErrorCode::None;
        }

        void clear()
        {
            code = DotNetErrorCode::None;
            nativeCode = 0;
            message.clear();
        }
    };
}
