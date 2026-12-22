#include "Renderer.h"

namespace hyp
{
    REGISTER_CLASS(Renderer)

    template <> Type* Reflection::createType<Renderer>()
    {
        return new TClass<Renderer, Component>("Renderer");
    }
}
