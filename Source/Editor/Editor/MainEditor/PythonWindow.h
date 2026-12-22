#pragma once

#if HYP_WITH_PYTHON

#include "../EditorWindow.h"

#include <PythonBinding/Host/PythonHost.h>

#include <string>

namespace hyp
{
    class Engine;
}

namespace hyp::ed
{
    class PythonWindow : public EditorWindow
    {
    public:
        PythonWindow(Engine& engine, py::PythonHost& host);

        void onDraw() override;

    private:
        Engine& mEngine;
        py::PythonHost& mHost;
        std::string mCode;
        std::string mStatus;
    };
}

#endif
