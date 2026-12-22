#include "PythonBinding.h"

namespace hyp::py
{
    void registerEngineAPI(pybind11::module_& m)
    {
        bindCore(m);
        bindObject(m);
        bindEngine(m);
        bindContext(m);
        bindAssets(m);
        bindInputMapping(m);
        bindComponents(m);
        bindPhysics(m);
    }
}

#ifdef BUILDING_EMBEDDED
#include <pybind11/embed.h>
PYBIND11_EMBEDDED_MODULE(HyperEngine, m)
{
    hyp::py::registerEngineAPI(m);
}
#else

PYBIND11_MODULE(HyperEngine, m)
{
    hyp::py::registerEngineAPI(m);
}
#endif
