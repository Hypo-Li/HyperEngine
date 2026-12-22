#include "ReflectedComponentPanel.h"
#include "../ComponentRef.h"
#include "../PropertyEditor/PropertyEditor.h"

#include <Engine/Component/Prefab/PrefabInstance.h>

#include <imgui.h>

namespace hyp::ed
{
    ReflectedComponentPanel::ReflectedComponentPanel(Component& component) :
        IComponentPanel(component)
    {
    }

    void ReflectedComponentPanel::onDraw()
    {
        PropertyEditContext context{
            getComponent(),
            [ref = ComponentRef::capture(getComponent())]() -> Object* { return ref.resolve(); },
            getUndoStack(),
            getAssetBrowser(),
            getIconProvider()
        };

        Component& component = getComponent();
        Entity* entity = component.getEntity();
        if (entity && entity->getScene())
        {
            for (Entity* ancestor = entity; ancestor; ancestor = ancestor->getParent())
            {
                PrefabInstance* instance = ancestor->getComponent<PrefabInstance>();
                if (!instance)
                    continue;
                std::optional<Guid> templateId = instance->findTemplateNodeId(&component);
                if (!templateId)
                    break;
                Guid instanceId = instance->getGuid();
                context.isOverridden = [instanceId, templateId = *templateId](HString propertyName)
                {
                    auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(instanceId));
                    return instance && instance->isOverridden(templateId, propertyName);
                };
                context.setOverridden = [instanceId, templateId = *templateId](HString propertyName, bool overridden)
                {
                    auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(instanceId));
                    if (!instance || !instance->resolveNode(templateId))
                        return;
                    if (overridden)
                        instance->addOverride(templateId, propertyName);
                    else
                        instance->removeOverride(templateId, propertyName);
                };
                Guid componentId = component.getGuid();
                context.revertOverride = [instanceId, templateId = *templateId, componentId](HString propertyName)
                {
                    auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(instanceId));
                    Object* node = instance ? instance->resolveNode(templateId) : nullptr;
                    return node && node->getGuid() == componentId &&
                        instance->revertOverride(templateId, propertyName);
                };
                context.applyOverride = [instanceId, templateId = *templateId, componentId](HString propertyName)
                {
                    auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(instanceId));
                    Object* node = instance ? instance->resolveNode(templateId) : nullptr;
                    return node && node->getGuid() == componentId &&
                        instance->applySingleOverride(templateId, propertyName);
                };
                break;
            }
        }

        if (drawObjectProperties(context, "ReflectedProperties", Component::staticClass()) == 0)
            ImGui::TextDisabled("No editable properties.");
    }
}
