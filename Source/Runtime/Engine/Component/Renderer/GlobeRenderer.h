#pragma once
#include <Core/Common/Api.h>
#include "Renderer.h"
#include "../../Framework/Transform.h"
#include "../../Geospatial/GlobeTileSource.h"
#include "../../Material/Material.h"

#include <Core/Geospatial/GeoMath.h>
#include <Core/Geospatial/Globe/GlobeTile.h>
#include <Core/Math/Box.h>
#include <Core/Math/Matrix.h>
#include <RenderBase/Proxy/ProxyHandle.h>

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace hyp
{
    struct GlobeImageryLayer
    {
        GlobeTileSource* source = nullptr;
        float opacity = 1.0f;
    };

    template <> HYP_API Type* Reflection::createType<GlobeImageryLayer>();

    class HYP_API GlobeRenderer : public Renderer, public ITransformListener
    {
        REFLECT_CLASS(GlobeRenderer)
    public:
        using ImageryLayers = std::array<GlobeImageryLayer, kMaxGlobeImageryLayers>;

        GlobeRenderer() = default;

        ~GlobeRenderer() noexcept;

        BoxSphereBoundsd computeBounds() override;

        void onRegister() override;

        void onUnregister() override;

        void onVisibilityChanged(bool visible) override;

        void onTransformUpdate(const Transform& transform) override;

        void onMobilityChanged(Mobility mobility) override;

        void setMaterial(Material* material);

        Material* getMaterial() const noexcept
        {
            return mMaterial;
        }

        void setMaxScreenSpaceError(float maxScreenSpaceError);

        void setMaxLevel(int maxLevel);

        void setMaxVisibleTiles(int maxVisibleTiles);

        void setTileResolution(int tileResolution);

        // 下标 0 是底图, 其余按顺序叠在上面
        void setImageryLayers(const ImageryLayers& layers);

        const ImageryLayers& getImageryLayers() const noexcept
        {
            return mImageryLayers;
        }

        void setElevation(GlobeTileSource* source);

        GlobeTileSource* getElevation() const noexcept
        {
            return mElevation;
        }

        void setElevationExaggeration(float elevationExaggeration);

        float getElevationExaggeration() const noexcept
        {
            return mElevationExaggeration;
        }

        // lonLatDeg 为 (经度, 纬度), 单位度; callback 在之后某一帧于游戏线程调用
        void queryElevations(std::vector<double2> lonLatDeg, std::function<void(std::vector<GlobeElevationSample>)> callback);

        Ellipsoid getEllipsoid() const noexcept
        {
            return Ellipsoid::wgs84();
        }

        // 缩放取三个轴世界缩放的最大值, 与 SphereCollider 的做法一致
        double4x4 computeWorldMatrix() const;

    private:
        void applyImagery(uint32_t index);

        void applyImageryOpacity(uint32_t index);

        void applyElevation();

        void applySelector();

        BoxSphereBoundsd computeBounds(const double4x4& worldMatrix) const;

    private:
        Material* mMaterial = nullptr;
        float mMaxScreenSpaceError = 2.0f;
        int mMaxLevel = 17;
        int mMaxVisibleTiles = 256;
        int mTileResolution = 256;
        ImageryLayers mImageryLayers;
        GlobeTileSource* mElevation = nullptr;
        float mElevationExaggeration = 1.0f;

        GeometryProxyHandle mGeometryHandle;
        GlobeRenderProxyHandle mProxyHandle;
    };

    template <> HYP_API Type* Reflection::createType<GlobeRenderer>();
}
