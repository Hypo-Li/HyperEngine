#pragma once
#include <cstdint>

// 数值与 GLFW 一致(GLFW_KEY_*、GLFW_MOUSE_BUTTON_*、GLFW_GAMEPAD_*), 事件里的整数直接 static_cast 成枚举
#define KEYBOARD_KEY_LIST(ENTRY) \
    ENTRY(Space, 32) \
    ENTRY(Apostrophe, 39) \
    ENTRY(Comma, 44) \
    ENTRY(Minus, 45) \
    ENTRY(Period, 46) \
    ENTRY(Slash, 47) \
    ENTRY(Digit_0, 48) \
    ENTRY(Digit_1, 49) \
    ENTRY(Digit_2, 50) \
    ENTRY(Digit_3, 51) \
    ENTRY(Digit_4, 52) \
    ENTRY(Digit_5, 53) \
    ENTRY(Digit_6, 54) \
    ENTRY(Digit_7, 55) \
    ENTRY(Digit_8, 56) \
    ENTRY(Digit_9, 57) \
    ENTRY(Semicolon, 59) \
    ENTRY(Equal, 61) \
    ENTRY(A, 65) \
    ENTRY(B, 66) \
    ENTRY(C, 67) \
    ENTRY(D, 68) \
    ENTRY(E, 69) \
    ENTRY(F, 70) \
    ENTRY(G, 71) \
    ENTRY(H, 72) \
    ENTRY(I, 73) \
    ENTRY(J, 74) \
    ENTRY(K, 75) \
    ENTRY(L, 76) \
    ENTRY(M, 77) \
    ENTRY(N, 78) \
    ENTRY(O, 79) \
    ENTRY(P, 80) \
    ENTRY(Q, 81) \
    ENTRY(R, 82) \
    ENTRY(S, 83) \
    ENTRY(T, 84) \
    ENTRY(U, 85) \
    ENTRY(V, 86) \
    ENTRY(W, 87) \
    ENTRY(X, 88) \
    ENTRY(Y, 89) \
    ENTRY(Z, 90) \
    ENTRY(Left_Bracket, 91) \
    ENTRY(Backslash, 92) \
    ENTRY(Right_Bracket, 93) \
    ENTRY(Grave_Accent, 96) \
    ENTRY(Escape, 256) \
    ENTRY(Enter, 257) \
    ENTRY(Tab, 258) \
    ENTRY(Backspace, 259) \
    ENTRY(Insert, 260) \
    ENTRY(Delete, 261) \
    ENTRY(Right, 262) \
    ENTRY(Left, 263) \
    ENTRY(Down, 264) \
    ENTRY(Up, 265) \
    ENTRY(Page_Up, 266) \
    ENTRY(Page_Down, 267) \
    ENTRY(Home, 268) \
    ENTRY(End, 269) \
    ENTRY(Caps_Lock, 280) \
    ENTRY(Scroll_Lock, 281) \
    ENTRY(Num_Lock, 282) \
    ENTRY(Print_Screen, 283) \
    ENTRY(Pause, 284) \
    ENTRY(F1, 290) \
    ENTRY(F2, 291) \
    ENTRY(F3, 292) \
    ENTRY(F4, 293) \
    ENTRY(F5, 294) \
    ENTRY(F6, 295) \
    ENTRY(F7, 296) \
    ENTRY(F8, 297) \
    ENTRY(F9, 298) \
    ENTRY(F10, 299) \
    ENTRY(F11, 300) \
    ENTRY(F12, 301) \
    ENTRY(F13, 302) \
    ENTRY(F14, 303) \
    ENTRY(F15, 304) \
    ENTRY(F16, 305) \
    ENTRY(F17, 306) \
    ENTRY(F18, 307) \
    ENTRY(F19, 308) \
    ENTRY(F20, 309) \
    ENTRY(F21, 310) \
    ENTRY(F22, 311) \
    ENTRY(F23, 312) \
    ENTRY(F24, 313) \
    ENTRY(F25, 314) \
    ENTRY(Keypad_0, 320) \
    ENTRY(Keypad_1, 321) \
    ENTRY(Keypad_2, 322) \
    ENTRY(Keypad_3, 323) \
    ENTRY(Keypad_4, 324) \
    ENTRY(Keypad_5, 325) \
    ENTRY(Keypad_6, 326) \
    ENTRY(Keypad_7, 327) \
    ENTRY(Keypad_8, 328) \
    ENTRY(Keypad_9, 329) \
    ENTRY(Keypad_Decimal, 330) \
    ENTRY(Keypad_Divide, 331) \
    ENTRY(Keypad_Multiply, 332) \
    ENTRY(Keypad_Subtract, 333) \
    ENTRY(Keypad_Add, 334) \
    ENTRY(Keypad_Enter, 335) \
    ENTRY(Keypad_Equal, 336) \
    ENTRY(Left_Shift, 340) \
    ENTRY(Left_Control, 341) \
    ENTRY(Left_Alt, 342) \
    ENTRY(Left_Super, 343) \
    ENTRY(Right_Shift, 344) \
    ENTRY(Right_Control, 345) \
    ENTRY(Right_Alt, 346) \
    ENTRY(Right_Super, 347) \
    ENTRY(Menu, 348)

namespace hyp
{
    enum class KeyboardKey : uint32_t
    {
#define KEYBOARD_KEY_ENUMERATOR(name, value) name = value,
        KEYBOARD_KEY_LIST(KEYBOARD_KEY_ENUMERATOR)
#undef KEYBOARD_KEY_ENUMERATOR
    };

    enum class MouseButton : uint32_t
    {
        Left,
        Right,
        Middle,
        Button_4,
        Button_5,
        Button_6,
        Button_7,
        Button_8,
    };

    enum class MouseAxis : uint32_t
    {
        Scroll_X,
        Scroll_Y,
        Move_X,
        Move_Y,
    };

    enum class GamepadButton : uint32_t
    {
        A,
        B,
        X,
        Y,
        Left_Bumper,
        Right_Bumper,
        Back,
        Start,
        Guide,
        Left_Thumb,
        Right_Thumb,
        DPad_Up,
        DPad_Right,
        DPad_Down,
        DPad_Left,
    };

    enum class GamepadAxis : uint32_t
    {
        Left_X,
        Left_Y,
        Right_X,
        Right_Y,
        Left_Trigger,
        Right_Trigger,
    };
}
