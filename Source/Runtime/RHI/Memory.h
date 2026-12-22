#pragma once
#include <cstdint>
#include <vector>

namespace hyp::rhi
{
    enum class MemoryType
    {
        Gpu_Only,
        Cpu_To_Gpu,
        Gpu_To_Cpu,
    };

    struct MemoryHeapStats
    {
        uint64_t budgetBytes = 0;
        uint64_t usageBytes = 0;
        bool deviceLocal = false;
    };

    struct MemoryTypeStats
    {
        uint32_t heapIndex = 0;
        bool deviceLocal = false;
        bool hostVisible = false;
        uint32_t blockCount = 0;
        uint32_t allocationCount = 0;
        uint64_t blockBytes = 0;
        uint64_t allocationBytes = 0;
    };

    struct DeviceMemoryStats
    {
        bool supported = false;
        std::vector<MemoryHeapStats> heaps;
        std::vector<MemoryTypeStats> types;
    };
}
