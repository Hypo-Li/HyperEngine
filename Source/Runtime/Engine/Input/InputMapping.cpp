#include "InputMapping.h"

namespace hyp
{
    REGISTER_CLASS(InputMapping)

    template <> Type* Reflection::createType<InputActionEntry>()
    {
        auto s = new TStructure<InputActionEntry>("InputActionEntry");
        s->addProperty("Name", &InputActionEntry::name);
        s->addProperty("Bindings", &InputActionEntry::bindings);
        return s;
    }

    template <> Type* Reflection::createType<InputAxis1DEntry>()
    {
        auto s = new TStructure<InputAxis1DEntry>("InputAxis1DEntry");
        s->addProperty("Name", &InputAxis1DEntry::name);
        s->addProperty("Bindings", &InputAxis1DEntry::bindings);
        return s;
    }

    template <> Type* Reflection::createType<InputAxis2DEntry>()
    {
        auto s = new TStructure<InputAxis2DEntry>("InputAxis2DEntry");
        s->addProperty("Name", &InputAxis2DEntry::name);
        s->addProperty("Bindings", &InputAxis2DEntry::bindings);
        return s;
    }

    template <> Type* Reflection::createType<InputMapping>()
    {
        auto c = new TClass<InputMapping, Object>("InputMapping");
        c->addProperty("Actions", &InputMapping::mActions);
        c->addProperty("Axes 1D", &InputMapping::mAxes1D);
        c->addProperty("Axes 2D", &InputMapping::mAxes2D);
        return c;
    }
}
