#include "Job.h"
#include "Spec.h"

#include <Core/Common/ModuleServiceRegistry.h>
#include <Core/Reflection/Reflection.h>
#include <Engine/Engine.h>
#include <FontUtility/FontUtility.h>
#include <MeshUtility/MeshUtility.h>
#include <RenderBase/Shader/ShaderCompiler.h>
#include <ShaderCompiler/SlangShaderCompiler.h>
#include <TextureUtility/TextureUtility.h>

#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace hyp;

namespace
{
    int printUsage()
    {
        std::cerr << "usage: AssetCreator <spec.json> [--validate]\n"
                     "  Imports the textures and creates the material template assets described by the spec.\n"
                     "  --validate  check the spec and the asset paths without writing anything\n"
                     "exit codes: 0 ok, 1 writing failed, 2 spec or pre-check errors, 64 bad usage\n";
        return 64;
    }
}

int main(int argc, char** argv)
{
    std::filesystem::path specPath;
    bool validateOnly = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::string argument = argv[i];
        if (argument == "--validate")
            validateOnly = true;
        else if (specPath.empty() && argument.rfind("--", 0) != 0)
            specPath = argument;
        else
            return printUsage();
    }
    if (specPath.empty())
        return printUsage();

    tool::JobSpec job;
    std::vector<std::string> errors;
    if (!tool::parseJobSpec(std::filesystem::absolute(specPath), job, errors))
    {
        for (const std::string& error : errors)
            std::cerr << error << '\n';
        return 2;
    }

    try
    {
        Reflection::collectTypes();
        ModuleServiceRegistry::get().registerService<IShaderCompiler>(std::make_unique<SlangShaderCompiler>());
        ModuleServiceRegistry::get().registerService<ITextureUtility>(std::make_unique<TextureUtility>());
        ModuleServiceRegistry::get().registerService<IMeshUtility>(std::make_unique<MeshUtility>());
        ModuleServiceRegistry::get().registerService<IFontUtility>(std::make_unique<FontUtility>());

        Engine engine;
        return tool::runJob(job, validateOnly);
    }
    catch (const std::exception& e)
    {
        std::cerr << "fatal: " << e.what() << '\n';
        return 1;
    }
}
