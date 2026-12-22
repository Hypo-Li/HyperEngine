#pragma once
#include <Core/Common/Api.h>
#include <array>
#include <limits>
#include <unordered_map>
#include <variant>
#include <vector>

#include <Core/Common/HString.h>
#include <Core/Math/Vector.h>
#include <Platform/Key.h>

namespace hyp
{
    using InputControl = std::variant<KeyboardKey, MouseButton, MouseAxis, GamepadButton, GamepadAxis>;

    enum class TriggerType : uint8_t
    {
        Press,
        Release,
        Hold,
    };

    enum class AxisDirection : uint8_t
    {
        Positive,
        Negative,
    };

    struct ActionModifier
    {
        // 触发 Triggered 状态时的行为
        TriggerType triggerType = TriggerType::Press;
        // 修饰键
        uint8_t modifierMask = 0;
        // Triggered 是否单次触发
        // TODO: implement isOneShot
        bool isOneShot = true;
        // 当 InputControl 为 axis时, 使用 axisDirection 确认轴为什么方向时触发 Triggered
        AxisDirection axisDirection = AxisDirection::Positive;
        // 当 InputControl 为 axis 时, 使用 axisThreshold 确认轴输入超过何值时触发 Triggered
        // 范围: [0.0f, 1.0f], 对于 Positive Direction, value > threshold 触发, 对于 Negative Direction, -value > threshold 触发
        float axisThreshold = 0.5f;
        // 当 triggerType 为 Hold 时, 使用 holdTimeThreshold 确认输入超过多少秒时触发 Triggered
        float holdTimeThreshold = 0.0f;
    };

    struct ActionBinding
    {
        InputControl input;
        ActionModifier modifier;
    };

    struct Axis1DComposite
    {
        InputControl positive;
        InputControl negative;
    };

    using Axis1DSource = std::variant<InputControl, Axis1DComposite>;

    struct Axis1DModifier
    {
        bool invert = false;
        float sensitivity = 1.0f;
        float deadzone = 0.1f;
    };

    struct Axis1DBinding
    {
        Axis1DSource source;
        Axis1DModifier modifier;
    };

    struct Axis2DComposite
    {
        Axis1DSource x;
        Axis1DSource y;
    };

    using Axis2DSource = Axis2DComposite;

    struct Axis2DModifier
    {
        bool invertX = false;
        bool invertY = false;
        bool enableRadialClamp = true;
        float2 sensitivity = float2(1.0f);
        float deadzone = 0.1f;
    };

    struct Axis2DBinding
    {
        Axis2DSource source;
        Axis2DModifier modifier;
    };

    template <> HYP_API Type* Reflection::createType<KeyboardKey>();
    template <> HYP_API Type* Reflection::createType<MouseButton>();
    template <> HYP_API Type* Reflection::createType<MouseAxis>();
    template <> HYP_API Type* Reflection::createType<GamepadButton>();
    template <> HYP_API Type* Reflection::createType<GamepadAxis>();
    template <> HYP_API Type* Reflection::createType<TriggerType>();
    template <> HYP_API Type* Reflection::createType<AxisDirection>();
    template <> HYP_API Type* Reflection::createType<ActionModifier>();
    template <> HYP_API Type* Reflection::createType<ActionBinding>();
    template <> HYP_API Type* Reflection::createType<Axis1DComposite>();
    template <> HYP_API Type* Reflection::createType<Axis1DModifier>();
    template <> HYP_API Type* Reflection::createType<Axis1DBinding>();
    template <> HYP_API Type* Reflection::createType<Axis2DComposite>();
    template <> HYP_API Type* Reflection::createType<Axis2DModifier>();
    template <> HYP_API Type* Reflection::createType<Axis2DBinding>();

    enum class InputActionState
    {
        None,
        Started,
        Ongoing,
        Triggered,
        Ended,
    };

    struct InputAction
    {
        std::vector<ActionBinding> bindings;
        InputActionState state = InputActionState::None;
    };

    struct InputAxis1D
    {
        std::vector<Axis1DBinding> bindings;
        float value = 0.0f;
    };

    struct InputAxis2D
    {
        std::vector<Axis2DBinding> bindings;
        float2 value = float2(0.0f, 0.0f);
    };

    class InputEvent;
    class InputMapping;
    class HYP_API PlayerInput
    {
    public:
        void preTick();

        bool handle(const InputEvent& event);

        void tick(float deltaTime);

        void addActionBinding(HString actionName, const ActionBinding& binding);

        void addAxis1DBinding(HString axisName, const Axis1DBinding& binding);

        void addAxis2DBinding(HString axisName, const Axis2DBinding& binding);

        // 清空所有已有绑定(包括 add*Binding 加进来的)后按 mapping 重建, nullptr 只清空
        void setMapping(const InputMapping* mapping);

        static bool isButton(const InputControl& input) noexcept;

        static bool isValidControl(const InputControl& input) noexcept;

        // 下面四个查询对没有绑定的名字都返回未激活值(None/0), 不报错
        InputActionState getActionState(HString actionName) const;

        float getActionHeldDuration(HString actionName) const;

        float getAxis1D(HString axisName) const;

        float2 getAxis2D(HString axisName) const;

    private:
        static constexpr size_t kInvalidIndex = std::numeric_limits<size_t>::max();

        static constexpr size_t kKeyCount = 512;
        static constexpr size_t kMouseButtonCount = 8;
        static constexpr size_t kGamepadButtonCount = 15;
        static constexpr size_t kButtonCount = kKeyCount + kMouseButtonCount + kGamepadButtonCount;

        static constexpr size_t kMouseAxisCount = 4;
        static constexpr size_t kGamepadAxisCount = 6;
        static constexpr size_t kAxisCount = kMouseAxisCount + kGamepadAxisCount;

        struct ButtonState
        {
            bool current = false;
            bool previous = false;
            float pressedDuration = 0.0f;
        };

        struct AxisTriggerState
        {
            bool currentPositive = false;
            bool previousPositive = false;
            bool currentNegative = false;
            bool previousNegative = false;
            float positiveDuration = 0.0f;
            float negativeDuration = 0.0f;
        };

        static size_t getButtonIndex(const InputControl& input) noexcept;

        static size_t getAxisIndex(const InputControl& input) noexcept;

        void accumulateActionDuration(const ActionBinding& binding, float deltaTime) noexcept;

        void applyAxisTriggered(const ActionBinding& binding) noexcept;

        InputActionState getActionState(const ActionBinding& binding) const noexcept;

        float getAxisValue(const InputControl& input) const noexcept;

    private:
        std::unordered_map<HString, InputAction> mActionBindings;
        std::unordered_map<HString, InputAxis1D> mAxis1DBindings;
        std::unordered_map<HString, InputAxis2D> mAxis2DBindings;

        // 下标布局: 键盘按键值, 其后是鼠标按钮, 其后是手柄按钮, 见 getButtonIndex()
        std::array<ButtonState, kButtonCount> mButtons{};

        // 下标布局: 鼠标轴, 其后是手柄轴, 见 getAxisIndex()
        std::array<float, kAxisCount> mRawAxisValues{};
        std::array<AxisTriggerState, kAxisCount> mAxisTriggers{};
    };
}
