#include "ScriptExecutor.h"
#include "../../Framework/Scene.h"

namespace hyp
{
    REGISTER_CLASS(ScriptExecutor)

    void ScriptExecutor::setScriptTickGroup(TickGroup group)
    {
        if (mScriptTickGroup == group)
            return;

        mScriptTickGroup = group;
        notifyScheduleChanged();
    }

    void ScriptExecutor::setExecutionOrder(int32_t order)
    {
        if (mExecutionOrder == order)
            return;

        mExecutionOrder = order;
        notifyScheduleChanged();
    }

    void ScriptExecutor::notifyScheduleChanged()
    {
        if (getState() == State::Registered)
            getScene()->getScriptSystem().onExecutorScheduleChanged(this);
    }

    void ScriptExecutor::onRegister()
    {
        getScene()->getScriptSystem().registerExecutor(this);
    }

    void ScriptExecutor::onUnregister()
    {
        getScene()->getScriptSystem().unregisterExecutor(this);
    }

    template <> Type* Reflection::createType<ScriptExecutor>()
    {
        auto c = new TClass<ScriptExecutor, Component>("ScriptExecutor");
        c->setDisplayName("Script Executor");
        c->addProperty("Script", &ScriptExecutor::mScript)->addAttribute(attr::AssetPicker{})->setCustomSetter(&ScriptExecutor::setScript);
        c->addProperty("Type Name", &ScriptExecutor::mTypeName);
        c->addProperty("Script Tick Group", &ScriptExecutor::mScriptTickGroup)
            ->setCustomSetter(&ScriptExecutor::setScriptTickGroup);
        c->addProperty("Execution Order", &ScriptExecutor::mExecutionOrder)
            ->setCustomSetter(&ScriptExecutor::setExecutionOrder);
        c->addProperty("Field Values", &ScriptExecutor::mFieldOverrides);
        return c;
    }
}
