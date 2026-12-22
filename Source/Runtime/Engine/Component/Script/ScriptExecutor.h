#pragma once
#include <Core/Common/Api.h>

#include "../../Framework/Component.h"
#include "../../Script/Script.h"
#include "../../Script/ScriptFieldValue.h"

#include <vector>

namespace hyp
{
    class HYP_API ScriptExecutor : public Component
    {
        REFLECT_CLASS(ScriptExecutor)
    public:
        ScriptExecutor() = default;

        Script* getScript() const noexcept
        {
            return mScript;
        }

        HString getResolvedTypeName() const noexcept
        {
            if (!mTypeName.empty() || !mScript)
                return mTypeName;
            return mScript->findDefaultTypeName(ScriptTypeKind::Entity_Script);
        }

        void setScript(Script* script) noexcept
        {
            mScript = script;
        }

        TickGroup getScriptTickGroup() const noexcept
        {
            return mScriptTickGroup;
        }

        void setScriptTickGroup(TickGroup group);

        int32_t getExecutionOrder() const noexcept
        {
            return mExecutionOrder;
        }

        void setExecutionOrder(int32_t order);

        const std::vector<ScriptFieldOverride>& getFieldOverrides() const noexcept
        {
            return mFieldOverrides;
        }

        void onRegister() override;

        void onUnregister() override;

    private:
        void notifyScheduleChanged();

    private:
        Script* mScript = nullptr;
        // 空表示用 Script 里唯一的实体脚本类
        HString mTypeName;
        TickGroup mScriptTickGroup = TickGroup::Pre_Physics;
        // 只在同一 TickGroup 内比较
        int32_t mExecutionOrder = 0;
        // 只存被改过的字段, 没有的字段保持脚本类自己构造出来的值
        std::vector<ScriptFieldOverride> mFieldOverrides;
    };

    template <> HYP_API Type* Reflection::createType<ScriptExecutor>();
}
