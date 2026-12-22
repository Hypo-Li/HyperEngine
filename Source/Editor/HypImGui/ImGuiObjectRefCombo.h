#pragma once
#include <Core/Common/Guid.h>

#include <functional>
#include <string>
#include <vector>

namespace hyp
{
    class Class;

    struct ObjectRefCandidate
    {
        std::string label;
        Guid guid;
        Class* clazz = nullptr;
    };

    // 按 Guid 引用某个对象的字段的通用选择控件, 候选项由调用方提供, 这个控件不依赖引擎层。
    // collectCandidates 只在下拉框展开的那些帧调用, 收起时不枚举候选项, 调用方不用为此付出
    // 每帧遍历的开销; previewLabel 是收起时显示的文字, 由调用方根据当前值拼好。
    // allowNone 为真时列表最前面有一个 (None) 项, 选中后 guid 置为空、clazz 置为 nullptr; 为假时
    // 没有这一项, 但已经为空的值不会被改动。
    //
    // 返回 true 表示这一帧用户点选了某一项(包括重新选了当前项), guid/clazz 已被改写。
    bool ObjectRefCombo(
        const char* strId,
        const char* previewLabel,
        bool allowNone,
        const std::function<void(std::vector<ObjectRefCandidate>&)>& collectCandidates,
        Guid& guid,
        Class*& clazz
    );
}
