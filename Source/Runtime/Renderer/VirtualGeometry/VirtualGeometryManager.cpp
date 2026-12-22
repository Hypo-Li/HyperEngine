#include <Renderer/VirtualGeometry/VirtualGeometryManager.h>

#include <Core/Common/LogSystem.h>
#include <RenderBase/RenderBackend.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <fstream>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

namespace hyp
{
    namespace
    {
        constexpr uint32_t kPagePoolDwordCapacity = 128u << 20;
        constexpr uint32_t kStreamingPageSlotDwords = vg::kStreamingPageSize / 4u;
        constexpr uint32_t kStreamingPoolBudgetDwords = (kPagePoolDwordCapacity * 3u) / 4u;
        constexpr uint32_t kMaxStreamingInstallsPerFrame = 32u;
        constexpr uint64_t kMaxStreamingInstallBytesPerFrame = 4u << 20;
        constexpr uint32_t kMaxInFlightIOPages = 64u;
        constexpr uint64_t kEvictionGracePeriodFrames = kMaxFramesInFlight + 2u;
        constexpr uint32_t kPageTableCapacity = 1u << 20;
        constexpr uint32_t kHierarchyNodeCapacity = 1u << 17;
        constexpr uint32_t kMeshCapacity = 1u << 12;
        constexpr uint32_t kInstanceCapacity = 1u << 16;
        constexpr uint32_t kNodeUploadChunk = 1024;
        constexpr uint32_t kMeshletHeaderFlagsRow = 4;
        constexpr uint32_t kMeshletHeaderFlagsByteOffset = 12;

        bool readFileRange(const std::filesystem::path& path, uint64_t offset, uint64_t size, std::vector<uint8_t>& out)
        {
            std::ifstream file(path, std::ios::binary);
            if (!file)
                return false;

            file.seekg(static_cast<std::streamoff>(offset));
            out.resize(size);
            file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
            return file.gcount() == static_cast<std::streamsize>(size);
        }

        uint32_t getMeshletFlagsDwordOffsetInPage(uint32_t meshletCount, uint32_t meshletIndex) noexcept
        {
            return (vg::kPageHeaderSize / 4u)
                + (kMeshletHeaderFlagsRow * meshletCount + meshletIndex) * 4u
                + (kMeshletHeaderFlagsByteOffset / 4u);
        }

        bool extractMeshletFlags(std::span<const uint32_t> words, uint32_t& outMeshletCount, std::vector<uint32_t>& outFlags)
        {
            const uint32_t meshletCount = words.empty() ? 0u : (words[0] & 0xFFFFu);
            outMeshletCount = meshletCount;
            outFlags.resize(meshletCount);
            for (uint32_t meshletIndex = 0; meshletIndex < meshletCount; ++meshletIndex)
            {
                const uint32_t dwordOffset = getMeshletFlagsDwordOffsetInPage(meshletCount, meshletIndex);
                if (dwordOffset >= words.size())
                    return false;
                outFlags[meshletIndex] = words[dwordOffset];
            }
            return true;
        }

        uint32_t computeHierarchyDepth(const std::vector<vg::HierarchyNode>& nodes, uint32_t rootNodeIndex)
        {
            if (rootNodeIndex >= nodes.size())
                return 0;

            std::vector<bool> visited(nodes.size(), false);
            std::vector<std::pair<uint32_t, uint32_t>> stack{ { rootNodeIndex, 1u } };
            uint32_t depth = 0;
            while (!stack.empty())
            {
                const auto [nodeIndex, nodeDepth] = stack.back();
                stack.pop_back();
                if (visited[nodeIndex])
                    continue;
                visited[nodeIndex] = true;
                depth = std::max(depth, nodeDepth);

                const vg::HierarchyNode& node = nodes[nodeIndex];
                for (uint32_t slot = 0; slot < vg::kHierarchyFanout; ++slot)
                {
                    if (node.pageRangeAndPart[slot].pageRangeKey != vg::kInteriorSlotPageRangeKey)
                        continue;
                    const uint32_t child = node.extentAndChild[slot].childReference;
                    if (child < nodes.size())
                        stack.emplace_back(child, nodeDepth + 1);
                }
            }
            return depth;
        }
    }

    VirtualGeometryManager::VirtualGeometryManager(RenderBackend& renderBackend) :
        mRenderBackend(renderBackend),
        mAliveGuard(std::make_shared<bool>(true)),
        mPagePool(renderBackend, kPagePoolDwordCapacity, "VirtualGeometryManager.PagePool"),
        mPageTable(renderBackend, kPageTableCapacity, "VirtualGeometryManager.PageTable"),
        mHierarchyNodes(renderBackend, kHierarchyNodeCapacity, "VirtualGeometryManager.HierarchyNodes"),
        mMeshTable(renderBackend, kMeshCapacity, "VirtualGeometryManager.MeshTable"),
        mInstanceTable(renderBackend, kInstanceCapacity, "VirtualGeometryManager.InstanceTable"),
        mStreamingIOPool(2u)
    {
        [[maybe_unused]] const std::optional<uint32_t> meshBase = mMeshTable.allocate(kMeshCapacity);
        [[maybe_unused]] const std::optional<uint32_t> instanceBase = mInstanceTable.allocate(kInstanceCapacity);
        assert(meshBase && *meshBase == 0 && instanceBase && *instanceBase == 0);

        auto& device = renderBackend.getDevice();
        rhi::BufferDesc requestDesc;
        requestDesc.size = kVGStreamingRequestBufferSize;
        requestDesc.usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Src | rhi::BufferUsage::Transfer_Dst;
        mStreamingRequestBuffer = device.createBuffer(requestDesc, rhi::MemoryType::Gpu_Only);
        mStreamingRequestBuffer->setDebugName("VirtualGeometryManager.StreamingRequests");

        rhi::BufferDesc readbackDesc;
        readbackDesc.size = kVGStreamingRequestBufferSize;
        readbackDesc.usage = rhi::BufferUsage::Transfer_Dst;
        static_assert(kMaxFramesInFlight + 1u <= 4u, "Streaming readback ring size must cover frames in flight");
        for (uint32_t i = 0; i < mStreamingReadbackBuffers.size(); ++i)
        {
            mStreamingReadbackBuffers[i] = device.createBuffer(readbackDesc, rhi::MemoryType::Gpu_To_Cpu);
            mStreamingReadbackBuffers[i]->setDebugName("VirtualGeometryManager.StreamingReadback"_hs(i));
        }
    }

    VirtualGeometryManager::~VirtualGeometryManager()
    {
        mAliveGuard.reset();
        mStreamingIOPool.shutdown();

        mRenderBackend.getDeferredTaskQueue().push(
            [requestBuffer = std::move(mStreamingRequestBuffer),
             readbackBuffers = std::move(mStreamingReadbackBuffers)]() mutable
            {
                requestBuffer = nullptr;
                for (auto& rb : readbackBuffers)
                    rb = nullptr;
            },
            kMaxFramesInFlight
        );
    }

    uint32_t VirtualGeometryManager::findMesh(const uint128_t& key) const noexcept
    {
        for (uint32_t meshId = 0; meshId < mMeshes.size(); ++meshId)
        {
            const MeshEntry& mesh = mMeshes[meshId];
            if (mesh.refCount != 0 && mesh.source->key == key)
                return meshId;
        }
        return kInvalidInstanceId;
    }

    uint32_t VirtualGeometryManager::addInstance(uint32_t instanceIndex, std::shared_ptr<const vg::MeshSource> source, bool receiveDecals, bool castShadow, uint64_t doubleSidedMaterialMask, uint64_t maskedMaterialMask)
    {
        if (!source || !source->geometry)
            return kInvalidInstanceId;

        uint32_t meshId = findMesh(source->key);
        if (meshId == kInvalidInstanceId)
        {
            if (!mFreeMeshIds.empty())
            {
                meshId = mFreeMeshIds.back();
                mFreeMeshIds.pop_back();
            }
            else if (mMeshes.size() < kMeshCapacity)
            {
                meshId = static_cast<uint32_t>(mMeshes.size());
                mMeshes.emplace_back();
            }
            else
            {
                LOG_ERROR("VirtualGeometryManager::addInstance: mesh table is full");
                return kInvalidInstanceId;
            }

            MeshEntry& mesh = mMeshes[meshId];
            const uint32_t currentGeneration = mesh.generation;
            mesh = MeshEntry{};
            mesh.generation = currentGeneration;
            mesh.source = std::move(source);
            if (!loadMesh(mesh))
            {
                releaseMesh(mesh);
                mFreeMeshIds.push_back(meshId);
                return kInvalidInstanceId;
            }
        }

        uint32_t instanceId = kInvalidInstanceId;
        if (!mFreeInstanceIds.empty())
        {
            instanceId = mFreeInstanceIds.back();
            mFreeInstanceIds.pop_back();
        }
        else if (mInstances.size() < kInstanceCapacity)
        {
            instanceId = static_cast<uint32_t>(mInstances.size());
            mInstances.emplace_back();
        }
        else
        {
            LOG_ERROR("VirtualGeometryManager::addInstance: instance table is full");
            if (mMeshes[meshId].refCount == 0)
            {
                releaseMesh(mMeshes[meshId]);
                mFreeMeshIds.push_back(meshId);
            }
            return kInvalidInstanceId;
        }

        ++mMeshes[meshId].refCount;
        const uint32_t flags = (receiveDecals ? kVGInstanceFlagReceiveDecals : 0u)
            | (castShadow ? kVGInstanceFlagCastShadow : 0u);
        mInstances[instanceId].data = {
            instanceIndex,
            meshId,
            flags,
            static_cast<uint32_t>(doubleSidedMaterialMask & 0xFFFFFFFFull),
            static_cast<uint32_t>(doubleSidedMaterialMask >> 32u),
            static_cast<uint32_t>(maskedMaterialMask & 0xFFFFFFFFull),
            static_cast<uint32_t>(maskedMaterialMask >> 32u),
            0u
        };
        ++mInstanceCount;
        mInstanceSlotCount = std::max(mInstanceSlotCount, instanceId + 1);
        writeInstanceSlot(instanceId, mInstances[instanceId].data);
        return instanceId;
    }

    void VirtualGeometryManager::removeInstance(uint32_t instanceId)
    {
        assert(instanceId < mInstances.size() && mInstances[instanceId].data.meshIndex != kInvalidInstanceId);

        const uint32_t meshId = mInstances[instanceId].data.meshIndex;
        MeshEntry& mesh = mMeshes[meshId];
        if (--mesh.refCount == 0)
        {
            releaseMesh(mesh);
            mFreeMeshIds.push_back(meshId);
        }

        mInstances[instanceId] = {};
        mFreeInstanceIds.push_back(instanceId);
        --mInstanceCount;
        writeInstanceSlot(instanceId, { UINT32_MAX, UINT32_MAX, 0, 0, 0, 0 });

        while (mInstanceSlotCount > 0 && mInstances[mInstanceSlotCount - 1].data.meshIndex == kInvalidInstanceId)
            --mInstanceSlotCount;
    }

    const VirtualGeometryInstanceData* VirtualGeometryManager::getInstanceData(uint32_t instanceId) const noexcept
    {
        if (instanceId >= mInstances.size() || mInstances[instanceId].data.meshIndex == kInvalidInstanceId)
            return nullptr;
        return &mInstances[instanceId].data;
    }

    void VirtualGeometryManager::setInstanceReceiveDecals(uint32_t instanceId, bool receiveDecals)
    {
        assert(getInstanceData(instanceId));
        auto& data = mInstances[instanceId].data;
        const uint32_t flags = receiveDecals ? data.flags | kVGInstanceFlagReceiveDecals : data.flags & ~kVGInstanceFlagReceiveDecals;
        if (flags != data.flags)
        {
            data.flags = flags;
            writeInstanceSlot(instanceId, data);
        }
    }

    void VirtualGeometryManager::setInstanceCastShadow(uint32_t instanceId, bool castShadow)
    {
        assert(getInstanceData(instanceId));
        auto& data = mInstances[instanceId].data;
        const uint32_t flags = castShadow ? data.flags | kVGInstanceFlagCastShadow : data.flags & ~kVGInstanceFlagCastShadow;
        if (flags != data.flags)
        {
            data.flags = flags;
            writeInstanceSlot(instanceId, data);
        }
    }

    void VirtualGeometryManager::setInstanceDoubleSidedMask(uint32_t instanceId, uint64_t doubleSidedMaterialMask)
    {
        assert(getInstanceData(instanceId));
        auto& data = mInstances[instanceId].data;
        const uint32_t maskLo = static_cast<uint32_t>(doubleSidedMaterialMask & 0xFFFFFFFFull);
        const uint32_t maskHi = static_cast<uint32_t>(doubleSidedMaterialMask >> 32u);
        if (data.doubleSidedMaterialMaskLo != maskLo || data.doubleSidedMaterialMaskHi != maskHi)
        {
            data.doubleSidedMaterialMaskLo = maskLo;
            data.doubleSidedMaterialMaskHi = maskHi;
            writeInstanceSlot(instanceId, data);
        }
    }

    void VirtualGeometryManager::setInstanceMaskedMask(uint32_t instanceId, uint64_t maskedMaterialMask)
    {
        assert(getInstanceData(instanceId));
        auto& data = mInstances[instanceId].data;
        const uint32_t maskLo = static_cast<uint32_t>(maskedMaterialMask & 0xFFFFFFFFull);
        const uint32_t maskHi = static_cast<uint32_t>(maskedMaterialMask >> 32u);
        if (data.maskedMaterialMaskLo != maskLo || data.maskedMaterialMaskHi != maskHi)
        {
            data.maskedMaterialMaskLo = maskLo;
            data.maskedMaterialMaskHi = maskHi;
            writeInstanceSlot(instanceId, data);
        }
    }

    void VirtualGeometryManager::writeInstanceSlot(uint32_t slot, const VirtualGeometryInstanceData& data)
    {
        mInstanceTable.queueUpload(slot, std::vector<VirtualGeometryInstanceData>{ data });
    }

    bool VirtualGeometryManager::parseFixupChunk(std::span<const uint8_t> bytes, ParsedFixupChunk& out)
    {
        vg::FixupChunkHeader header;
        if (bytes.size() < sizeof(header))
            return false;
        std::memcpy(&header, bytes.data(), sizeof(header));
        if (header.magic != vg::kFixupMagic)
            return false;

        const size_t expectedSize = vg::getFixupChunkSize(
            header.groupFixupCount, header.partFixupCount, header.parentFixupCount,
            header.hierarchyLocationCount, header.reconsiderPageCount, header.meshletIndexCount);
        if (bytes.size() < expectedSize)
            return false;

        const uint8_t* cursor = bytes.data() + sizeof(header);
        auto readArray = [&cursor](auto& array, size_t count)
        {
            using Element = typename std::decay_t<decltype(array)>::value_type;
            array.resize(count);
            std::memcpy(array.data(), cursor, count * sizeof(Element));
            cursor += count * sizeof(Element);
        };
        readArray(out.groups, header.groupFixupCount);
        readArray(out.parts, header.partFixupCount);
        readArray(out.parents, header.parentFixupCount);
        readArray(out.locations, header.hierarchyLocationCount);
        readArray(out.reconsiderPages, header.reconsiderPageCount);
        readArray(out.meshletIndices, header.meshletIndexCount);
        return true;
    }

    bool VirtualGeometryManager::arePageDependenciesResident(const MeshEntry& mesh, vg::PageRangeKey pageRangeKey, uint32_t pageToExclude) const noexcept
    {
        if (pageRangeKey.isEmpty())
            return true;

        const uint32_t startPage = pageRangeKey.getStartPage();
        const uint32_t endPage = startPage + pageRangeKey.getPageCount();
        if (endPage > mesh.pages.size())
            return false;

        for (uint32_t pageIndex = startPage; pageIndex < endPage; ++pageIndex)
        {
            if (pageIndex == pageToExclude || !mesh.pages[pageIndex].isResident)
                return false;
        }
        return true;
    }

    bool VirtualGeometryManager::applyPageFixups(
        MeshEntry& mesh,
        uint32_t pageIndex,
        uint32_t pageToExclude,
        bool uninstall,
        bool allowReconsider,
        bool allowReinstall,
        std::vector<uint32_t>& dirtyNodes,
        std::vector<std::pair<uint32_t, uint32_t>>& dirtyMeshletFlags)
    {
        if (pageIndex >= mesh.pages.size() || !mesh.pages[pageIndex].fixupChunk)
        {
            LOG_ERROR("applyPageFixups: invalid page {} or missing fixupChunk (uninstall={}, pages={})",
                pageIndex, uninstall ? 1 : 0, mesh.pages.size());
            return false;
        }

        const uint32_t meshId = static_cast<uint32_t>(&mesh - mMeshes.data());
        ParsedFixupChunk& chunk = *mesh.pages[pageIndex].fixupChunk;
        const uint32_t pageCount = static_cast<uint32_t>(mesh.pages.size());

        for (vg::GroupFixup& group : chunk.groups)
        {
            if (!allowReinstall && uninstall == ((group.flags & vg::kFixupFlagInstalled) == 0u))
                continue;

            const bool dependenciesSatisfied = arePageDependenciesResident(mesh, vg::PageRangeKey{ group.pageRangeKey }, pageToExclude);
            if (uninstall == dependenciesSatisfied)
                continue;

            if (uint32_t(group.firstPartFixup) + group.partFixupCount > chunk.parts.size()
                || uint32_t(group.firstParentFixup) + group.parentFixupCount > chunk.parents.size())
            {
                LOG_ERROR("applyPageFixups: group range out of bounds (mesh={}, page={}, uninstall={})",
                    meshId, pageIndex, uninstall ? 1 : 0);
                return false;
            }

            if (uninstall)
                group.flags &= ~vg::kFixupFlagInstalled;
            else
                group.flags |= vg::kFixupFlagInstalled;

            for (uint32_t i = 0; i < group.partFixupCount; ++i)
            {
                const vg::PartFixup& part = chunk.parts[group.firstPartFixup + i];
                if (part.pageIndex >= pageCount || uint64_t(part.firstHierarchyLocation) + part.hierarchyLocationCount > chunk.locations.size())
                {
                    LOG_ERROR("applyPageFixups: partFixup out of bounds (mesh={}, page={}, partPage={}, uninstall={})",
                        meshId, pageIndex, part.pageIndex, uninstall ? 1 : 0);
                    return false;
                }

                uint32_t reference = vg::kInvalidChildReference;
                if (!uninstall)
                {
                    if (!mesh.pages[part.pageIndex].isResident)
                    {
                        LOG_ERROR("applyPageFixups: partPage not resident (mesh={}, page={}, partPage={})",
                            meshId, pageIndex, part.pageIndex);
                        return false;
                    }
                    reference = ((mesh.pageTableBase + part.pageIndex) << 8) | part.startMeshletIndex;
                }

                for (uint32_t l = 0; l < part.hierarchyLocationCount; ++l)
                {
                    const uint32_t location = chunk.locations[part.firstHierarchyLocation + l];
                    const uint32_t nodeIdx = location >> 2;
                    if (nodeIdx >= mesh.nodes.size())
                    {
                        LOG_ERROR("applyPageFixups: part nodeIdx out of range (mesh={}, page={}, nodeIdx={}, nodes={})",
                            meshId, pageIndex, nodeIdx, mesh.nodes.size());
                        return false;
                    }
                    mesh.nodes[nodeIdx].extentAndChild[location & 3].childReference = reference;
                    dirtyNodes.push_back(nodeIdx);
                }
            }

            for (uint32_t i = 0; i < group.parentFixupCount; ++i)
            {
                const vg::ParentFixup& parent = chunk.parents[group.firstParentFixup + i];
                if (parent.partFixupPageIndex >= pageCount || parent.pageIndex >= pageCount
                    || !mesh.pages[parent.partFixupPageIndex].fixupChunk
                    || parent.partFixupIndex >= mesh.pages[parent.partFixupPageIndex].fixupChunk->parts.size()
                    || uint32_t(parent.firstMeshletIndex) + parent.meshletIndexCount > chunk.meshletIndices.size())
                {
                    LOG_ERROR("applyPageFixups: parentFixup invalid (mesh={}, page={}, uninstall={}, partFixupPage={}, hasChunk={}, resident={}, parentPage={})",
                        meshId, pageIndex, uninstall ? 1 : 0, parent.partFixupPageIndex,
                        parent.partFixupPageIndex < pageCount && mesh.pages[parent.partFixupPageIndex].fixupChunk ? 1 : 0,
                        parent.partFixupPageIndex < pageCount && mesh.pages[parent.partFixupPageIndex].isResident ? 1 : 0,
                        parent.pageIndex);
                    return false;
                }

                ParsedFixupChunk& parentChunk = *mesh.pages[parent.partFixupPageIndex].fixupChunk;
                vg::PartFixup& parentPart = parentChunk.parts[parent.partFixupIndex];
                const uint8_t oldLeafCounter = parentPart.leafCounter;
                if (uninstall)
                {
                    if (parentPart.leafCounter == 0xFFu)
                    {
                        LOG_ERROR("applyPageFixups: leafCounter overflow (mesh={}, page={}, partFixupPage={}, partFixupIdx={})",
                            meshId, pageIndex, parent.partFixupPageIndex, parent.partFixupIndex);
                        return false;
                    }
                    ++parentPart.leafCounter;
                }
                else
                {
                    if (parentPart.leafCounter == 0u)
                    {
                        LOG_ERROR("applyPageFixups: leafCounter underflow (mesh={}, page={}, partFixupPage={}, partFixupIdx={})",
                            meshId, pageIndex, parent.partFixupPageIndex, parent.partFixupIndex);
                        return false;
                    }
                    --parentPart.leafCounter;
                }

                if (parentPart.leafCounter == 0u || oldLeafCounter == 0u)
                {
                    for (uint32_t l = 0; l < parentPart.hierarchyLocationCount; ++l)
                    {
                        if (uint64_t(parentPart.firstHierarchyLocation) + l >= parentChunk.locations.size())
                        {
                            LOG_ERROR("applyPageFixups: parent location out of range (mesh={}, page={}, uninstall={})",
                                meshId, pageIndex, uninstall ? 1 : 0);
                            return false;
                        }
                        const uint32_t location = parentChunk.locations[parentPart.firstHierarchyLocation + l];
                        const uint32_t nodeIdx = location >> 2;
                        if (nodeIdx >= mesh.nodes.size())
                        {
                            LOG_ERROR("applyPageFixups: parent nodeIdx out of range (mesh={}, page={}, nodeIdx={}, nodes={})",
                                meshId, pageIndex, nodeIdx, mesh.nodes.size());
                            return false;
                        }

                        if (parentPart.leafCounter == 0u)
                            mesh.nodes[nodeIdx].centerAndErrors[location & 3].errors &= ~vg::kNegativeMinLodErrorBit;
                        else
                            mesh.nodes[nodeIdx].centerAndErrors[location & 3].errors |= vg::kNegativeMinLodErrorBit;

                        dirtyNodes.push_back(nodeIdx);
                    }
                }

                PageSlot& parentPage = mesh.pages[parent.pageIndex];
                if (parentPage.isResident && parent.pageIndex != pageToExclude)
                {
                    for (uint32_t c = 0; c < parent.meshletIndexCount; ++c)
                    {
                        const uint32_t meshletIndex = chunk.meshletIndices[parent.firstMeshletIndex + c];
                        if (meshletIndex >= parentPage.meshletFlags.size())
                        {
                            LOG_ERROR("applyPageFixups: meshletIndex out of range (mesh={}, page={}, parentPage={}, meshletIdx={}, flagsSize={})",
                                meshId, pageIndex, parent.pageIndex, meshletIndex, parentPage.meshletFlags.size());
                            return false;
                        }

                        if (uninstall)
                            parentPage.meshletFlags[meshletIndex] |= vg::kMeshletFlagStreamingLeaf;
                        else
                            parentPage.meshletFlags[meshletIndex] &= ~vg::kMeshletFlagStreamingLeaf;

                        dirtyMeshletFlags.emplace_back(parent.pageIndex, meshletIndex);
                    }
                }
            }
        }

        if (allowReconsider)
        {
            for (const uint16_t reconsiderPageIndex : chunk.reconsiderPages)
            {
                if (reconsiderPageIndex < pageCount
                    && reconsiderPageIndex != pageToExclude
                    && mesh.pages[reconsiderPageIndex].isResident
                    && mesh.pages[reconsiderPageIndex].fixupChunk)
                {
                    if (!applyPageFixups(mesh, reconsiderPageIndex, pageToExclude, uninstall, false, false, dirtyNodes, dirtyMeshletFlags))
                    {
                        LOG_ERROR("applyPageFixups: reconsider failed (mesh={}, page={}, reconsiderPage={}, uninstall={})",
                            meshId, pageIndex, reconsiderPageIndex, uninstall ? 1 : 0);
                        return false;
                    }
                }
            }
        }

        return true;
    }

    void VirtualGeometryManager::flushFrameFixupUploads()
    {
        if (mFrameDirtyFixups.empty())
            return;

        std::vector<uint32_t> newlyUploadedPages;
        for (auto& [meshId, dirty] : mFrameDirtyFixups)
        {
            if (meshId >= mMeshes.size())
                continue;
            const MeshEntry& mesh = mMeshes[meshId];
            if (mesh.refCount == 0)
                continue;

            newlyUploadedPages.clear();

            // 1. 先提交本帧新安装页的整页数据，并把最新 meshletFlags 合并进整页缓冲，避免同帧重叠写入。
            for (auto& [pageIndex, pageWords] : dirty.pendingNewPages)
            {
                if (pageIndex >= mesh.pages.size())
                    continue;
                const PageSlot& page = mesh.pages[pageIndex];
                if (!page.isResident || page.offset == kInvalidPageOffset)
                    continue;

                for (uint32_t m = 0; m < page.meshletCount && m < page.meshletFlags.size(); ++m)
                {
                    const uint32_t dwordInPage = getMeshletFlagsDwordOffsetInPage(page.meshletCount, m);
                    if (dwordInPage < pageWords.size())
                        pageWords[dwordInPage] = page.meshletFlags[m];
                }

                mPagePool.queueUpload(page.offset, std::move(pageWords));
                newlyUploadedPages.push_back(pageIndex);
            }

            if (!newlyUploadedPages.empty())
            {
                std::sort(newlyUploadedPages.begin(), newlyUploadedPages.end());
            }

            // 2. 仅对非本帧新上传的老驻留页提交局部 4 字节 meshletFlags 更新。
            if (!dirty.dirtyMeshletFlags.empty())
            {
                std::sort(dirty.dirtyMeshletFlags.begin(), dirty.dirtyMeshletFlags.end());
                dirty.dirtyMeshletFlags.erase(
                    std::unique(dirty.dirtyMeshletFlags.begin(), dirty.dirtyMeshletFlags.end()),
                    dirty.dirtyMeshletFlags.end());

                for (const auto& [pageIndex, meshletIndex] : dirty.dirtyMeshletFlags)
                {
                    if (std::binary_search(newlyUploadedPages.begin(), newlyUploadedPages.end(), pageIndex))
                        continue;
                    if (pageIndex >= mesh.pages.size())
                        continue;
                    const PageSlot& page = mesh.pages[pageIndex];
                    if (!page.isResident || page.offset == kInvalidPageOffset || meshletIndex >= page.meshletFlags.size())
                        continue;
                    const uint32_t dwordOffset = page.offset + getMeshletFlagsDwordOffsetInPage(page.meshletCount, meshletIndex);
                    mPagePool.queueUpload(dwordOffset, std::vector<uint32_t>{ page.meshletFlags[meshletIndex] });
                }
            }

            // 3. 按最终驻留状态批量更新 PageTable。
            if (!dirty.dirtyPageTablePages.empty())
            {
                std::sort(dirty.dirtyPageTablePages.begin(), dirty.dirtyPageTablePages.end());
                dirty.dirtyPageTablePages.erase(
                    std::unique(dirty.dirtyPageTablePages.begin(), dirty.dirtyPageTablePages.end()),
                    dirty.dirtyPageTablePages.end());

                for (const uint32_t pageIndex : dirty.dirtyPageTablePages)
                {
                    if (pageIndex >= mesh.pages.size())
                        continue;
                    const PageSlot& page = mesh.pages[pageIndex];
                    const uint32_t tableEntry = page.isResident ? page.offset : kInvalidPageOffset;
                    mPageTable.queueUpload(mesh.pageTableBase + pageIndex, std::vector<uint32_t>{ tableEntry });
                }
            }

            // 4. 去重并合并连续 HierarchyNode 区间，直接从最终 CPU 镜像生成上传。
            if (!dirty.dirtyNodes.empty())
            {
                std::sort(dirty.dirtyNodes.begin(), dirty.dirtyNodes.end());
                dirty.dirtyNodes.erase(
                    std::unique(dirty.dirtyNodes.begin(), dirty.dirtyNodes.end()),
                    dirty.dirtyNodes.end());

                size_t i = 0;
                while (i < dirty.dirtyNodes.size())
                {
                    const uint32_t firstNode = dirty.dirtyNodes[i];
                    uint32_t lastNode = firstNode;
                    while (i + 1 < dirty.dirtyNodes.size() && dirty.dirtyNodes[i + 1] == lastNode + 1)
                    {
                        ++i;
                        lastNode = dirty.dirtyNodes[i];
                    }
                    const uint32_t count = lastNode - firstNode + 1;
                    mHierarchyNodes.queueUpload(mesh.nodeBase + firstNode, std::span<const vg::HierarchyNode>(mesh.nodes.data() + firstNode, count));
                    ++i;
                }
            }
        }

        mFrameDirtyFixups.clear();
    }

    void VirtualGeometryManager::deferFreePagePoolRange(uint32_t offset, uint32_t dwordCount)
    {
        if (dwordCount == 0 || offset == kInvalidPageOffset)
            return;

        std::weak_ptr<bool> alive = mAliveGuard;
        mRenderBackend.getDeferredTaskQueue().push(
            [this, alive, offset, dwordCount]()
            {
                if (!alive.expired())
                    mPagePool.free(offset, dwordCount);
            },
            kMaxFramesInFlight
        );
    }

    bool VirtualGeometryManager::loadMesh(MeshEntry& mesh)
    {
        const vg::MeshSource& source = *mesh.source;
        const vg::PagedGeometry& geometry = *source.geometry;
        const vg::MetadataHeader& header = geometry.header;
        const uint32_t pageCount = static_cast<uint32_t>(geometry.pageStates.size());
        const uint32_t rootPageCount = header.rootPageCount;
        if (pageCount == 0 || pageCount != header.pageCount || rootPageCount == 0 || rootPageCount > pageCount || geometry.hierarchyNodes.size() != header.hierarchyNodeCount)
        {
            LOG_ERROR("VirtualGeometryManager::loadMesh: metadata is inconsistent");
            return false;
        }

        // 启动加载阶段只解析并常驻 Root Pages，Streaming Pages 按需再异步加载。
        std::vector<std::vector<uint32_t>> rootPageWords(rootPageCount);
        std::vector<std::unique_ptr<ParsedFixupChunk>> rootChunks(rootPageCount);
        std::vector<uint32_t> rootMeshletCounts(rootPageCount);
        std::vector<std::vector<uint32_t>> rootMeshletFlags(rootPageCount);
        for (uint32_t pageIndex = 0; pageIndex < rootPageCount; ++pageIndex)
        {
            const vg::PageState& state = geometry.pageStates[pageIndex];
            const std::vector<uint8_t>& bulk = geometry.rootData;
            if (state.bulkSize < state.pageSize || state.pageSize % 4 != 0 || uint64_t(state.bulkOffset) + state.bulkSize > bulk.size())
            {
                LOG_ERROR("VirtualGeometryManager::loadMesh: root page {} is out of range", pageIndex);
                return false;
            }

            const uint32_t chunkSize = state.bulkSize - state.pageSize;
            rootChunks[pageIndex] = std::make_unique<ParsedFixupChunk>();
            if (!parseFixupChunk({ bulk.data() + state.bulkOffset, chunkSize }, *rootChunks[pageIndex]))
            {
                LOG_ERROR("VirtualGeometryManager::loadMesh: fixup chunk of root page {} is invalid", pageIndex);
                return false;
            }

            rootPageWords[pageIndex].resize(state.pageSize / 4);
            std::memcpy(rootPageWords[pageIndex].data(), bulk.data() + state.bulkOffset + chunkSize, state.pageSize);
            if (!extractMeshletFlags(rootPageWords[pageIndex], rootMeshletCounts[pageIndex], rootMeshletFlags[pageIndex]))
            {
                LOG_ERROR("VirtualGeometryManager::loadMesh: root page {} meshlet header is out of range", pageIndex);
                return false;
            }
        }

        const uint32_t nodeCount = static_cast<uint32_t>(geometry.hierarchyNodes.size());
        const std::optional<uint32_t> nodeBase = mHierarchyNodes.allocate(nodeCount);
        const std::optional<uint32_t> pageTableBase = mPageTable.allocate(pageCount);
        if (!nodeBase || !pageTableBase)
        {
            if (nodeBase)
                mHierarchyNodes.free(*nodeBase, nodeCount);
            if (pageTableBase)
                mPageTable.free(*pageTableBase, pageCount);
            LOG_ERROR("VirtualGeometryManager::loadMesh: hierarchy node or page table range is exhausted");
            return false;
        }
        mesh.nodeBase = *nodeBase;
        mesh.nodeCount = nodeCount;
        mesh.pageTableBase = *pageTableBase;
        mesh.pageTableCount = pageCount;
        mesh.nodes = geometry.hierarchyNodes;

        mesh.pages.resize(pageCount);
        for (uint32_t pageIndex = 0; pageIndex < rootPageCount; ++pageIndex)
        {
            const uint32_t dwordCount = static_cast<uint32_t>(rootPageWords[pageIndex].size());
            const std::optional<uint32_t> offset = mPagePool.allocate(dwordCount);
            if (!offset)
            {
                LOG_ERROR("VirtualGeometryManager::loadMesh: page pool is exhausted");
                return false;
            }
            PageSlot& slot = mesh.pages[pageIndex];
            slot.offset = *offset;
            slot.dwordCount = dwordCount;
            slot.meshletCount = rootMeshletCounts[pageIndex];
            slot.isRoot = true;
            slot.isResident = true;
            slot.fixupChunk = std::move(rootChunks[pageIndex]);
            slot.meshletFlags = std::move(rootMeshletFlags[pageIndex]);
        }

        std::vector<uint32_t> dirtyNodes;
        std::vector<std::pair<uint32_t, uint32_t>> dirtyMeshletFlags;
        for (uint32_t pageIndex = 0; pageIndex < rootPageCount; ++pageIndex)
        {
            if (!applyPageFixups(mesh, pageIndex, UINT32_MAX, false, false, true, dirtyNodes, dirtyMeshletFlags))
            {
                LOG_ERROR("VirtualGeometryManager::loadMesh: root fixup records reference data outside the mesh");
                return false;
            }
        }

        mesh.hierarchyDepth = computeHierarchyDepth(mesh.nodes, header.rootNodeIndex);

        std::vector<uint32_t> pageTableEntries(pageCount, kInvalidPageOffset);
        for (uint32_t pageIndex = 0; pageIndex < rootPageCount; ++pageIndex)
        {
            pageTableEntries[pageIndex] = mesh.pages[pageIndex].offset;
            mPagePool.queueUpload(mesh.pages[pageIndex].offset, std::move(rootPageWords[pageIndex]));
        }
        mPageTable.queueUpload(mesh.pageTableBase, std::move(pageTableEntries));

        for (uint32_t first = 0; first < mesh.nodeCount; first += kNodeUploadChunk)
        {
            const uint32_t count = std::min(kNodeUploadChunk, mesh.nodeCount - first);
            mHierarchyNodes.queueUpload(mesh.nodeBase + first, std::span<const vg::HierarchyNode>(mesh.nodes.data() + first, count));
        }

        const uint32_t meshIndex = static_cast<uint32_t>(&mesh - mMeshes.data());
        VirtualGeometryMeshData meshData{};
        meshData.boundsOrigin = header.boundsOrigin;
        meshData.hierarchyOffset = mesh.nodeBase;
        meshData.boundsExtent = header.boundsExtent;
        meshData.rootNodeIndex = header.rootNodeIndex;
        meshData.boundsRadius = header.boundsRadius;
        meshData.meshIdAndGen = (meshIndex & 0xFFFFu) | (mesh.generation << 16u);
        mMeshTable.queueUpload(meshIndex, std::vector<VirtualGeometryMeshData>{ meshData });
        return true;
    }

    void VirtualGeometryManager::releaseMesh(MeshEntry& mesh) noexcept
    {
        const uint32_t meshId = static_cast<uint32_t>(&mesh - mMeshes.data());
        mFrameDirtyFixups.erase(meshId);
        std::erase_if(mResidentStreamingPages, [meshId](const auto& entry)
        {
            return entry.first == meshId;
        });
        for (uint32_t i = 0; i < static_cast<uint32_t>(mResidentStreamingPages.size()); ++i)
        {
            const auto [otherMeshId, otherPageIndex] = mResidentStreamingPages[i];
            if (otherMeshId < mMeshes.size() && otherPageIndex < mMeshes[otherMeshId].pages.size())
                mMeshes[otherMeshId].pages[otherPageIndex].residentListIndex = i;
        }

        for (const PageSlot& page : mesh.pages)
        {
            if (page.isResident && page.dwordCount != 0 && page.offset != kInvalidPageOffset)
            {
                if (!page.isRoot)
                    mAllocatedStreamingDwords -= std::min(mAllocatedStreamingDwords, page.dwordCount);
                deferFreePagePoolRange(page.offset, page.dwordCount);
            }
        }
        if (mesh.nodeCount != 0)
            mHierarchyNodes.free(mesh.nodeBase, mesh.nodeCount);
        if (mesh.pageTableCount != 0)
            mPageTable.free(mesh.pageTableBase, mesh.pageTableCount);
        const uint32_t nextGeneration = mesh.generation + 1u;
        mesh = MeshEntry{};
        mesh.generation = nextGeneration == 0u ? 1u : nextGeneration;
    }

    bool VirtualGeometryManager::installStreamingPage(uint32_t meshId, uint32_t pageIndex, std::span<const uint8_t> pageBulkBytes)
    {
        if (meshId >= mMeshes.size())
            return false;
        MeshEntry& mesh = mMeshes[meshId];
        if (mesh.refCount == 0 || !mesh.source || !mesh.source->geometry)
            return false;

        const vg::PagedGeometry& geometry = *mesh.source->geometry;
        if (pageIndex >= mesh.pages.size() || pageIndex >= geometry.pageStates.size())
            return false;

        PageSlot& slot = mesh.pages[pageIndex];
        if (slot.isRoot || slot.isResident)
            return false;

        const vg::PageState& state = geometry.pageStates[pageIndex];
        if (state.bulkSize < state.pageSize || state.pageSize % 4 != 0 || pageBulkBytes.size() < state.bulkSize)
        {
            LOG_ERROR("VirtualGeometryManager::installStreamingPage: page {} bulk size mismatch", pageIndex);
            return false;
        }

        const uint32_t chunkSize = state.bulkSize - state.pageSize;
        auto fixupChunk = std::make_unique<ParsedFixupChunk>();
        if (!parseFixupChunk(pageBulkBytes.subspan(0, chunkSize), *fixupChunk))
        {
            LOG_ERROR("VirtualGeometryManager::installStreamingPage: invalid fixup chunk for page {}", pageIndex);
            return false;
        }

        std::vector<uint32_t> pageWords(state.pageSize / 4);
        std::memcpy(pageWords.data(), pageBulkBytes.data() + chunkSize, state.pageSize);

        uint32_t meshletCount = 0;
        std::vector<uint32_t> meshletFlags;
        if (!extractMeshletFlags(pageWords, meshletCount, meshletFlags))
        {
            LOG_ERROR("VirtualGeometryManager::installStreamingPage: meshlet header out of range for page {}", pageIndex);
            return false;
        }

        ReadyStreamingPage readyPage;
        readyPage.meshId = meshId;
        readyPage.generation = mesh.generation;
        readyPage.pageIndex = pageIndex;
        readyPage.bulkSize = state.bulkSize;
        readyPage.meshletCount = meshletCount;
        readyPage.success = true;
        readyPage.fixupChunk = std::move(fixupChunk);
        readyPage.pageWords = std::move(pageWords);
        readyPage.meshletFlags = std::move(meshletFlags);
        return installParsedStreamingPage(readyPage);
    }

    bool VirtualGeometryManager::installParsedStreamingPage(ReadyStreamingPage& readyPage)
    {
        if (readyPage.meshId >= mMeshes.size())
            return false;
        MeshEntry& mesh = mMeshes[readyPage.meshId];
        if (mesh.refCount == 0 || mesh.generation != readyPage.generation || readyPage.pageIndex >= mesh.pages.size())
            return false;

        PageSlot& slot = mesh.pages[readyPage.pageIndex];
        if (slot.isRoot || slot.isResident)
            return false;

        const uint32_t wordCount = static_cast<uint32_t>(readyPage.pageWords.size());
        const uint32_t allocatedDwords = std::max(wordCount, kStreamingPageSlotDwords);
        const std::optional<uint32_t> offset = mPagePool.allocate(allocatedDwords);
        if (!offset)
            return false;

        slot.offset = *offset;
        slot.dwordCount = allocatedDwords;
        slot.meshletCount = readyPage.meshletCount;
        slot.lastRequestedFrame = mCurrentFrame;
        slot.isResident = true;
        slot.isIORequested = false;
        slot.fixupChunk = std::move(readyPage.fixupChunk);
        slot.meshletFlags = std::move(readyPage.meshletFlags);
        mAllocatedStreamingDwords += allocatedDwords;
        slot.residentListIndex = static_cast<uint32_t>(mResidentStreamingPages.size());
        mResidentStreamingPages.emplace_back(readyPage.meshId, readyPage.pageIndex);

        if (mesh.source && mesh.source->geometry && readyPage.pageIndex < mesh.source->geometry->pageStates.size())
        {
            const vg::PagedGeometry& geometry = *mesh.source->geometry;
            const vg::PageState& state = geometry.pageStates[readyPage.pageIndex];
            for (uint32_t d = 0; d < state.dependencyCount; ++d)
            {
                const uint32_t depPage = geometry.pageDependencies[state.firstDependency + d];
                if (depPage < mesh.pages.size())
                    ++mesh.pages[depPage].residentDependentCount;
            }
        }

        std::vector<uint32_t> dirtyNodes;
        std::vector<std::pair<uint32_t, uint32_t>> dirtyMeshletFlags;
        if (!applyPageFixups(mesh, readyPage.pageIndex, UINT32_MAX, false, true, false, dirtyNodes, dirtyMeshletFlags))
        {
            LOG_ERROR("VirtualGeometryManager::installParsedStreamingPage: fixup failed for page {}", readyPage.pageIndex);
            uninstallStreamingPage(readyPage.meshId, readyPage.pageIndex, true);
            return false;
        }

        FrameFixupDirtyState& frameDirty = mFrameDirtyFixups[readyPage.meshId];
        frameDirty.dirtyNodes.insert(frameDirty.dirtyNodes.end(), dirtyNodes.begin(), dirtyNodes.end());
        frameDirty.dirtyMeshletFlags.insert(frameDirty.dirtyMeshletFlags.end(), dirtyMeshletFlags.begin(), dirtyMeshletFlags.end());
        frameDirty.dirtyPageTablePages.push_back(readyPage.pageIndex);
        frameDirty.pendingNewPages[readyPage.pageIndex] = std::move(readyPage.pageWords);
        return true;
    }

    bool VirtualGeometryManager::canUninstallStreamingPage(uint32_t meshId, uint32_t pageIndex) const noexcept
    {
        if (meshId >= mMeshes.size())
            return false;
        const MeshEntry& mesh = mMeshes[meshId];
        if (mesh.refCount == 0 || !mesh.source || !mesh.source->geometry || pageIndex >= mesh.pages.size())
            return false;

        const PageSlot& targetSlot = mesh.pages[pageIndex];
        return !targetSlot.isRoot && targetSlot.isResident && targetSlot.residentDependentCount == 0;
    }

    bool VirtualGeometryManager::uninstallStreamingPage(uint32_t meshId, uint32_t pageIndex, bool applyFixup)
    {
        if (meshId >= mMeshes.size())
            return false;
        MeshEntry& mesh = mMeshes[meshId];
        if (mesh.refCount == 0 || pageIndex >= mesh.pages.size())
            return false;

        PageSlot& slot = mesh.pages[pageIndex];
        if (slot.isRoot || !slot.isResident)
            return false;

        if (applyFixup)
        {
            FrameFixupDirtyState& frameDirty = mFrameDirtyFixups[meshId];
            if (!applyPageFixups(mesh, pageIndex, pageIndex, true, true, false, frameDirty.dirtyNodes, frameDirty.dirtyMeshletFlags))
                LOG_ERROR("VirtualGeometryManager::uninstallStreamingPage: fixup failed for mesh {}, page {}", meshId, pageIndex);
            frameDirty.dirtyPageTablePages.push_back(pageIndex);
            frameDirty.pendingNewPages.erase(pageIndex);
        }

        if (mesh.source && mesh.source->geometry && pageIndex < mesh.source->geometry->pageStates.size())
        {
            const vg::PagedGeometry& geometry = *mesh.source->geometry;
            const vg::PageState& state = geometry.pageStates[pageIndex];
            for (uint32_t d = 0; d < state.dependencyCount; ++d)
            {
                const uint32_t depPage = geometry.pageDependencies[state.firstDependency + d];
                if (depPage < mesh.pages.size() && mesh.pages[depPage].residentDependentCount > 0)
                    --mesh.pages[depPage].residentDependentCount;
            }
        }

        mAllocatedStreamingDwords -= std::min(mAllocatedStreamingDwords, slot.dwordCount);
        if (slot.residentListIndex < mResidentStreamingPages.size())
        {
            const uint32_t idx = slot.residentListIndex;
            const uint32_t lastIdx = static_cast<uint32_t>(mResidentStreamingPages.size() - 1);
            if (idx != lastIdx)
            {
                const auto moved = mResidentStreamingPages[lastIdx];
                mResidentStreamingPages[idx] = moved;
                if (moved.first < mMeshes.size() && moved.second < mMeshes[moved.first].pages.size())
                    mMeshes[moved.first].pages[moved.second].residentListIndex = idx;
            }
            mResidentStreamingPages.pop_back();
        }
        slot.residentListIndex = UINT32_MAX;

        deferFreePagePoolRange(slot.offset, slot.dwordCount);
        slot.offset = kInvalidPageOffset;
        slot.dwordCount = 0;
        slot.meshletCount = 0;
        slot.lastRequestedFrame = 0;
        slot.isResident = false;
        slot.fixupChunk.reset();
        slot.meshletFlags.clear();
        return true;
    }

    const vg::MeshSource* VirtualGeometryManager::getMeshSource(uint32_t meshId) const noexcept
    {
        if (meshId >= mMeshes.size() || mMeshes[meshId].refCount == 0)
            return nullptr;
        return mMeshes[meshId].source.get();
    }

    bool VirtualGeometryManager::isPageResident(uint32_t meshId, uint32_t pageIndex) const noexcept
    {
        if (meshId >= mMeshes.size() || mMeshes[meshId].refCount == 0 || pageIndex >= mMeshes[meshId].pages.size())
            return false;
        return mMeshes[meshId].pages[pageIndex].isResident;
    }

    TRefCountPtr<rhi::Buffer> VirtualGeometryManager::acquireStreamingReadbackBuffer() noexcept
    {
        TRefCountPtr<rhi::Buffer> result = mStreamingReadbackBuffers[mStreamingReadbackIndex];
        mStreamingReadbackIndex = (mStreamingReadbackIndex + 1u) % mStreamingReadbackBuffers.size();
        return result;
    }

    void VirtualGeometryManager::enqueueCompletedStreamingRequests(std::span<const VirtualGeometryStreamingRequest> requests)
    {
        if (requests.empty())
            return;
        std::lock_guard<std::mutex> lock(mReadbackMutex);
        mCompletedRequests.insert(mCompletedRequests.end(), requests.begin(), requests.end());
    }

    bool VirtualGeometryManager::evictStreamingPagesForBudget(
        uint32_t requiredFreeDwords,
        const std::unordered_set<uint64_t>& protectedDependencies)
    {
        struct EvictCandidate
        {
            uint32_t meshId;
            uint32_t pageIndex;
            uint64_t lastRequestedFrame;
        };

        bool evictedAny = false;
        std::vector<EvictCandidate> candidates;
        while (mAllocatedStreamingDwords + requiredFreeDwords > kStreamingPoolBudgetDwords)
        {
            candidates.clear();
            candidates.reserve(mResidentStreamingPages.size());
            for (const auto& [meshId, pageIndex] : mResidentStreamingPages)
            {
                if (protectedDependencies.contains((static_cast<uint64_t>(meshId) << 32u) | pageIndex))
                    continue;
                if (!canUninstallStreamingPage(meshId, pageIndex))
                    continue;
                const PageSlot& slot = mMeshes[meshId].pages[pageIndex];
                if (mCurrentFrame <= slot.lastRequestedFrame + kEvictionGracePeriodFrames)
                    continue;
                candidates.push_back({ meshId, pageIndex, slot.lastRequestedFrame });
            }

            if (candidates.empty())
                break;

            std::sort(candidates.begin(), candidates.end(),
                [](const EvictCandidate& a, const EvictCandidate& b)
                {
                    return a.lastRequestedFrame < b.lastRequestedFrame;
                });

            bool passEvicted = false;
            for (const EvictCandidate& cand : candidates)
            {
                if (mAllocatedStreamingDwords + requiredFreeDwords <= kStreamingPoolBudgetDwords)
                    break;
                if (!uninstallStreamingPage(cand.meshId, cand.pageIndex, true))
                    continue;
                evictedAny = true;
                passEvicted = true;
            }

            if (!passEvicted)
                break;
        }
        return evictedAny;
    }

    void VirtualGeometryManager::installReadyStreamingPages()
    {
        mPoolPressureBlockedInstall = false;

        {
            std::lock_guard<std::mutex> lock(mReadyMutex);
            for (ReadyStreamingPage& page : mReadyPages)
            {
                if (page.meshId < mMeshes.size())
                {
                    MeshEntry& mesh = mMeshes[page.meshId];
                    if (mesh.refCount != 0 && mesh.generation == page.generation && page.pageIndex < mesh.pages.size())
                        mesh.pages[page.pageIndex].isIORequested = false;
                }
                if (page.success && page.fixupChunk)
                    mDeferredReadyPages.push_back(std::move(page));
            }
            mReadyPages.clear();
        }

        if (mDeferredReadyPages.empty())
            return;

        // 过滤掉已过期、已卸载、已驻留或 FixupChunk 已被移走的页面。
        std::erase_if(mDeferredReadyPages, [this](const ReadyStreamingPage& page)
        {
            if (!page.fixupChunk || page.meshId >= mMeshes.size())
                return true;
            const MeshEntry& mesh = mMeshes[page.meshId];
            if (mesh.refCount == 0 || mesh.generation != page.generation || page.pageIndex >= mesh.pages.size())
                return true;
            const PageSlot& slot = mesh.pages[page.pageIndex];
            return slot.isRoot || slot.isResident;
        });

        if (mDeferredReadyPages.empty())
            return;

        std::sort(mDeferredReadyPages.begin(), mDeferredReadyPages.end(),
            [](const ReadyStreamingPage& a, const ReadyStreamingPage& b)
            {
                return a.priority > b.priority;
            });

        // 保护等待安装页所需的所有父依赖页，避免子页安装前误淘汰父页。
        std::unordered_set<uint64_t> protectedDependencies;
        protectedDependencies.reserve(mDeferredReadyPages.size() * 2u);
        for (const ReadyStreamingPage& pending : mDeferredReadyPages)
        {
            const MeshEntry& mesh = mMeshes[pending.meshId];
            if (!mesh.source || !mesh.source->geometry)
                continue;
            const vg::PagedGeometry& geometry = *mesh.source->geometry;
            if (pending.pageIndex >= geometry.pageStates.size())
                continue;
            const vg::PageState& state = geometry.pageStates[pending.pageIndex];
            for (uint32_t d = 0; d < state.dependencyCount; ++d)
            {
                const uint32_t depPage = geometry.pageDependencies[state.firstDependency + d];
                protectedDependencies.insert((static_cast<uint64_t>(pending.meshId) << 32u) | depPage);
            }
        }

        uint32_t installedCount = 0;
        uint64_t installedBytes = 0;
        uint32_t evictionExhaustedForDwords = UINT32_MAX;
        std::vector<bool> consumed(mDeferredReadyPages.size(), false);

        bool progress = true;
        while (progress && installedCount < kMaxStreamingInstallsPerFrame && installedBytes < kMaxStreamingInstallBytesPerFrame)
        {
            progress = false;
            for (size_t i = 0; i < mDeferredReadyPages.size(); ++i)
            {
                if (consumed[i])
                    continue;
                if (installedCount >= kMaxStreamingInstallsPerFrame || installedBytes >= kMaxStreamingInstallBytesPerFrame)
                    break;

                ReadyStreamingPage& ready = mDeferredReadyPages[i];
                if (!ready.fixupChunk)
                {
                    consumed[i] = true;
                    continue;
                }

                if (installedCount > 0 && installedBytes + ready.bulkSize > kMaxStreamingInstallBytesPerFrame)
                    continue;

                const uint32_t slotDwords = std::max(static_cast<uint32_t>(ready.pageWords.size()), kStreamingPageSlotDwords);
                if (mAllocatedStreamingDwords + slotDwords > kStreamingPoolBudgetDwords)
                {
                    if (slotDwords < evictionExhaustedForDwords)
                        evictStreamingPagesForBudget(slotDwords, protectedDependencies);
                    if (mAllocatedStreamingDwords + slotDwords > kStreamingPoolBudgetDwords)
                    {
                        evictionExhaustedForDwords = std::min(evictionExhaustedForDwords, slotDwords);
                        mPoolPressureBlockedInstall = true;
                        continue;
                    }
                }

                // 在淘汰之后校验父依赖是否依然全部驻留，防止装入缺父依赖的页。
                MeshEntry& mesh = mMeshes[ready.meshId];
                const vg::PagedGeometry& geometry = *mesh.source->geometry;
                const vg::PageState& state = geometry.pageStates[ready.pageIndex];
                bool depsReady = true;
                for (uint32_t d = 0; d < state.dependencyCount; ++d)
                {
                    const uint32_t depPage = geometry.pageDependencies[state.firstDependency + d];
                    if (depPage >= mesh.pages.size() || !mesh.pages[depPage].isResident)
                    {
                        depsReady = false;
                        break;
                    }
                }
                if (!depsReady)
                    continue;

                if (installParsedStreamingPage(ready))
                {
                    consumed[i] = true;
                    ++installedCount;
                    installedBytes += ready.bulkSize;
                    progress = true;
                }
                else if (!ready.fixupChunk)
                {
                    // 所有权已被移走但 Fixup 失败，丢弃该条目防止空壳跨帧重试。
                    consumed[i] = true;
                }
                else
                {
                    mPoolPressureBlockedInstall = true;
                }
            }
        }

        std::vector<ReadyStreamingPage> remaining;
        remaining.reserve(mDeferredReadyPages.size());
        for (size_t i = 0; i < mDeferredReadyPages.size(); ++i)
        {
            if (!consumed[i])
                remaining.push_back(std::move(mDeferredReadyPages[i]));
        }

        constexpr size_t kMaxDeferredReadyPages = kMaxInFlightIOPages * 2u;
        if (remaining.size() > kMaxDeferredReadyPages)
            remaining.resize(kMaxDeferredReadyPages);

        mDeferredReadyPages = std::move(remaining);
    }

    void VirtualGeometryManager::processCompletedStreamingRequests()
    {
        std::vector<VirtualGeometryStreamingRequest> requests;
        {
            std::lock_guard<std::mutex> lock(mReadbackMutex);
            if (mCompletedRequests.empty())
                return;
            requests = std::move(mCompletedRequests);
            mCompletedRequests.clear();
        }

        auto makeKey = [](uint32_t meshId, uint32_t pageIndex) -> uint64_t
        {
            return (static_cast<uint64_t>(meshId) << 32u) | pageIndex;
        };

        std::unordered_map<uint64_t, uint32_t> pendingPriorities;
        pendingPriorities.reserve(std::min<size_t>(requests.size(), 4096u));
        std::vector<std::pair<uint32_t, uint32_t>> dependencyQueue;

        for (const VirtualGeometryStreamingRequest& req : requests)
        {
            const uint32_t meshId = req.meshIdAndGen & 0xFFFFu;
            const uint32_t generation = req.meshIdAndGen >> 16u;
            if (meshId >= mMeshes.size())
                continue;

            MeshEntry& mesh = mMeshes[meshId];
            if (mesh.refCount == 0 || mesh.generation != generation)
                continue;

            const vg::PageRangeKey key{ req.pageRangeKey };
            if (key.isEmpty())
                continue;

            const uint32_t startPage = key.getStartPage();
            const uint32_t endPage = startPage + key.getPageCount();
            if (endPage > mesh.pages.size())
                continue;

            for (uint32_t pageIndex = startPage; pageIndex < endPage; ++pageIndex)
            {
                PageSlot& slot = mesh.pages[pageIndex];
                slot.lastRequestedFrame = mCurrentFrame;
                if (slot.isRoot || slot.isResident || slot.isIORequested)
                    continue;

                const uint64_t k = makeKey(meshId, pageIndex);
                auto [it, inserted] = pendingPriorities.emplace(k, req.priority);
                if (inserted)
                    dependencyQueue.emplace_back(meshId, pageIndex);
                else if (req.priority > it->second)
                    it->second = req.priority;
            }
        }

        if (pendingPriorities.empty())
            return;

        // 递归补全未驻留的父依赖页，确保父页优先级不低于子页且能先于子页安装。
        for (size_t i = 0; i < dependencyQueue.size(); ++i)
        {
            const auto [meshId, pageIndex] = dependencyQueue[i];
            const MeshEntry& mesh = mMeshes[meshId];
            const vg::PagedGeometry& geometry = *mesh.source->geometry;
            const uint32_t childPriority = pendingPriorities[makeKey(meshId, pageIndex)];
            const vg::PageState& state = geometry.pageStates[pageIndex];

            for (uint32_t d = 0; d < state.dependencyCount; ++d)
            {
                const uint32_t depPage = geometry.pageDependencies[state.firstDependency + d];
                if (depPage >= mesh.pages.size())
                    continue;

                const PageSlot& depSlot = mesh.pages[depPage];
                if (depSlot.isRoot || depSlot.isResident || depSlot.isIORequested)
                    continue;

                const uint64_t depKey = makeKey(meshId, depPage);
                auto [it, inserted] = pendingPriorities.emplace(depKey, childPriority);
                if (inserted)
                    dependencyQueue.emplace_back(meshId, depPage);
                else if (childPriority > it->second)
                    it->second = childPriority;
            }
        }

        // 更新已驻留/延迟队列中同页的优先级，避免重复提交 IO。
        for (ReadyStreamingPage& deferred : mDeferredReadyPages)
        {
            const uint64_t k = makeKey(deferred.meshId, deferred.pageIndex);
            if (auto it = pendingPriorities.find(k); it != pendingPriorities.end())
            {
                deferred.priority = std::max(deferred.priority, it->second);
                pendingPriorities.erase(it);
            }
        }

        if (pendingPriorities.empty())
            return;

        struct IOCandidate
        {
            uint32_t meshId;
            uint32_t pageIndex;
            uint32_t priority;
        };
        std::vector<IOCandidate> candidates;
        candidates.reserve(pendingPriorities.size());
        for (const auto& [k, priority] : pendingPriorities)
            candidates.push_back({ static_cast<uint32_t>(k >> 32u), static_cast<uint32_t>(k & 0xFFFFFFFFu), priority });

        std::sort(candidates.begin(), candidates.end(),
            [](const IOCandidate& a, const IOCandidate& b)
            {
                return a.priority > b.priority;
            });

        for (const IOCandidate& cand : candidates)
        {
            if (mInFlightIOCount.load(std::memory_order_relaxed) >= kMaxInFlightIOPages)
                break;

            MeshEntry& mesh = mMeshes[cand.meshId];
            if (mesh.refCount == 0 || cand.pageIndex >= mesh.pages.size())
                continue;

            PageSlot& slot = mesh.pages[cand.pageIndex];
            if (slot.isRoot || slot.isResident || slot.isIORequested)
                continue;

            const vg::PagedGeometry& geometry = *mesh.source->geometry;
            const vg::PageState& state = geometry.pageStates[cand.pageIndex];
            const vg::StreamingSource& streaming = mesh.source->streaming;
            if (streaming.size == 0 || state.bulkSize < state.pageSize || state.pageSize % 4 != 0
                || uint64_t(state.bulkOffset) + state.bulkSize > streaming.size)
            {
                continue;
            }

            slot.isIORequested = true;
            mInFlightIOCount.fetch_add(1u, std::memory_order_relaxed);

            std::weak_ptr<bool> alive = mAliveGuard;
            const uint32_t generation = mesh.generation;
            const std::filesystem::path filePath = streaming.path;
            const uint64_t fileOffset = streaming.offset + state.bulkOffset;
            const uint32_t bulkSize = state.bulkSize;
            const uint32_t pageSize = state.pageSize;

            mStreamingIOPool.submit(
                [this, alive, meshId = cand.meshId, generation, pageIndex = cand.pageIndex,
                 priority = cand.priority, filePath, fileOffset, bulkSize, pageSize]()
                {
                    ReadyStreamingPage ready;
                    ready.meshId = meshId;
                    ready.generation = generation;
                    ready.pageIndex = pageIndex;
                    ready.priority = priority;
                    ready.bulkSize = bulkSize;

                    std::vector<uint8_t> rawBytes;
                    if (readFileRange(filePath, fileOffset, bulkSize, rawBytes))
                    {
                        const uint32_t chunkSize = bulkSize - pageSize;
                        auto fixupChunk = std::make_unique<ParsedFixupChunk>();
                        if (parseFixupChunk(std::span<const uint8_t>(rawBytes.data(), chunkSize), *fixupChunk))
                        {
                            std::vector<uint32_t> pageWords(pageSize / 4u);
                            std::memcpy(pageWords.data(), rawBytes.data() + chunkSize, pageSize);

                            uint32_t meshletCount = 0;
                            std::vector<uint32_t> meshletFlags;
                            if (extractMeshletFlags(pageWords, meshletCount, meshletFlags))
                            {
                                ready.meshletCount = meshletCount;
                                ready.fixupChunk = std::move(fixupChunk);
                                ready.pageWords = std::move(pageWords);
                                ready.meshletFlags = std::move(meshletFlags);
                                ready.success = true;
                            }
                        }
                    }

                    if (!alive.expired())
                    {
                        std::lock_guard<std::mutex> lock(mReadyMutex);
                        mReadyPages.push_back(std::move(ready));
                    }
                    mInFlightIOCount.fetch_sub(1u, std::memory_order_relaxed);
                }
            );
        }
    }

    void VirtualGeometryManager::prepare(rhi::CommandList& cmdList)
    {
        ++mCurrentFrame;
        // 先消费 GPU 回读刷新热页的 lastRequestedFrame，再执行安装与淘汰，避免误杀当前帧在用页。
        processCompletedStreamingRequests();
        installReadyStreamingPages();
        flushFrameFixupUploads();

        const float poolUsage = static_cast<float>(mAllocatedStreamingDwords) / static_cast<float>(kStreamingPoolBudgetDwords);
        if (mPoolPressureBlockedInstall)
            mDynamicPixelErrorScale = std::min(mDynamicPixelErrorScale * 1.1f, 8.0f);
        else if (poolUsage < 0.85f && mDynamicPixelErrorScale > 1.0f)
            mDynamicPixelErrorScale = std::max(mDynamicPixelErrorScale * 0.99f, 1.0f);

        mPagePool.prepare(cmdList);
        mPageTable.prepare(cmdList);
        mHierarchyNodes.prepare(cmdList);
        mMeshTable.prepare(cmdList);
        mInstanceTable.prepare(cmdList);
    }

    bool VirtualGeometryManager::hasPendingUploads() const noexcept
    {
        return mPagePool.hasPendingUploads() || mPageTable.hasPendingUploads() || mHierarchyNodes.hasPendingUploads()
            || mMeshTable.hasPendingUploads();
    }

    uint32_t VirtualGeometryManager::getMaxHierarchyDepth() const noexcept
    {
        uint32_t depth = 0;
        for (const MeshEntry& mesh : mMeshes)
        {
            if (mesh.refCount != 0)
                depth = std::max(depth, mesh.hierarchyDepth);
        }
        return depth;
    }
}
