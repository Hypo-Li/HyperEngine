#pragma once

#include "../Context.h"

#include <memory>
#include <string>

namespace hyp::py
{
    struct PythonExecutionResult
    {
        bool executed = false;
        bool succeeded = false;
        std::string standardOutput;
        std::string standardError;
        std::string error;
    };

    class PythonHost
    {
    public:
        explicit PythonHost(Context context = {});

        ~PythonHost();

        PythonHost(const PythonHost&) = delete;
        PythonHost& operator=(const PythonHost&) = delete;

        bool run(const std::string& source);

        PythonExecutionResult execute(const std::string& source);

        void reset();

    private:
        struct Impl;

        bool ensureInitialized();

    private:
        Context mContext;
        std::unique_ptr<Impl> mImpl;
    };
}
