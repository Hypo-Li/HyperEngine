#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <variant>
#include <vector>
#include <Core/Common/Guid.h>

namespace hyp
{
    class Asset;
    class Class;
}

namespace hyp::ed
{
    inline constexpr uint32_t kThumbnailSize = 128;

    class IThumbnailGenerator
    {
    public:
        using Pixels = std::vector<uint8_t>;
        using Work = std::function<std::optional<Pixels>()>;

        enum class Status { Pending, Success, Retry, Failed };
        struct Result
        {
            Status status = Status::Pending;
            Pixels pixels;
        };
        class Task
        {
        public:
            virtual ~Task() = default;
            virtual Result update() = 0;
        };
        using Preparation = std::variant<Work, std::unique_ptr<Task>>;

        virtual ~IThumbnailGenerator() = default;
        virtual bool supports(const Class& assetClass) const noexcept = 0;
        // Main-thread preparation returns either worker-owned CPU work or a task
        // advanced on the main thread. Success returns display-ready RGBA8 pixels.
        virtual Preparation prepare(Asset& asset) const = 0;
        virtual bool canGenerate(Asset&) const { return true; }
    };
}
