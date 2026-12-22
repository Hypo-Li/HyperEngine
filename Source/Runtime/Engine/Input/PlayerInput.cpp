#include "PlayerInput.h"
#include "InputMapping.h"
#include "InputSystem.h"
#include <Core/Common/LogSystem.h>
#include <Core/Math/Math.h>

#include <algorithm>
#include <cassert>
#include <type_traits>

namespace hyp
{
    namespace
    {
        constexpr float kDegreePerPixel = 0.022f;

        int getInputActionStatePriority(InputActionState state)
        {
            switch (state)
            {
            case InputActionState::Started: return 2;
            case InputActionState::Ongoing: return 1;
            case InputActionState::Triggered: return 3;
            case InputActionState::Ended: return 1;
            default: return 0;
            }
        }

        HString toDisplayName(std::string_view identifier)
        {
            std::string name(identifier);
            std::replace(name.begin(), name.end(), '_', ' ');
            return HString(name);
        }

        void accumulateDuration(bool previous, float& duration, float deltaTime) noexcept
        {
            duration = previous ? duration + deltaTime : 0.0f;
        }

        bool isValidSource(const Axis1DSource& source) noexcept
        {
            if (const InputControl* control = std::get_if<InputControl>(&source))
                return PlayerInput::isValidControl(*control);
            const Axis1DComposite& composite = std::get<Axis1DComposite>(source);
            return PlayerInput::isValidControl(composite.positive) && PlayerInput::isValidControl(composite.negative);
        }
    }

    void PlayerInput::preTick()
    {
        for (ButtonState& button : mButtons)
            button.previous = button.current;

        for (AxisTriggerState& trigger : mAxisTriggers)
        {
            trigger.previousPositive = trigger.currentPositive;
            trigger.previousNegative = trigger.currentNegative;
        }

        mRawAxisValues[static_cast<size_t>(MouseAxis::Scroll_X)] = 0.0f;
        mRawAxisValues[static_cast<size_t>(MouseAxis::Scroll_Y)] = 0.0f;
        mRawAxisValues[static_cast<size_t>(MouseAxis::Move_X)] = 0.0f;
        mRawAxisValues[static_cast<size_t>(MouseAxis::Move_Y)] = 0.0f;
    }

    bool PlayerInput::handle(const InputEvent& event)
    {
        switch (event.getType())
        {
        case InputEventType::Key_Press:
        case InputEventType::Key_Release:
        {
            const auto eventData = event.getData<KeyboardData>();
            const size_t key = static_cast<size_t>(eventData.key);
            if (key < kKeyCount)
                mButtons[key].current = event.getType() == InputEventType::Key_Press;
            return true;
        }
        case InputEventType::Mouse_Button_Press:
        case InputEventType::Mouse_Button_Release:
        {
            const auto eventData = event.getData<MouseButtonData>();
            const size_t button = static_cast<size_t>(eventData.button);
            if (button < kMouseButtonCount)
                mButtons[kKeyCount + button].current = event.getType() == InputEventType::Mouse_Button_Press;
            return true;
        }
        case InputEventType::Mouse_Scroll:
        {
            const auto eventData = event.getData<MouseScrollData>();
            mRawAxisValues[static_cast<size_t>(MouseAxis::Scroll_X)] += eventData.offsetX;
            mRawAxisValues[static_cast<size_t>(MouseAxis::Scroll_Y)] += eventData.offsetY;
            return true;
        }
        case InputEventType::Mouse_Move:
        {
            const auto eventData = event.getData<MouseMoveData>();
            mRawAxisValues[static_cast<size_t>(MouseAxis::Move_X)] += eventData.deltaX;
            mRawAxisValues[static_cast<size_t>(MouseAxis::Move_Y)] += eventData.deltaY;
            return true;
        }
        case InputEventType::Gamepad_Button_Press:
        case InputEventType::Gamepad_Button_Release:
        {
            const auto eventData = event.getData<GamepadButtonData>();
            if (eventData.button < kGamepadButtonCount)
                mButtons[kKeyCount + kMouseButtonCount + eventData.button].current =
                    event.getType() == InputEventType::Gamepad_Button_Press;
            return true;
        }
        case InputEventType::Gamepad_Axis_Change:
        {
            // TODO: 支持多个手柄
            const auto eventData = event.getData<GamepadAxisData>();
            if (eventData.axis < kGamepadAxisCount)
                mRawAxisValues[kMouseAxisCount + eventData.axis] = eventData.value;
            return true;
        }
        default:
            return false;
        }
    }

    void PlayerInput::tick(float deltaTime)
    {
        for (auto& [name, action] : mActionBindings)
        {
            InputActionState highestState = InputActionState::None;
            for (const auto& binding : action.bindings)
            {
                accumulateActionDuration(binding, deltaTime);
                if (!isButton(binding.input))
                {
                    applyAxisTriggered(binding);
                }
                InputActionState state = getActionState(binding);
                if (getInputActionStatePriority(state) > getInputActionStatePriority(highestState))
                {
                    highestState = state;
                }
            }
            action.state = highestState;
        }

        auto evaluateAxis1DSource = [this](const Axis1DSource& source) -> float
            {
                float contribution = 0.0f;
                if (std::holds_alternative<InputControl>(source))
                {
                    contribution = getAxisValue(std::get<InputControl>(source));
                }
                else
                {
                    const Axis1DComposite& axis1DComposite = std::get<Axis1DComposite>(source);
                    contribution += getAxisValue(axis1DComposite.positive);
                    contribution -= getAxisValue(axis1DComposite.negative);
                }
                return contribution;
            };

        for (auto& [name, axis1D] : mAxis1DBindings)
        {
            axis1D.value = 0.0f;
            float maxPositive = 0.0f;
            float maxNegative = 0.0f;
            for (const auto& binding : axis1D.bindings)
            {
                float delta = evaluateAxis1DSource(binding.source);
                if (std::abs(delta) > binding.modifier.deadzone)
                {
                    float factor = binding.modifier.invert ? -binding.modifier.sensitivity : binding.modifier.sensitivity;

                    delta *= factor;

                    if (delta > 0.0f)
                        maxPositive = std::max(maxPositive, delta);
                    else
                        maxNegative = std::min(maxNegative, delta);
                }
            }

            axis1D.value = maxPositive + maxNegative;
        }

        for (auto& [name, axis2D] : mAxis2DBindings)
        {
            axis2D.value = float2(0.0f);
            float2 highestContribution = float2(0.0f);
            float maxLenSqr = 0.0f;
            for (const auto& binding : axis2D.bindings)
            {
                float2 contribution = float2{
                    evaluateAxis1DSource(binding.source.x),
                    evaluateAxis1DSource(binding.source.y)
                };

                float rawLenSqr = 0.0f;
                if (binding.modifier.enableRadialClamp)
                {
                    float rawLength = Math::length(contribution);

                    float minDead = binding.modifier.deadzone;
                    float maxDead = 1.0f;

                    if (rawLength > minDead)
                    {
                        float clampedLength = std::min(rawLength, maxDead);
                        float normalizedLength = (clampedLength - minDead) / (maxDead - minDead);
                        contribution = (contribution / rawLength) * normalizedLength;
                        rawLenSqr = Math::lengthSqr(contribution);
                    }
                    else
                    {
                        contribution = float2(0.0f);
                    }
                }
                else
                {
                    float deadzone = binding.modifier.deadzone;
                    if (std::abs(contribution.x) < deadzone) contribution.x = 0.0f;
                    if (std::abs(contribution.y) < deadzone) contribution.y = 0.0f;

                    rawLenSqr = Math::lengthSqr(contribution);
                }

                if (rawLenSqr > 0.0f)
                {
                    if (binding.modifier.invertX) contribution.x *= -1.0f;
                    if (binding.modifier.invertY) contribution.y *= -1.0f;

                    contribution.x *= binding.modifier.sensitivity.x;
                    contribution.y *= binding.modifier.sensitivity.y;

                    if (rawLenSqr > maxLenSqr)
                    {
                        maxLenSqr = rawLenSqr;
                        highestContribution = contribution;
                    }
                }

                axis2D.value = highestContribution;
            }
        }
    }

    void PlayerInput::setMapping(const InputMapping* mapping)
    {
        mActionBindings.clear();
        mAxis1DBindings.clear();
        mAxis2DBindings.clear();
        if (!mapping)
            return;

        for (const InputActionEntry& entry : mapping->getActions())
        {
            for (const ActionBinding& binding : entry.bindings)
            {
                if (isValidControl(binding.input))
                    addActionBinding(entry.name, binding);
                else
                    LOG_WARN("InputMapping: action '{}' has a binding with an invalid input, ignored", entry.name.toStringView());
            }
        }

        for (const InputAxis1DEntry& entry : mapping->getAxes1D())
        {
            for (const Axis1DBinding& binding : entry.bindings)
            {
                if (isValidSource(binding.source))
                    addAxis1DBinding(entry.name, binding);
                else
                    LOG_WARN("InputMapping: axis '{}' has a binding with an invalid input, ignored", entry.name.toStringView());
            }
        }

        for (const InputAxis2DEntry& entry : mapping->getAxes2D())
        {
            for (const Axis2DBinding& binding : entry.bindings)
            {
                if (isValidSource(binding.source.x) && isValidSource(binding.source.y))
                    addAxis2DBinding(entry.name, binding);
                else
                    LOG_WARN("InputMapping: axis '{}' has a binding with an invalid input, ignored", entry.name.toStringView());
            }
        }
    }

    void PlayerInput::addActionBinding(HString actionName, const ActionBinding& binding)
    {
        assert(isValidControl(binding.input));
        mActionBindings[actionName].bindings.push_back(binding);
    }

    void PlayerInput::addAxis1DBinding(HString axisName, const Axis1DBinding& binding)
    {
        assert(isValidSource(binding.source));
        mAxis1DBindings[axisName].bindings.push_back(binding);
    }

    void PlayerInput::addAxis2DBinding(HString axisName, const Axis2DBinding& binding)
    {
        assert(isValidSource(binding.source.x) && isValidSource(binding.source.y));
        mAxis2DBindings[axisName].bindings.push_back(binding);
    }

    InputActionState PlayerInput::getActionState(HString actionName) const
    {
        auto it = mActionBindings.find(actionName);
        return it != mActionBindings.end() ? it->second.state : InputActionState::None;
    }

    float PlayerInput::getActionHeldDuration(HString actionName) const
    {
        auto it = mActionBindings.find(actionName);
        if (it == mActionBindings.end())
            return 0.0f;

        float maxDuration = 0.0f;
        for (const ActionBinding& binding : it->second.bindings)
        {
            float duration = 0.0f;
            if (isButton(binding.input))
            {
                duration = mButtons[getButtonIndex(binding.input)].pressedDuration;
            }
            else
            {
                const AxisTriggerState& trigger = mAxisTriggers[getAxisIndex(binding.input)];
                duration = binding.modifier.axisDirection == AxisDirection::Positive
                    ? trigger.positiveDuration : trigger.negativeDuration;
            }
            maxDuration = std::max(maxDuration, duration);
        }
        return maxDuration;
    }

    float PlayerInput::getAxis1D(HString axisName) const
    {
        auto it = mAxis1DBindings.find(axisName);
        return it != mAxis1DBindings.end() ? it->second.value : 0.0f;
    }

    float2 PlayerInput::getAxis2D(HString axisName) const
    {
        auto it = mAxis2DBindings.find(axisName);
        return it != mAxis2DBindings.end() ? it->second.value : float2(0.0f);
    }

    void PlayerInput::accumulateActionDuration(const ActionBinding& binding, float deltaTime) noexcept
    {
        if (isButton(binding.input))
        {
            ButtonState& button = mButtons[getButtonIndex(binding.input)];
            accumulateDuration(button.previous, button.pressedDuration, deltaTime);
            return;
        }

        AxisTriggerState& trigger = mAxisTriggers[getAxisIndex(binding.input)];
        if (binding.modifier.axisDirection == AxisDirection::Positive)
            accumulateDuration(trigger.previousPositive, trigger.positiveDuration, deltaTime);
        else
            accumulateDuration(trigger.previousNegative, trigger.negativeDuration, deltaTime);
    }

    void PlayerInput::applyAxisTriggered(const ActionBinding& binding) noexcept
    {
        const size_t axisIndex = getAxisIndex(binding.input);
        AxisTriggerState& trigger = mAxisTriggers[axisIndex];
        const ActionModifier& modifier = binding.modifier;

        if (modifier.axisDirection == AxisDirection::Positive)
            trigger.currentPositive = mRawAxisValues[axisIndex] > modifier.axisThreshold;
        else
            trigger.currentNegative = -mRawAxisValues[axisIndex] > modifier.axisThreshold;
    }

    // FIXME: 还需要实现mods
    InputActionState PlayerInput::getActionState(const ActionBinding& binding) const noexcept
    {
        const ActionModifier& modifier = binding.modifier;

        bool currentPressed = false;
        bool previousPressed = false;
        bool holdEnough = false;

        if (isButton(binding.input))
        {
            const ButtonState& button = mButtons[getButtonIndex(binding.input)];
            currentPressed = button.current;
            previousPressed = button.previous;
            holdEnough = button.pressedDuration >= modifier.holdTimeThreshold;
        }
        else
        {
            const AxisTriggerState& trigger = mAxisTriggers[getAxisIndex(binding.input)];
            if (modifier.axisDirection == AxisDirection::Positive)
            {
                currentPressed = trigger.currentPositive;
                previousPressed = trigger.previousPositive;
                holdEnough = trigger.positiveDuration >= modifier.holdTimeThreshold;
            }
            else
            {
                currentPressed = trigger.currentNegative;
                previousPressed = trigger.previousNegative;
                holdEnough = trigger.negativeDuration >= modifier.holdTimeThreshold;
            }
        }

        InputActionState state = InputActionState::None;
        if (currentPressed)
        {
            if (previousPressed)
            {
                state = (modifier.triggerType == TriggerType::Hold && holdEnough) ?
                    InputActionState::Triggered : InputActionState::Ongoing;
            }
            else
            {
                state = modifier.triggerType == TriggerType::Press ?
                    InputActionState::Triggered : InputActionState::Started;
            }
        }
        else
        {
            if (previousPressed)
            {
                state = modifier.triggerType == TriggerType::Release ?
                    InputActionState::Triggered : InputActionState::Ended;
            }
            else
            {
                state = InputActionState::None;
            }
        }
        return state;
    }

    float PlayerInput::getAxisValue(const InputControl& input) const noexcept
    {
        if (isButton(input))
            return mButtons[getButtonIndex(input)].current ? 1.0f : 0.0f;

        const float rawValue = mRawAxisValues[getAxisIndex(input)];
        if (const MouseAxis* axis = std::get_if<MouseAxis>(&input))
        {
            const bool isMove = *axis == MouseAxis::Move_X || *axis == MouseAxis::Move_Y;
            return isMove ? rawValue * kDegreePerPixel : rawValue;
        }
        return rawValue;
    }

    bool PlayerInput::isButton(const InputControl& input) noexcept
    {
        return !std::holds_alternative<MouseAxis>(input) && !std::holds_alternative<GamepadAxis>(input);
    }

    bool PlayerInput::isValidControl(const InputControl& input) noexcept
    {
        return std::visit([](auto value) -> bool
        {
            using T = decltype(value);
            const size_t index = static_cast<size_t>(value);
            if constexpr (std::is_same_v<T, KeyboardKey>)
                return index < kKeyCount;
            else if constexpr (std::is_same_v<T, MouseButton>)
                return index < kMouseButtonCount;
            else if constexpr (std::is_same_v<T, MouseAxis>)
                return index < kMouseAxisCount;
            else if constexpr (std::is_same_v<T, GamepadButton>)
                return index < kGamepadButtonCount;
            else
                return index < kGamepadAxisCount;
        }, input);
    }

    size_t PlayerInput::getButtonIndex(const InputControl& input) noexcept
    {
        if (const KeyboardKey* key = std::get_if<KeyboardKey>(&input))
            return static_cast<size_t>(*key);
        if (const MouseButton* button = std::get_if<MouseButton>(&input))
            return kKeyCount + static_cast<size_t>(*button);
        if (const GamepadButton* button = std::get_if<GamepadButton>(&input))
            return kKeyCount + kMouseButtonCount + static_cast<size_t>(*button);
        return kInvalidIndex;
    }

    size_t PlayerInput::getAxisIndex(const InputControl& input) noexcept
    {
        static_assert(static_cast<size_t>(MouseAxis::Move_Y) + 1 == kMouseAxisCount);
        static_assert(static_cast<size_t>(GamepadAxis::Right_Trigger) + 1 == kGamepadAxisCount);

        if (const MouseAxis* axis = std::get_if<MouseAxis>(&input))
            return static_cast<size_t>(*axis);
        if (const GamepadAxis* axis = std::get_if<GamepadAxis>(&input))
            return kMouseAxisCount + static_cast<size_t>(*axis);
        return kInvalidIndex;
    }

    template <> Type* Reflection::createType<KeyboardKey>()
    {
        auto e = new TEnumeration<KeyboardKey>("KeyboardKey");
#define ADD_KEYBOARD_KEY(name, value) e->addValue(toDisplayName(#name), KeyboardKey::name);
        KEYBOARD_KEY_LIST(ADD_KEYBOARD_KEY)
#undef ADD_KEYBOARD_KEY
        return e;
    }

    template <> Type* Reflection::createType<MouseButton>()
    {
        auto e = new TEnumeration<MouseButton>("MouseButton");
        e->addValue("Left", MouseButton::Left);
        e->addValue("Right", MouseButton::Right);
        e->addValue("Middle", MouseButton::Middle);
        e->addValue("Button 4", MouseButton::Button_4);
        e->addValue("Button 5", MouseButton::Button_5);
        e->addValue("Button 6", MouseButton::Button_6);
        e->addValue("Button 7", MouseButton::Button_7);
        e->addValue("Button 8", MouseButton::Button_8);
        return e;
    }

    template <> Type* Reflection::createType<MouseAxis>()
    {
        auto e = new TEnumeration<MouseAxis>("MouseAxis");
        e->addValue("Scroll X", MouseAxis::Scroll_X);
        e->addValue("Scroll Y", MouseAxis::Scroll_Y);
        e->addValue("Move X", MouseAxis::Move_X);
        e->addValue("Move Y", MouseAxis::Move_Y);
        return e;
    }

    template <> Type* Reflection::createType<GamepadButton>()
    {
        auto e = new TEnumeration<GamepadButton>("GamepadButton");
        e->addValue("A", GamepadButton::A);
        e->addValue("B", GamepadButton::B);
        e->addValue("X", GamepadButton::X);
        e->addValue("Y", GamepadButton::Y);
        e->addValue("Left Bumper", GamepadButton::Left_Bumper);
        e->addValue("Right Bumper", GamepadButton::Right_Bumper);
        e->addValue("Back", GamepadButton::Back);
        e->addValue("Start", GamepadButton::Start);
        e->addValue("Guide", GamepadButton::Guide);
        e->addValue("Left Thumb", GamepadButton::Left_Thumb);
        e->addValue("Right Thumb", GamepadButton::Right_Thumb);
        e->addValue("DPad Up", GamepadButton::DPad_Up);
        e->addValue("DPad Right", GamepadButton::DPad_Right);
        e->addValue("DPad Down", GamepadButton::DPad_Down);
        e->addValue("DPad Left", GamepadButton::DPad_Left);
        return e;
    }

    template <> Type* Reflection::createType<GamepadAxis>()
    {
        auto e = new TEnumeration<GamepadAxis>("GamepadAxis");
        e->addValue("Left X", GamepadAxis::Left_X);
        e->addValue("Left Y", GamepadAxis::Left_Y);
        e->addValue("Right X", GamepadAxis::Right_X);
        e->addValue("Right Y", GamepadAxis::Right_Y);
        e->addValue("Left Trigger", GamepadAxis::Left_Trigger);
        e->addValue("Right Trigger", GamepadAxis::Right_Trigger);
        return e;
    }

    template <> Type* Reflection::createType<TriggerType>()
    {
        auto e = new TEnumeration<TriggerType>("TriggerType");
        e->addValue("Press", TriggerType::Press);
        e->addValue("Release", TriggerType::Release);
        e->addValue("Hold", TriggerType::Hold);
        return e;
    }

    template <> Type* Reflection::createType<AxisDirection>()
    {
        auto e = new TEnumeration<AxisDirection>("AxisDirection");
        e->addValue("Positive", AxisDirection::Positive);
        e->addValue("Negative", AxisDirection::Negative);
        return e;
    }

    template <> Type* Reflection::createType<ActionModifier>()
    {
        auto s = new TStructure<ActionModifier>("ActionModifier");
        s->addProperty("Trigger Type", &ActionModifier::triggerType);
        s->addProperty("Modifier Mask", &ActionModifier::modifierMask);
        s->addProperty("Is One Shot", &ActionModifier::isOneShot);
        s->addProperty("Axis Direction", &ActionModifier::axisDirection);
        s->addProperty("Axis Threshold", &ActionModifier::axisThreshold);
        s->addProperty("Hold Time Threshold", &ActionModifier::holdTimeThreshold);
        return s;
    }

    template <> Type* Reflection::createType<ActionBinding>()
    {
        auto s = new TStructure<ActionBinding>("ActionBinding");
        s->addProperty("Input", &ActionBinding::input);
        s->addProperty("Modifier", &ActionBinding::modifier);
        return s;
    }

    template <> Type* Reflection::createType<Axis1DComposite>()
    {
        auto s = new TStructure<Axis1DComposite>("Axis1DComposite");
        s->addProperty("Positive", &Axis1DComposite::positive);
        s->addProperty("Negative", &Axis1DComposite::negative);
        return s;
    }

    template <> Type* Reflection::createType<Axis1DModifier>()
    {
        auto s = new TStructure<Axis1DModifier>("Axis1DModifier");
        s->addProperty("Invert", &Axis1DModifier::invert);
        s->addProperty("Sensitivity", &Axis1DModifier::sensitivity);
        s->addProperty("Deadzone", &Axis1DModifier::deadzone);
        return s;
    }

    template <> Type* Reflection::createType<Axis1DBinding>()
    {
        auto s = new TStructure<Axis1DBinding>("Axis1DBinding");
        s->addProperty("Source", &Axis1DBinding::source);
        s->addProperty("Modifier", &Axis1DBinding::modifier);
        return s;
    }

    template <> Type* Reflection::createType<Axis2DComposite>()
    {
        auto s = new TStructure<Axis2DComposite>("Axis2DComposite");
        s->addProperty("X", &Axis2DComposite::x);
        s->addProperty("Y", &Axis2DComposite::y);
        return s;
    }

    template <> Type* Reflection::createType<Axis2DModifier>()
    {
        auto s = new TStructure<Axis2DModifier>("Axis2DModifier");
        s->addProperty("Invert X", &Axis2DModifier::invertX);
        s->addProperty("Invert Y", &Axis2DModifier::invertY);
        s->addProperty("Enable Radial Clamp", &Axis2DModifier::enableRadialClamp);
        s->addProperty("Sensitivity", &Axis2DModifier::sensitivity);
        s->addProperty("Deadzone", &Axis2DModifier::deadzone);
        return s;
    }

    template <> Type* Reflection::createType<Axis2DBinding>()
    {
        auto s = new TStructure<Axis2DBinding>("Axis2DBinding");
        s->addProperty("Source", &Axis2DBinding::source);
        s->addProperty("Modifier", &Axis2DBinding::modifier);
        return s;
    }
}
