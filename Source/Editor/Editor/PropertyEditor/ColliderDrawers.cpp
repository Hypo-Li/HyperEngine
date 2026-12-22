#include "PropertyDrawer.h"

#include <Engine/Component/Collider/Collider.h>
#include <Engine/Context.h>
#include <Engine/Physics/PhysicsSystem.h>

#include <HypImGui/ImGuiEnumWidgets.h>
#include <HypImGui/ImGuiFilterableCombo.h>

#include <string>

namespace hyp::ed
{
    namespace
    {
        PropertyDrawerRegistrar<Collider, HString> gLayerDrawer("Layer",
            [](DrawContext& context, HString& layer)
            {
                context.discrete = true;

                PhysicsSystem& physicsSystem = Context::get().getPhysicsSystem();
                const HString current = layer;
                std::string preview = current.toCString();
                if (physicsSystem.findLayerSlot(current) < 0)
                    preview += " (Missing)";

                bool changed = false;
                if (BeginFilterableCombo("##v", preview.c_str()))
                {
                    const HString defaultLayerName = PhysicsLayerSettings::getDefaultLayerName();
                    if (FilterableComboItem(defaultLayerName.toCString(), current == defaultLayerName))
                    {
                        layer = defaultLayerName;
                        changed = true;
                    }
                    for (HString name : physicsSystem.getLayerSettings().layerNames)
                    {
                        if (FilterableComboItem(name.toCString(), current == name))
                        {
                            layer = name;
                            changed = true;
                        }
                    }
                    EndFilterableCombo();
                }
                return changed;
            });

        PropertyDrawerRegistrar<Collider, MotionType> gMotionTypeDrawer("Motion Type",
            [](DrawContext& context, MotionType& motionType)
            {
                context.discrete = true;

                if (static_cast<const Collider&>(context.object).supportsDynamicMotion())
                    return EnumCombo("##v", &motionType);
                return EnumCombo<MotionType>("##v", &motionType, [](MotionType value) { return value != MotionType::Dynamic; });
            });
    }
}
