#include <Renderer/Proxy/SceneProxy.h>
#include <Renderer/Proxy/Drawable/MeshRenderProxy.h>
#include <Renderer/Proxy/CameraProxy.h>
#include <Renderer/Proxy/Drawable/DecalRenderProxy.h>
#include <Renderer/Proxy/Light/DirectionalLightProxy.h>
#include <Renderer/Lumen/GlobalDistanceField.h>
#include <Renderer/Proxy/Drawable/GlobeRenderProxy.h>
#include <Renderer/Proxy/Drawable/GSplatRenderProxy.h>
#include <Renderer/Proxy/Drawable/QuadRenderProxy.h>
#include <Renderer/RendererContext.h>
#include <Renderer/Proxy/Environment/SkyLightProxy.h>

#include <span>
#include <vector>

namespace hyp
{
    SceneProxy::SceneProxy(uint32_t sceneId, const rhi::Buffer& indicesBuffer) :
        mSceneId(sceneId),
        mIndicesBuffer(&indicesBuffer)
    {
        auto& device = getRenderBackend().getDevice();

        {
            rhi::BufferDesc bufferDesc;
            bufferDesc.size = kBaseInstanceCount * sizeof(InstanceData);
            bufferDesc.usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst;
            mInstanceDataBuffer = device.createBuffer(bufferDesc, rhi::MemoryType::Gpu_Only);
        }

        {
            rhi::BufferDesc bufferDesc;
            bufferDesc.size = kBaseLightCount * sizeof(LightData);
            bufferDesc.usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst;
            mLightDataBuffer = device.createBuffer(bufferDesc, rhi::MemoryType::Gpu_Only);
        }

        {
            rhi::BufferDesc bufferDesc;
            bufferDesc.size = kBaseMeshInstanceCount * sizeof(MeshInstanceData);
            bufferDesc.usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Transfer_Dst;
            mMeshInstanceDataBuffer = device.createBuffer(bufferDesc, rhi::MemoryType::Gpu_Only);
        }

        auto& bindGroupLayoutCache = getRenderBackend().getBindGroupLayoutCache();

        rhi::BufferBindingInfo instanceDataBinding;
        instanceDataBinding.buffer = mInstanceDataBuffer.get();
        instanceDataBinding.offset = 0;
        instanceDataBinding.range = kBaseInstanceCount * sizeof(InstanceData);

        mInstanceDataBindGroup = device.createBindGroup(*RendererContext::createInstanceDataBindGroupLayout(bindGroupLayoutCache));
        rhi::BindGroupEntry instanceDataEntry = {};
        instanceDataEntry.binding = 0;
        instanceDataEntry.type = rhi::BindingType::Storage_Buffer;
        instanceDataEntry.buffers = { &instanceDataBinding, 1 };
        mInstanceDataBindGroup->update({ &instanceDataEntry, 1 });

        mStaticMeshBindGroup = device.createBindGroup(*RendererContext::createStaticMeshBindGroupLayout(bindGroupLayoutCache));
        RendererContext::writeVertexLayoutBuffers(*mStaticMeshBindGroup, getVertexLayoutBuffers(VertexLayoutType::Static_Mesh));

        mDecalBindGroup = device.createBindGroup(*RendererContext::createDecalBindGroupLayout(bindGroupLayoutCache));
        RendererContext::writeVertexLayoutBuffers(*mDecalBindGroup, getVertexLayoutBuffers(VertexLayoutType::Decal));
    }

    SceneProxy::~SceneProxy() noexcept
    {
        assert(mStaticMeshRenderProxies.empty() && mSkeletalMeshRenderProxies.empty() && mSplineMeshRenderProxies.empty() && mQuadRenderProxies.empty() && mGlobeRenderProxies.empty() && mGSplatRenderProxies.empty()
            && mCameraProxies.empty() && mDirectionalLightProxies.empty() && mLocalLightProxies.empty()
            && mAtmosphereProxies.empty() && mVolumetricCloudProxies.empty() && mSkyLightProxies.empty() && mSkyBackgroundProxies.empty()
            && "场景元素的 proxy 必须先于 SceneProxy 销毁");

        getRenderBackend().getDeferredTaskQueue().push(
            [instanceDataBuffer = std::move(mInstanceDataBuffer),
            lightDataBuffer = std::move(mLightDataBuffer),
            meshInstanceDataBuffer = std::move(mMeshInstanceDataBuffer),
            instanceDataBindGroup = std::move(mInstanceDataBindGroup),
            staticMeshBindGroup = std::move(mStaticMeshBindGroup),
            decalBindGroup = std::move(mDecalBindGroup)
            ]() mutable
            {
                decalBindGroup = nullptr;
                staticMeshBindGroup = nullptr;
                instanceDataBindGroup = nullptr;
                lightDataBuffer = nullptr;
                instanceDataBuffer = nullptr;
                meshInstanceDataBuffer = nullptr;
            },
            kMaxFramesInFlight
        );
    }

    void SceneProxy::markInstanceDataUpdated(uint32_t instanceIndex) noexcept
    {
        mInstanceData.markUpdated(instanceIndex);
    }

    bool SceneProxy::isInstanceTransformUpdated(uint32_t instanceIndex) const noexcept
    {
        uint32_t wordIndex = instanceIndex / 64;
        assert(wordIndex < mInstanceTransformUpdatedBitset.size());
        return (mInstanceTransformUpdatedBitset[wordIndex] & (1ull << (instanceIndex % 64))) != 0;
    }

    void SceneProxy::markInstanceTransformUpdated(uint32_t instanceIndex) noexcept
    {
        markInstanceDataUpdated(instanceIndex);
        uint32_t wordIndex = instanceIndex / 64;
        assert(wordIndex < mInstanceTransformUpdatedBitset.size());
        mInstanceTransformUpdatedBitset[wordIndex] |= 1ull << (instanceIndex % 64);
    }

    void SceneProxy::markLightDataUpdated(uint32_t lightIndex) noexcept
    {
        mLightData.markUpdated(lightIndex);
    }

    void SceneProxy::markMeshInstanceDataUpdated(uint32_t meshInstanceIndex) noexcept
    {
        mMeshInstanceData.markUpdated(meshInstanceIndex);
    }

    uint32_t SceneProxy::acquireMeshInstanceIndex()
    {
        return mMeshInstanceData.acquire();
    }

    void SceneProxy::releaseMeshInstanceIndex(uint32_t meshInstanceIndex) noexcept
    {
        mMeshInstanceData.release(meshInstanceIndex);
    }

    Boxd SceneProxy::getSceneBounds() const noexcept
    {
        updateBoundsIfDirty(Mobility::Static);
        updateBoundsIfDirty(Mobility::Dynamic);
        return mStaticBounds + mDynamicBounds;
    }

    void SceneProxy::markBoundsDirty(Mobility mobility) const noexcept
    {
        if (mobility == Mobility::Static)
            mStaticBoundsDirty = true;
        else
            mDynamicBoundsDirty = true;
    }

    void SceneProxy::setLumenEnabled(bool enabled) noexcept
    {
        if (mLumenEnabled == enabled)
            return;
        mLumenEnabled = enabled;

        if (enabled)
        {
            for (CameraProxy* cameraProxy : mCameraProxies)
                cameraProxy->getGlobalDistanceField().markAllDirty();
        }
    }

    void SceneProxy::markGlobalDistanceFieldDirty(Boxd instanceWorldBounds, Mobility mobility) const noexcept
    {
        if (!mLumenEnabled)
            return;

        for (CameraProxy* cameraProxy : mCameraProxies)
            cameraProxy->getGlobalDistanceField().markModified(instanceWorldBounds, mobility);
    }

    void SceneProxy::updateBoundsIfDirty(Mobility mobility) const noexcept
    {
        bool& dirty = mobility == Mobility::Static ? mStaticBoundsDirty : mDynamicBoundsDirty;
        if (!dirty)
            return;

        Boxd& bounds = mobility == Mobility::Static ? mStaticBounds : mDynamicBounds;
        bounds = Boxd();
        auto include = [&](const DrawableProxy* drawable)
        {
            if (drawable->getMobility() == mobility)
                bounds += drawable->getBoundingBox();
        };
        forEachMeshRenderProxy(include);
        for (const QuadRenderProxy* quad : mQuadRenderProxies)
            include(quad);
        for (const DecalRenderProxy* decal : mDecalRenderProxies)
            include(decal);
        for (const GSplatRenderProxy* gsplat : mGSplatRenderProxies)
            include(gsplat);
        dirty = false;
    }

    SkyBackgroundProxy* SceneProxy::getActiveSkyBackgroundProxy() const noexcept
    {
        for (SkyBackgroundProxy* proxy : mSkyBackgroundProxies)
        {
            if (proxy->isVisible() && proxy->getMaterial())
                return proxy;
        }
        return nullptr;
    }

    void SceneProxy::selectSunLights(bool requireAffectAtmosphere, DirectionalLightProxy* (&sunLights)[2]) const noexcept
    {
        sunLights[0] = nullptr;
        sunLights[1] = nullptr;
        for (auto* candidate : mDirectionalLightProxies)
        {
            uint32_t sunLightIndex = candidate->getAtmosphereSunLightIndex();
            if (!candidate->isVisible() ||
                (requireAffectAtmosphere && !candidate->isAffectAtmosphere()) ||
                sunLightIndex >= 2)
                continue;

            auto*& selected = sunLights[sunLightIndex];
            if (!selected)
            {
                selected = candidate;
                continue;
            }

            float candidateIntensitySqr = Math::lengthSqr(candidate->getIntensity());
            float selectedIntensitySqr = Math::lengthSqr(selected->getIntensity());
            if (candidateIntensitySqr > selectedIntensitySqr + 1e-6f)
            {
                selected = candidate;
            }
        }
    }

    AtmosphereProxy* SceneProxy::getActiveAtmosphereProxy() const noexcept
    {
        for (AtmosphereProxy* proxy : mAtmosphereProxies)
        {
            if (proxy->isVisible())
                return proxy;
        }
        return nullptr;
    }

    VolumetricCloudProxy* SceneProxy::getActiveVolumetricCloudProxy() const noexcept
    {
        for (VolumetricCloudProxy* proxy : mVolumetricCloudProxies)
        {
            if (proxy->isVisible() && proxy->getMaterial())
                return proxy;
        }
        return nullptr;
    }

    SkyLightProxy* SceneProxy::getActiveSkyLightProxy() const noexcept
    {
        SkyLightProxy* selected = nullptr;
        for (SkyLightProxy* candidate : mSkyLightProxies)
        {
            if (!candidate->isVisible())
                continue;

            if (!selected || candidate->getIntensity() > selected->getIntensity() + 1e-6f)
                selected = candidate;
        }
        return selected;
    }

    void SceneProxy::setGSplatRenderProxySplatData(GSplatRenderProxy* gsplatRenderProxy, std::vector<GPUSplatData>&& gpuSplatData)
    {
        auto it = std::find(mGSplatRenderProxies.begin(), mGSplatRenderProxies.end(), gsplatRenderProxy);
        if (it == mGSplatRenderProxies.end())
            return;

        if (!mGSplatScene)
        {
            mGSplatScene = std::make_unique<GSplatScene>(getRenderBackend());
        }

        mGSplatScene->removeGSplat(gsplatRenderProxy->getGSplatId());
        uint32_t instanceIndex = gsplatRenderProxy->getInstanceIndex();
        for (auto& splat : gpuSplatData)
        {
            splat.instanceIndex = instanceIndex;
        }
        uint32_t gsplatId = mGSplatScene->addGSplat(std::move(gpuSplatData));
        gsplatRenderProxy->setGSplatId(gsplatId);
    }

    void SceneProxy::clearGSplatRenderProxySplatData(GSplatRenderProxy* gsplatRenderProxy)
    {
        if (!mGSplatScene)
            return;

        mGSplatScene->removeGSplat(gsplatRenderProxy->getGSplatId());
        if (mGSplatRenderProxies.empty())
            mGSplatScene = nullptr;
    }

    void SceneProxy::releaseVirtualGeometryManager()
    {
        getRenderBackend().getDeferredTaskQueue().push(
            [manager = std::shared_ptr<VirtualGeometryManager>(std::move(mVirtualGeometryManager))]() mutable
            {
                manager = nullptr;
            },
            kMaxFramesInFlight
        );
    }

    void SceneProxy::setStaticMeshRenderProxyVirtualGeometry(StaticMeshRenderProxy* staticMeshRenderProxy, std::shared_ptr<const vg::MeshSource> source)
    {
        if (!mVirtualGeometryManager)
        {
            mVirtualGeometryManager = std::make_unique<VirtualGeometryManager>(getRenderBackend());
        }

        const uint32_t oldInstanceId = staticMeshRenderProxy->getVirtualGeometryInstanceId();
        const uint32_t newInstanceId = mVirtualGeometryManager->addInstance(
            staticMeshRenderProxy->getInstanceIndex(),
            std::move(source),
            staticMeshRenderProxy->getVirtualGeometryReceiveDecals(),
            staticMeshRenderProxy->getVirtualGeometryCastShadow(),
            staticMeshRenderProxy->getVirtualGeometryDoubleSidedMask(),
            staticMeshRenderProxy->getVirtualGeometryMaskedMask());
        if (oldInstanceId != VirtualGeometryManager::kInvalidInstanceId)
            mVirtualGeometryManager->removeInstance(oldInstanceId);
        staticMeshRenderProxy->setVirtualGeometryInstanceId(newInstanceId);

        if (mVirtualGeometryManager->getInstanceCount() == 0)
            releaseVirtualGeometryManager();
    }

    void SceneProxy::clearStaticMeshRenderProxyVirtualGeometry(StaticMeshRenderProxy* staticMeshRenderProxy)
    {
        const uint32_t instanceId = staticMeshRenderProxy->getVirtualGeometryInstanceId();
        if (!mVirtualGeometryManager || instanceId == VirtualGeometryManager::kInvalidInstanceId)
            return;

        mVirtualGeometryManager->removeInstance(instanceId);
        staticMeshRenderProxy->setVirtualGeometryInstanceId(VirtualGeometryManager::kInvalidInstanceId);
        if (mVirtualGeometryManager->getInstanceCount() == 0)
            releaseVirtualGeometryManager();
    }

    void SceneProxy::update()
    {
        if (mGlobeManager)
            mGlobeManager->update();

        // 唯一的创建入口: mLumenEnabled 是显式开关(见 setLumenEnabled 的注释)
        if (mLumenEnabled && !mLumenScene)
        {
            mLumenScene = std::make_unique<LumenScene>(getRenderBackend());
        }

        if (!mLumenScene)
            return;

        if (!mLumenEnabled)
            return;

        // card 分页/GDF cascade 的决策已经下放给 CardCapturePass/GlobalDistanceFieldCompositePass
        // 自己的 builder——这里只剩阴影候选剔选还没有专属 pass 可以挂, 暂时留在这里直接调用。
        // referenceOrigin 固定用第一个相机(跟 CardDirectLightingPass 点/聚光阴影固定用主相机
        // GDF 是同一个简化, 见 Lumen_GI_Roadmap.md), 没有相机时退化用世界原点——这种情况下
        // mCameraProxies 为空, updateDirectLightingShadowCandidates() 内部会直接整体跳过
        WorldCoord referenceOrigin;
        if (!mCameraProxies.empty())
        {
            referenceOrigin.fromDouble3(mCameraProxies[0]->getWorldPosition());
        }
        mLumenScene->updateDirectLightingShadowCandidates(mStaticMeshRenderProxies,mCameraProxies, mDirectionalLightProxies, referenceOrigin);

        // 把每盏方向光刚算出来的 tile grid 在共享 buffer 里的偏移写回它的 LightData——
        // LumenScene 故意不持有 SceneProxy(只接收它需要的那几个 span), 这份"写回调用方
        // 的数据"的职责因此落在这里, 不是 LumenScene 自己的事
        for (DirectionalLightProxy* directionalLightProxy : mDirectionalLightProxies)
        {
            const LumenScene::DirectLightingShadowTileGrid* tileGrid =
                mLumenScene->getDirectLightingShadowTileGrid(directionalLightProxy);
            uint32_t lightIndex = directionalLightProxy->getLightIndex();
            uint32_t newOffset = tileGrid ? tileGrid->gpuBufferOffset : kInvalidSurfaceCacheAtlasPageIndex;
            if (getLightData(lightIndex).shadowTileGridOffset != newOffset)
            {
                getLightData(lightIndex).shadowTileGridOffset = newOffset;
                markLightDataUpdated(lightIndex);
            }
        }
    }

    SkinningManager& SceneProxy::getOrCreateSkinningManager()
    {
        if (!mSkinningManager)
        {
            mSkinningManager = std::make_unique<SkinningManager>(getRenderBackend(), kBaseSkinningMatrixCapacity, getMeshSceneBuffers());
        }
        return *mSkinningManager;
    }

    std::vector<const rhi::Buffer*> SceneProxy::getVertexLayoutBuffers(VertexLayoutType vertexLayoutType) const
    {
        switch (vertexLayoutType)
        {
        case VertexLayoutType::Static_Mesh:
        {
            const std::array<const rhi::Buffer*, 3> buffers = getMeshSceneBuffers();
            return std::vector<const rhi::Buffer*>(buffers.begin(), buffers.end());
        }
        case VertexLayoutType::Decal:
        {
            const std::array<const rhi::Buffer*, 2> buffers = getCommonSceneBuffers();
            return std::vector<const rhi::Buffer*>(buffers.begin(), buffers.end());
        }
        case VertexLayoutType::Skeletal_Mesh:
            assert(mSkinningManager);
            return mSkinningManager->getBuffers(getMeshSceneBuffers());
        case VertexLayoutType::Quad:
            assert(mQuadManager);
            return mQuadManager->getBuffers(getCommonSceneBuffers());
        case VertexLayoutType::Spline_Mesh:
            assert(mSplineManager);
            return mSplineManager->getBuffers(getMeshSceneBuffers());
        case VertexLayoutType::Globe:
            assert(mGlobeManager);
            return mGlobeManager->getBuffers(getCommonSceneBuffers());
        case VertexLayoutType::Unknown:
            break;
        }
        assert(false && "Invalid VertexLayoutType");
        return {};
    }

    QuadManager& SceneProxy::getOrCreateQuadManager()
    {
        if (!mQuadManager)
        {
            mQuadManager = std::make_unique<QuadManager>(
                getRenderBackend(), kBaseQuadElementCapacity, kBaseQuadInstanceCapacity, getCommonSceneBuffers());
        }
        return *mQuadManager;
    }

    SplineManager& SceneProxy::getOrCreateSplineManager()
    {
        if (!mSplineManager)
        {
            mSplineManager = std::make_unique<SplineManager>(getRenderBackend(), kBaseSplineWordCapacity, getMeshSceneBuffers());
        }
        return *mSplineManager;
    }

    GlobeManager& SceneProxy::getOrCreateGlobeManager()
    {
        if (!mGlobeManager)
        {
            mGlobeManager = std::make_unique<GlobeManager>(getRenderBackend(), getCommonSceneBuffers());
        }
        return *mGlobeManager;
    }

    void SceneProxy::prepare(rhi::CommandList& cmdList)
    {
        if (mLumenScene)
        {
            SurfaceCacheAtlas& surfaceCacheAtlas = mLumenScene->getSurfaceCacheAtlas();
            surfaceCacheAtlas.prepare(cmdList);
            surfaceCacheAtlas.flushCardPageTableUploads(cmdList);
        }

        if (mSkinningManager)
        {
            mSkinningManager->prepare(cmdList);

            mSkinningBaseChanges.clear();
            mSkinningManager->takeBaseChanges(mSkinningBaseChanges);
            for (const SkinningManager::BaseChange& change : mSkinningBaseChanges)
            {
                MeshInstanceData& meshInstanceData = mMeshInstanceData[change.ownerId];
                meshInstanceData.boneMatrixRangeBase = change.currentBase;
                meshInstanceData.prevBoneMatrixRangeBase = change.prevBase;
                markMeshInstanceDataUpdated(change.ownerId);
            }
        }

        if (mQuadManager)
            mQuadManager->prepare(cmdList);

        if (mSplineManager)
            mSplineManager->prepare(cmdList);

        if (mGlobeManager)
            mGlobeManager->prepare(cmdList);

        if (mVirtualGeometryManager)
            mVirtualGeometryManager->prepare(cmdList);

        auto& stagingAllocator = getRenderBackend().getStagingAllocator();

        // 上一帧发生过 Transform 变化、但本帧没有继续变化的实例，需要补写一次
        // prev=current，让其 Velocity 从本帧开始稳定回到 0。这里只标通用上传脏位，不能再标
        // Transform 脏位，否则该实例会每帧反复进入这个分支并永久上传。
        for (uint32_t wordIndex = 0; wordIndex < mPrevInstanceTransformUpdatedBitset.size(); ++wordIndex)
        {
            uint64_t resetWord = mPrevInstanceTransformUpdatedBitset[wordIndex]
                & ~mInstanceTransformUpdatedBitset[wordIndex];
            while (resetWord != 0)
            {
                uint32_t bitIndex = static_cast<uint32_t>(std::countr_zero(resetWord));
                uint32_t instanceIndex = wordIndex * 64 + bitIndex;
                auto& instanceData = mInstanceData[instanceIndex];
                instanceData.prevObjectToWorld = instanceData.objectToWorld;
                markInstanceDataUpdated(instanceIndex);

                resetWord &= resetWord - 1;
            }
        }

        struct TableUpload
        {
            std::vector<std::pair<size_t, size_t>> ranges;
            size_t elementSize;
            uint8_t* srcData;
            rhi::Buffer* dstBuffer;
        };

        TableUpload tableUploads[] = {
            { mInstanceData.generateUpdateRanges(), sizeof(InstanceData), reinterpret_cast<uint8_t*>(mInstanceData.data()), mInstanceDataBuffer.get() },
            { mLightData.generateUpdateRanges(), sizeof(LightData), reinterpret_cast<uint8_t*>(mLightData.data()), mLightDataBuffer.get() },
            { mMeshInstanceData.generateUpdateRanges(), sizeof(MeshInstanceData), reinterpret_cast<uint8_t*>(mMeshInstanceData.data()), mMeshInstanceDataBuffer.get() },
        };

        auto makeBarrier = [](rhi::Buffer* buffer, rhi::ResourceState oldState, rhi::ResourceState newState)
        {
            rhi::BufferBarrier barrier;
            barrier.buffer = buffer;
            barrier.offset = 0;
            barrier.size = rhi::kWholeBuffer;
            barrier.oldState = oldState;
            barrier.newState = newState;
            return barrier;
        };

        std::vector<rhi::BufferBarrier> preBarriers;
        for (const TableUpload& upload : tableUploads)
        {
            if (!upload.ranges.empty())
            {
                preBarriers.push_back(makeBarrier(upload.dstBuffer, rhi::ResourceState::Shader_Storage_Read, rhi::ResourceState::Transfer_Dst));
            }
        }

        if (!preBarriers.empty())
        {
            cmdList.insertBarriers(preBarriers);
        }

        std::vector<rhi::BufferBarrier> postBarriers;
        for (const TableUpload& upload : tableUploads)
        {
            if (!upload.ranges.empty())
            {
                uploadData(cmdList, upload.ranges, upload.elementSize, upload.srcData, upload.dstBuffer, stagingAllocator);
                postBarriers.push_back(makeBarrier(upload.dstBuffer, rhi::ResourceState::Transfer_Dst, rhi::ResourceState::Shader_Storage_Read));
            }
        }

        mInstanceData.clearUpdated();
        mLightData.clearUpdated();
        mMeshInstanceData.clearUpdated();

        if (!postBarriers.empty())
        {
            cmdList.insertBarriers(postBarriers);
        }

        // previous 只继承本帧的真实 Transform 变化；上面生成的 prev=current 修正只存在于
        // mInstanceData 的上传脏位中，因此不会被带到下一帧形成循环上传。
        mPrevInstanceTransformUpdatedBitset.swap(mInstanceTransformUpdatedBitset);
        std::fill(mInstanceTransformUpdatedBitset.begin(), mInstanceTransformUpdatedBitset.end(), 0);

        DirectionalLightProxy* mainLights[2];
        selectSunLights(false, mainLights);
        for (uint32_t i = 0; i < 2; ++i)
        {
            mMainLightDirections[i] = mainLights[i] ? -mainLights[i]->getDirection() : float3(0, 0, 1);
            mMainLightIntensities[i] = mainLights[i] ? mainLights[i]->getIntensity() : float3(0);
        }

        if (AtmosphereProxy* activeAtmosphere = getActiveAtmosphereProxy())
        {
            DirectionalLightProxy* sunLights[2];
            selectSunLights(true, sunLights);

            for (uint32_t i = 0; i < 2; ++i)
            {
                float3 direction = sunLights[i] ? -sunLights[i]->getDirection() : float3(0, 0, 1);
                float3 intensity = sunLights[i] ? sunLights[i]->getIntensity() : float3(0);

                activeAtmosphere->setSunLight(i, direction, intensity);
            }

            activeAtmosphere->prepare(cmdList);
        }

        if (VolumetricCloudProxy* activeCloud = getActiveVolumetricCloudProxy())
            activeCloud->prepare(cmdList);

        if (SkyLightProxy* activeSkyLight = getActiveSkyLightProxy())
            activeSkyLight->prepare(cmdList);

        if (mGSplatScene)
        {
            mGSplatScene->prepare(cmdList);
        }
    }

    std::vector<SceneViewGroup> SceneProxy::gatherSceneViewGroups(ViewDataManager& viewDataManager) const
    {
        std::vector<SceneViewGroup> sceneViewGroups;

        // extent 为 0 表示相机当前不输出, 此时宽高比是 0/0, 投影矩阵会带 NaN
        std::vector<const CameraProxy*> activeCameraProxies;
        activeCameraProxies.reserve(mCameraProxies.size());
        for (CameraProxy* cameraProxy : mCameraProxies)
        {
            if (!cameraProxy->isViewportEmpty())
                activeCameraProxies.push_back(cameraProxy);
        }

        size_t expectedSceneViewCount = mDirectionalLightProxies.size() * activeCameraProxies.size() + activeCameraProxies.size();
        sceneViewGroups.reserve(expectedSceneViewCount);
        for (auto directionalLightProxy : mDirectionalLightProxies)
        {
            if (!directionalLightProxy->isVisible() || !directionalLightProxy->isCastShadows())
                continue;

            auto shadowSceneViewGroups = directionalLightProxy->getShadowSceneViewGroups(activeCameraProxies, viewDataManager);

            sceneViewGroups.insert(
                sceneViewGroups.end(),
                std::make_move_iterator(shadowSceneViewGroups.begin()),
                std::make_move_iterator(shadowSceneViewGroups.end())
            );
        }
        for (const CameraProxy* cameraProxy : activeCameraProxies)
        {
            sceneViewGroups.emplace_back(cameraProxy->getSceneViewGroup());
        }
        return sceneViewGroups;
    }

    uint32_t SceneProxy::acquireInstanceIndex()
    {
        uint32_t instanceIndex = mInstanceData.acquire();
        size_t bitsetWordCount = (mInstanceData.size() + 64 - 1) / 64;
        mInstanceTransformUpdatedBitset.resize(bitsetWordCount, 0);
        mPrevInstanceTransformUpdatedBitset.resize(bitsetWordCount, 0);
        return instanceIndex;
    }

    void SceneProxy::releaseInstanceIndex(uint32_t instanceIndex)
    {
        uint32_t wordIndex = instanceIndex / 64;
        uint64_t bit = 1ull << (instanceIndex % 64);
        assert(wordIndex < mInstanceTransformUpdatedBitset.size());
        mInstanceTransformUpdatedBitset[wordIndex] &= ~bit;
        mPrevInstanceTransformUpdatedBitset[wordIndex] &= ~bit;
        getInstanceData(instanceIndex).flags = InstanceFlags::None;
        markInstanceDataUpdated(instanceIndex);
        mInstanceData.release(instanceIndex);
    }

    uint32_t SceneProxy::acquireLightIndex()
    {
        return mLightData.acquire();
    }

    void SceneProxy::releaseLightIndex(uint32_t lightIndex)
    {
        mLightData.release(lightIndex);
    }

    void SceneProxy::uploadData(
        rhi::CommandList& cmdList,
        std::span<const std::pair<size_t, size_t>> updatedRanges,
        size_t elementSize,
        uint8_t* srcData,
        rhi::Buffer* dstBuffer,
        StagingAllocator& stagingAllocator
    )
    {
        std::vector<rhi::BufferCopyRegion> bufferCopyRegions;
        bufferCopyRegions.reserve(updatedRanges.size());
        size_t totalSize = 0;
        for (auto& range : updatedRanges)
        {
            totalSize += range.second * elementSize;
        }
        auto allocation = stagingAllocator.forceAllocate(totalSize);
        size_t srcOffset = 0;
        for (auto& range : updatedRanges)
        {
            auto& copyRegion = bufferCopyRegions.emplace_back();
            size_t rangeSize = range.second * elementSize;
            copyRegion.srcOffset = allocation.offset + srcOffset;
            copyRegion.dstOffset = range.first * elementSize;
            copyRegion.size = rangeSize;
            std::memcpy((uint8_t*)(allocation.mappedData) + srcOffset, srcData + range.first * elementSize, rangeSize);
            srcOffset += rangeSize;
        }
        cmdList.copyBuffer(allocation.buffer, dstBuffer, bufferCopyRegions);
    }

}
