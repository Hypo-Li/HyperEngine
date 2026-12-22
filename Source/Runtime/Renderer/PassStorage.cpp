#include <Renderer/PassStorage.h>

#include <mutex>
#include <string>
#include <unordered_map>

namespace hyp
{
    size_t PassStorage::getOrAllocateSlot(std::string_view typeSignature) noexcept
    {
        static std::mutex sMutex;
        static std::unordered_map<std::string, size_t> sSlotMap;
        std::lock_guard<std::mutex> lock(sMutex);

        auto [it, inserted] = sSlotMap.emplace(std::string(typeSignature), sSlotMap.size());
        return it->second;
    }
}
