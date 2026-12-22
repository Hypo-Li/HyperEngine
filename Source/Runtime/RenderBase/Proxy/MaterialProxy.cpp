#include <RenderBase/Proxy/MaterialProxy.h>
#include <RenderBase/RenderBackend.h>

#include <Core/Common/LogSystem.h>

namespace hyp
{
    static bool useDitherOpacityMask(const MaterialProxy::Attributes& attributes) noexcept
    {
        return attributes.ditherOpacityMask && attributes.blendMode == BlendMode::Masked;
    }

    static void markBoundTextureNeedsPrepare(const MaterialProxy::Parameter& parameter)
    {
        if (!isTextureParameterType(parameter.type))
            return;

        if (TextureProxy* texture = std::get<std::pair<TextureProxy*, SamplerProxy*>>(parameter.value).first)
            texture->markNeedsPrepare();
    }

    MaterialProxy::MaterialProxy(
        Attributes attributes,
        std::shared_ptr<MaterialShader> materialShader,
        const std::vector<Parameter>& parameters
    ) : mAttributes(attributes),
        mRenderMask(evaluateBuiltinRenderMask(attributes)),
        mMaterialShader(std::move(materialShader)),
        mShaderMacros(makeShaderMacros(attributes)),
        mUsesImplicitDerivatives(attributes.implicitDerivatives),
        mBindlessEnabled(getRenderBackend().getDevice().getFeatures().bindless)
    {
        buildParameterBindings(parameters);
        createParameterResources();
    }

    MaterialProxy::~MaterialProxy() noexcept
    {
        destroyParameterResources();
    }

    void MaterialProxy::update(
        Attributes attributes,
        std::shared_ptr<MaterialShader> materialShader,
        const std::vector<Parameter>& parameters
    )
    {
        destroyParameterResources();
        mAttributes = attributes;
        mRenderMask = evaluateBuiltinRenderMask(attributes);
        mMaterialShader = std::move(materialShader);
        mShaderMacros = makeShaderMacros(attributes);
        mUsesImplicitDerivatives = attributes.implicitDerivatives;
        buildParameterBindings(parameters);
        createParameterResources();

        mCachedPipelines.clear();
    }

    bool MaterialProxy::usesImplicitDerivatives()
    {
        if (!mUsesImplicitDerivatives)
        {
            const std::optional<bool> analyzed = mMaterialShader
                ? mMaterialShader->getOrAnalyzeImplicitDerivatives(mShaderMacros)
                : std::nullopt;
            mUsesImplicitDerivatives = analyzed.value_or(true);
        }
        return *mUsesImplicitDerivatives;
    }

    void MaterialProxy::updateParameters(std::span<const Parameter> updatedParameters)
    {
        for (auto& parameter : updatedParameters)
        {
            auto it = mNameToBindingIndex.find(parameter.name);
            if (it != mNameToBindingIndex.end())
            {
                auto& binding = mParameterBindings[it->second];

                assert(parameter.type == binding.parameter.type);
                binding.parameter = parameter;

                if (isTextureParameterType(binding.parameter.type) && !mBindlessEnabled)
                {
                    const auto& [texture, sampler] = std::get<std::pair<TextureProxy*, SamplerProxy*>>(parameter.value);
                    const auto& bound = mBoundTextureBindings[(binding.bindingSlot - 1) / 2];
                    if (bound.textureViewId != texture->getTextureView().getUniqueId() ||
                        bound.samplerId != sampler->getSampler().getUniqueId())
                    {
                        mTextureParametersDirty = true;
                    }
                }
                else
                {
                    copyParameterBindingToUniformBufferCache(binding);
                    mParametersDirty = true;
                }

                markBoundTextureNeedsPrepare(parameter);
                markNeedsPrepare();
            }
        }
    }

    static uint32_t getStd140Alignment(MaterialParameterType type) noexcept
    {
        switch (type)
        {
        case MaterialParameterType::Bool:
        case MaterialParameterType::Int:
        case MaterialParameterType::Float:
            return 4;
        case MaterialParameterType::Float2:
            return 8;
        case MaterialParameterType::Float3:
            return 16;
        case MaterialParameterType::Float4:
            return 16;
        case MaterialParameterType::Texture_2D:
        case MaterialParameterType::Texture_2D_Array:
        case MaterialParameterType::Texture_3D:
        case MaterialParameterType::Texture_Cube:
            return 4;
        default:
            assert(false && "Invalid Material Parameter Type");
            return 0;
        }
    }

    static uint32_t getParameterSize(MaterialParameterType type) noexcept
    {
        switch (type)
        {
        case MaterialParameterType::Bool:
        case MaterialParameterType::Int:
        case MaterialParameterType::Float:
            return 4;
        case MaterialParameterType::Float2:
            return 8;
        case MaterialParameterType::Float3:
            return 12;
        case MaterialParameterType::Float4:
            return 16;
        case MaterialParameterType::Texture_2D:
        case MaterialParameterType::Texture_2D_Array:
        case MaterialParameterType::Texture_3D:
        case MaterialParameterType::Texture_Cube:
            return 8;
        default:
            assert(false && "Invalid Material Parameter Type");
            return 0;
        }
    }

    bool MaterialProxy::prepare(rhi::CommandList& cmdList)
    {
        if (isParametersDirty())
        {
            uploadToGPU(cmdList);
        }
        return true;
    }

    ShaderVariant MaterialProxy::getOrCreateShaderVariant(
        HString renderTag,
        VertexLayout vertexLayout
    ) noexcept
    {
        auto& materialShaderManager = getRenderBackend().getMaterialShaderManager();

        if ((mAttributes.usage == MaterialUsage::Spline_Mesh && vertexLayout.getType() != VertexLayoutType::Spline_Mesh)
            || (mAttributes.usage == MaterialUsage::Globe && vertexLayout.getType() != VertexLayoutType::Globe))
        {
            LOG_ERROR("Material usage is incompatible with the vertex layout.");
            return materialShaderManager.getErrorMaterialShader(renderTag, vertexLayout);
        }

        if (usesSharedGeometryShader(renderTag))
        {
            MaterialShader* sharedShader = materialShaderManager.getOrCreateSharedGeometryShader(renderTag);
            if (auto variant = sharedShader->getOrCreateVariant(renderTag, vertexLayout, {}))
                return *variant;
            return materialShaderManager.getErrorMaterialShader(renderTag, vertexLayout);
        }

        if (mMaterialShader)
        {
            if (auto variant = mMaterialShader->getOrCreateVariant(renderTag, vertexLayout, mShaderMacros))
                return *variant;
        }
        return materialShaderManager.getErrorMaterialShader(renderTag, vertexLayout);
    }

    bool MaterialProxy::usesSharedGeometryShader(HString renderTag) const noexcept
    {
        return getRenderBackend().getRenderTagRegistry().hasFlags(renderTag, RenderTagFlags::Geometry_Only)
            && mAttributes.blendMode == BlendMode::Opaque
            && !mAttributes.hasVertexPositionOffset;
    }

    void MaterialProxy::cachePipeline(
        HString renderTag,
        VertexLayout vertexLayout,
        rhi::Pipeline* pipeline
    )
    {
        PipelineLookupKey pipelineLookupKey = {};
        pipelineLookupKey.vertexLayout = vertexLayout;
        pipelineLookupKey.renderTag = renderTag;
        mCachedPipelines[pipelineLookupKey] = pipeline;
    }

    rhi::Pipeline* MaterialProxy::getCachedPipeline(
        HString renderTag,
        VertexLayout vertexLayout
    ) const noexcept
    {
        PipelineLookupKey pipelineLookupKey = {};
        pipelineLookupKey.vertexLayout = vertexLayout;
        pipelineLookupKey.renderTag = renderTag;
        auto it = mCachedPipelines.find(pipelineLookupKey);
        if (it != mCachedPipelines.end())
            return it->second;
        return nullptr;
    }

    void MaterialProxy::copyParameterBindingToUniformBufferCache(const ParameterBinding& binding)
    {
        if (binding.size == 0)
            return;

        std::visit([&](auto&& arg)
            {
                using T = std::decay_t<decltype(arg)>;
                if constexpr (std::is_same_v<T, std::pair<TextureProxy*, SamplerProxy*>>)
                {
                    if (mBindlessEnabled)
                    {
                        uint32_t indices[2];
                        indices[0] = arg.first->getBindlessHandle().index;
                        indices[1] = arg.second->getBindlessHandle().index;
                        memcpy(mParametersBufferCache.data() + binding.offset, indices, binding.size);
                    }
                }
                else if constexpr (std::is_same_v<T, bool>)
                {
                    // C++ bool 只有 1 字节, binding.size(Bool 类型对应 uint, 4 字节)按原始
                    // memcpy 会多读 3 字节没初始化的垃圾——显式转成 uint32_t 再拷贝
                    uint32_t boolValue = arg ? 1u : 0u;
                    memcpy(mParametersBufferCache.data() + binding.offset, &boolValue, binding.size);
                }
                else
                {
                    memcpy(mParametersBufferCache.data() + binding.offset, &arg, binding.size);
                }
            },
            binding.parameter.value
        );
    }

    void MaterialProxy::buildParameterBindings(const std::vector<Parameter>& parameters)
    {
        mParameterBindings.clear();
        mNameToBindingIndex.clear();

        mParameterBindings.reserve(parameters.size());

        uint32_t currentOffset = 0;
        uint32_t textureIndex = 0;

        for (const auto& parameter : parameters)
        {
            const bool isTexture = isTextureParameterType(parameter.type);
            if (isTexture && !mBindlessEnabled)
            {
                uint32_t bindingSlot = 1 + 2 * textureIndex;
                ++textureIndex;

                mNameToBindingIndex[parameter.name] = static_cast<uint32_t>(mParameterBindings.size());
                mParameterBindings.emplace_back(parameter, 0u, 0u, bindingSlot);
            }
            else
            {
                uint32_t alignment = getStd140Alignment(parameter.type);
                uint32_t size = getParameterSize(parameter.type);

                currentOffset = (currentOffset + alignment - 1) & ~(alignment - 1);

                mNameToBindingIndex[parameter.name] = static_cast<uint32_t>(mParameterBindings.size());
                mParameterBindings.emplace_back(parameter, currentOffset, size, 0u);

                currentOffset += size;
            }
        }

        uint32_t uniformBufferSize = 0;
        for (const auto& binding : mParameterBindings)
        {
            if (binding.size > 0)
                uniformBufferSize = std::max(uniformBufferSize, binding.offset + binding.size);
        }
        if (uniformBufferSize > 0)
        {
            static constexpr uint32_t kMaxAlignment = 16;
            uniformBufferSize = (uniformBufferSize + kMaxAlignment - 1) & ~(kMaxAlignment - 1);
        }

        mParametersBufferCache.resize(uniformBufferSize);
        for (const auto& binding : mParameterBindings)
        {
            copyParameterBindingToUniformBufferCache(binding);
        }

        mParametersDirty = true;
        mBoundTextureBindings.assign(textureIndex, BoundTextureBinding{});
        mTextureParametersDirty = !mBoundTextureBindings.empty();

        for (const auto& binding : mParameterBindings)
        {
            markBoundTextureNeedsPrepare(binding.parameter);
        }
        markNeedsPrepare();
    }

    void MaterialProxy::uploadToGPU(rhi::CommandList& cmdList)
    {
        assert(mParametersDirty || mTextureParametersDirty);

        if (mParametersBufferCache.empty() && !mParametersBindGroup)
        {
            mParametersDirty = false;
            mTextureParametersDirty = false;
            return;
        }

        if (mParametersBuffer && mParametersDirty)
        {
            rhi::BufferBarrier preBarrier;
            preBarrier.buffer = mParametersBuffer;
            preBarrier.offset = 0;
            preBarrier.size = mParametersBufferCache.size();
            preBarrier.oldState = rhi::ResourceState::Shader_Uniform;
            preBarrier.newState = rhi::ResourceState::Transfer_Dst;
            cmdList.insertBarriers({ &preBarrier, 1 });

            auto allocation = getRenderBackend().getStagingAllocator().forceAllocate(mParametersBufferCache.size());
            std::memcpy(allocation.mappedData, mParametersBufferCache.data(), mParametersBufferCache.size());
            rhi::BufferCopyRegion region;
            region.srcOffset = allocation.offset;
            region.dstOffset = 0;
            region.size = allocation.size;
            cmdList.copyBuffer(allocation.buffer, mParametersBuffer, { &region, 1 });

            rhi::BufferBarrier postBarrier;
            postBarrier.buffer = mParametersBuffer;
            postBarrier.offset = 0;
            postBarrier.size = allocation.size;
            postBarrier.oldState = rhi::ResourceState::Transfer_Dst;
            postBarrier.newState = rhi::ResourceState::Shader_Uniform;
            cmdList.insertBarriers({ &postBarrier, 1 });

            mParametersDirty = false;
        }

        if (!mBindlessEnabled && mParametersBindGroup && mTextureParametersDirty)
        {
            getRenderBackend().getDeferredTaskQueue().push(
                [parametersBindGroup = std::move(mParametersBindGroup)]() mutable
                {
                    parametersBindGroup = nullptr;
                },
                kMaxFramesInFlight
            );

            updateParametersBindGroup();
        }
    }

    uint32_t MaterialProxy::evaluateBuiltinRenderMask(Attributes attributes) noexcept
    {
        const auto& registry = getRenderBackend().getRenderTagRegistry();
        uint32_t mask = registry.getBuiltinRenderMask(attributes.domain, attributes.blendMode);
        if (attributes.hasVertexPositionOffset)
            mask &= ~(registry.getBuiltinVGResolveMask() | registry.getBuiltinVGResolveGradMask());
        return mask;
    }

    std::vector<ShaderMacro> MaterialProxy::makeShaderMacros(Attributes attributes)
    {
        std::vector<ShaderMacro> shaderMacros;
        shaderMacros.reserve(8);
        shaderMacros.emplace_back("MATERIAL_DOMAIN"_hs, HString(getShaderMacroName(attributes.domain)));
        shaderMacros.emplace_back("MATERIAL_USAGE"_hs, HString(getShaderMacroName(attributes.usage)));
        shaderMacros.emplace_back("BLEND_MODE"_hs, HString(getShaderMacroName(attributes.blendMode)));
        shaderMacros.emplace_back("SHADING_MODEL"_hs, HString(getShaderMacroName(attributes.shadingModel)));
        // 不能像上下几个那样只在 true 时发射——宏缺席时 Opaque.slang 的 #ifndef 兜底会把它定义成 1
        shaderMacros.emplace_back("TANGENT_SPACE_NORMAL"_hs, attributes.tangentSpaceNormal ? "1"_hs : "0"_hs);
        if (attributes.anisotropic)
            shaderMacros.emplace_back("IS_ANISOTROPIC"_hs, "1"_hs);
        // 消费处见 Opaque.slang 的 HAS_VPO/TIME_DEPENDENT_VPO
        if (attributes.hasVertexPositionOffset)
            shaderMacros.emplace_back("HAS_VPO"_hs, "1"_hs);
        if (attributes.hasVertexPositionOffset && attributes.isTimeDependent)
            shaderMacros.emplace_back("TIME_DEPENDENT_VPO"_hs, "1"_hs);
        if (useDitherOpacityMask(attributes))
            shaderMacros.emplace_back("DITHER_OPACITY_MASK"_hs, "1"_hs);
        return shaderMacros;
    }

    void MaterialProxy::createParameterResources()
    {
        if ((mParameterBindings.empty() && !useDitherOpacityMask(mAttributes)) || !mMaterialShader)
            return;

        auto& device = getRenderBackend().getDevice();

        if (!mParametersBufferCache.empty())
        {
            rhi::BufferDesc bufferDesc;
            bufferDesc.size = mParametersBufferCache.size();
            bufferDesc.usage = rhi::BufferUsage::Uniform | rhi::BufferUsage::Transfer_Dst;
            mParametersBuffer = device.createBuffer(bufferDesc, rhi::MemoryType::Gpu_Only);
        }

        std::vector<rhi::BindGroupLayoutEntry> layoutEntries;
        if (mParametersBuffer)
        {
            auto& uniformEntry = layoutEntries.emplace_back();
            uniformEntry.binding = 0;
            uniformEntry.type = rhi::BindingType::Uniform_Buffer;
            uniformEntry.access = rhi::BindingAccess::Read_Only;
            uniformEntry.count = 1;
            uniformEntry.stageFlags = rhi::ShaderStage::All;
        }

        if (!mBindlessEnabled)
        {
            for (const auto& binding : mParameterBindings)
            {
                if (isTextureParameterType(binding.parameter.type))
                {
                    auto [texture, sampler] = std::get<std::pair<TextureProxy*, SamplerProxy*>>(binding.parameter.value);

                    auto& textureEntry = layoutEntries.emplace_back();
                    textureEntry.binding = binding.bindingSlot;
                    textureEntry.type = rhi::BindingType::Sampled_Texture;
                    textureEntry.access = rhi::BindingAccess::Read_Only;
                    textureEntry.count = 1;
                    textureEntry.textureViewType = texture->getTextureView().getDesc().type;
                    textureEntry.textureSampleType = rhi::TextureSampleType::Float;
                    textureEntry.stageFlags = rhi::ShaderStage::All;

                    auto& samplerEntry = layoutEntries.emplace_back();
                    samplerEntry.binding = binding.bindingSlot + 1;
                    samplerEntry.type = rhi::BindingType::Sampler;
                    samplerEntry.access = rhi::BindingAccess::Read_Only;
                    samplerEntry.count = 1;
                    samplerEntry.samplerBindingType = rhi::SamplerBindingType::Filtering;
                    samplerEntry.stageFlags = rhi::ShaderStage::All;
                }
            }
        }

        rhi::TextureView* blueNoiseView = &getRenderBackend().getDefaultResources().getBlueNoiseVec2View();
        if (useDitherOpacityMask(mAttributes))
        {
            auto& blueNoiseEntry = layoutEntries.emplace_back();
            blueNoiseEntry.binding = 1 + 2 * static_cast<uint32_t>(mBoundTextureBindings.size());
            blueNoiseEntry.type = rhi::BindingType::Sampled_Texture;
            blueNoiseEntry.access = rhi::BindingAccess::Read_Only;
            blueNoiseEntry.count = 1;
            blueNoiseEntry.textureViewType = blueNoiseView->getDesc().type;
            blueNoiseEntry.textureSampleType = rhi::TextureSampleType::Float;
            blueNoiseEntry.stageFlags = rhi::ShaderStage::All;
        }

        if (layoutEntries.empty())
            return;

        mParametersBindGroupLayout = getRenderBackend().getBindGroupLayoutCache().getOrCreate(layoutEntries);
        updateParametersBindGroup();
    }

    void MaterialProxy::updateParametersBindGroup()
    {
        mParametersBindGroup = getRenderBackend().getDevice().createBindGroup(*mParametersBindGroupLayout);

        rhi::BufferBindingInfo bufferBinding;
        std::vector<rhi::TextureView*> textureBindings;
        std::vector<rhi::Sampler*> samplerBindings;
        // BindGroupEntry 的 span 指向数组元素，填充期间不能扩容。
        textureBindings.reserve(mBoundTextureBindings.size());
        samplerBindings.reserve(mBoundTextureBindings.size());

        std::vector<rhi::BindGroupEntry> bindingEntries;
        if (mParametersBuffer)
        {
            bufferBinding = { mParametersBuffer, 0, mParametersBufferCache.size() };
            auto& entry = bindingEntries.emplace_back();
            entry.binding = 0u;
            entry.type = rhi::BindingType::Uniform_Buffer;
            entry.buffers = { &bufferBinding, 1 };
        }

        if (!mBindlessEnabled)
        {
            for (const auto& binding : mParameterBindings)
            {
                if (!isTextureParameterType(binding.parameter.type))
                    continue;

                const auto& [texture, sampler] = std::get<std::pair<TextureProxy*, SamplerProxy*>>(binding.parameter.value);
                textureBindings.push_back(&texture->getTextureView());
                samplerBindings.push_back(&sampler->getSampler());

                auto& textureEntry = bindingEntries.emplace_back();
                textureEntry.binding = binding.bindingSlot;
                textureEntry.type = rhi::BindingType::Sampled_Texture;
                textureEntry.textures = { &textureBindings.back(), 1 };

                auto& samplerEntry = bindingEntries.emplace_back();
                samplerEntry.binding = binding.bindingSlot + 1;
                samplerEntry.type = rhi::BindingType::Sampler;
                samplerEntry.samplers = { &samplerBindings.back(), 1 };
            }
        }

        rhi::TextureView* blueNoiseView = &getRenderBackend().getDefaultResources().getBlueNoiseVec2View();
        if (useDitherOpacityMask(mAttributes))
        {
            auto& blueNoiseEntry = bindingEntries.emplace_back();
            blueNoiseEntry.binding = 1 + 2 * static_cast<uint32_t>(mBoundTextureBindings.size());
            blueNoiseEntry.type = rhi::BindingType::Sampled_Texture;
            blueNoiseEntry.textures = { &blueNoiseView, 1 };
        }

        mParametersBindGroup->update(bindingEntries);
        for (size_t i = 0; i < mBoundTextureBindings.size(); ++i)
        {
            mBoundTextureBindings[i] = { textureBindings[i]->getUniqueId(), samplerBindings[i]->getUniqueId() };
        }
        mTextureParametersDirty = false;
    }

    void MaterialProxy::destroyParameterResources()
    {
        if (mParametersBuffer || mParametersBindGroup)
        {
            getRenderBackend().getDeferredTaskQueue().push(
                [parametersBuffer = std::move(mParametersBuffer),
                bindGroupLayout = std::move(mParametersBindGroupLayout),
                bindGroup = std::move(mParametersBindGroup)]() mutable
                {
                    bindGroup = nullptr;
                    bindGroupLayout = nullptr;
                    parametersBuffer = nullptr;
                },
                kMaxFramesInFlight
            );
        }
    }

}
