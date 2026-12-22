#pragma once
#include <Core/Common/Api.h>
#include <variant>

#include <RenderBase/Proxy/ResourceProxy.h>
#include <RenderBase/Shader/Shader.h>
#include <RenderBase/Proxy/TextureProxy.h>
#include <RenderBase/Proxy/SamplerProxy.h>
#include <RenderBase/MaterialTypes.h>

#include <Core/Common/HString.h>
#include <RHI/Buffer.h>
#include <RHI/BindGroup.h>
#include <RHI/CommandList.h>

namespace hyp
{
    class HYP_API MaterialProxy : public ResourceProxy
    {
    public:
        struct Attributes
        {
            MaterialDomain domain = MaterialDomain::Surface;
            MaterialUsage usage = MaterialUsage::Default;
            ShadingModel shadingModel = ShadingModel::Standard;
            BlendMode blendMode = BlendMode::Opaque;
            bool ditherOpacityMask = false;
            bool doubleSided = true;
            bool tangentSpaceNormal = true;
            // 对应 MaterialTemplate::isAnisotropic(), 驱动 IS_ANISOTROPIC 宏, 见 Opaque.slang
            bool anisotropic = false;
            // 对应 MaterialTemplate::hasVertexPositionOffset(): 渲染线程判断能否走共享 shader/pipeline
            // 用它, makeShaderMacros() 也靠它驱动 HAS_VPO 宏(见 Opaque.slang)
            bool hasVertexPositionOffset = false;
            // 对应 MaterialTemplate::isTimeDependent(), 驱动 TIME_DEPENDENT_VPO 宏, 见 Opaque.slang
            bool isTimeDependent = false;
            DecalWriteFlags decalWriteFlags = DecalWriteFlags::None;
            // 为 true 时 CS Resolve 走 Builtin_Resolve(quad 隐式导数), 否则走 Builtin_ResolveGrad
            std::optional<bool> implicitDerivatives;
        };

        struct Parameter
        {
            MaterialParameterType type;
            HString name;
            using ValueType = std::variant<
                bool,
                int,
                float,
                float2,
                float3,
                float4,
                std::pair<TextureProxy*, SamplerProxy*>
            >;
            ValueType value;
        };

        MaterialProxy(
            Attributes attributes,
            std::shared_ptr<MaterialShader> materialShader,
            const std::vector<Parameter>& parameters
        );

        ~MaterialProxy() noexcept;

        // 0 保留给"没有材质", 排序键里只有 20 位有效
        uint32_t getId() const noexcept
        {
            return getIndex() + 1;
        }

        uint32_t getRenderMask() const noexcept
        {
            return mRenderMask;
        }

        Attributes getAttributes() const noexcept
        {
            return mAttributes;
        }

        static std::vector<ShaderMacro> makeShaderMacros(Attributes attributes);

        // Attributes::implicitDerivatives 为 nullopt 时首次调用会分析并缓存结果
        bool usesImplicitDerivatives();

        MaterialShader* getMaterialShader() const noexcept
        {
            return mMaterialShader.get();
        }

        void update(
            Attributes attributes,
            std::shared_ptr<MaterialShader> materialShader,
            const std::vector<Parameter>& parameters
        );

        void updateParameters(std::span<const Parameter> updatedParameters);

        const rhi::BindGroup* getParametersBindGroup() const noexcept
        {
            return mParametersBindGroup;
        }

        bool prepare(rhi::CommandList& cmdList) override;

        bool isParametersDirty() const noexcept
        {
            return mParametersDirty || mTextureParametersDirty;
        }

        ShaderVariant getOrCreateShaderVariant(
            HString renderTag,
            VertexLayout vertexLayout
        ) noexcept;

        // RenderTagFlags::Geometry_Only 的 render tag 下,静态不透明且无顶点位置偏移的材质会被
        // 重定向到跨材质共享的 shader,此时不应该再绑材质参数 bind group(共享 shader 根本没有
        // 材质参数),getOrCreateShaderVariant 内部据此选择共享/独立 shader,这里暴露判断结果供
        // pass 侧决定要不要把材质参数 bind group layout 塞进 pipeline layout
        bool usesSharedGeometryShader(HString renderTag) const noexcept;

        void cachePipeline(
            HString renderTag,
            VertexLayout vertexLayout,
            rhi::Pipeline* pipeline
        );

        rhi::Pipeline* getCachedPipeline(
            HString renderTag,
            VertexLayout vertexLayout
        ) const noexcept;

    private:
        struct ParameterBinding
        {
            Parameter parameter;
            uint32_t offset;
            uint32_t size;
            uint32_t bindingSlot;

            ParameterBinding() = default;

            ParameterBinding(Parameter p, uint32_t o, uint32_t s, uint32_t slot)
                : parameter(p), offset(o), size(s), bindingSlot(slot)
            {
            }
        };

        struct BoundTextureBinding
        {
            uint64_t textureViewId = 0;
            uint64_t samplerId = 0;
        };

        void copyParameterBindingToUniformBufferCache(const ParameterBinding& binding);

        void buildParameterBindings(const std::vector<Parameter>& parameters);

        void uploadToGPU(rhi::CommandList& cmdList);

        uint32_t evaluateBuiltinRenderMask(Attributes attributes) noexcept;

        void createParameterResources();

        void updateParametersBindGroup();

        void destroyParameterResources();

    private:
        uint32_t mRenderMask;
        Attributes mAttributes;
        std::shared_ptr<MaterialShader> mMaterialShader;
        // 由 makeShaderMacros(mAttributes) 派生,传给 getOrCreateShaderVariant;同一个
        // mMaterialShader 可能被多个 Attributes 组合不同的 Proxy 共用,各自缓存各自的 variant
        std::vector<ShaderMacro> mShaderMacros;
        std::optional<bool> mUsesImplicitDerivatives;

        bool mBindlessEnabled;
        std::vector<ParameterBinding> mParameterBindings;
        // Proxy 在原槽位重建后地址不变，非 Bindless 材质需要保留上次绑定的 RHI 资源 ID。
        std::vector<BoundTextureBinding> mBoundTextureBindings;
        std::unordered_map<HString, uint32_t> mNameToBindingIndex;
        std::vector<uint8_t> mParametersBufferCache;

        TRefCountPtr<rhi::Buffer> mParametersBuffer;
        TRefCountPtr<rhi::BindGroupLayout> mParametersBindGroupLayout;
        TRefCountPtr<rhi::BindGroup> mParametersBindGroup;
        bool mParametersDirty = false;
        bool mTextureParametersDirty = false;

        struct PipelineLookupKey
        {
            VertexLayout vertexLayout;
            HString renderTag;

            bool operator==(const PipelineLookupKey& other) const
            {
                return vertexLayout == other.vertexLayout &&
                    renderTag == other.renderTag;
            }
        };

        struct PipelineLookupKeyHasher
        {
            size_t operator()(const PipelineLookupKey& key) const
            {
                size_t seed = 0;
                Hash::combine(seed, key.vertexLayout.getId());
                Hash::combine(seed, key.renderTag);
                return seed;
            }
        };
        std::unordered_map<PipelineLookupKey, TRefCountPtr<rhi::Pipeline>, PipelineLookupKeyHasher> mCachedPipelines;

    };

    template <>
    struct TProxyTraits<ProxyType::Material>
    {
        using Proxy = MaterialProxy;
    };
}
