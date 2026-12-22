#include "SplineMeshRenderer.h"
#include "../../Framework/Entity.h"
#include "../../Context.h"

#include <RenderBase/RenderFrontend.h>
#include <Renderer/Proxy/Drawable/SplineMeshRenderProxy.h>

#include <algorithm>
#include <cmath>

namespace hyp
{
    REGISTER_CLASS(SplineMeshRenderer)

    namespace
    {
        std::vector<float2> makeIntervals(const SplineBakedData& baked, SplineMeshMode mode, int32_t count)
        {
            std::vector<float2> intervals;
            if (mode == SplineMeshMode::Per_Segment)
            {
                intervals.reserve(baked.segments.size());
                for (const SplineBakedSegment& segment : baked.segments)
                    intervals.emplace_back(segment.startDistance, segment.startDistance + segment.length);
                return intervals;
            }

            const int32_t intervalCount = std::max(1, count);
            intervals.reserve(intervalCount);
            for (int32_t i = 0; i < intervalCount; ++i)
            {
                intervals.emplace_back(
                    baked.totalLength * static_cast<float>(i) / static_cast<float>(intervalCount),
                    baked.totalLength * static_cast<float>(i + 1) / static_cast<float>(intervalCount));
            }
            return intervals;
        }
    }

    void SplineMeshRenderer::onRegister()
    {
        createRenderProxy<ProxyType::Spline_Mesh_Render>();
        MeshRenderer::onRegister();
        subscribeToSpline();
        updateSplineProxy();
    }

    void SplineMeshRenderer::onUnregister()
    {
        unsubscribeFromSpline();
        MeshRenderer::onUnregister();
        destroyRenderProxy<ProxyType::Spline_Mesh_Render>();
    }

    void SplineMeshRenderer::onSplineChanged()
    {
        updateSplineProxy();
    }

    void SplineMeshRenderer::setMesh(StaticMesh* newMesh)
    {
        if (mMesh == newMesh)
            return;

        StaticMesh* oldMesh = mMesh;
        mMesh = newMesh;
        onMeshChanged(oldMesh);
        updateSplineProxy();
    }

    void SplineMeshRenderer::setSpline(Spline* spline)
    {
        if (mSpline.resolve() == spline)
            return;

        const bool registered = getProxyHandle().isValid();
        if (registered)
            unsubscribeFromSpline();
        mSpline = TObjSoftRef<Spline>(spline);
        if (registered)
            subscribeToSpline();

        updateSplineProxy();
    }

    void SplineMeshRenderer::setMode(SplineMeshMode mode)
    {
        if (mMode == mode)
            return;
        mMode = mode;
        updateSplineProxy();
    }

    void SplineMeshRenderer::setCount(int32_t count)
    {
        count = std::max(1, count);
        if (mCount == count)
            return;
        mCount = count;
        updateSplineProxy();
    }

    void SplineMeshRenderer::setForwardAxis(SplineMeshForwardAxis forwardAxis)
    {
        if (mForwardAxis == forwardAxis)
            return;
        mForwardAxis = forwardAxis;
        updateSplineProxy();
    }

    BoxSphereBoundsd SplineMeshRenderer::computeBounds()
    {
        const Spline* spline = mSpline.resolve();
        if (!spline || !mMesh || spline->getBakedData().samples.empty())
            return MeshRenderer::computeBounds();

        const SplineBakedData& baked = spline->getBakedData();
        const Boxf& meshBounds = mMesh->getOrUpdateBounds().getBox();

        float3 minPosition = baked.samples.front().position;
        float3 maxPosition = minPosition;
        float maxSectionScale = 0.0f;
        for (const SplineBakedSample& sample : baked.samples)
        {
            minPosition = glm::min(minPosition, sample.position);
            maxPosition = glm::max(maxPosition, sample.position);
            maxSectionScale = std::max(maxSectionScale, std::max(std::abs(sample.sectionScale.x), std::abs(sample.sectionScale.y)));
        }

        const int32_t axis = static_cast<int32_t>(mForwardAxis);
        const int32_t sectionAxis0 = (axis + 1) % 3;
        const int32_t sectionAxis1 = (axis + 2) % 3;
        const float extent0 = std::max(std::abs(meshBounds.getMin()[sectionAxis0]), std::abs(meshBounds.getMax()[sectionAxis0]));
        const float extent1 = std::max(std::abs(meshBounds.getMin()[sectionAxis1]), std::abs(meshBounds.getMax()[sectionAxis1]));
        const float radius = std::sqrt(extent0 * extent0 + extent1 * extent1) * maxSectionScale;

        const Boxd localBounds(double3(minPosition - float3(radius)), double3(maxPosition + float3(radius)));
        return BoxSphereBoundsd(localBounds).transformBy(getEntity()->getTransform().getWorldMatrix());
    }

    void SplineMeshRenderer::updateSplineProxy()
    {
        if (!getProxyHandle().isValid())
            return;

        SplineBakedData baked;
        std::vector<float2> intervals;
        float axisMin = 0.0f;
        float axisMax = 0.0f;

        const Spline* spline = mSpline.resolve();
        if (spline && mMesh)
        {
            baked = spline->getBakedData();
            intervals = makeIntervals(baked, mMode, mCount);

            const Boxf& meshBounds = mMesh->getOrUpdateBounds().getBox();
            const int32_t axis = static_cast<int32_t>(mForwardAxis);
            axisMin = meshBounds.getMin()[axis];
            axisMax = meshBounds.getMax()[axis];
        }

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = SplineMeshRenderProxyHandle(getProxyHandle()),
            baked = std::move(baked),
            intervals = std::move(intervals),
            forwardAxis = static_cast<uint32_t>(mForwardAxis),
            axisMin,
            axisMax,
            bounds = computeBounds()](FrameContext& context) mutable
            {
                SplineMeshRenderProxy* proxy = context.getProxyManager().getProxy(proxyHandle);
                proxy->setSplineMesh(std::move(baked), std::move(intervals), forwardAxis, axisMin, axisMax);
                proxy->setBounds(bounds);
            }
        );
    }

    void SplineMeshRenderer::subscribeToSpline()
    {
        unsubscribeFromSpline();

        Spline* spline = mSpline.resolve();
        if (!spline)
            return;

        spline->addListener(this);
        mSubscribedSpline = spline;
    }

    void SplineMeshRenderer::unsubscribeFromSpline()
    {
        // 样条已经被销毁时, 它的监听列表也跟着没了, 不能再对旧指针调用
        if (mSubscribedSpline && mSubscribedSpline == mSpline.resolve())
            mSubscribedSpline->removeListener(this);
        mSubscribedSpline = nullptr;
    }

    template <> Type* Reflection::createType<SplineMeshMode>()
    {
        auto e = new TEnumeration<SplineMeshMode>("SplineMeshMode");
        e->addValue("Per Segment", SplineMeshMode::Per_Segment);
        e->addValue("Fixed Count", SplineMeshMode::Fixed_Count);
        return e;
    }

    template <> Type* Reflection::createType<SplineMeshForwardAxis>()
    {
        auto e = new TEnumeration<SplineMeshForwardAxis>("SplineMeshForwardAxis");
        e->addValue("X", SplineMeshForwardAxis::X);
        e->addValue("Y", SplineMeshForwardAxis::Y);
        e->addValue("Z", SplineMeshForwardAxis::Z);
        return e;
    }

    template <> Type* Reflection::createType<SplineMeshRenderer>()
    {
        auto c = new TClass<SplineMeshRenderer, MeshRenderer>("SplineMeshRenderer");
        c->setDisplayName("Spline Mesh Renderer");
        c->addProperty("Mesh", &SplineMeshRenderer::mMesh)->addAttribute(attr::AssetPicker{})
            ->setCustomSetter(&SplineMeshRenderer::setMesh)
            ->addAttribute(attr::Affects::members(&MeshRenderer::mOverrideMaterials))
            ->addAttribute(attr::DisplayPriority{ -1 });
        c->addProperty("Spline", &SplineMeshRenderer::mSpline)
            ->setCustomSetter([](SplineMeshRenderer& renderer, const TObjSoftRef<Spline>& spline) { renderer.setSpline(spline.resolve()); });
        c->addProperty("Mode", &SplineMeshRenderer::mMode)->setCustomSetter(&SplineMeshRenderer::setMode);
        c->addProperty("Count", &SplineMeshRenderer::mCount)
            ->setCustomSetter(&SplineMeshRenderer::setCount)
            ->addAttribute(attr::Range{ 1.0f, 4096.0f, 0.2f })
            ->addAttribute(attr::EnableIf([](const Object& object)
            {
                return static_cast<const SplineMeshRenderer&>(object).getMode() == SplineMeshMode::Fixed_Count;
            }));
        c->addProperty("Forward Axis", &SplineMeshRenderer::mForwardAxis)->setCustomSetter(&SplineMeshRenderer::setForwardAxis);
        return c;
    }
}
