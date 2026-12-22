#pragma once
#include <Core/Common/Api.h>
#include <string>
#include <vector>
#include <functional>
#include <atomic>
#include <cstdint>

#include <glm/vec2.hpp>

namespace hyp
{
    enum class WindowingSystem
    {
        Unknown,
        Win32,
        Wayland,
        Xcb,
        Xlib,
    };

    class HYP_API Window
    {
    public:
        Window(int width, int height, const std::string& title);
        ~Window();

        // 仅在 Linux 上有意义,返回当前 GLFW 实际选中的 windowing system
        static WindowingSystem getWindowingSystem();

        static void pollEvents();

        static void waitEvents();

        void setFramebufferSize(glm::uvec2 size);

        glm::uvec2 getFramebufferSize() const;

        glm::dvec2 getCursorPosition() const;

        glm::dvec2 getScrollOffset() const;

        glm::vec2 getContentScale() const;

        void captureCursor() const;

        void releaseCursor() const;

        uint64_t getCursorModeRevision() const noexcept { return mCursorModeRevision; }

        bool shouldClose() const;

        void setResizeCallback(std::function<void(Window*, int, int)>&& callback);

        void setMouseButtonCallback(std::function<void(Window*, int, int, int)>&& callback);

        void setCursorPositionCallback(std::function<void(Window*, double, double)>&& callback);

        void setScrollCallback(std::function<void(Window*, double, double)>&& callback);

        void setKeyCallback(std::function<void(Window*, int, int, int, int)>&& callback);

        static void setJoystickCallback(std::function<void(int, int)>&& callback);

        void getGlfwHandle(void* glfwWindow) const;

        void getWin32Handle(void* hWnd) const;

        void getX11Display(void* display) const;

        void getX11Handle(void* window) const;

        void getXcbConnection(void* connection) const;

        void getXcbHandle(void* window) const;

        void getWaylandDisplay(void* display) const;

        void getWaylandSurface(void* surface) const;

    private:
        std::atomic<glm::uvec2> mFramebufferSize;
        std::string mTitle;
        void* mWindow;
        mutable uint64_t mCursorModeRevision = 0;
    };
}
