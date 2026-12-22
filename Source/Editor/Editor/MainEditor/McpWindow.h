#pragma once

#if HYP_WITH_PYTHON
#include "../EditorWindow.h"

#include <string>

namespace hyp::ed
{
    class McpServer;

    class McpWindow : public EditorWindow
    {
    public:
        explicit McpWindow(McpServer& server);

        void onDraw() override;

    private:
        McpServer& mMcpServer;
        bool mInitialized = false;
        std::string mAddress;
        int mPort = 8765;
    };
}
#endif
