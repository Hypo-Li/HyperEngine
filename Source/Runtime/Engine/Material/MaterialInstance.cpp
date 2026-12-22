#include "MaterialInstance.h"

#include "../Config.h"
#include "../Context.h"
#include <RenderBase/RenderFrontend.h>
#include <RenderBase/Proxy/MaterialProxy.h>

#include <algorithm>
#include <span>

namespace hyp
{
    namespace
    {
        const MaterialProxy::Attributes kDefaultAttributes;
    }

    REGISTER_CLASS(MaterialInstance)

    MaterialInstance::MaterialInstance() :
        mResourceObserver(*this)
    {
    }

    MaterialInstance::~MaterialInstance() = default;

    void MaterialInstance::preDestroy()
    {
        if (mTemplate)
        {
            mTemplate->unregisterInstance(this);
            mTemplate = nullptr;
        }
        mResourceObserver.sync({});
        Material::preDestroy();
    }

    void MaterialInstance::finalizeLoad()
    {
        if (mTemplate)
            mTemplate->registerInstance(this);
        reconcileParameterOverrides();
        syncResourceObserver();
    }

    void MaterialInstance::setTemplate(MaterialTemplate* newTemplate)
    {
        if (mTemplate == newTemplate)
            return;

        if (mTemplate)
            mTemplate->unregisterInstance(this);

        mTemplate = newTemplate;
        mParameterOverrides.clear();

        if (mTemplate)
        {
            mTemplate->registerInstance(this);
            reconcileParameterOverrides();
        }
        syncResourceObserver();
        updateMaterialProxy();
    }

    bool MaterialInstance::setParameterOverriddenValue(uint32_t index, const MaterialParameterValue& value)
    {
        if (index >= mParameterOverrides.size() || index >= mTemplate->getParameterCount())
            return false;

        const MaterialParameterType type = value.getType();
        if (mTemplate->getParameters()[index].value.getType() != type)
            return false;

        ParameterOverride& parameterOverride = mParameterOverrides[index];
        const bool sameValue = parameterOverride.value && *parameterOverride.value == value;
        if (parameterOverride.enabled && sameValue)
            return true;

        const bool isResource = isTextureParameterType(type) || type == MaterialParameterType::Font;
        parameterOverride.enabled = true;
        parameterOverride.value = value;
        if (isResource && !sameValue)
            syncResourceObserver();

        if (getMaterialProxyHandle().isValid())
            updateParameter(index);

        return true;
    }

    void MaterialInstance::setParameterOverrideEnabled(uint32_t index, bool enabled)
    {
        if (index >= mParameterOverrides.size() || index >= mTemplate->getParameterCount())
            return;

        ParameterOverride& parameterOverride = mParameterOverrides[index];
        parameterOverride.enabled = enabled;
        if (!parameterOverride.value)
        {
            parameterOverride.value = mTemplate->getParameters()[index].value;
            syncResourceObserver();
        }

        if (getMaterialProxyHandle().isValid())
            updateParameter(index);
    }

    const MaterialInstance::ParameterOverride* MaterialInstance::getParameterOverride(uint32_t index) const
    {
        return index < mParameterOverrides.size() ? &mParameterOverrides[index] : nullptr;
    }

    std::optional<MaterialParameterValue> MaterialInstance::getParameterEffectiveValue(uint32_t index) const
    {
        if (!mTemplate || index >= mTemplate->getParameterCount())
            return std::nullopt;

        if (index < mParameterOverrides.size())
        {
            const ParameterOverride& parameterOverride = mParameterOverrides[index];
            if (parameterOverride.enabled && parameterOverride.value)
                return parameterOverride.value;
        }
        return mTemplate->getParameters()[index].value;
    }

    void MaterialInstance::setAlphaCutoffOverride(std::optional<float> alphaCutoff) noexcept
    {
        if (mAlphaCutoffOverride == alphaCutoff)
            return;

        mAlphaCutoffOverride = alphaCutoff;
        if (mTemplate)
            mTemplate->updateAlphaCutoffParameter(getMaterialProxyHandle(), getEffectiveAlphaCutoff());
    }

    float MaterialInstance::getEffectiveAlphaCutoff() const noexcept
    {
        return mAlphaCutoffOverride.value_or(mTemplate ? mTemplate->getAlphaCutoff() : MaterialTemplate::kDefaultAlphaCutoff);
    }

    void MaterialInstance::setDoubleSidedOverride(std::optional<bool> doubleSided) noexcept
    {
        if (mDoubleSidedOverride == doubleSided)
            return;

        mDoubleSidedOverride = doubleSided;
        if (getMaterialProxyHandle().isValid())
        {
            updateMaterialProxy();
        }
    }

    bool MaterialInstance::getEffectiveDoubleSided() const noexcept
    {
        return mDoubleSidedOverride.value_or(mTemplate ? mTemplate->isDoubleSided() : kDefaultAttributes.doubleSided);
    }

    void MaterialInstance::onTemplateUpdated(MaterialTemplate::DirtyFlags dirtyFlags)
    {
        if (enumHasAnyFlags(dirtyFlags, MaterialTemplate::DirtyFlags::Shader))
        {
            reconcileParameterOverrides();
            syncResourceObserver();
        }

        if (enumHasAnyFlags(dirtyFlags, MaterialTemplate::DirtyFlags::Pipeline | MaterialTemplate::DirtyFlags::Shader))
        {
            updateMaterialProxy();
        }
        else if (enumHasAnyFlags(dirtyFlags, MaterialTemplate::DirtyFlags::Parameters))
        {
            updateAllParameters();
        }
        else if (enumHasAnyFlags(dirtyFlags, MaterialTemplate::DirtyFlags::AlphaCutoff) && !mAlphaCutoffOverride && mTemplate)
        {
            mTemplate->updateAlphaCutoffParameter(getMaterialProxyHandle(), mTemplate->getAlphaCutoff());
        }
    }

    void MaterialInstance::onParameterResourceChanged()
    {
        updateAllParameters();
    }

    std::vector<MaterialParameter> MaterialInstance::makeEffectiveParameters()
    {
        auto materialInstanceParams = mTemplate->makeEffectiveParameterList(getEffectiveAlphaCutoff());
        const auto parameterCount = mTemplate->getParameterCount();
        for (uint32_t i = 0; i < mParameterOverrides.size() && i < parameterCount; ++i)
        {
            const ParameterOverride& parameterOverride = mParameterOverrides[i];
            if (parameterOverride.enabled && parameterOverride.value)
                materialInstanceParams[i].value = *parameterOverride.value;
        }

        return materialInstanceParams;
    }

    void MaterialInstance::createMaterialProxy(MaterialProxyHandle handle)
    {
        MaterialProxy::Attributes attributes;
        MaterialShaderHandle shaderHandle;
        std::vector<MaterialParameter> effectiveParameters;
        if (mTemplate)
        {
            attributes.domain = mTemplate->getMaterialDomain();
            attributes.usage = isMaterialUsageSupported(attributes.domain, mTemplate->getMaterialUsage()) ? mTemplate->getMaterialUsage() : MaterialUsage::Default;
            attributes.shadingModel = mTemplate->getShadingModel();
            attributes.blendMode = mTemplate->getBlendMode();
            attributes.ditherOpacityMask = mTemplate->isDitherOpacityMask();
            attributes.doubleSided = getEffectiveDoubleSided();
            attributes.tangentSpaceNormal = mTemplate->isTangentSpaceNormal();
            attributes.anisotropic = mTemplate->isAnisotropic();
            attributes.hasVertexPositionOffset = mTemplate->hasVertexPositionOffset();
            attributes.isTimeDependent = mTemplate->isTimeDependent();
            attributes.decalWriteFlags = mTemplate->getDecalWriteFlags();
            attributes.implicitDerivatives = mTemplate->requiresImplicitDerivatives();

            shaderHandle = mTemplate->getOrCreateMaterialShader();
            effectiveParameters = makeEffectiveParameters();
        }

        std::vector<MaterialProxy::Parameter> proxyParams;
        std::vector<std::pair<TextureProxyHandle, SamplerProxyHandle>> textureBindings;
        makeMaterialProxyParameters(effectiveParameters, proxyParams, textureBindings);

        auto& renderFrontend = Context::get().getRenderFrontend();
        renderFrontend.enqueueLambda(
            [shaderHandle,
            handle,
            attributes,
            parameters = std::move(proxyParams),
            textureBindings = std::move(textureBindings)
            ](FrameContext& context) mutable
            {
                auto& proxyManager = context.getProxyManager();
                resolveTextureBindings(parameters, textureBindings, proxyManager);

                std::shared_ptr<MaterialShader> materialShader = shaderHandle.isValid()
                    ? context.getMaterialShaderManager().getMaterialShader(shaderHandle)
                    : nullptr;
                proxyManager.createProxy(
                    handle,
                    attributes,
                    materialShader,
                    parameters
                );
            }
        );
    }

    void MaterialInstance::updateParameter(uint32_t index)
    {
        if (!getMaterialProxyHandle().isValid())
            return;

        auto effectiveValueOpt = getParameterEffectiveValue(index);
        assert(effectiveValueOpt.has_value());

        const MaterialParameterType type = effectiveValueOpt->getType();
        if (!isTextureParameterType(type) && type != MaterialParameterType::Font)
        {
            MaterialProxy::Parameter proxyParam;
            proxyParam.type = type;
            proxyParam.name = mTemplate->getParameterName(index);
            effectiveValueOpt->visit([&proxyParam](auto&& value)
            {
                using ValueType = std::decay_t<decltype(value)>;
                if constexpr (!is_sampled_texture_v<ValueType> && !std::is_same_v<ValueType, SampledFont>)
                    proxyParam.value = value;
            });

            Context::get().getRenderFrontend().enqueueLambda(
                [proxyHandle = getMaterialProxyHandle(), proxyParam](FrameContext& context)
                {
                    context.getProxyManager().getProxy(proxyHandle)->updateParameters(std::span(&proxyParam, 1));
                }
            );
            return;
        }

        std::vector<MaterialParameter> parameters(1);
        parameters[0].name = mTemplate->getParameterName(index);
        parameters[0].value = *effectiveValueOpt;

        std::vector<MaterialProxy::Parameter> proxyParams;
        std::vector<std::pair<TextureProxyHandle, SamplerProxyHandle>> textureBindings;
        makeMaterialProxyParameters(parameters, proxyParams, textureBindings);

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = getMaterialProxyHandle(),
            proxyParams = std::move(proxyParams),
            textureBindings = std::move(textureBindings)](FrameContext& context) mutable
            {
                auto& proxyManager = context.getProxyManager();
                resolveTextureBindings(proxyParams, textureBindings, proxyManager);
                MaterialProxy* proxy = proxyManager.getProxy(proxyHandle);
                proxy->updateParameters(proxyParams);
            }
        );
    }

    void MaterialInstance::updateAllParameters()
    {
        MaterialProxyHandle proxyHandle = getMaterialProxyHandle();
        if (!proxyHandle.isValid() || !mTemplate)
            return;

        auto effectiveParameters = makeEffectiveParameters();
        std::vector<MaterialProxy::Parameter> proxyParams;
        std::vector<std::pair<TextureProxyHandle, SamplerProxyHandle>> textureBindings;
        makeMaterialProxyParameters(effectiveParameters, proxyParams, textureBindings);

        auto& renderFrontend = Context::get().getRenderFrontend();
        renderFrontend.enqueueLambda(
            [proxyHandle,
            parameters = std::move(proxyParams),
            textureBindings = std::move(textureBindings)](FrameContext& context) mutable
            {
                auto& proxyManager = context.getProxyManager();
                resolveTextureBindings(parameters, textureBindings, proxyManager);

                MaterialProxy* proxy = proxyManager.getProxy(proxyHandle);
                proxy->updateParameters(parameters);
            }
        );
    }

    void MaterialInstance::updateMaterialProxy()
    {
        MaterialProxyHandle proxyHandle = getMaterialProxyHandle();
        if (!proxyHandle.isValid())
            return;

        MaterialProxy::Attributes attributes;
        MaterialShaderHandle shaderHandle;
        std::vector<MaterialParameter> effectiveParameters;
        if (mTemplate)
        {
            attributes.domain = mTemplate->getMaterialDomain();
            attributes.usage = isMaterialUsageSupported(attributes.domain, mTemplate->getMaterialUsage()) ? mTemplate->getMaterialUsage() : MaterialUsage::Default;
            attributes.shadingModel = mTemplate->getShadingModel();
            attributes.blendMode = mTemplate->getBlendMode();
            attributes.ditherOpacityMask = mTemplate->isDitherOpacityMask();
            attributes.doubleSided = getEffectiveDoubleSided();
            attributes.tangentSpaceNormal = mTemplate->isTangentSpaceNormal();
            attributes.anisotropic = mTemplate->isAnisotropic();
            attributes.hasVertexPositionOffset = mTemplate->hasVertexPositionOffset();
            attributes.isTimeDependent = mTemplate->isTimeDependent();
            attributes.decalWriteFlags = mTemplate->getDecalWriteFlags();
            attributes.implicitDerivatives = mTemplate->requiresImplicitDerivatives();

            shaderHandle = mTemplate->getOrCreateMaterialShader();
            effectiveParameters = makeEffectiveParameters();
        }

        std::vector<MaterialProxy::Parameter> proxyParams;
        std::vector<std::pair<TextureProxyHandle, SamplerProxyHandle>> textureBindings;
        makeMaterialProxyParameters(effectiveParameters, proxyParams, textureBindings);

        auto& renderFrontend = Context::get().getRenderFrontend();
        renderFrontend.enqueueLambda(
            [shaderHandle,
            proxyHandle,
            attributes,
            parameters = std::move(proxyParams),
            textureBindings = std::move(textureBindings)
            ](FrameContext& context) mutable
            {
                auto& proxyManager = context.getProxyManager();
                resolveTextureBindings(parameters, textureBindings, proxyManager);

                std::shared_ptr<MaterialShader> materialShader = shaderHandle.isValid()
                    ? context.getMaterialShaderManager().getMaterialShader(shaderHandle)
                    : nullptr;
                MaterialProxy* proxy = proxyManager.getProxy(proxyHandle);
                proxy->update(
                    attributes,
                    materialShader,
                    parameters
                );
            }
        );
    }

    void MaterialInstance::syncResourceObserver()
    {
        std::vector<MaterialParameterValue> values;
        values.reserve(mParameterOverrides.size());
        for (const ParameterOverride& parameterOverride : mParameterOverrides)
        {
            if (parameterOverride.value)
                values.push_back(*parameterOverride.value);
        }
        mResourceObserver.sync(values);
    }

    void MaterialInstance::reconcileParameterOverrides()
    {
        std::vector<ParameterOverride> reconciled;
        if (mTemplate)
        {
            std::span<const MaterialParameter> parameters = mTemplate->getParameters();
            reconciled.resize(parameters.size());
            for (size_t i = 0; i < parameters.size(); ++i)
            {
                reconciled[i].name = parameters[i].name;

                auto previous = std::find_if(mParameterOverrides.begin(), mParameterOverrides.end(),
                    [&parameters, i](const ParameterOverride& candidate) { return candidate.name == parameters[i].name; });
                if (previous == mParameterOverrides.end() || !previous->value)
                    continue;

                // 参数已被 Template 删除或类型改变 → 丢弃 override; 名字和类型都匹配才保留
                if (previous->value->getType() == parameters[i].value.getType())
                {
                    reconciled[i].enabled = previous->enabled;
                    reconciled[i].value = std::move(previous->value);
                }
            }
        }
        mParameterOverrides = std::move(reconciled);
    }

    template <> Type* Reflection::createType<MaterialInstance::ParameterOverride>()
    {
        auto s = new TStructure<MaterialInstance::ParameterOverride>("MaterialInstance.ParameterOverride");
        s->addProperty("Name", &MaterialInstance::ParameterOverride::name);
        s->addProperty("Enabled", &MaterialInstance::ParameterOverride::enabled);
        s->addProperty("Value", &MaterialInstance::ParameterOverride::value);
        return s;
    }

    template <> Type* Reflection::createType<MaterialInstance>()
    {
        auto c = new TClass<MaterialInstance, Material>("MaterialInstance");
        c->setDisplayName("Material Instance");
        c->addProperty("Template", &MaterialInstance::mTemplate)->addAttribute(attr::AssetPicker{});
        c->addProperty("Parameter Overrides", &MaterialInstance::mParameterOverrides);
        c->addProperty("Alpha Cutoff Override", &MaterialInstance::mAlphaCutoffOverride);
        c->addProperty("Double Sided Override", &MaterialInstance::mDoubleSidedOverride);
        return c;
    }

}
