#pragma once
#include <Core/Common/Api.h>
#include "../../Framework/Component.h"

namespace hyp
{
    class AutoRotator : public Component
    {
        REFLECT_CLASS(AutoRotator)
    public:
        AutoRotator() = default;

        ~AutoRotator() = default;

        virtual void onTick(float deltaTime) override;
    };

    template <> HYP_API Type* Reflection::createType<AutoRotator>();
}
