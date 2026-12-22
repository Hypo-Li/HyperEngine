#pragma once
#include <Core/Common/Api.h>
#include "PlayerInput.h"

#include <Core/Object/Object.h>

#include <vector>

namespace hyp
{
    struct InputActionEntry
    {
        HString name;
        std::vector<ActionBinding> bindings;
    };

    struct InputAxis1DEntry
    {
        HString name;
        std::vector<Axis1DBinding> bindings;
    };

    struct InputAxis2DEntry
    {
        HString name;
        std::vector<Axis2DBinding> bindings;
    };

    template <> HYP_API Type* Reflection::createType<InputActionEntry>();
    template <> HYP_API Type* Reflection::createType<InputAxis1DEntry>();
    template <> HYP_API Type* Reflection::createType<InputAxis2DEntry>();

    class HYP_API InputMapping : public Object
    {
        REFLECT_CLASS(InputMapping)
    public:
        const std::vector<InputActionEntry>& getActions() const noexcept
        {
            return mActions;
        }

        std::vector<InputActionEntry>& getActions() noexcept
        {
            return mActions;
        }

        const std::vector<InputAxis1DEntry>& getAxes1D() const noexcept
        {
            return mAxes1D;
        }

        std::vector<InputAxis1DEntry>& getAxes1D() noexcept
        {
            return mAxes1D;
        }

        const std::vector<InputAxis2DEntry>& getAxes2D() const noexcept
        {
            return mAxes2D;
        }

        std::vector<InputAxis2DEntry>& getAxes2D() noexcept
        {
            return mAxes2D;
        }

    private:
        std::vector<InputActionEntry> mActions;
        std::vector<InputAxis1DEntry> mAxes1D;
        std::vector<InputAxis2DEntry> mAxes2D;
    };

    template <> HYP_API Type* Reflection::createType<InputMapping>();
}
