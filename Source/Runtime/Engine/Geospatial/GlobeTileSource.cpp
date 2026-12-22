#include "GlobeTileSource.h"

namespace hyp
{
    REGISTER_CLASS(GlobeTileSource)

    template <> Type* Reflection::createType<GlobeTileSource>()
    {
        auto c = new TClass<GlobeTileSource>("GlobeTileSource");
        c->setDisplayName("Globe Tile Source");
        c->addProperty("Template", &GlobeTileSource::mTemplate);
        c->addProperty("Kind", &GlobeTileSource::mKind);
        c->addProperty("Projection", &GlobeTileSource::mProjection);
        c->addProperty("Max Level", &GlobeTileSource::mMaxLevel);
        c->addProperty("Elevation Encoding", &GlobeTileSource::mElevationEncoding)
            ->addAttribute(attr::ShowIf([](const Object& object)
            {
                return static_cast<const GlobeTileSource&>(object).getKind() == GlobeLayerKind::Elevation;
            }));
        return c;
    }
}
