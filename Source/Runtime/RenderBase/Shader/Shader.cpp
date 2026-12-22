#include <RenderBase/Shader/Shader.h>
#include <RenderBase/Shader/ShaderCompiler.h>

#include <format>
#include <string_view>

#include <Core/Common/Hash.h>
#include <Core/Common/LogSystem.h>
#include <Core/Common/ModuleServiceRegistry.h>

namespace hyp
{
    template <> Type* Reflection::createType<ShaderMacro>()
    {
        auto s = new TStructure<ShaderMacro>("ShaderMacro");
        s->addProperty("Name", &ShaderMacro::name);
        s->addProperty("Value", &ShaderMacro::value);
        return s;
    }

    namespace
    {
        std::string_view getParameterTypeName(MaterialParameterType type)
        {
            switch (type)
            {
            // bool 不是 WGSL 的 host-shareable 类型, 不能出现在 uniform 地址空间的结构体里
            // (Dawn 编译期直接拒绝)——统一用 uint 表示布尔材质参数(0/1), SPIR-V/HLSL 也兼容
            case MaterialParameterType::Bool: return "uint";
            case MaterialParameterType::Int: return "int";
            case MaterialParameterType::Float: return "float";
            case MaterialParameterType::Float2: return "float2";
            case MaterialParameterType::Float3: return "float3";
            case MaterialParameterType::Float4: return "float4";
            default: return "unknown";
            }
        }

        std::string_view getTextureTypeName(MaterialParameterType type)
        {
            switch (type)
            {
            case MaterialParameterType::Texture_2D: return "Texture2D";
            case MaterialParameterType::Texture_2D_Array: return "Texture2DArray";
            case MaterialParameterType::Texture_3D: return "Texture3D";
            case MaterialParameterType::Texture_Cube: return "TextureCube";
            default: return "Texture2D";
            }
        }

        std::string_view getBindlessTextureMacroName(MaterialParameterType type)
        {
            switch (type)
            {
            case MaterialParameterType::Texture_2D: return "BINDLESS_TEXTURE2D";
            case MaterialParameterType::Texture_2D_Array: return "BINDLESS_TEXTURE2D_ARRAY";
            case MaterialParameterType::Texture_3D: return "BINDLESS_TEXTURE3D";
            case MaterialParameterType::Texture_Cube: return "BINDLESS_TEXTURE_CUBE";
            default: return "BINDLESS_TEXTURE2D";
            }
        }

        std::string makeBlueNoiseDeclaration(uint32_t occupiedTextureCount)
        {
            return std::format(
                "#if DITHER_OPACITY_MASK\n[[vk::binding({}, 2)]]\nTexture2D uBlueNoiseVec2;\n#endif\n",
                1 + 2 * occupiedTextureCount
            );
        }
    }

    // 材质参数里的标量/向量: 常量缓冲区结构体 + 让材质代码按参数名直接取值的宏
    std::string makeMaterialConstants(std::span<const MaterialParameterMetadata> parameterMetadata, bool bindlessEnabled)
    {
        if (parameterMetadata.empty())
            return {};

        std::string structBody;
        structBody.reserve(512);

        std::string macroPart;
        macroPart.reserve(512);

        for (const auto& parameter : parameterMetadata)
        {
            auto type = parameter.type;
            auto name = parameter.name.toStringView();

            if (isTextureParameterType(type))
            {
                if (bindlessEnabled)
                {
                    std::format_to(std::back_inserter(structBody),
                        "    uint {}TextureIndex;\n    uint {}SamplerIndex;\n", name, name);
                }
            }
            else
            {
                const auto typeName = getParameterTypeName(type);
                std::format_to(std::back_inserter(structBody),
                    "    {} {};\n", typeName, name);
                // 带类型构造让参数在 Grad 区间内随 float 家族一起提升成带梯度的类型
                std::format_to(std::back_inserter(macroPart),
                    "#define {} {}(uMaterialParameters.{})\n", name, typeName, name);
            }
        }

        std::string constants = "struct MaterialParameters\n{\n";
        constants += structBody;
        constants += "};\n[[vk::binding(0, 2)]]\nConstantBuffer<MaterialParameters> uMaterialParameters;\n";
        constants += macroPart;
        return constants;
    }

    // 材质参数里的纹理: 绑定位置声明(或 bindless 索引取值宏) + 蓝噪声纹理
    std::string makeMaterialResources(std::span<const MaterialParameterMetadata> parameterMetadata, bool bindlessEnabled)
    {
        std::string resources;
        resources.reserve(1024);

        uint32_t textureIndex = 0;
        for (const auto& parameter : parameterMetadata)
        {
            auto type = parameter.type;
            auto name = parameter.name.toStringView();
            if (!isTextureParameterType(type))
                continue;

            if (bindlessEnabled)
            {
                std::format_to(std::back_inserter(resources),
                    "#define {}Texture {}(uMaterialParameters.{}TextureIndex)\n",
                    name, getBindlessTextureMacroName(type), name
                );
                std::format_to(std::back_inserter(resources),
                    "#define {}Sampler BindlessSamplers[uMaterialParameters.{}SamplerIndex]\n",
                    name, name
                );
            }
            else
            {
                uint32_t imageBinding = 1 + 2 * textureIndex;
                uint32_t samplerBinding = imageBinding + 1;
                std::format_to(std::back_inserter(resources),
                    "[[vk::binding({}, 2)]]\n{} {}Texture;\n",
                    imageBinding, getTextureTypeName(type), name
                );
                std::format_to(std::back_inserter(resources),
                    "[[vk::binding({}, 2)]]\nSamplerState {}Sampler;\n",
                    samplerBinding, name
                );
                std::format_to(std::back_inserter(resources),
                    "#define {} {}Texture\n",
                    name, name
                );
                std::format_to(std::back_inserter(resources),
                    "#define {}Sampler {}Sampler\n",
                    name, name
                );
            }
            ++textureIndex;
        }

        resources += makeBlueNoiseDeclaration(bindlessEnabled ? 0 : textureIndex);
        return resources;
    }

    MaterialShader::MaterialShader(
        rhi::Backend rhiBackend,
        const rhi::Device& device,
        RenderTagRegistry& renderTagRegistry,
        ShaderCache& shaderCache,
        const std::filesystem::path& shaderDir,
        HString name,
        std::vector<MaterialParameterMetadata>&& parameterMetadata,
        std::string&& materialImplementation
    ) : mRHIBackend(rhiBackend),
        mDevice(device),
        mRenderTagRegistry(renderTagRegistry),
        mShaderCache(shaderCache),
        mShaderDir(shaderDir),
        mName(name),
        mParameterMetadata(std::move(parameterMetadata)),
        mMaterialImplementation(std::move(materialImplementation))
    {
    }

    std::optional<bool> MaterialShader::getOrAnalyzeImplicitDerivatives(std::span<const ShaderMacro> shaderMacros)
    {
        std::vector<ShaderMacro> key(shaderMacros.begin(), shaderMacros.end());
        auto it = mImplicitDerivativeUsage.find(key);
        if (it != mImplicitDerivativeUsage.end())
        {
            return it->second;
        }

        const std::optional<bool> usesDerivatives = mShaderCache.analyzeImplicitDerivatives(
            makeMaterialConstants(mParameterMetadata, false),
            makeMaterialResources(mParameterMetadata, false),
            mMaterialImplementation,
            shaderMacros
        );
        if (usesDerivatives)
        {
            mImplicitDerivativeUsage.emplace(std::move(key), *usesDerivatives);
        }
        return usesDerivatives;
    }

    std::optional<ShaderVariant> MaterialShader::getOrCreateVariant(
        HString renderTag,
        VertexLayout vertexLayout,
        std::span<const ShaderMacro> shaderMacros
    )
    {
        VariantKey key = { renderTag, vertexLayout, std::vector<ShaderMacro>(shaderMacros.begin(), shaderMacros.end()) };
        auto it = mVariants.find(key);
        if (it != mVariants.end())
        {
            return it->second;
        }
        if (mFailedVariants.contains(key))
        {
            return std::nullopt;
        }

        std::optional<ShaderVariant> variant = createVariant(renderTag, vertexLayout, shaderMacros);
        if (!variant)
        {
            mFailedVariants.insert(std::move(key));
            return std::nullopt;
        }
        return mVariants[std::move(key)] = *variant;
    }

    std::optional<ShaderVariant> MaterialShader::createVariant(
        HString renderTag,
        VertexLayout vertexLayout,
        std::span<const ShaderMacro> shaderMacros
    )
    {
        auto& shaderFileName = mRenderTagRegistry.getShaderFileName(renderTag);
        const rhi::ShaderCompileTarget& shaderCompileTarget = mDevice.getShaderCompileTarget();
        rhi::ShaderCodeFormat codeFormat = shaderCompileTarget.codeFormat;

        // Release 下 material shader 应该是优化且不带调试信息的;和 RenderBackend.cpp 里
        // enableValidation 用的是同一个 _DEBUG 判断
#ifdef _DEBUG
        constexpr bool withDebugInfo = true;
#else
        constexpr bool withDebugInfo = false;
#endif

        const bool bindlessEnabled = mDevice.getFeatures().bindless;
        const std::string materialConstants = makeMaterialConstants(mParameterMetadata, bindlessEnabled);
        const std::string materialResources = makeMaterialResources(mParameterMetadata, bindlessEnabled);

        uint128_t cacheKey = mShaderCache.computeVariantKey(
            renderTag,
            vertexLayout,
            materialConstants,
            materialResources,
            mMaterialImplementation,
            shaderMacros,
            withDebugInfo
        );

        std::optional<ShaderCache::CachedVariant> cached = mShaderCache.tryLoad(cacheKey);
        auto isValidVariant = [](const ShaderCache::CachedVariant& variant)
        {
            return !variant.computeCode.empty()
                || (!variant.vertexCode.empty() && !variant.fragmentCode.empty())
                || (!variant.meshCode.empty() && !variant.fragmentCode.empty());
        };
        if (cached && !isValidVariant(*cached))
            cached.reset();
        if (!cached)
        {
            std::string shaderSource = mRenderTagRegistry.makeShaderSource(renderTag, materialConstants, materialResources, mMaterialImplementation, vertexLayout.getVertexAttributeImplementation());
            cached = mShaderCache.compileAndCache(
                cacheKey,
                mName.toCString(),
                shaderSource,
                shaderFileName.c_str(),
                shaderMacros,
                withDebugInfo
            );
        }

        if (!cached)
        {
            return std::nullopt;
        }

        const std::string moduleNamePrefix = std::string(mName.toStringView()) + "_" + std::string(renderTag.toStringView());

        ShaderVariant result;
        if (!cached->computeCode.empty())
        {
            result.computeModule = mDevice.createShaderModule(rhi::ShaderStage::Compute, std::move(cached->computeCode), codeFormat);
            std::string computeModuleName = moduleNamePrefix + "_Compute";
            result.computeModule->setDebugName(std::string_view(computeModuleName));
            return result;
        }

        if (!cached->meshCode.empty())
        {
            if (!cached->taskCode.empty())
            {
                result.taskModule = mDevice.createShaderModule(rhi::ShaderStage::Task, std::move(cached->taskCode), codeFormat);
                std::string taskModuleName = moduleNamePrefix + "_Task";
                result.taskModule->setDebugName(std::string_view(taskModuleName));
            }
            result.meshModule = mDevice.createShaderModule(rhi::ShaderStage::Mesh, std::move(cached->meshCode), codeFormat);
            std::string meshModuleName = moduleNamePrefix + "_Mesh";
            result.meshModule->setDebugName(std::string_view(meshModuleName));
        }
        else
        {
            result.vertexModule = mDevice.createShaderModule(rhi::ShaderStage::Vertex, std::move(cached->vertexCode), codeFormat);
            std::string vertexModuleName = moduleNamePrefix + "_Vertex";
            result.vertexModule->setDebugName(std::string_view(vertexModuleName));
        }

        result.fragmentModule = mDevice.createShaderModule(rhi::ShaderStage::Fragment, std::move(cached->fragmentCode), codeFormat);
        std::string fragmentModuleName = moduleNamePrefix + "_Fragment";
        result.fragmentModule->setDebugName(std::string_view(fragmentModuleName));

        return result;
    }

    bool MaterialShader::VariantKey::operator==(const VariantKey& other) const noexcept
    {
        return renderTag == other.renderTag && vertexLayout == other.vertexLayout && shaderMacros == other.shaderMacros;
    }

    std::size_t MaterialShader::VariantKeyHash::operator()(const VariantKey& key) const noexcept
    {
        size_t seed = 0;
        Hash::combine(seed, key.renderTag);
        Hash::combine(seed, key.vertexLayout);
        Hash::combine(seed, key.shaderMacros);
        return seed;
    }

    MaterialShaderManager::MaterialShaderManager(rhi::Backend rhiBackend, const rhi::Device& device, RenderTagRegistry& renderTagRegistry, const std::filesystem::path& shaderDir) :
        mRHIBackend(rhiBackend),
        mDevice(device),
        mRenderTagRegistry(renderTagRegistry),
        mShaderCache(renderTagRegistry, shaderDir, device.getShaderCompileTarget()),
        mShaderDir(shaderDir)
    {
    }

    MaterialShaderHandle MaterialShaderManager::allocateHandle()
    {
        uint32_t index;
        uint32_t version;

        if (!mFreeIndices.empty())
        {
            index = mFreeIndices.back();
            mFreeIndices.pop_back();
            version = mVersions[index];
        }
        else
        {
            index = static_cast<uint32_t>(mVersions.size());
            version = 1;
            mVersions.push_back(version);
        }
        return MaterialShaderHandle(index, version);
    }

    void MaterialShaderManager::freeHandle(MaterialShaderHandle handle)
    {
        uint32_t index = handle.getIndex();
        assert(index < mVersions.size() && mVersions[index] == handle.getVersion());
        mVersions[index]++;
        mFreeIndices.push_back(index);
    }

    // 材质没有自己写顶点位置偏移(vertex position offset)函数时补一个永远返回 0 的默认实现——
    // MaterialTemplate::hasVertexPositionOffset() 只看源码字符串是不是空, 真正"没写就给默认值"
    // 这一步放在这里做, 和 makeMaterialConstants 拼接参数结构体是同一类"按需补全材质源码"的操作
    std::string resolveVertexPositionOffsetSource(const std::string& vertexPositionOffsetSource)
    {
        if (!vertexPositionOffsetSource.empty())
        {
            return vertexPositionOffsetSource;
        }
        return "float3 evaluateVertexPositionOffset(in VertexPositionOffsetInput vpoi) { return float3(0, 0, 0); }\n";
    }

    // 贴花域不读着色模型, 底色也要设成品红才不会被光照提亮; Sky 域的 MaterialOutput 没有这些字段
    static constexpr const char* kErrorMaterialSource =
        "void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo)\n"
        "{\n"
        "    mo.emissive = float3(1.0, 0.0, 1.0);\n"
        "#if MATERIAL_DOMAIN == MATERIAL_DOMAIN_DECAL\n"
        "    mo.baseColor = float3(1.0, 0.0, 1.0);\n"
        "    mo.specular = 0.0;\n"
        "#endif\n"
        "}\n";

    void MaterialShaderManager::createMaterialShader(
        MaterialShaderHandle handle,
        HString name,
        const std::string& materialFunctionLibrarySource,
        const std::string& materialSource,
        const std::string& vertexPositionOffsetSource,
        std::span<const MaterialParameterMetadata> parameterMetadata
    )
    {
        uint32_t index = handle.getIndex();
        if (index >= mSlots.size())
        {
            mSlots.resize(index + 1);
        }
        auto& slot = mSlots[index];
        assert(slot.shader == nullptr);
        slot.version = handle.getVersion();

        // materialFunctionLibrarySource 不能拼进 vertexPositionOffsetSource 参数本身——
        // resolveVertexPositionOffsetSource() 靠这个参数是否为空判断用户写没写自己的顶点
        // 偏移函数, 拼进去会让这个判断永远落在"非空"分支
        std::string materialImplementation = materialFunctionLibrarySource
            + resolveVertexPositionOffsetSource(vertexPositionOffsetSource)
            + materialSource;
        slot.shader = std::make_shared<MaterialShader>(
            mRHIBackend,
            mDevice,
            mRenderTagRegistry,
            mShaderCache,
            mShaderDir,
            name,
            std::vector<MaterialParameterMetadata>(parameterMetadata.begin(), parameterMetadata.end()),
            std::move(materialImplementation)
        );
    }

    void MaterialShaderManager::destroyMaterialShader(MaterialShaderHandle handle)
    {
        uint32_t index = handle.getIndex();
        assert(index < mSlots.size());
        auto& slot = mSlots[index];
        assert(slot.shader != nullptr && slot.version == handle.getVersion());
        slot.shader = nullptr;
        slot.version = 0;
    }

    std::shared_ptr<MaterialShader> MaterialShaderManager::getMaterialShader(MaterialShaderHandle handle) const
    {
        uint32_t index = handle.getIndex();
        assert(index < mSlots.size());
        auto& slot = mSlots[index];
        assert(slot.shader != nullptr && slot.version == handle.getVersion());
        return slot.shader;
    }

    MaterialShader* MaterialShaderManager::getOrCreateSharedGeometryShader(HString renderTag)
    {
        auto it = mSharedGeometryShaders.find(renderTag);
        if (it != mSharedGeometryShaders.end())
        {
            return it->second.get();
        }

        std::string materialImplementation = resolveVertexPositionOffsetSource("");
        auto shader = std::make_unique<MaterialShader>(
            mRHIBackend,
            mDevice,
            mRenderTagRegistry,
            mShaderCache,
            mShaderDir,
            HString("SharedGeometryShader_" + std::string(renderTag.toStringView())),
            std::vector<MaterialParameterMetadata>(),
            std::move(materialImplementation)
        );
        MaterialShader* result = shader.get();
        mSharedGeometryShaders.emplace(renderTag, std::move(shader));
        return result;
    }

    ShaderVariant MaterialShaderManager::getErrorMaterialShader(HString renderTag, VertexLayout vertexLayout)
    {
        if (!mErrorMaterialShader)
        {
            mErrorMaterialShader = std::make_unique<MaterialShader>(
                mRHIBackend,
                mDevice,
                mRenderTagRegistry,
                mShaderCache,
                mShaderDir,
                "ErrorMaterialShader"_hs,
                std::vector<MaterialParameterMetadata>(),
                resolveVertexPositionOffsetSource("") + kErrorMaterialSource
            );
        }

        const ShaderMacro unlitMacro("SHADING_MODEL"_hs, HString(getShaderMacroName(ShadingModel::Unlit)));
        auto variant = mErrorMaterialShader->getOrCreateVariant(renderTag, vertexLayout, std::span<const ShaderMacro>(&unlitMacro, 1));
        assert(variant && "cook 阶段必须保证兜底材质对所有 renderTag 都能编译成功, 见 getErrorMaterialShader() 声明处的注释");
        return *variant;
    }

    PassShader::PassShader(
        const rhi::Device& device,
        HString name,
        const PassShaderBytecode& bytecode
    )
    {
        auto createModule = [&](rhi::ShaderStage stage, std::span<const uint8_t> stageBytecode, const char* stageLabel) -> TRefCountPtr<rhi::ShaderModule>
        {
            if (stageBytecode.empty())
                return nullptr;

            std::vector<uint8_t> code(stageBytecode.begin(), stageBytecode.end());

            TRefCountPtr<rhi::ShaderModule> module = device.createShaderModule(stage, std::move(code), bytecode.codeFormat);
            std::string debugName = std::string(name.toStringView()) + "_" + stageLabel;
            module->setDebugName(std::string_view(debugName));
            return module;
        };

        mVariant.vertexModule = createModule(rhi::ShaderStage::Vertex, bytecode.vertex, "Vertex");
        mVariant.fragmentModule = createModule(rhi::ShaderStage::Fragment, bytecode.fragment, "Fragment");
        mVariant.computeModule = createModule(rhi::ShaderStage::Compute, bytecode.compute, "Compute");
        mVariant.taskModule = createModule(rhi::ShaderStage::Task, bytecode.task, "Task");
        mVariant.meshModule = createModule(rhi::ShaderStage::Mesh, bytecode.mesh, "Mesh");
    }

}
