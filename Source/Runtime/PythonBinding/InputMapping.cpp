#include "PythonBinding.h"

#include <Engine/Input/InputMapping.h>

#include <algorithm>

namespace hyp::py
{
    namespace p = pybind11;
    using InputMappingRef = Ref<InputMapping>;

    namespace
    {
        template <typename Entry, typename Binding>
        void addBinding(std::vector<Entry>& entries, HString name, const Binding& binding)
        {
            auto it = std::find_if(entries.begin(), entries.end(),
                [name](const Entry& entry) { return entry.name == name; });
            if (it == entries.end())
            {
                entries.push_back(Entry{name, {binding}});
                return;
            }
            it->bindings.push_back(binding);
        }
    }

    void bindInputMapping(p::module_& m)
    {
        auto keyboard = p::enum_<KeyboardKey>(m, "KeyboardKey");
#define BIND_KEY(name, keyValue) keyboard.value(#name, KeyboardKey::name);
        KEYBOARD_KEY_LIST(BIND_KEY)
#undef BIND_KEY
        p::enum_<MouseButton>(m, "MouseButton")
            .value("Left", MouseButton::Left)
            .value("Right", MouseButton::Right)
            .value("Middle", MouseButton::Middle)
            .value("Button_4", MouseButton::Button_4)
            .value("Button_5", MouseButton::Button_5)
            .value("Button_6", MouseButton::Button_6)
            .value("Button_7", MouseButton::Button_7)
            .value("Button_8", MouseButton::Button_8);
        p::enum_<MouseAxis>(m, "MouseAxis")
            .value("Scroll_X", MouseAxis::Scroll_X)
            .value("Scroll_Y", MouseAxis::Scroll_Y)
            .value("Move_X", MouseAxis::Move_X)
            .value("Move_Y", MouseAxis::Move_Y);
        p::enum_<GamepadButton>(m, "GamepadButton")
            .value("A", GamepadButton::A)
            .value("B", GamepadButton::B)
            .value("X", GamepadButton::X)
            .value("Y", GamepadButton::Y)
            .value("Left_Bumper", GamepadButton::Left_Bumper)
            .value("Right_Bumper", GamepadButton::Right_Bumper)
            .value("Back", GamepadButton::Back)
            .value("Start", GamepadButton::Start)
            .value("Guide", GamepadButton::Guide)
            .value("Left_Thumb", GamepadButton::Left_Thumb)
            .value("Right_Thumb", GamepadButton::Right_Thumb)
            .value("DPad_Up", GamepadButton::DPad_Up)
            .value("DPad_Right", GamepadButton::DPad_Right)
            .value("DPad_Down", GamepadButton::DPad_Down)
            .value("DPad_Left", GamepadButton::DPad_Left);
        p::enum_<GamepadAxis>(m, "GamepadAxis")
            .value("Left_X", GamepadAxis::Left_X)
            .value("Left_Y", GamepadAxis::Left_Y)
            .value("Right_X", GamepadAxis::Right_X)
            .value("Right_Y", GamepadAxis::Right_Y)
            .value("Left_Trigger", GamepadAxis::Left_Trigger)
            .value("Right_Trigger", GamepadAxis::Right_Trigger);
        p::enum_<TriggerType>(m, "TriggerType")
            .value("Press", TriggerType::Press)
            .value("Release", TriggerType::Release)
            .value("Hold", TriggerType::Hold);
        p::enum_<AxisDirection>(m, "AxisDirection")
            .value("Positive", AxisDirection::Positive)
            .value("Negative", AxisDirection::Negative);

        p::class_<ActionModifier>(m, "ActionModifier")
            .def(p::init<>())
            .def_readwrite("trigger_type", &ActionModifier::triggerType)
            .def_readwrite("modifier_mask", &ActionModifier::modifierMask)
            .def_readwrite("is_one_shot", &ActionModifier::isOneShot)
            .def_readwrite("axis_direction", &ActionModifier::axisDirection)
            .def_readwrite("axis_threshold", &ActionModifier::axisThreshold)
            .def_readwrite("hold_time_threshold", &ActionModifier::holdTimeThreshold);
        p::class_<Axis1DModifier>(m, "Axis1DModifier")
            .def(p::init<>())
            .def_readwrite("invert", &Axis1DModifier::invert)
            .def_readwrite("sensitivity", &Axis1DModifier::sensitivity)
            .def_readwrite("deadzone", &Axis1DModifier::deadzone);
        p::class_<Axis2DModifier>(m, "Axis2DModifier")
            .def(p::init<>())
            .def_readwrite("invert_x", &Axis2DModifier::invertX)
            .def_readwrite("invert_y", &Axis2DModifier::invertY)
            .def_readwrite("enable_radial_clamp", &Axis2DModifier::enableRadialClamp)
            .def_readwrite("sensitivity", &Axis2DModifier::sensitivity)
            .def_readwrite("deadzone", &Axis2DModifier::deadzone);
        p::class_<Axis1DComposite>(m, "Axis1DComposite")
            .def(p::init([](InputControl positive, InputControl negative) { return Axis1DComposite{positive, negative}; }),
                p::arg("positive"), p::arg("negative"))
            .def_readwrite("positive", &Axis1DComposite::positive)
            .def_readwrite("negative", &Axis1DComposite::negative);
        p::class_<Axis2DComposite>(m, "Axis2DComposite")
            .def(p::init([](Axis1DSource x, Axis1DSource y) { return Axis2DComposite{x, y}; }),
                p::arg("x"), p::arg("y"))
            .def_readwrite("x", &Axis2DComposite::x)
            .def_readwrite("y", &Axis2DComposite::y);
#define BIND_BINDING(Type, field) \
        p::class_<Type>(m, #Type).def_readonly(#field, &Type::field).def_readonly("modifier", &Type::modifier);
        BIND_BINDING(ActionBinding, input)
        BIND_BINDING(Axis1DBinding, source)
        BIND_BINDING(Axis2DBinding, source)
#undef BIND_BINDING
#define BIND_ENTRY(Type) \
        p::class_<Type>(m, #Type).def_readonly("name", &Type::name).def_readonly("bindings", &Type::bindings);
        BIND_ENTRY(InputActionEntry)
        BIND_ENTRY(InputAxis1DEntry)
        BIND_ENTRY(InputAxis2DEntry)
#undef BIND_ENTRY
        auto mapping = bindObjectClass<InputMapping>(m, "InputMapping");
        mapping
            .def_property_readonly("actions", [](const InputMappingRef& self) { return self.get().getActions(); })
            .def_property_readonly("axes_1d", [](const InputMappingRef& self) { return self.get().getAxes1D(); })
            .def_property_readonly("axes_2d", [](const InputMappingRef& self) { return self.get().getAxes2D(); })
            .def("add_action", [](const InputMappingRef& self, HString name, InputControl input, const ActionModifier& modifier) {
                addBinding(self.get().getActions(), name, ActionBinding{input, modifier});
            }, p::arg("name"), p::arg("input"), p::arg("modifier") = ActionModifier{})
            .def("add_axis_1d", [](const InputMappingRef& self, HString name, Axis1DSource source, const Axis1DModifier& modifier) {
                addBinding(self.get().getAxes1D(), name, Axis1DBinding{source, modifier});
            }, p::arg("name"), p::arg("source"), p::arg("modifier") = Axis1DModifier{})
            .def("add_axis_2d", [](const InputMappingRef& self, HString name, Axis2DComposite source, const Axis2DModifier& modifier) {
                addBinding(self.get().getAxes2D(), name, Axis2DBinding{source, modifier});
            }, p::arg("name"), p::arg("source"), p::arg("modifier") = Axis2DModifier{})
            .def("clear_actions", [](const InputMappingRef& self) { self.get().getActions().clear(); })
            .def("clear_axes_1d", [](const InputMappingRef& self) { self.get().getAxes1D().clear(); })
            .def("clear_axes_2d", [](const InputMappingRef& self) { self.get().getAxes2D().clear(); })
            .def("clear", [](const InputMappingRef& self) {
                auto& mapping = self.get();
                mapping.getActions().clear();
                mapping.getAxes1D().clear();
                mapping.getAxes2D().clear();
            });
    }
}
