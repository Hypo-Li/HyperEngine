#include "GlobeRenderer.h"
#include "../../Framework/Entity.h"
#include "../../Framework/Scene.h"
#include "../../Context.h"

#include <Core/Common/LogSystem.h>
#include <Core/Geospatial/Globe/FileGlobeTileFetcher.h>
#include <Core/Geospatial/GeoMath.h>
#include <Core/Geospatial/Globe/NetworkGlobeTileFetcher.h>
#include <Core/Geospatial/Globe/GlobeTileAddressTemplate.h>
#include <RenderBase/RenderFrontend.h>
#include <RenderBase/Proxy/GeometryProxy.h>
#include <Renderer/Globe/GlobeLayer.h>
#include <Renderer/Globe/GlobeManager.h>
#include <Renderer/Proxy/Drawable/GlobeRenderProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <future>

namespace hyp
{
    REGISTER_CLASS(GlobeRenderer)

    namespace
    {
        constexpr double kBoundingMarginMeters = 10000.0;
        constexpr float kElevationMarginMeters = 10000.0f;

        Boxd computeLocalBoundingBox(float elevationExaggeration)
        {
            const Ellipsoid ellipsoid = Ellipsoid::wgs84();
            const double margin = kBoundingMarginMeters * std::max(1.0, std::abs(static_cast<double>(elevationExaggeration)));
            const double equatorial = ellipsoid.semiMajorAxis + margin;
            const double polar = ellipsoid.getSemiMinorAxis() + margin;
            return Boxd(double3(-equatorial, -equatorial, -polar), double3(equatorial, equatorial, polar));
        }

        GlobeTileSelectorSettings makeSelectorSettings(float maxScreenSpaceError, int maxLevel, int maxVisibleTiles, int tileResolution)
        {
            GlobeTileSelectorSettings selector;
            selector.maxScreenSpaceError = maxScreenSpaceError;
            selector.maxLevel = static_cast<uint32_t>(std::max(maxLevel, 0));
            selector.maxVisibleTiles = static_cast<uint32_t>(std::max(maxVisibleTiles, 1));
            selector.tileResolution = static_cast<uint32_t>(std::max(tileResolution, 1));
            selector.elevationMargin = kElevationMarginMeters;
            return selector;
        }

        std::string deriveFormatKey(const std::string& text)
        {
            const size_t dot = text.find_last_of('.');
            const size_t separator = text.find_last_of("/\\}");
            if (dot == std::string::npos || (separator != std::string::npos && dot < separator))
                return {};

            std::string key = text.substr(dot + 1);
            if (key.empty() || key.size() > 8)
                return {};
            for (char& character : key)
            {
                if (!std::isalnum(static_cast<unsigned char>(character)))
                    return {};
                character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
            }
            return key;
        }

        GlobeLayerSource makeLayerSource(const GlobeTileSource* asset, GlobeLayerKind expectedKind)
        {
            GlobeLayerSource source;
            if (!asset || asset->getTemplate().empty())
                return source;

            const std::string& addressText = asset->getTemplate();
            if (asset->getKind() != expectedKind)
            {
                LOG_ERROR("GlobeRenderer: tile source '{}' has the wrong kind for this slot", addressText);
                return source;
            }

            std::string error;
            std::optional<GlobeTileAddressTemplate> addressTemplate = GlobeTileAddressTemplate::parse(addressText, &error);
            if (!addressTemplate)
            {
                LOG_ERROR("GlobeRenderer: invalid tile template '{}': {}", addressText, error);
                return source;
            }

            source.format = deriveFormatKey(addressText);
            source.projection = asset->getProjection();
            source.maxLevel = static_cast<uint32_t>(std::max(asset->getMaxLevel(), 0));
            if (addressText.starts_with("http://") || addressText.starts_with("https://"))
                source.fetcher = std::make_shared<NetworkGlobeTileFetcher>(std::move(*addressTemplate));
            else
                source.fetcher = std::make_shared<FileGlobeTileFetcher>(std::move(*addressTemplate));

            if (expectedKind == GlobeLayerKind::Elevation)
            {
                const ElevationEncoding encoding = asset->getElevationEncoding();
                const bool nodeCentered = source.projection == ImageryProjection::Geodetic;
                source.pixelConverter = [encoding, nodeCentered](std::vector<uint8_t>& pixels, uint32_t width, uint32_t height)
                {
                    // repairElevationPixels 修补 Terrarium 瓦片里 SRTM 拼接缝上整行或整列的偏差条带, 并把负高程钳到 0。
                    // Float32 是直接存高程的 DEM, 不经过这种拼接, 且它的负值是真实的低于海平面高程, 不能钳掉。
                    if (encoding != ElevationEncoding::Float32)
                    {
                        decodeElevationPixels(encoding, pixels);
                        repairElevationPixels(pixels, width, height);
                    }
                    resampleElevationTile(pixels, width, height, kGlobeElevationTileSize, nodeCentered);
                };
            }
            return source;
        }
    }

    void GlobeRenderer::applyElevation()
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, source = makeLayerSource(mElevation, GlobeLayerKind::Elevation)](FrameContext& context) mutable
            {
                context.getProxyManager().getProxy(proxyHandle)->setElevation(std::move(source));
            }
        );
    }

    void GlobeRenderer::setElevation(GlobeTileSource* source)
    {
        mElevation = source;
        applyElevation();
    }

    void GlobeRenderer::applySelector()
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            selector = makeSelectorSettings(mMaxScreenSpaceError, mMaxLevel, mMaxVisibleTiles, mTileResolution)](FrameContext& context)
            {
                context.getProxyManager().getProxy(proxyHandle)->setSelectorSettings(selector);
            }
        );
    }

    void GlobeRenderer::setMaxScreenSpaceError(float maxScreenSpaceError)
    {
        mMaxScreenSpaceError = maxScreenSpaceError;
        applySelector();
    }

    void GlobeRenderer::setMaxLevel(int maxLevel)
    {
        mMaxLevel = maxLevel;
        applySelector();
    }

    void GlobeRenderer::setMaxVisibleTiles(int maxVisibleTiles)
    {
        mMaxVisibleTiles = maxVisibleTiles;
        applySelector();
    }

    void GlobeRenderer::setTileResolution(int tileResolution)
    {
        mTileResolution = tileResolution;
        applySelector();
    }

    void GlobeRenderer::setElevationExaggeration(float elevationExaggeration)
    {
        mElevationExaggeration = elevationExaggeration;
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, elevationExaggeration, bounds = computeBounds(computeWorldMatrix())](FrameContext& context)
            {
                GlobeRenderProxy* proxy = context.getProxyManager().getProxy(proxyHandle);
                proxy->setElevationExaggeration(elevationExaggeration);
                proxy->setBounds(bounds);
            }
        );
    }

    void GlobeRenderer::queryElevations(std::vector<double2> lonLatDeg, std::function<void(std::vector<GlobeElevationSample>)> callback)
    {
        auto promise = std::make_shared<std::promise<std::vector<GlobeElevationSample>>>();
        std::future<std::vector<GlobeElevationSample>> future = promise->get_future();

        auto& renderFrontend = Context::get().getRenderFrontend();
        if (mProxyHandle.isValid())
        {
            renderFrontend.enqueueLambda(
                [proxyHandle = mProxyHandle, points = std::move(lonLatDeg), promise](FrameContext& context) mutable
                {
                    std::vector<GlobeElevationSample> samples;
                    if (GlobeRenderProxy* proxy = context.getProxyManager().getProxy(proxyHandle))
                        proxy->queryElevations(points, samples);
                    else
                        samples.assign(points.size(), GlobeElevationSample{});
                    promise->set_value(std::move(samples));
                }
            );
        }
        else
        {
            promise->set_value(std::vector<GlobeElevationSample>(lonLatDeg.size()));
        }

        renderFrontend.onFutureReady(std::move(future), std::move(callback));
    }

    void GlobeRenderer::applyImagery(uint32_t index)
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, index, source = makeLayerSource(mImageryLayers[index].source, GlobeLayerKind::Imagery)](FrameContext& context) mutable
            {
                context.getProxyManager().getProxy(proxyHandle)->setImagery(index, std::move(source));
            }
        );
    }

    void GlobeRenderer::applyImageryOpacity(uint32_t index)
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, index, opacity = mImageryLayers[index].opacity](FrameContext& context)
            {
                context.getProxyManager().getProxy(proxyHandle)->setImageryOpacity(index, opacity);
            }
        );
    }

    void GlobeRenderer::setImageryLayers(const ImageryLayers& layers)
    {
        const ImageryLayers previous = mImageryLayers;
        mImageryLayers = layers;
        for (uint32_t index = 0; index < kMaxGlobeImageryLayers; ++index)
        {
            if (previous[index].source != layers[index].source)
                applyImagery(index);
            if (previous[index].opacity != layers[index].opacity)
                applyImageryOpacity(index);
        }
    }

    double4x4 GlobeRenderer::computeWorldMatrix() const
    {
        double4x4 matrix = getEntity()->getTransform().getWorldMatrix();
        double axisLengths[3];
        double maxLength = 0.0;
        for (int axis = 0; axis < 3; ++axis)
        {
            axisLengths[axis] = glm::length(double3(matrix[axis]));
            maxLength = std::max(maxLength, axisLengths[axis]);
        }
        for (int axis = 0; axis < 3; ++axis)
        {
            if (axisLengths[axis] > 0.0)
                matrix[axis] = double4(double3(matrix[axis]) / axisLengths[axis] * maxLength, 0.0);
        }
        return matrix;
    }

    BoxSphereBoundsd GlobeRenderer::computeBounds()
    {
        return computeBounds(computeWorldMatrix());
    }

    BoxSphereBoundsd GlobeRenderer::computeBounds(const double4x4& worldMatrix) const
    {
        const Boxd localBox = computeLocalBoundingBox(mElevationExaggeration);
        const double3 extent = localBox.getExtent();
        return BoxSphereBoundsd(localBox.getCenter(), extent, std::max(extent.x, extent.z)).transformBy(worldMatrix);
    }

    GlobeRenderer::~GlobeRenderer() noexcept
    {
    }

    void GlobeRenderer::onRegister()
    {
        MaterialProxyHandle materialHandle;
        if (mMaterial)
            materialHandle = mMaterial->getOrCreateMaterialProxy();

        auto& renderFrontend = Context::get().getRenderFrontend();
        mGeometryHandle = renderFrontend.allocateProxyHandle<ProxyType::Geometry>();
        mProxyHandle = renderFrontend.allocateProxyHandle<ProxyType::Globe_Render>();

        const std::vector<uint16_t> indices = GlobeManager::makeTileIndices();
        std::vector<uint8_t> indexData(indices.size() * sizeof(uint16_t));
        std::memcpy(indexData.data(), indices.data(), indexData.size());

        std::vector<GeometryProxy::Section> sections(1);
        sections[0].indexCount = static_cast<uint32_t>(indices.size());
        sections[0].firstIndex = 0;
        sections[0].vertexOffset = 0;

        renderFrontend.enqueueLambda(
            [geometryHandle = mGeometryHandle,
            indexData = std::move(indexData),
            sections = std::move(sections)](FrameContext& context) mutable
            {
                context.getProxyManager().createProxy(
                    geometryHandle,
                    VertexAttributeMask::None,
                    VertexEncoding{},
                    std::vector<uint8_t>{},
                    std::vector<uint64_t>{},
                    std::move(indexData),
                    rhi::IndexType::Uint16,
                    std::move(sections)
                );
            }
        );

        const GlobeTileSelectorSettings selector = makeSelectorSettings(mMaxScreenSpaceError, mMaxLevel, mMaxVisibleTiles, mTileResolution);

        auto& transform = getEntity()->getTransform();
        Scene* scene = getScene();
        SceneProxyHandle sceneProxyHandle = scene->getOrCreateSceneProxy();

        std::array<GlobeLayerSource, kMaxGlobeImageryLayers> imagery;
        std::array<float, kMaxGlobeImageryLayers> opacity;
        for (uint32_t index = 0; index < kMaxGlobeImageryLayers; ++index)
        {
            imagery[index] = makeLayerSource(mImageryLayers[index].source, GlobeLayerKind::Imagery);
            opacity[index] = mImageryLayers[index].opacity;
        }

        const double4x4 worldMatrix = computeWorldMatrix();
        renderFrontend.enqueueLambda(
            [proxyHandle = mProxyHandle,
            geometryHandle = mGeometryHandle,
            materialHandle,
            selector,
            imagery = std::move(imagery),
            opacity,
            elevation = makeLayerSource(mElevation, GlobeLayerKind::Elevation),
            elevationExaggeration = mElevationExaggeration,
            bounds = computeBounds(worldMatrix),
            worldMatrix,
            mobility = getEntity()->getMobility(),
            visible = getEntity()->isEffectivelyVisible(),
            renderMask = ~Context::get().getRenderTagRegistry().getBuiltinDecalMask(),
            owner = getGuid(),
            sceneProxyHandle](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(sceneProxyHandle);
                proxyManager.createProxy(proxyHandle, *sceneProxy, GlobeRenderProxy::Desc{
                    .drawable = {
                        .instance = { .visible = visible, .mobility = mobility, .worldMatrix = worldMatrix },
                        .bounds = bounds,
                        .renderMask = renderMask,
                        .owner = owner
                    },
                    .material = materialHandle.isValid() ? proxyManager.getProxy(materialHandle) : nullptr,
                    .geometry = proxyManager.getProxy(geometryHandle),
                    .selector = selector,
                    .imagery = imagery,
                    .imageryOpacity = opacity,
                    .elevation = elevation,
                    .elevationExaggeration = elevationExaggeration
                });
            }
        );

        scene->registerTransformListener(&transform, this);
    }

    void GlobeRenderer::onUnregister()
    {
        Scene* scene = getScene();
        scene->unregisterTransformListener(&getEntity()->getTransform(), this);

        auto& renderFrontend = Context::get().getRenderFrontend();
        renderFrontend.enqueueLambda(
            [proxyHandle = mProxyHandle, geometryHandle = mGeometryHandle](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                proxyManager.destroyProxy(proxyHandle);
                proxyManager.destroyProxy(geometryHandle);
            }
        );

        renderFrontend.freeProxyHandle(mProxyHandle);
        renderFrontend.freeProxyHandle(mGeometryHandle);
        mProxyHandle.reset();
        mGeometryHandle.reset();
    }

    void GlobeRenderer::onVisibilityChanged(bool visible)
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, visible](FrameContext& context)
            {
                context.getProxyManager().getProxy(proxyHandle)->setVisible(visible);
            }
        );
    }

    void GlobeRenderer::onTransformUpdate(const Transform& transform)
    {
        if (!mProxyHandle.isValid())
            return;

        const double4x4 worldMatrix = computeWorldMatrix();
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            bounds = computeBounds(worldMatrix),
            worldMatrix](FrameContext& context)
            {
                GlobeRenderProxy* proxy = context.getProxyManager().getProxy(proxyHandle);
                proxy->setBounds(bounds);
                proxy->setWorldMatrix(worldMatrix);
            }
        );
    }

    void GlobeRenderer::onMobilityChanged(Mobility mobility)
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, mobility](FrameContext& context)
            {
                context.getProxyManager().getProxy(proxyHandle)->setMobility(mobility);
            }
        );
    }

    void GlobeRenderer::setMaterial(Material* material)
    {
        if (mMaterial == material)
            return;
        mMaterial = material;

        if (!mProxyHandle.isValid())
            return;

        MaterialProxyHandle materialHandle;
        if (material)
            materialHandle = material->getOrCreateMaterialProxy();

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, materialHandle](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                proxyManager.getProxy(proxyHandle)->setMaterial(
                    materialHandle.isValid() ? proxyManager.getProxy(materialHandle) : nullptr
                );
            }
        );
    }

    template <> Type* Reflection::createType<GlobeImageryLayer>()
    {
        auto s = new TStructure<GlobeImageryLayer>("GlobeImageryLayer");
        s->addProperty("Source", &GlobeImageryLayer::source)->addAttribute(attr::AssetPicker{});
        s->addProperty("Opacity", &GlobeImageryLayer::opacity)->addAttribute(attr::Range{ 0.0f, 1.0f, 0.01f });
        return s;
    }

    template <> Type* Reflection::createType<GlobeRenderer>()
    {
        auto c = new TClass<GlobeRenderer, Renderer>("GlobeRenderer");
        c->setDisplayName("Globe Renderer");
        c->addProperty("Material", &GlobeRenderer::mMaterial)->addAttribute(attr::AssetPicker{})->setCustomSetter(&GlobeRenderer::setMaterial);
        c->addProperty("Max Screen Space Error", &GlobeRenderer::mMaxScreenSpaceError)
            ->setCustomSetter(&GlobeRenderer::setMaxScreenSpaceError)
            ->addAttribute(attr::Range{ 0.1f, 64.0f, 0.1f });
        c->addProperty("Max Level", &GlobeRenderer::mMaxLevel)->setCustomSetter(&GlobeRenderer::setMaxLevel);
        c->addProperty("Max Visible Tiles", &GlobeRenderer::mMaxVisibleTiles)->setCustomSetter(&GlobeRenderer::setMaxVisibleTiles);
        c->addProperty("Tile Resolution", &GlobeRenderer::mTileResolution)->setCustomSetter(&GlobeRenderer::setTileResolution);
        c->addProperty("Imagery Layers", &GlobeRenderer::mImageryLayers)
            ->setCustomSetter(&GlobeRenderer::setImageryLayers)
            ->addAttribute(attr::ElementLabel([](size_t index) { return index == 0 ? std::string("Base") : "Overlay " + std::to_string(index); }));
        c->addProperty("Elevation", &GlobeRenderer::mElevation)->addAttribute(attr::AssetPicker{})->setCustomSetter(&GlobeRenderer::setElevation);
        c->addProperty("Elevation Exaggeration", &GlobeRenderer::mElevationExaggeration)
            ->setCustomSetter(&GlobeRenderer::setElevationExaggeration)
            ->addAttribute(attr::Range{ -100.0f, 100.0f, 0.1f });
        return c;
    }
}
