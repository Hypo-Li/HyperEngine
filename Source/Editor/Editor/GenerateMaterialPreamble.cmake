# GenerateMaterialPreamble.cmake
#
# Build-time generator: preprocesses the real Slang material headers with `slangc -E` and
# bakes the results into MaterialPreamble.generated.h.
#
# The editor's tree-sitter / slangd preamble must match what the shader compiler sees.
# Keeping a hand-written mirror in MaterialTemplateEditor.cpp in sync was error-prone, so
# Shader/Common/*.slang is now the single source of truth: this script is only rerun when
# one of those headers (or this script) changes, and the refreshed header then triggers a
# recompile of the editor source that includes it.
#
# Required -D arguments:
#   SLANGC      absolute path to slangc
#   SHADER_DIR  absolute path to the repository's Shader directory
#   OUTPUT      absolute path of the generated header

if(NOT SLANGC OR NOT SHADER_DIR OR NOT OUTPUT)
    message(FATAL_ERROR "GenerateMaterialPreamble.cmake: SLANGC, SHADER_DIR and OUTPUT are required")
endif()

set(material_io_source "${SHADER_DIR}/Common/MaterialIO.slang")
set(vertex_position_offset_source "${SHADER_DIR}/Common/VertexPositionOffset.slang")

# Shading models that MaterialIO.slang / Opaque.slang actually branch on.
set(model_pairs
    "SHADING_MODEL_UNLIT|ShadingModel::Unlit"
    "SHADING_MODEL_STANDARD|ShadingModel::Standard"
    "SHADING_MODEL_CLEAR_COAT|ShadingModel::Clear_Coat"
    "SHADING_MODEL_SHEEN|ShadingModel::Sheen"
    "SHADING_MODEL_FROM_MATERIAL|ShadingModel::From_Material"
)

# Runs slangc -E and returns the stripped preprocessed text (with one trailing newline)
# in the caller's scope through <out_var>.
function(preprocess_slang out_var)
    execute_process(
        COMMAND "${SLANGC}" -E -I "${SHADER_DIR}" ${ARGN}
        OUTPUT_VARIABLE text
        ERROR_VARIABLE error_text
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "slangc -E failed (${result}): ${error_text}")
    endif()

    string(STRIP "${text}" text)
    string(FIND "${text}" ")SLANG_PREAMBLE\"" terminator_position)
    if(NOT terminator_position EQUAL -1)
        message(FATAL_ERROR "Preprocessed output contains the raw string terminator")
    endif()

    set(${out_var} "${text}\n" PARENT_SCOPE)
endfunction()

macro(append_material_entry domain_enum usage_enum model_enum aniso_bool domain_macro usage_macro model_macro aniso_value extra)
    preprocess_slang(_entry_text
        "-D" "MATERIAL_DOMAIN=${domain_macro}"
        "-D" "MATERIAL_USAGE=${usage_macro}"
        "-D" "SHADING_MODEL=${model_macro}"
        "-D" "IS_ANISOTROPIC=${aniso_value}"
        "${material_io_source}")
    string(APPEND material_entries
        "        { ${domain_enum}, ${usage_enum}, ${model_enum}, ${aniso_bool}, R\"SLANG_PREAMBLE(${_entry_text}${extra})SLANG_PREAMBLE\" },\n")
endmacro()

set(material_entries "")

# Surface is the only domain whose MaterialOutput reacts to shading model and anisotropy.
# Post_Process / User_Interface have no render tags yet and MaterialIO.slang
# treats them like Surface, so the lookup below aliases them to the Surface entries.
foreach(model_pair IN LISTS model_pairs)
    string(REPLACE "|" ";" model_parts "${model_pair}")
    list(GET model_parts 0 model_macro)
    list(GET model_parts 1 model_enum)

    foreach(aniso IN ITEMS 0 1)
        if(aniso EQUAL 1)
            set(aniso_bool "true")
        else()
            set(aniso_bool "false")
        endif()

        foreach(usage_pair IN ITEMS "MATERIAL_USAGE_DEFAULT|MaterialUsage::Default" "MATERIAL_USAGE_SPLINE_MESH|MaterialUsage::Spline_Mesh" "MATERIAL_USAGE_GLOBE|MaterialUsage::Globe")
            string(REPLACE "|" ";" usage_parts "${usage_pair}")
            list(GET usage_parts 0 usage_macro)
            list(GET usage_parts 1 usage_enum)
            append_material_entry("MaterialDomain::Surface" "${usage_enum}" "${model_enum}" "${aniso_bool}" "MATERIAL_DOMAIN_SURFACE" "${usage_macro}" "${model_macro}" "${aniso}" "")
        endforeach()
    endforeach()
endforeach()

# Sky and Decal have a single MaterialOutput shape each; shading model and anisotropy are
# ignored by MaterialIO.slang (and disabled in the editor UI), so one entry each is enough.
append_material_entry("MaterialDomain::Decal" "MaterialUsage::Default" "ShadingModel::Standard" "false" "MATERIAL_DOMAIN_DECAL" "MATERIAL_USAGE_DEFAULT" "SHADING_MODEL_STANDARD" "0" "")
append_material_entry("MaterialDomain::Sky" "MaterialUsage::Default" "ShadingModel::Standard" "false" "MATERIAL_DOMAIN_SKY" "MATERIAL_USAGE_DEFAULT" "SHADING_MODEL_STANDARD" "0" "")
append_material_entry("MaterialDomain::Volume" "MaterialUsage::Default" "ShadingModel::Standard" "false" "MATERIAL_DOMAIN_VOLUME" "MATERIAL_USAGE_DEFAULT" "SHADING_MODEL_STANDARD" "0" "")
append_material_entry("MaterialDomain::Volume" "MaterialUsage::Volumetric_Cloud" "ShadingModel::Standard" "false" "MATERIAL_DOMAIN_VOLUME" "MATERIAL_USAGE_VOLUMETRIC_CLOUD" "SHADING_MODEL_STANDARD" "0" "")

preprocess_slang(vertex_position_offset_text "${vertex_position_offset_source}")

set(header "// Generated by GenerateMaterialPreamble.cmake - do not edit.\n")
string(APPEND header "// Source of truth: Shader/Common/MaterialIO.slang and Shader/Common/VertexPositionOffset.slang.\n")
string(APPEND header "#pragma once\n\n")
string(APPEND header "#include <string_view>\n\n")
string(APPEND header "#include <RenderBase/MaterialTypes.h>\n\n")
string(APPEND header "namespace hyp::ed\n{\n")
string(APPEND header "    struct MaterialIOPreambleEntry\n    {\n")
string(APPEND header "        MaterialDomain domain;\n")
string(APPEND header "        MaterialUsage usage;\n")
string(APPEND header "        ShadingModel shadingModel;\n")
string(APPEND header "        bool anisotropic;\n")
string(APPEND header "        std::string_view text;\n")
string(APPEND header "    };\n\n")
string(APPEND header "    inline constexpr MaterialIOPreambleEntry kMaterialIOPreambleEntries[] = {\n")
string(APPEND header "${material_entries}")
string(APPEND header "    };\n\n")
string(APPEND header "    inline std::string_view materialIOPreamble(MaterialDomain domain, MaterialUsage usage, ShadingModel shadingModel, bool anisotropic)\n")
string(APPEND header "    {\n")
string(APPEND header "        // Sky and Decal ignore shading model / anisotropy; MaterialIO.slang has one shape each.\n")
string(APPEND header "        if (domain == MaterialDomain::Sky || domain == MaterialDomain::Decal)\n")
string(APPEND header "        {\n")
string(APPEND header "            for (const MaterialIOPreambleEntry& entry : kMaterialIOPreambleEntries)\n")
string(APPEND header "                if (entry.domain == domain)\n")
string(APPEND header "                    return entry.text;\n")
string(APPEND header "        }\n\n")
string(APPEND header "        if (domain == MaterialDomain::Volume)\n")
string(APPEND header "        {\n")
string(APPEND header "            if (usage != MaterialUsage::Volumetric_Cloud) usage = MaterialUsage::Default;\n")
string(APPEND header "            for (const MaterialIOPreambleEntry& entry : kMaterialIOPreambleEntries)\n")
string(APPEND header "                if (entry.domain == domain && entry.usage == usage)\n")
string(APPEND header "                    return entry.text;\n")
string(APPEND header "        }\n\n")
string(APPEND header "        // Post_Process / User_Interface still share the Surface input and output.\n")
string(APPEND header "        if (domain != MaterialDomain::Surface) usage = MaterialUsage::Default;\n")
string(APPEND header "        for (const MaterialIOPreambleEntry& entry : kMaterialIOPreambleEntries)\n")
string(APPEND header "            if (entry.domain == MaterialDomain::Surface && entry.usage == usage && entry.shadingModel == shadingModel && entry.anisotropic == anisotropic)\n")
string(APPEND header "                return entry.text;\n")
string(APPEND header "        for (const MaterialIOPreambleEntry& entry : kMaterialIOPreambleEntries)\n")
string(APPEND header "            if (entry.domain == MaterialDomain::Surface && entry.usage == MaterialUsage::Default && entry.shadingModel == ShadingModel::Standard && !entry.anisotropic)\n")
string(APPEND header "                return entry.text;\n")
string(APPEND header "        return {};\n")
string(APPEND header "    }\n\n")
string(APPEND header "    inline constexpr std::string_view kVertexPositionOffsetPreamble =\n")
string(APPEND header "        R\"SLANG_PREAMBLE(${vertex_position_offset_text})SLANG_PREAMBLE\";\n")
string(APPEND header "}\n")

file(WRITE "${OUTPUT}" "${header}")
message(STATUS "Generated ${OUTPUT}")
