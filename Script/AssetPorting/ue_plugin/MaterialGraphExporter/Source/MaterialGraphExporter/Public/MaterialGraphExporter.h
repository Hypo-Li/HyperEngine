#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MaterialGraphExporter.generated.h"

class UMaterial;
class UStaticMesh;

USTRUCT(BlueprintType)
struct MATERIALGRAPHEXPORTER_API FMaterialGraphBridgeResult
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Material Graph Exporter")
    bool bSuccess = false;

    UPROPERTY(BlueprintReadOnly, Category = "Material Graph Exporter")
    FString Json;

    UPROPERTY(BlueprintReadOnly, Category = "Material Graph Exporter")
    FString Error;
};

USTRUCT(BlueprintType)
struct MATERIALGRAPHEXPORTER_API FMaterialGraphHlslResult
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Material Graph Exporter")
    bool bSuccess = false;

    UPROPERTY(BlueprintReadOnly, Category = "Material Graph Exporter")
    FString Error;

    UPROPERTY(BlueprintReadOnly, Category = "Material Graph Exporter")
    FString Translator;

    UPROPERTY(BlueprintReadOnly, Category = "Material Graph Exporter")
    FString Platform;

    UPROPERTY(BlueprintReadOnly, Category = "Material Graph Exporter")
    FString Quality;

    UPROPERTY(BlueprintReadOnly, Category = "Material Graph Exporter")
    FString Pixel;

    UPROPERTY(BlueprintReadOnly, Category = "Material Graph Exporter")
    FString Vertex;

    UPROPERTY(BlueprintReadOnly, Category = "Material Graph Exporter")
    FString Uniforms;
};

/** Python-facing, read-only bridge. Exposed as unreal.MaterialGraphExporter. */
UCLASS()
class MATERIALGRAPHEXPORTER_API UMaterialGraphExporter : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintPure, Category = "Material Graph Exporter")
    static FString GetBridgeVersion();

    UFUNCTION(BlueprintCallable, Category = "Material Graph Exporter")
    static FMaterialGraphBridgeResult GetGraphSemanticsJson(UObject* MaterialOrFunction);

    UFUNCTION(BlueprintCallable, Category = "Material Graph Exporter")
    static FMaterialGraphHlslResult GetMaterialHlslSections(UMaterial* Material);

    // Per-connection resolved value types (Float1/Float2/Float3/...), sourced from the same
    // FMaterialInsights compilation side-product as GetMaterialHlslSections. Only populated when
    // the material uses the New HLSL Generator -- see the returned error message otherwise.
    UFUNCTION(BlueprintCallable, Category = "Material Graph Exporter")
    static FMaterialGraphBridgeResult GetMaterialConnectionTypesJson(UMaterial* Material);

    UFUNCTION(BlueprintCallable, Category = "Material Graph Exporter")
    static FMaterialGraphBridgeResult GetStaticMeshCollisionJson(UStaticMesh* StaticMesh);
};
