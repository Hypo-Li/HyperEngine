#include <Renderer/Proxy/Drawable/DrawableProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

namespace hyp
{
    DrawableProxy::DrawableProxy(SceneProxy& sceneProxy, const Desc& desc) :
        InstanceProxy(sceneProxy, desc.instance),
        mRenderMask(desc.renderMask),
        mSortOrder(desc.sortOrder),
        mOwner(desc.owner)
    {
        DrawableProxy::setBounds(desc.bounds);
    }

    DrawableProxy::~DrawableProxy() noexcept
    {
        getSceneProxy().markBoundsDirty(getMobility());
    }

    void DrawableProxy::setBounds(BoxSphereBoundsd bounds) noexcept
    {
        mBounds = bounds;
        getSceneProxy().markBoundsDirty(getMobility());
    }

    void DrawableProxy::setVisible(bool visible) noexcept
    {
        InstanceProxy::setVisible(visible);
    }

    void DrawableProxy::setMobility(Mobility mobility) noexcept
    {
        Mobility oldMobility = getMobility();
        if (oldMobility == mobility)
            return;

        InstanceProxy::setMobility(mobility);

        SceneProxy& sceneProxy = getSceneProxy();
        sceneProxy.markBoundsDirty(oldMobility);
        sceneProxy.markBoundsDirty(mobility);
    }
}
