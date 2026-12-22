#include <pybind11/embed.h>

#include "PythonHost.h"
#include "../PythonBinding.h"

#include <Core/Common/LogSystem.h>

#include <optional>

using namespace pybind11::literals;

namespace hyp::py
{
    struct PythonHost::Impl
    {
        bool initialized = false;
        std::optional<pybind11::module_> module;
        std::optional<pybind11::dict> scope;
        std::shared_ptr<Context> context;
        std::string standardOutput;
        std::string standardError;
        PythonExecutionResult* result = nullptr;

        static void emit(bool isError, const std::string& line)
        {
            if (line.empty())
                return;
            if (isError)
                LOG_ERROR("{}", line);
            else
                LOG_INFO("{}", line);
        }

        void append(bool isError, const std::string& text)
        {
            if (result)
                (isError ? result->standardError : result->standardOutput) += text;
            std::string& buffer = isError ? standardError : standardOutput;
            buffer += text;
            for (size_t newline = buffer.find('\n'); newline != std::string::npos; newline = buffer.find('\n'))
            {
                emit(isError, buffer.substr(0, newline));
                buffer.erase(0, newline + 1);
            }
        }

        void flush()
        {
            emit(false, standardOutput);
            emit(true, standardError);
            standardOutput.clear();
            standardError.clear();
        }

        void redirectStandardStreams()
        {
            pybind11::dict scope;
            pybind11::exec(R"(
class _HypLogWriter:
    def __init__(self, write):
        self._write = write

    def write(self, text):
        self._write(text)
        return len(text)

    def flush(self):
        pass
)", scope);

            pybind11::object writerType = scope["_HypLogWriter"];
            pybind11::module_ sys = pybind11::module_::import("sys");
            sys.attr("stdout") = writerType(pybind11::cpp_function([this](const std::string& text) { append(false, text); }));
            sys.attr("stderr") = writerType(pybind11::cpp_function([this](const std::string& text) { append(true, text); }));
        }
    };

    PythonHost::PythonHost(Context context)
        : mContext(std::move(context)), mImpl(std::make_unique<Impl>())
    {
    }

    PythonHost::~PythonHost()
    {
        if (mImpl->initialized)
        {
            if (mImpl->context)
                *mImpl->context = {};
            mImpl->scope.reset();
            mImpl->context.reset();
            mImpl->module.reset();
            Py_Finalize();
        }
    }

    bool PythonHost::ensureInitialized()
    {
        if (mImpl->initialized)
            return true;

        PyConfig config;
        PyConfig_InitPythonConfig(&config);
        PyStatus status = PyConfig_SetBytesString(&config, &config.home, HYP_PYTHON_HOME);
        if (!PyStatus_Exception(status))
            status = Py_InitializeFromConfig(&config);
        PyConfig_Clear(&config);
        if (PyStatus_Exception(status))
        {
            LOG_ERROR("Failed to initialize Python from '{}': {}", HYP_PYTHON_HOME,
                status.err_msg ? status.err_msg : "unknown error");
            return false;
        }

        try
        {
            mImpl->module = pybind11::module_::import("HyperEngine");
            mImpl->context = mImpl->module->attr("context").cast<std::shared_ptr<Context>>();
            mImpl->redirectStandardStreams();
            *mImpl->context = std::move(mContext);
        }
        catch (const pybind11::error_already_set& error)
        {
            LOG_ERROR("Failed to set up Python: {}", error.what());
            if (mImpl->context)
                *mImpl->context = {};
            mImpl->context.reset();
            mImpl->module.reset();
            Py_Finalize();
            return false;
        }

        mImpl->initialized = true;
        return true;
    }

    bool PythonHost::run(const std::string& source)
    {
        return execute(source).succeeded;
    }

    PythonExecutionResult PythonHost::execute(const std::string& source)
    {
        PythonExecutionResult result;
        if (!ensureInitialized())
        {
            result.error = "Python initialization failed; see the editor log.";
            return result;
        }

        result.succeeded = true;
        mImpl->result = &result;
        struct ResetResult
        {
            Impl& impl;
            ~ResetResult() { impl.result = nullptr; }
        } resetResult{*mImpl};
        try
        {
            if (!mImpl->scope)
                mImpl->scope.emplace(pybind11::dict("hyp"_a = *mImpl->module));
            result.executed = true;
            pybind11::exec(source, *mImpl->scope);
        }
        catch (const pybind11::error_already_set& error)
        {
            result.succeeded = false;
            result.error = error.what();
        }
        catch (const std::exception& error)
        {
            result.succeeded = false;
            result.error = error.what();
        }

        mImpl->flush();
        if (!result.succeeded)
            LOG_ERROR("{}", result.error);
        return result;
    }

    void PythonHost::reset()
    {
        mImpl->scope.reset();
    }
}
