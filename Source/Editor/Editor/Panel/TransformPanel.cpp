#include "TransformPanel.h"
#include "../ComponentRef.h"
#include <Engine/Component/Prefab/PrefabInstance.h>
#include "../MainEditor/Inspector.h"

#include <Engine/Context.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Scene.h>
#include <Engine/Input/InputSystem.h>

#include <HypImGui/IconsMaterialSymbols.h>
#include <HypImGui/ImGuiDragCapture.h>
#include <HypImGui/ImGuiPropertyWidgets.h>
#include <HypImGui/ImGuiWidgets.h>

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <cmath>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace hyp::ed
{
    namespace
    {
        constexpr char kScalarFormat[] = "%.3f";

        // Transform 不是 Component, 用不上 ComponentRef, 但"稳定身份 + 现查"这个道理跟
        // ComponentRef 是一样的——直接复用 EntityRef(它已经处理了 Entity 挂在 Scene 还是
        // Prefab 模板里这两种情况), 现查出 Entity 再取它的 Transform。
        struct PrefabTransformRef
        {
            Guid instanceId;
            Guid templateId;

            static PrefabTransformRef capture(Transform& transform)
            {
                Entity* entity = static_cast<Entity*>(transform.getOwner());
                if (!entity || !entity->getScene() || entity->getComponent<PrefabInstance>())
                    return {};
                for (Entity* ancestor = entity->getParent(); ancestor; ancestor = ancestor->getParent())
                {
                    PrefabInstance* instance = ancestor->getComponent<PrefabInstance>();
                    if (!instance)
                        continue;
                    if (auto id = instance->findTemplateTransformId(entity))
                        return { instance->getGuid(), *id };
                    break;
                }
                return {};
            }

            bool get(HString name) const
            {
                auto* instance = instanceId.isValid()
                    ? static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(instanceId)) : nullptr;
                return instance && instance->isOverridden(templateId, name);
            }

            void set(HString name, bool value) const
            {
                auto* instance = instanceId.isValid()
                    ? static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(instanceId)) : nullptr;
                if (!instance)
                    return;
                if (value)
                    instance->addOverride(templateId, name);
                else
                    instance->removeOverride(templateId, name);
            }
        };

        void drawTransformOverride(PrefabTransformRef prefab, HString property, std::function<void()>& deferredAction)
        {
            if (!prefab.get(property))
                return;
            ImGuiTable* table = ImGui::GetCurrentTable();
            if (!table)
                return;
            const float x = table->OuterRect.Min.x;
            const float y = table->RowPosY1;
            const float rowHeight = GetCurrentPropertyRowHeight();
            const ImVec2 clipMin(x, std::max(y, table->InnerClipRect.Min.y));
            const ImVec2 clipMax(x + 3.0f, std::min(y + rowHeight, table->InnerClipRect.Max.y));
            if (clipMax.y > clipMin.y)
            {
                ImDrawList* drawList = ImGui::GetWindowDrawList();
                drawList->PushClipRect(clipMin, clipMax, false);
                drawList->AddRectFilled(ImVec2(x, y), ImVec2(x + 3.0f, y + rowHeight), IM_COL32(102, 179, 255, 255));
                drawList->PopClipRect();
            }

            ImGui::PushID(property.toCString());
            if (ImGui::IsWindowHovered() &&
                ImGui::IsMouseHoveringRect(ImVec2(x, y),
                    ImVec2(table->OuterRect.Max.x, y + GetCurrentPropertyRowHeight()), false) &&
                ImGui::IsMouseClicked(ImGuiMouseButton_Right))
                ImGui::OpenPopup("PrefabTransformActions");
            if (ImGui::BeginPopup("PrefabTransformActions"))
            {
                if (ImGui::MenuItem("Revert to Prefab"))
                    deferredAction = [prefab, property]()
                    {
                        auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(prefab.instanceId));
                        if (!instance || !instance->revertOverride(prefab.templateId, property))
                            LOG_WARN("Failed to revert Prefab property {}", property.toStringView());
                    };
                if (ImGui::MenuItem("Apply to Prefab"))
                    deferredAction = [prefab, property]()
                    {
                        auto* instance = static_cast<PrefabInstance*>(PrefabInstance::staticClass()->findByGuid(prefab.instanceId));
                        if (!instance || !instance->applySingleOverride(prefab.templateId, property))
                            LOG_WARN("Failed to apply Prefab property {}", property.toStringView());
                    };
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }

        template <typename T>
        struct TransformEditValue
        {
            T value;
            bool overridden;
            bool operator==(const TransformEditValue&) const = default;
        };

        template <typename T, typename Setter>
        void trackTransformGesture(UndoStack& stack, const char* label, const T& before,
            const T& after, bool changed, Setter setter, PrefabTransformRef prefab, HString property)
        {
            static std::unordered_map<ImGuiID, TransformEditValue<T>> gestures;
            bool oldOverride = prefab.get(property);
            auto apply = [setter, prefab, property](const TransformEditValue<T>& value)
            {
                setter(value.value);
                prefab.set(property, value.overridden);
            };
            const ImGuiID id = ImGui::GetItemID();
            if (ImGui::IsItemActivated())
                gestures.insert_or_assign(id, TransformEditValue<T>{ before, oldOverride });
            auto it = gestures.find(id);
            if (it != gestures.end() && ImGui::IsKeyPressed(ImGuiKey_Escape) &&
                (ImGui::IsItemActive() || ImGui::IsItemDeactivated()))
            {
                apply(it->second);
                gestures.erase(it);
                return;
            }
            stack.trackGesture(label, TransformEditValue<T>{ before, oldOverride },
                TransformEditValue<T>{ after, changed || oldOverride }, apply);
            if (changed)
                apply(TransformEditValue<T>{ after, true });
            if (ImGui::IsItemDeactivated())
                gestures.erase(id);
        }

        template <typename T, typename Setter>
        void resetTransformValue(UndoStack& stack, const char* label, const T& before,
            const T& after, Setter setter, PrefabTransformRef prefab, HString property)
        {
            const bool wasOverridden = prefab.get(property);
            setter(after);
            prefab.set(property, true);
            stack.push(label,
                [setter, before, prefab, property, wasOverridden]() { setter(before); prefab.set(property, wasOverridden); },
                [setter, after, prefab, property]() { setter(after); prefab.set(property, true); });
        }

        struct TransformRef
        {
            EntityRef entityRef;

            static TransformRef capture(Transform& transform)
            {
                return TransformRef{ EntityRef::capture(*static_cast<Entity*>(transform.getOwner())) };
            }

            Transform& resolve() const
            {
                return entityRef.resolve()->getTransform();
            }
        };

        // 被拖动的那一个分量按它自己的变化比例带动另外两个; 该分量原值为 0 时没有比例可言, 三个分量统一取新值。
        float3 applyProportionalScale(const float3& before, const float3& after)
        {
            for (int axis = 0; axis < 3; ++axis)
            {
                if (after[axis] == before[axis])
                    continue;

                if (std::abs(before[axis]) < 1e-6f)
                    return float3(after[axis]);
                return before * (after[axis] / before[axis]);
            }
            return after;
        }

        HString makeSocketName(const std::string& text)
        {
            return text.empty() ? HString() : HString(std::string_view(text));
        }

        bool IsDescendantOf(Transform& transform, Transform& ancestor)
        {
            for (Transform* parent = transform.getParent(); parent; parent = parent->getParent())
            {
                if (parent == &ancestor)
                    return true;
            }
            return false;
        }
    }

    TransformPanel::TransformPanel(Transform& transform, TransformSpace& space, bool& scaleLocked, UndoStack& undoStack, Inspector& inspector) noexcept :
        IInspectorPanel(transform),
        mTransform(transform),
        mSpace(space),
        mScaleLocked(scaleLocked),
        mUndoStack(undoStack),
        mInspector(inspector),
        mRotationCacheSpace(space),
        mRotationCache(space == TransformSpace::World ? transform.getWorldRotationEuler() : transform.getLocalRotationEuler()),
        mSyncedVersion(transform.getChangeVersion())
    {
    }

    void TransformPanel::syncRotationCache(bool sourceWasWorldSpace, const float3& euler) noexcept
    {
        bool currentWorldSpace = mSpace == TransformSpace::World;
        mRotationCache = (sourceWasWorldSpace == currentWorldSpace)
            ? euler
            : (currentWorldSpace ? mTransform.getWorldRotationEuler() : mTransform.getLocalRotationEuler());
        mSyncedVersion = mTransform.getChangeVersion();
    }

    void TransformPanel::refreshRotationCache() noexcept
    {
        bool worldSpace = mSpace == TransformSpace::World;
        mRotationCache = worldSpace ? mTransform.getWorldRotationEuler() : mTransform.getLocalRotationEuler();
        mSyncedVersion = mTransform.getChangeVersion();
    }

    void TransformPanel::onDraw()
    {
        Window& window = Context::get().getInputSystem().getWindow();

        if (mTransform.getChangeVersion() != mSyncedVersion)
            refreshRotationCache();

        if (!BeginPropertyTable("TransformProperties", ImGuiTableFlags_BordersInnerH))
        {
            return;
        }

        BeginPropertyRow("Space");
        int selectedSpace = static_cast<int>(mSpace);
        if (ImGui::Combo("##Space", &selectedSpace, "Local\0World\0"))
        {
            mSpace = static_cast<TransformSpace>(selectedSpace);
        }

        const bool worldSpace = mSpace == TransformSpace::World;
        TransformRef transformRef = TransformRef::capture(mTransform);
        PrefabTransformRef prefabRef = PrefabTransformRef::capture(mTransform);
        std::function<void()> deferredAction;

        BeginPropertyRow("Position");
        drawTransformOverride(prefabRef, "Local Position"_hs, deferredAction);
        double3 position = worldSpace
            ? mTransform.getWorldPosition()
            : mTransform.getLocalPosition();
        double3 positionBeforeWidget = position;
        // 不能捕获 this: Transform 目标一变(切换实体、Entity 被删除又撤销恢复出新地址)
        // Inspector 就会把这个 TransformPanel 整个销毁重建, 而 undo command 要活到之后
        // 任意一帧才可能被调用, 捕获 this 存进 undo 栈到那时候就是野指针。也不能直接捕获
        // &mTransform, 见上面 TransformRef 的注释, 改成捕获 transformRef, 每次现查。
        auto applyPosition = [ref = transformRef, worldSpace](const double3& v)
        {
            if (worldSpace)
                ref.resolve().setWorldPosition(v);
            else
                ref.resolve().setLocalPosition(v);
        };
        bool positionChanged = ImGui::DragScalarN(
            "##Position",
            ImGuiDataType_Double,
            &position.x,
            3,
            0.01f,
            nullptr,
            nullptr,
            kScalarFormat);
        CaptureCursorDuringDrag(window);
        trackTransformGesture(mUndoStack, "Change Position", positionBeforeWidget, position,
            positionChanged, applyPosition, prefabRef, "Local Position"_hs);
        double3 positionBeforeReset = position;
        if (DrawPropertyReset("Position", position, double3(0.0)))
        {
            resetTransformValue(mUndoStack, "Reset Position", positionBeforeReset, position,
                applyPosition, prefabRef, "Local Position"_hs);
        }

        BeginPropertyRow("Rotation");
        drawTransformOverride(prefabRef, "Local Rotation"_hs, deferredAction);
        if (mRotationCacheSpace != mSpace)
        {
            mRotationCacheSpace = mSpace;
            mRotationCache = worldSpace
                ? mTransform.getWorldRotationEuler()
                : mTransform.getLocalRotationEuler();
        }
        float3& rotation = mRotationCache;
        float3 rotationBeforeWidget = rotation;
        // 跟 applyPosition 一样不能捕获 this, 但 Inspector 是单例窗口, 寿命贯穿整个编辑器
        // 会话, 捕获它是安全的——undo/redo 触发时借它现查一遍当前显示的 TransformPanel,
        // 是不是还是这同一个 Transform, 是的话把历史欧拉角原样写回它的缓存。
        auto applyRotation = [ref = transformRef, worldSpace, inspector = &mInspector](const float3& v)
        {
            Transform& transform = ref.resolve();
            if (worldSpace)
                transform.setWorldRotationEuler(v);
            else
                transform.setLocalRotationEuler(v);

            if (TransformPanel* panel = inspector->getTransformPanel())
            {
                Transform& displayed = panel->getTransform();
                if (&displayed == &transform)
                    panel->syncRotationCache(worldSpace, v);
                else if (IsDescendantOf(displayed, transform))
                    panel->refreshRotationCache();
            }
        };
        bool rotationChanged = ImGui::DragFloat3(
            "##Rotation",
            &rotation.x,
            0.1f,
            0.0f,
            0.0f,
            kScalarFormat);
        CaptureCursorDuringDrag(window);
        trackTransformGesture(mUndoStack, "Change Rotation", rotationBeforeWidget, rotation,
            rotationChanged, applyRotation, prefabRef, "Local Rotation"_hs);
        float3 rotationBeforeReset = rotation;
        if (DrawPropertyReset("Rotation", rotation, float3(0.0f)))
        {
            resetTransformValue(mUndoStack, "Reset Rotation", rotationBeforeReset, rotation,
                applyRotation, prefabRef, "Local Rotation"_hs);
        }

        BeginPropertyRow("Scale");
        drawTransformOverride(prefabRef, "Local Scale"_hs, deferredAction);
        float3 scale = worldSpace
            ? mTransform.getWorldScale()
            : mTransform.getLocalScale();
        float3 scaleBeforeWidget = scale;
        auto applyScale = [ref = transformRef, worldSpace](const float3& v)
        {
            if (worldSpace)
                ref.resolve().setWorldScale(v);
            else
                ref.resolve().setLocalScale(v);
        };
        bool scaleChanged = ImGui::DragFloat3(
            "##Scale",
            &scale.x,
            0.01f,
            0.0f,
            0.0f,
            kScalarFormat);
        CaptureCursorDuringDrag(window);
        if (scaleChanged && mScaleLocked)
            scale = applyProportionalScale(scaleBeforeWidget, scale);
        trackTransformGesture(mUndoStack, "Change Scale", scaleBeforeWidget, scale,
            scaleChanged, applyScale, prefabRef, "Local Scale"_hs);
        float3 scaleBeforeReset = scale;
        if (DrawPropertyReset("Scale", scale, float3(1.0f)))
        {
            resetTransformValue(mUndoStack, "Reset Scale", scaleBeforeReset, scale,
                applyScale, prefabRef, "Local Scale"_hs);
        }

        // 锁图标画在 Property 列的 "Scale" 标签后面, 必须等上面的 DragFloat3 和 trackGesture 都
        // 调完再切回第 0 列, 中间不能插入别的 item。
        ImGui::TableSetColumnIndex(0);
        const char* lockIcon = mScaleLocked ? ICON_MS_LOCK : ICON_MS_LOCK_OPEN;
        AlignVerticallyInRow(GetCurrentPropertyRowHeight(), ImGui::CalcTextSize(lockIcon).y);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::CalcTextSize("Scale").x + ImGui::GetStyle().ItemSpacing.x);
        if (TextOnlyButton(lockIcon))
            mScaleLocked = !mScaleLocked;

        BeginPropertyRow("Socket Name");
        drawTransformOverride(prefabRef, "Socket Name"_hs, deferredAction);
        const HString currentSocketName = mTransform.getSocketName();
        std::string socketName = currentSocketName.empty() ? std::string() : std::string(currentSocketName.toStringView());
        const std::string socketNameBeforeWidget = socketName;
        auto applySocketName = [ref = transformRef](const std::string& text)
        {
            ref.resolve().setSocketName(makeSocketName(text));
        };
        bool socketNameChanged = ImGui::InputText("##SocketName", &socketName);
        trackTransformGesture(mUndoStack, "Change Socket Name", socketNameBeforeWidget, socketName,
            socketNameChanged, applySocketName, prefabRef, "Socket Name"_hs);
        if (socketNameChanged)
        {
            refreshRotationCache();
        }
        const std::string socketNameBeforeReset = socketName;
        if (DrawPropertyReset("Socket Name", socketName, std::string()))
        {
            resetTransformValue(mUndoStack, "Reset Socket Name", socketNameBeforeReset, socketName,
                applySocketName, prefabRef, "Socket Name"_hs);
            refreshRotationCache();
        }

        EndPropertyTable();
        mSyncedVersion = mTransform.getChangeVersion();
        if (deferredAction)
            deferredAction();
    }
}
