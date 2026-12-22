#pragma once
#include <Core/Common/Api.h>
#include "MaterialTemplate.h"

namespace hyp
{
    class HYP_API MaterialInstance : public Material
    {
        REFLECT_CLASS(MaterialInstance)
        friend class MaterialTemplate;
    public:
        MaterialInstance();

        ~MaterialInstance();

        void preDestroy() override;

        void finalizeLoad() override;

        void setTemplate(MaterialTemplate* newTemplate);

        MaterialTemplate* getTemplate() const noexcept
        {
            return mTemplate;
        }

        struct ParameterOverride
        {
            HString name;
            bool enabled = false;
            // nullopt 表示这个参数从未被设置过
            std::optional<MaterialParameterValue> value;
        };

        bool setParameterOverriddenValue(uint32_t index, const MaterialParameterValue& value);

        void setParameterOverrideEnabled(uint32_t index, bool enabled);

        // Raw override state (not resolved against the template default), or nullptr if index is out of range.
        const ParameterOverride* getParameterOverride(uint32_t index) const;

        std::optional<MaterialParameterValue> getParameterEffectiveValue(uint32_t index) const;

        void setAlphaCutoffOverride(std::optional<float> alphaCutoff) noexcept;

        std::optional<float> getAlphaCutoffOverride() const noexcept
        {
            return mAlphaCutoffOverride;
        }

        float getEffectiveAlphaCutoff() const noexcept;

        void setDoubleSidedOverride(std::optional<bool> doubleSided) noexcept;

        std::optional<bool> getDoubleSidedOverride() const noexcept
        {
            return mDoubleSidedOverride;
        }

        bool getEffectiveDoubleSided() const noexcept;

        void onTemplateUpdated(MaterialTemplate::DirtyFlags dirtyFlags);

        void onParameterResourceChanged() override;

    private:
        std::vector<MaterialParameter> makeEffectiveParameters();

        void createMaterialProxy(MaterialProxyHandle handle) override;

        void updateParameter(uint32_t index);

        void updateAllParameters();

        void updateMaterialProxy();

        void reconcileParameterOverrides();

        void syncResourceObserver();

    private:
        MaterialTemplate* mTemplate = nullptr;
        // 下标对齐模板的参数下标, 模板为空时为空
        std::vector<ParameterOverride> mParameterOverrides;

        std::optional<float> mAlphaCutoffOverride;
        std::optional<bool> mDoubleSidedOverride;

        MaterialResourceObserver mResourceObserver;
    };

    template <> HYP_API Type* Reflection::createType<MaterialInstance::ParameterOverride>();

    template <> HYP_API Type* Reflection::createType<MaterialInstance>();
}
