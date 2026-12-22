#pragma once

#include "ComponentPanel.h"

namespace hyp::ed
{
    class ReflectedComponentPanel final : public IComponentPanel
    {
    public:
        explicit ReflectedComponentPanel(Component& component);

    protected:
        void onDraw() override;
    };
}
