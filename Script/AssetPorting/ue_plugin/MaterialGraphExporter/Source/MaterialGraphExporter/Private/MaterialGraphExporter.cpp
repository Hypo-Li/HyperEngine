#include "MaterialGraphExporter.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraphNode.h"
#include "Engine/StaticMesh.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/ConvexElem.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionCurveAtlasRowParameter.h"
#include "Curves/CurveLinearColorAtlas.h"
#include "Materials/MaterialExpressionComment.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInsights.h"
#include "MaterialShared.h"
#include "RHI.h"
#include "RHIStrings.h"
#include "SceneTypes.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Shader/ShaderTypes.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"

namespace MaterialGraphExporter::Private
{
constexpr int32 BridgeSchemaVersion = 1;
constexpr int32 BridgeSchemaRevision = 2;

struct FGraphView
{
    UObject* Owner = nullptr;
    TArray<UMaterialExpression*> Expressions;
    TArray<UMaterialExpressionComment*> Comments;
    UMaterial* Material = nullptr;
};

static TSharedPtr<FJsonValue> JsonNumber(double Value)
{
    return MakeShared<FJsonValueNumber>(Value);
}

static TSharedPtr<FJsonValue> JsonString(const FString& Value)
{
    return MakeShared<FJsonValueString>(Value);
}

static TSharedPtr<FJsonValue> JsonArray(std::initializer_list<double> Values)
{
    TArray<TSharedPtr<FJsonValue>> Result;
    Result.Reserve(static_cast<int32>(Values.size()));
    for (const double Value : Values)
    {
        Result.Add(JsonNumber(Value));
    }
    return MakeShared<FJsonValueArray>(MoveTemp(Result));
}

static bool IsExcludedStruct(const UScriptStruct* Struct)
{
    // FExpressionInput and its subclasses are noexport structs, so they are recognised by shape.
    return Struct == TBaseStructure<FGuid>::Get() ||
           Struct->GetName().Contains(TEXT("ExpressionOutput")) ||
           (Struct->FindPropertyByName(TEXT("Expression")) && Struct->FindPropertyByName(TEXT("OutputIndex")));
}

static bool ShouldExportMember(const FProperty* Property)
{
    if (Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated))
    {
        return false;
    }

    const FProperty* ValueProperty = Property;
    if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
    {
        ValueProperty = ArrayProperty->Inner;
    }
    const FStructProperty* StructProperty = CastField<FStructProperty>(ValueProperty);
    return !StructProperty || !IsExcludedStruct(StructProperty->Struct);
}

static bool SerializePropertyValue(
    const FProperty* Property,
    const void* Value,
    TSharedPtr<FJsonValue>& OutValue,
    FString& OutError)
{
    if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
    {
        OutValue = MakeShared<FJsonValueBoolean>(BoolProperty->GetPropertyValue(Value));
        return true;
    }

    if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
    {
        const int64 NumericValue = EnumProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value);
        const FString Name = EnumProperty->GetEnum()->GetNameStringByValue(NumericValue);
        if (Name.IsEmpty())
        {
            OutError = FString::Printf(TEXT("Enum property %s has unknown value %lld."), *Property->GetName(), NumericValue);
            return false;
        }
        OutValue = JsonString(Name);
        return true;
    }

    if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Property))
    {
        const uint8 NumericValue = ByteProperty->GetPropertyValue(Value);
        if (ByteProperty->Enum)
        {
            const FString Name = ByteProperty->Enum->GetNameStringByValue(NumericValue);
            if (Name.IsEmpty())
            {
                OutError = FString::Printf(TEXT("Enum property %s has unknown value %u."), *Property->GetName(), NumericValue);
                return false;
            }
            OutValue = JsonString(Name);
        }
        else
        {
            OutValue = JsonNumber(NumericValue);
        }
        return true;
    }

    if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property))
    {
        if (NumericProperty->IsFloatingPoint())
        {
            OutValue = JsonNumber(NumericProperty->GetFloatingPointPropertyValue(Value));
        }
        else if (CastField<FUInt16Property>(Property) ||
                 CastField<FUInt32Property>(Property) ||
                 CastField<FUInt64Property>(Property))
        {
            OutValue = JsonNumber(static_cast<double>(NumericProperty->GetUnsignedIntPropertyValue(Value)));
        }
        else
        {
            OutValue = JsonNumber(static_cast<double>(NumericProperty->GetSignedIntPropertyValue(Value)));
        }
        return true;
    }

    if (const FNameProperty* NameProperty = CastField<FNameProperty>(Property))
    {
        OutValue = JsonString(NameProperty->GetPropertyValue(Value).ToString());
        return true;
    }

    if (const FStrProperty* StringProperty = CastField<FStrProperty>(Property))
    {
        OutValue = JsonString(StringProperty->GetPropertyValue(Value));
        return true;
    }

    if (const FTextProperty* TextProperty = CastField<FTextProperty>(Property))
    {
        OutValue = JsonString(TextProperty->GetPropertyValue(Value).ToString());
        return true;
    }

    if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
    {
        const UObject* Object = ObjectProperty->GetObjectPropertyValue(Value);
        OutValue = Object ? JsonString(Object->GetPathName()) : MakeShared<FJsonValueNull>();
        return true;
    }

    if (const FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(Property))
    {
        const FSoftObjectPtr SoftObject = SoftObjectProperty->GetPropertyValue(Value);
        OutValue = JsonString(SoftObject.ToSoftObjectPath().ToString());
        return true;
    }

    if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
    {
        const UScriptStruct* Struct = StructProperty->Struct;
        if (Struct == TBaseStructure<FVector2D>::Get())
        {
            const FVector2D& V = *static_cast<const FVector2D*>(Value);
            OutValue = JsonArray({V.X, V.Y});
            return true;
        }
        if (Struct == TBaseStructure<FVector>::Get())
        {
            const FVector& V = *static_cast<const FVector*>(Value);
            OutValue = JsonArray({V.X, V.Y, V.Z});
            return true;
        }
        if (Struct == TBaseStructure<FVector4>::Get())
        {
            const FVector4& V = *static_cast<const FVector4*>(Value);
            OutValue = JsonArray({V.X, V.Y, V.Z, V.W});
            return true;
        }
        if (Struct == TVariantStructure<FVector2f>::Get())
        {
            const FVector2f& V = *static_cast<const FVector2f*>(Value);
            OutValue = JsonArray({V.X, V.Y});
            return true;
        }
        if (Struct == TVariantStructure<FVector3f>::Get())
        {
            const FVector3f& V = *static_cast<const FVector3f*>(Value);
            OutValue = JsonArray({V.X, V.Y, V.Z});
            return true;
        }
        if (Struct == TVariantStructure<FVector4f>::Get())
        {
            const FVector4f& V = *static_cast<const FVector4f*>(Value);
            OutValue = JsonArray({V.X, V.Y, V.Z, V.W});
            return true;
        }
        if (Struct == TBaseStructure<FLinearColor>::Get())
        {
            const FLinearColor& V = *static_cast<const FLinearColor*>(Value);
            OutValue = JsonArray({V.R, V.G, V.B, V.A});
            return true;
        }
        if (Struct == TBaseStructure<FColor>::Get())
        {
            const FColor& V = *static_cast<const FColor*>(Value);
            OutValue = JsonArray({static_cast<double>(V.R), static_cast<double>(V.G), static_cast<double>(V.B), static_cast<double>(V.A)});
            return true;
        }

        TSharedPtr<FJsonObject> StructObject = MakeShared<FJsonObject>();
        for (TFieldIterator<FProperty> It(Struct); It; ++It)
        {
            const FProperty* Member = *It;
            if (!ShouldExportMember(Member))
            {
                continue;
            }

            TSharedPtr<FJsonValue> MemberValue;
            if (!SerializePropertyValue(Member, Member->ContainerPtrToValuePtr<void>(Value), MemberValue, OutError))
            {
                OutError = FString::Printf(TEXT("%s.%s: %s"), *Struct->GetName(), *Member->GetName(), *OutError);
                return false;
            }
            StructObject->SetField(Member->GetName(), MemberValue);
        }
        OutValue = MakeShared<FJsonValueObject>(StructObject);
        return true;
    }

    if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
    {
        FScriptArrayHelper Helper(ArrayProperty, Value);
        TArray<TSharedPtr<FJsonValue>> Values;
        Values.Reserve(Helper.Num());
        for (int32 Index = 0; Index < Helper.Num(); ++Index)
        {
            TSharedPtr<FJsonValue> Element;
            if (!SerializePropertyValue(ArrayProperty->Inner, Helper.GetRawPtr(Index), Element, OutError))
            {
                OutError = FString::Printf(TEXT("Array property %s[%d]: %s"), *Property->GetName(), Index, *OutError);
                return false;
            }
            Values.Add(MoveTemp(Element));
        }
        OutValue = MakeShared<FJsonValueArray>(MoveTemp(Values));
        return true;
    }

    OutError = FString::Printf(TEXT("Unsupported property type %s for %s."), *Property->GetClass()->GetName(), *Property->GetName());
    return false;
}

static bool ResolveGraph(UObject* Object, FGraphView& OutGraph, FString& OutError)
{
    if (UMaterial* Material = Cast<UMaterial>(Object))
    {
        OutGraph.Owner = Material;
        OutGraph.Material = Material;
        for (UMaterialExpression* Expression : Material->GetExpressions())
        {
            if (Expression)
            {
                OutGraph.Expressions.Add(Expression);
            }
        }
        for (UMaterialExpressionComment* Comment : Material->GetEditorComments())
        {
            if (Comment)
            {
                OutGraph.Comments.Add(Comment);
            }
        }
        return true;
    }

    if (UMaterialFunctionInterface* FunctionInterface = Cast<UMaterialFunctionInterface>(Object))
    {
        UMaterialFunction* Function = FunctionInterface->GetBaseFunction();
        if (!Function)
        {
            OutError = FString::Printf(TEXT("Material function %s has no base function."), *Object->GetPathName());
            return false;
        }
        OutGraph.Owner = Function;
        for (UMaterialExpression* Expression : Function->GetExpressions())
        {
            if (Expression)
            {
                OutGraph.Expressions.Add(Expression);
            }
        }
        for (UMaterialExpressionComment* Comment : Function->GetEditorComments())
        {
            if (Comment)
            {
                OutGraph.Comments.Add(Comment);
            }
        }
        return true;
    }

    OutError = Object
        ? FString::Printf(TEXT("Expected Material or MaterialFunction, got %s (%s)."), *Object->GetPathName(), *Object->GetClass()->GetName())
        : TEXT("MaterialOrFunction is null.");
    return false;
}

static FString GetInputPropertyName(UMaterialExpression* Expression, const FExpressionInput* Input, int32 InputIndex)
{
    for (TFieldIterator<FStructProperty> It(Expression->GetClass(), EFieldIterationFlags::IncludeSuper); It; ++It)
    {
        FStructProperty* Property = *It;
        if (Property->ContainerPtrToValuePtr<void>(Expression) == Input)
        {
            return Property->GetName();
        }
    }

    const FName DisplayName = Expression->GetInputName(InputIndex);
    return DisplayName.IsNone() ? FString::Printf(TEXT("Input%d"), InputIndex) : DisplayName.ToString();
}

static const FProperty* FindInputProperty(const UMaterialExpression* Expression, const FExpressionInput* Input)
{
    for (TFieldIterator<FStructProperty> It(Expression->GetClass(), EFieldIterationFlags::IncludeSuper); It; ++It)
    {
        const FStructProperty* Property = *It;
        if (Property->ContainerPtrToValuePtr<void>(Expression) == Input)
        {
            return Property;
        }
    }
    return nullptr;
}

static TArray<const FProperty*> FindOverridingProperties(const UMaterialExpression* Expression, const FString& InputPropertyName)
{
    TArray<const FProperty*> Result;
    for (TFieldIterator<FProperty> It(Expression->GetClass(), EFieldIterationFlags::IncludeSuper); It; ++It)
    {
        const FProperty* Property = *It;
        if (Property->HasMetaData(TEXT("OverridingInputProperty")) &&
            Property->GetMetaData(TEXT("OverridingInputProperty")).Equals(InputPropertyName, ESearchCase::IgnoreCase))
        {
            Result.Add(Property);
        }
    }
    return Result;
}

static FString MakeSwizzle(const FExpressionInput& Input)
{
    if (!Input.Mask)
    {
        return FString();
    }

    FString Swizzle;
    if (Input.MaskR) { Swizzle += TEXT('r'); }
    if (Input.MaskG) { Swizzle += TEXT('g'); }
    if (Input.MaskB) { Swizzle += TEXT('b'); }
    if (Input.MaskA) { Swizzle += TEXT('a'); }
    return Swizzle;
}

static bool MakeConnection(const FExpressionInput& Input, TSharedPtr<FJsonObject>& OutConnection, FString& OutError)
{
    if (!Input.Expression)
    {
        return false;
    }

    const TArray<FExpressionOutput>& Outputs = Input.Expression->GetOutputs();
    if (!Outputs.IsValidIndex(Input.OutputIndex))
    {
        OutError = FString::Printf(
            TEXT("Connection from %s has invalid output index %d (output count %d)."),
            *Input.Expression->GetPathName(), Input.OutputIndex, Outputs.Num());
        return false;
    }

    OutConnection = MakeShared<FJsonObject>();
    OutConnection->SetStringField(TEXT("expression"), Input.Expression->GetPathName());
    OutConnection->SetNumberField(TEXT("outputIndex"), Input.OutputIndex);
    OutConnection->SetStringField(TEXT("outputName"), Outputs[Input.OutputIndex].OutputName.ToString());
    const FString Swizzle = MakeSwizzle(Input);
    if (!Swizzle.IsEmpty())
    {
        OutConnection->SetStringField(TEXT("swizzle"), Swizzle);
    }
    return true;
}

static bool ShouldExportCandidateProperty(const FProperty* Property)
{
    if (!ShouldExportMember(Property))
    {
        return false;
    }

    static const TSet<FName> EditorOnlyNames = {
        TEXT("Desc"), TEXT("MaterialExpressionEditorX"), TEXT("MaterialExpressionEditorY"),
        TEXT("bCommentBubbleVisible"), TEXT("bHidePreviewWindow"), TEXT("bCollapsed"),
        TEXT("bRealtimePreview"), TEXT("bShowOutputNameOnPin")
    };
    if (EditorOnlyNames.Contains(Property->GetFName()))
    {
        return false;
    }

    return Property->GetOwnerClass() != UMaterialExpression::StaticClass() ||
           Property->HasAnyPropertyFlags(CPF_Edit);
}

static bool ShouldExportMaterialProperty(const FProperty* Property)
{
    return Property->HasAnyPropertyFlags(CPF_Edit) && ShouldExportMember(Property);
}

static bool IsContentlessJson(const TSharedPtr<FJsonValue>& Value)
{
    if (Value->Type == EJson::Object)
    {
        return Value->AsObject()->Values.IsEmpty();
    }
    if (Value->Type == EJson::Array)
    {
        const TArray<TSharedPtr<FJsonValue>>& Elements = Value->AsArray();
        for (const TSharedPtr<FJsonValue>& Element : Elements)
        {
            if (!IsContentlessJson(Element))
            {
                return false;
            }
        }
        return !Elements.IsEmpty();
    }
    return false;
}

static void ExportObjectProperties(
    const UObject* Object,
    bool (*ShouldExport)(const FProperty*),
    TSharedPtr<FJsonObject>& OutProperties,
    TArray<TSharedPtr<FJsonValue>>& OutUnserialized)
{
    OutProperties = MakeShared<FJsonObject>();
    const UObject* DefaultObject = Object->GetClass()->GetDefaultObject();
    for (TFieldIterator<FProperty> It(Object->GetClass(), EFieldIterationFlags::IncludeSuper); It; ++It)
    {
        const FProperty* Property = *It;
        if (!ShouldExport(Property) ||
            Property->Identical_InContainer(static_cast<const void*>(Object), static_cast<const void*>(DefaultObject)))
        {
            continue;
        }

        TSharedPtr<FJsonValue> Value;
        FString Reason;
        if (!SerializePropertyValue(Property, Property->ContainerPtrToValuePtr<void>(Object), Value, Reason))
        {
            TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
            Entry->SetStringField(TEXT("property"), Property->GetName());
            Entry->SetStringField(TEXT("reason"), Reason);
            OutUnserialized.Add(MakeShared<FJsonValueObject>(Entry));
            continue;
        }
        if (!IsContentlessJson(Value))
        {
            OutProperties->SetField(Property->GetName(), Value);
        }
    }
}

static TSharedPtr<FJsonObject> ExportClassDefaults(const UObject* DefaultObject, bool (*ShouldExport)(const FProperty*))
{
    TSharedPtr<FJsonObject> Defaults = MakeShared<FJsonObject>();
    for (TFieldIterator<FProperty> It(DefaultObject->GetClass(), EFieldIterationFlags::IncludeSuper); It; ++It)
    {
        const FProperty* Property = *It;
        TSharedPtr<FJsonValue> Value;
        FString IgnoredReason;
        if (ShouldExport(Property) &&
            SerializePropertyValue(Property, Property->ContainerPtrToValuePtr<void>(DefaultObject), Value, IgnoredReason) &&
            !IsContentlessJson(Value))
        {
            Defaults->SetField(Property->GetName(), Value);
        }
    }
    return Defaults;
}

static bool ExportExpression(
    UMaterialExpression* Expression,
    TMap<FString, TSharedPtr<FJsonObject>>& ClassDefaults,
    TSharedPtr<FJsonObject>& OutObject,
    FString& OutError)
{
    OutObject = MakeShared<FJsonObject>();
    const FString ClassPath = Expression->GetClass()->GetPathName();
    if (!ClassDefaults.Contains(ClassPath))
    {
        ClassDefaults.Add(ClassPath, ExportClassDefaults(Expression->GetClass()->GetDefaultObject(), ShouldExportCandidateProperty));
    }
    OutObject->SetStringField(TEXT("class"), ClassPath);
    OutObject->SetStringField(TEXT("name"), Expression->GetName());
    if (!Expression->Desc.IsEmpty())
    {
        OutObject->SetStringField(TEXT("comment"), Expression->Desc);
    }
    OutObject->SetNumberField(TEXT("x"), Expression->MaterialExpressionEditorX);
    OutObject->SetNumberField(TEXT("y"), Expression->MaterialExpressionEditorY);

    TArray<TSharedPtr<FJsonValue>> Inputs;
    for (FExpressionInputIterator It{Expression}; It; ++It)
    {
        FExpressionInput* Input = It.Input;
        const FString InputPropertyName = GetInputPropertyName(Expression, Input, It.Index);
        const FProperty* InputProperty = FindInputProperty(Expression, Input);
        const FName DisplayName = Expression->GetInputName(It.Index);

        TSharedPtr<FJsonObject> InputObject = MakeShared<FJsonObject>();
        InputObject->SetNumberField(TEXT("index"), It.Index);
        InputObject->SetStringField(TEXT("name"), DisplayName.IsNone() ? InputPropertyName : DisplayName.ToString());
        InputObject->SetStringField(TEXT("property"), InputPropertyName);
        if (InputProperty && InputProperty->HasMetaData(TEXT("RequiredInput")))
        {
            const bool bRequired = !InputProperty->GetMetaData(TEXT("RequiredInput")).Equals(TEXT("false"), ESearchCase::IgnoreCase);
            InputObject->SetBoolField(TEXT("required"), bRequired);
        }

        if (Input->Expression)
        {
            TSharedPtr<FJsonObject> Source;
            if (!MakeConnection(*Input, Source, OutError))
            {
                OutError = FString::Printf(TEXT("%s input %s: %s"), *Expression->GetPathName(), *InputPropertyName, *OutError);
                return false;
            }
            InputObject->SetObjectField(TEXT("source"), Source);
        }
        else
        {
            const TArray<const FProperty*> DefaultProperties = FindOverridingProperties(Expression, InputPropertyName);
            if (!DefaultProperties.IsEmpty())
            {
                TArray<TSharedPtr<FJsonValue>> JsonValues;
                JsonValues.Reserve(DefaultProperties.Num());
                for (const FProperty* DefaultProperty : DefaultProperties)
                {
                    TSharedPtr<FJsonValue> JsonValue;
                    if (!SerializePropertyValue(
                            DefaultProperty,
                            DefaultProperty->ContainerPtrToValuePtr<void>(Expression),
                            JsonValue,
                            OutError))
                    {
                        OutError = FString::Printf(
                            TEXT("%s input %s default property %s: %s"),
                            *Expression->GetClass()->GetName(), *InputPropertyName, *DefaultProperty->GetName(), *OutError);
                        return false;
                    }
                    JsonValues.Add(MoveTemp(JsonValue));
                }

                TSharedPtr<FJsonObject> DefaultObject = MakeShared<FJsonObject>();
                if (DefaultProperties.Num() == 1)
                {
                    DefaultObject->SetStringField(TEXT("property"), DefaultProperties[0]->GetName());
                    DefaultObject->SetField(TEXT("value"), JsonValues[0]);
                }
                else
                {
                    TArray<TSharedPtr<FJsonValue>> PropertyNames;
                    PropertyNames.Reserve(DefaultProperties.Num());
                    for (const FProperty* DefaultProperty : DefaultProperties)
                    {
                        PropertyNames.Add(JsonString(DefaultProperty->GetName()));
                    }
                    DefaultObject->SetArrayField(TEXT("properties"), MoveTemp(PropertyNames));
                    DefaultObject->SetArrayField(TEXT("value"), MoveTemp(JsonValues));
                }
                InputObject->SetObjectField(TEXT("default"), DefaultObject);
            }
            else if (InputProperty &&
                     InputProperty->HasMetaData(TEXT("RequiredInput")) &&
                     InputProperty->GetMetaData(TEXT("RequiredInput")).Equals(TEXT("false"), ESearchCase::IgnoreCase))
            {
                InputObject->SetBoolField(TEXT("requiresBuiltinDefault"), true);
            }
        }
        Inputs.Add(MakeShared<FJsonValueObject>(InputObject));
    }
    OutObject->SetArrayField(TEXT("inputs"), MoveTemp(Inputs));

    TArray<TSharedPtr<FJsonValue>> Outputs;
    const TArray<FExpressionOutput>& ExpressionOutputs = Expression->GetOutputs();
    Outputs.Reserve(ExpressionOutputs.Num());
    for (int32 Index = 0; Index < ExpressionOutputs.Num(); ++Index)
    {
        TSharedPtr<FJsonObject> Output = MakeShared<FJsonObject>();
        Output->SetNumberField(TEXT("index"), Index);
        Output->SetStringField(TEXT("name"), ExpressionOutputs[Index].OutputName.ToString());
        Outputs.Add(MakeShared<FJsonValueObject>(Output));
    }
    OutObject->SetArrayField(TEXT("outputs"), MoveTemp(Outputs));

    TSharedPtr<FJsonObject> Properties;
    TArray<TSharedPtr<FJsonValue>> Unserialized;
    ExportObjectProperties(Expression, ShouldExportCandidateProperty, Properties, Unserialized);
    OutObject->SetObjectField(TEXT("properties"), Properties);

    if (const UMaterialExpressionCurveAtlasRowParameter* CurveNode = Cast<UMaterialExpressionCurveAtlasRowParameter>(Expression))
    {
        UCurveLinearColorAtlas* Atlas = CurveNode->Atlas;
        UCurveLinearColor* Curve = CurveNode->Curve;
        int32 CurveIndex = INDEX_NONE;
        if (Atlas && Curve && Atlas->GetCurveIndex(Curve, CurveIndex))
        {
            // The Python exporter writes UTexture2D::Source pixels. GetSizeX/Y read
            // platform data and can report the 32x32 default texture while the
            // atlas source being exported has a different size.
            const int32 AtlasWidth = Atlas->Source.GetSizeX();
            const int32 AtlasHeight = Atlas->Source.GetSizeY();
            if (AtlasWidth <= 0 || AtlasHeight <= 0 || CurveIndex < 0 || CurveIndex >= AtlasHeight)
            {
                OutError = FString::Printf(TEXT("%s has invalid atlas source dimensions or curve row (%d x %d, row %d)."),
                    *Expression->GetPathName(), AtlasWidth, AtlasHeight, CurveIndex);
                return false;
            }
            Properties->SetNumberField(TEXT("AtlasCurveIndex"), CurveIndex);
            Properties->SetNumberField(TEXT("AtlasWidth"), AtlasWidth);
            Properties->SetNumberField(TEXT("AtlasHeight"), AtlasHeight);
        }
        else
        {
            OutError = FString::Printf(TEXT("%s has no valid curve row in its atlas."), *Expression->GetPathName());
            return false;
        }
    }
    if (!Unserialized.IsEmpty())
    {
        OutObject->SetArrayField(TEXT("unserialized"), MoveTemp(Unserialized));
    }
    return true;
}

struct FMaterialOutputDefinition
{
    const TCHAR* Name;
    EMaterialProperty Property;
};

static constexpr FMaterialOutputDefinition MaterialOutputs[] = {
    {TEXT("BaseColor"), MP_BaseColor},
    {TEXT("Metallic"), MP_Metallic},
    {TEXT("Specular"), MP_Specular},
    {TEXT("Roughness"), MP_Roughness},
    {TEXT("Anisotropy"), MP_Anisotropy},
    {TEXT("ClearCoat"), MP_CustomData0},
    {TEXT("ClearCoatRoughness"), MP_CustomData1},
    {TEXT("EmissiveColor"), MP_EmissiveColor},
    {TEXT("Opacity"), MP_Opacity},
    {TEXT("OpacityMask"), MP_OpacityMask},
    {TEXT("Normal"), MP_Normal},
    {TEXT("Tangent"), MP_Tangent},
    {TEXT("WorldPositionOffset"), MP_WorldPositionOffset},
    {TEXT("SubsurfaceColor"), MP_SubsurfaceColor},
    {TEXT("AmbientOcclusion"), MP_AmbientOcclusion},
    {TEXT("Refraction"), MP_Refraction},
    {TEXT("PixelDepthOffset"), MP_PixelDepthOffset},
    {TEXT("ShadingModel"), MP_ShadingModel},
    {TEXT("FrontMaterial"), MP_FrontMaterial},
    {TEXT("SurfaceThickness"), MP_SurfaceThickness},
    {TEXT("Displacement"), MP_Displacement},
    {TEXT("MaterialAttributes"), MP_MaterialAttributes},
    {TEXT("CustomizedUV0"), MP_CustomizedUVs0},
    {TEXT("CustomizedUV1"), MP_CustomizedUVs1},
    {TEXT("CustomizedUV2"), MP_CustomizedUVs2},
    {TEXT("CustomizedUV3"), MP_CustomizedUVs3},
    {TEXT("CustomizedUV4"), MP_CustomizedUVs4},
    {TEXT("CustomizedUV5"), MP_CustomizedUVs5},
    {TEXT("CustomizedUV6"), MP_CustomizedUVs6},
    {TEXT("CustomizedUV7"), MP_CustomizedUVs7}
};

static bool ExportMaterialOutputs(UMaterial* Material, TSharedPtr<FJsonObject>& OutObject, FString& OutError)
{
    OutObject = MakeShared<FJsonObject>();
    if (!Material)
    {
        return true;
    }

    for (const FMaterialOutputDefinition& Definition : MaterialOutputs)
    {
        FExpressionInput* Input = Material->GetExpressionInputForProperty(Definition.Property);
        if (!Input || !Input->Expression)
        {
            continue;
        }

        TSharedPtr<FJsonObject> Connection;
        if (!MakeConnection(*Input, Connection, OutError))
        {
            OutError = FString::Printf(TEXT("Material output %s: %s"), Definition.Name, *OutError);
            return false;
        }
        OutObject->SetObjectField(Definition.Name, Connection);
    }
    return true;
}

static TArray<TSharedPtr<FJsonValue>> GetCommentMembers(
    UMaterialExpressionComment* Comment,
    const TArray<UMaterialExpression*>& Expressions,
    FString& OutMembershipSource)
{
    TSet<UMaterialExpression*> Members;

    // NodesUnderComment and MaterialExpression live in editor graph classes. Reading them by
    // reflected property keeps this bridge independent from the large UnrealEd module while
    // still using UE's exact cached membership whenever a graph widget has populated it.
    if (UObject* GraphComment = Comment->GraphNode)
    {
        const FArrayProperty* NodesProperty = FindFProperty<FArrayProperty>(GraphComment->GetClass(), TEXT("NodesUnderComment"));
        const FObjectPropertyBase* NodeObjectProperty = NodesProperty
            ? CastField<FObjectPropertyBase>(NodesProperty->Inner)
            : nullptr;
        if (NodesProperty && NodeObjectProperty)
        {
            const void* ArrayValue = NodesProperty->ContainerPtrToValuePtr<void>(GraphComment);
            FScriptArrayHelper Helper(NodesProperty, ArrayValue);
            for (int32 Index = 0; Index < Helper.Num(); ++Index)
            {
                UObject* Node = NodeObjectProperty->GetObjectPropertyValue(Helper.GetRawPtr(Index));
                if (!Node)
                {
                    continue;
                }
                const FObjectPropertyBase* ExpressionProperty =
                    FindFProperty<FObjectPropertyBase>(Node->GetClass(), TEXT("MaterialExpression"));
                if (ExpressionProperty)
                {
                    UObject* Value = ExpressionProperty->GetObjectPropertyValue(
                        ExpressionProperty->ContainerPtrToValuePtr<void>(Node));
                    if (UMaterialExpression* Expression = Cast<UMaterialExpression>(Value))
                    {
                        Members.Add(Expression);
                    }
                }
            }
        }
        if (!Members.IsEmpty())
        {
            OutMembershipSource = TEXT("graphWidgetCache");
        }
    }

    if (Members.IsEmpty())
    {
        OutMembershipSource = TEXT("anchorContainment");
        const int32 Left = Comment->MaterialExpressionEditorX;
        const int32 Top = Comment->MaterialExpressionEditorY;
        const int32 Right = Left + Comment->SizeX;
        const int32 Bottom = Top + Comment->SizeY;
        for (UMaterialExpression* Expression : Expressions)
        {
            if (Expression &&
                Expression->MaterialExpressionEditorX >= Left && Expression->MaterialExpressionEditorX <= Right &&
                Expression->MaterialExpressionEditorY >= Top && Expression->MaterialExpressionEditorY <= Bottom)
            {
                Members.Add(Expression);
            }
        }
    }

    TArray<UMaterialExpression*> SortedMembers = Members.Array();
    SortedMembers.Sort([](const UMaterialExpression& A, const UMaterialExpression& B)
    {
        return A.GetPathName() < B.GetPathName();
    });

    TArray<TSharedPtr<FJsonValue>> Result;
    Result.Reserve(SortedMembers.Num());
    for (const UMaterialExpression* Member : SortedMembers)
    {
        Result.Add(JsonString(Member->GetPathName()));
    }
    return Result;
}

static TArray<TSharedPtr<FJsonValue>> ExportComments(const FGraphView& Graph)
{
    TArray<UMaterialExpressionComment*> SortedComments = Graph.Comments;
    SortedComments.Sort([](const UMaterialExpressionComment& A, const UMaterialExpressionComment& B)
    {
        return A.GetPathName() < B.GetPathName();
    });

    TArray<TSharedPtr<FJsonValue>> Result;
    Result.Reserve(SortedComments.Num());
    for (UMaterialExpressionComment* Comment : SortedComments)
    {
        FString MembershipSource;
        TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
        Object->SetStringField(TEXT("expression"), Comment->GetPathName());
        Object->SetStringField(TEXT("text"), Comment->Text);
        Object->SetNumberField(TEXT("x"), Comment->MaterialExpressionEditorX);
        Object->SetNumberField(TEXT("y"), Comment->MaterialExpressionEditorY);
        Object->SetNumberField(TEXT("width"), Comment->SizeX);
        Object->SetNumberField(TEXT("height"), Comment->SizeY);
        Object->SetArrayField(TEXT("nodes"), GetCommentMembers(Comment, Graph.Expressions, MembershipSource));
        Object->SetStringField(TEXT("membershipSource"), MembershipSource);
        Result.Add(MakeShared<FJsonValueObject>(Object));
    }
    return Result;
}

// Forces material translation (if not already cached) and returns the resulting FMaterialInsights.
// Shared by GetMaterialHlslSections and GetMaterialConnectionTypesJson, both of which need the
// same translated-resource lookup before reading their respective FMaterialInsights fields.
static const FMaterialInsights* ResolveMaterialInsights(
    UMaterial* Material,
    EMaterialQualityLevel::Type& OutQualityLevel,
    FString& OutError)
{
    if (!Material)
    {
        OutError = TEXT("Material is null.");
        return nullptr;
    }
    if (GMaxRHIShaderPlatform == SP_NumPlatforms)
    {
        OutError = TEXT("No active RHI shader platform is available.");
        return nullptr;
    }

    OutQualityLevel = GetCurrentMaterialQualityLevelChecked();
    FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform, OutQualityLevel);
    if (!Resource)
    {
        Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
    }
    if (!Resource)
    {
        OutError = FString::Printf(
            TEXT("Material resource is unavailable for %s on %s."),
            *Material->GetPathName(), *LegacyShaderPlatformToShaderFormat(GMaxRHIShaderPlatform).ToString());
        return nullptr;
    }

    FString FullSource;
    if (!Resource->GetMaterialExpressionSource(FullSource))
    {
        OutError = FString::Printf(TEXT("Material translation failed for %s."), *Material->GetPathName());
        return nullptr;
    }

    const FMaterialInsights* Insights = Material->MaterialInsight.Get();
    if (!Insights)
    {
        OutError = TEXT("Material translation produced no FMaterialInsights data.");
        return nullptr;
    }
    return Insights;
}

// Group *display order* is a property of the Material itself (UMaterialEditorOnlyData::
// ParameterGroupData -- GroupName + independent GroupSortPriority), not derivable from any
// individual parameter expression's own SortPriority. Material Functions have no such concept.
static TArray<TSharedPtr<FJsonValue>> ExportParameterGroups(UMaterial* Material)
{
    TArray<TSharedPtr<FJsonValue>> Result;
    if (!Material)
    {
        return Result;
    }

#if WITH_EDITORONLY_DATA
    const UMaterialEditorOnlyData* EditorOnly = Material->GetEditorOnlyData();
    if (!EditorOnly)
    {
        return Result;
    }

    // ParameterGroupData is append-only editor-UI state (MaterialPropertyHelpers.cpp's group
    // lookup-or-create helper only dedupes within a single UI-side working copy, not against the
    // persisted array) -- real assets with a long edit history commonly accumulate repeated
    // entries for the same GroupName. Dedupe here, first occurrence wins, same as that helper's
    // own first-match linear scan.
    TSet<FString> SeenNames;
    for (const FParameterGroupData& GroupData : EditorOnly->ParameterGroupData)
    {
        if (GroupData.GroupName.IsEmpty() || SeenNames.Contains(GroupData.GroupName))
        {
            continue;
        }
        SeenNames.Add(GroupData.GroupName);
        TSharedPtr<FJsonObject> GroupObject = MakeShared<FJsonObject>();
        GroupObject->SetStringField(TEXT("name"), GroupData.GroupName);
        GroupObject->SetNumberField(TEXT("sortPriority"), GroupData.GroupSortPriority);
        Result.Add(MakeShared<FJsonValueObject>(GroupObject));
    }
#endif // WITH_EDITORONLY_DATA
    return Result;
}

static void AppendHlslSection(FString& Destination, const FString& Key, const FString& Value)
{
    if (Value.IsEmpty())
    {
        return;
    }
    Destination += FString::Printf(TEXT("// %s\n%s\n"), *Key, *Value);
}

static void SplitHlslSections(
    const TMap<FString, FString>& Parameters,
    FString& OutPixel,
    FString& OutVertex,
    FString& OutUniforms)
{
    TArray<FString> Keys;
    Parameters.GetKeys(Keys);
    Keys.Sort();

    for (const FString& Key : Keys)
    {
        const FString LowerKey = Key.ToLower();
        const FString& Value = Parameters.FindChecked(Key);
        if (LowerKey.Contains(TEXT("uniform")) || LowerKey.Contains(TEXT("preshader")))
        {
            AppendHlslSection(OutUniforms, Key, Value);
        }
        else if (LowerKey.Contains(TEXT("world_position_offset")) ||
                 LowerKey.Contains(TEXT("worldpositionoffset")) ||
                 LowerKey.Contains(TEXT("customized_uv")) ||
                 LowerKey.Contains(TEXT("custom_interpolator")) ||
                 LowerKey.Contains(TEXT("vertex")) ||
                 LowerKey.Contains(TEXT("displacement")))
        {
            AppendHlslSection(OutVertex, Key, Value);
        }
        else
        {
            AppendHlslSection(OutPixel, Key, Value);
        }
    }
}
} // namespace MaterialGraphExporter::Private

FString UMaterialGraphExporter::GetBridgeVersion()
{
    return TEXT("1.1");
}

FMaterialGraphBridgeResult UMaterialGraphExporter::GetGraphSemanticsJson(UObject* MaterialOrFunction)
{
    using namespace MaterialGraphExporter::Private;

    FMaterialGraphBridgeResult Result;
    FGraphView Graph;
    if (!ResolveGraph(MaterialOrFunction, Graph, Result.Error))
    {
        return Result;
    }

    Graph.Expressions.Sort([](const UMaterialExpression& A, const UMaterialExpression& B)
    {
        return A.GetPathName() < B.GetPathName();
    });

    TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("version"), BridgeSchemaVersion);
    Root->SetNumberField(TEXT("revision"), BridgeSchemaRevision);
    Root->SetStringField(TEXT("owner"), Graph.Owner->GetPathName());
    Root->SetStringField(TEXT("ownerClass"), Graph.Owner->GetClass()->GetPathName());

    TMap<FString, TSharedPtr<FJsonObject>> ClassDefaults;
    TSharedPtr<FJsonObject> Expressions = MakeShared<FJsonObject>();
    for (UMaterialExpression* Expression : Graph.Expressions)
    {
        TSharedPtr<FJsonObject> ExpressionObject;
        if (!ExportExpression(Expression, ClassDefaults, ExpressionObject, Result.Error))
        {
            return Result;
        }
        Expressions->SetObjectField(Expression->GetPathName(), ExpressionObject);
    }
    Root->SetObjectField(TEXT("expressions"), Expressions);

    TSharedPtr<FJsonObject> ClassDefaultsObject = MakeShared<FJsonObject>();
    for (const TPair<FString, TSharedPtr<FJsonObject>>& Pair : ClassDefaults)
    {
        ClassDefaultsObject->SetObjectField(Pair.Key, Pair.Value);
    }
    Root->SetObjectField(TEXT("classDefaults"), ClassDefaultsObject);

    if (Graph.Material)
    {
        TSharedPtr<FJsonObject> MaterialProperties;
        TArray<TSharedPtr<FJsonValue>> MaterialUnserialized;
        ExportObjectProperties(Graph.Material, ShouldExportMaterialProperty, MaterialProperties, MaterialUnserialized);
        Root->SetObjectField(TEXT("materialProps"), MaterialProperties);
        Root->SetObjectField(
            TEXT("materialDefaults"),
            ExportClassDefaults(Graph.Material->GetClass()->GetDefaultObject(), ShouldExportMaterialProperty));
        if (!MaterialUnserialized.IsEmpty())
        {
            Root->SetArrayField(TEXT("materialUnserialized"), MoveTemp(MaterialUnserialized));
        }
    }

    TSharedPtr<FJsonObject> Outputs;
    if (!ExportMaterialOutputs(Graph.Material, Outputs, Result.Error))
    {
        return Result;
    }
    Root->SetObjectField(TEXT("materialOutputs"), Outputs);
    Root->SetArrayField(TEXT("parameterGroups"), ExportParameterGroups(Graph.Material));
    Root->SetArrayField(TEXT("comments"), ExportComments(Graph));

    const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Result.Json);
    if (!FJsonSerializer::Serialize(Root.ToSharedRef(), Writer))
    {
        Result.Error = TEXT("Failed to serialize graph semantics JSON.");
        Result.Json.Reset();
        return Result;
    }

    Result.bSuccess = true;
    return Result;
}

FMaterialGraphHlslResult UMaterialGraphExporter::GetMaterialHlslSections(UMaterial* Material)
{
    using namespace MaterialGraphExporter::Private;

    FMaterialGraphHlslResult Result;
    EMaterialQualityLevel::Type QualityLevel = EMaterialQualityLevel::Num;
    const FMaterialInsights* Insights = ResolveMaterialInsights(Material, QualityLevel, Result.Error);
    if (!Insights)
    {
        return Result;
    }

    const bool bNewTranslator = Material->IsUsingNewHLSLGenerator();
    const TMap<FString, FString>& Parameters = bNewTranslator
        ? Insights->New_ShaderStringParameters
        : Insights->Legacy_ShaderStringParameters;
    if (Parameters.IsEmpty())
    {
        Result.Error = FString::Printf(
            TEXT("The active %s translator produced no material-specific HLSL sections."),
            bNewTranslator ? TEXT("New") : TEXT("Legacy"));
        return Result;
    }

    Result.Translator = bNewTranslator ? TEXT("New") : TEXT("Legacy");
    Result.Platform = LegacyShaderPlatformToShaderFormat(GMaxRHIShaderPlatform).ToString();
    Result.Quality = LexToString(QualityLevel);
    SplitHlslSections(Parameters, Result.Pixel, Result.Vertex, Result.Uniforms);
    if (Result.Pixel.IsEmpty() && Result.Vertex.IsEmpty() && Result.Uniforms.IsEmpty())
    {
        Result.Error = TEXT("Material-specific HLSL sections were empty after classification.");
        return Result;
    }

    Result.bSuccess = true;
    return Result;
}

FMaterialGraphBridgeResult UMaterialGraphExporter::GetMaterialConnectionTypesJson(UMaterial* Material)
{
    using namespace MaterialGraphExporter::Private;

    FMaterialGraphBridgeResult Result;
    EMaterialQualityLevel::Type QualityLevel = EMaterialQualityLevel::Num;
    const FMaterialInsights* Insights = ResolveMaterialInsights(Material, QualityLevel, Result.Error);
    if (!Insights)
    {
        return Result;
    }

    // FMaterialInsights::ConnectionInsights is only populated by the MaterialIR builder used by
    // the New HLSL Generator; the legacy translator never fills it in, regardless of material
    // complexity, so an empty array here is ambiguous with "no connections" unless callers also
    // check the translator field this result reports.
    if (!Material->IsUsingNewHLSLGenerator())
    {
        Result.Error = FString::Printf(
            TEXT("%s uses the Legacy HLSL translator, which does not produce per-connection resolved value types. ")
            TEXT("Enable 'New' as the material's HLSL Generator (project setting or per-material override) to use this export."),
            *Material->GetPathName());
        return Result;
    }

    TArray<TSharedPtr<FJsonValue>> Connections;
    Connections.Reserve(Insights->ConnectionInsights.Num());
    for (const FMaterialInsights::FConnectionInsight& Insight : Insights->ConnectionInsights)
    {
        if (!Insight.InputObject || !Insight.OutputExpression)
        {
            continue;
        }

        TSharedPtr<FJsonObject> ConnectionObject = MakeShared<FJsonObject>();
        ConnectionObject->SetStringField(TEXT("outputExpression"), Insight.OutputExpression->GetPathName());
        ConnectionObject->SetNumberField(TEXT("outputIndex"), Insight.OutputIndex);
        ConnectionObject->SetStringField(TEXT("inputExpression"), Insight.InputObject->GetPathName());
        ConnectionObject->SetNumberField(TEXT("inputIndex"), Insight.InputIndex);
        ConnectionObject->SetStringField(TEXT("valueType"), UE::Shader::GetValueTypeDescription(Insight.ValueType).Name);
        Connections.Add(MakeShared<FJsonValueObject>(ConnectionObject));
    }

    TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("version"), BridgeSchemaVersion);
    Root->SetStringField(TEXT("owner"), Material->GetPathName());
    Root->SetArrayField(TEXT("connections"), Connections);

    const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Result.Json);
    if (!FJsonSerializer::Serialize(Root.ToSharedRef(), Writer))
    {
        Result.Error = TEXT("Failed to serialize connection type JSON.");
        Result.Json.Reset();
        return Result;
    }

    Result.bSuccess = true;
    return Result;
}

FMaterialGraphBridgeResult UMaterialGraphExporter::GetStaticMeshCollisionJson(UStaticMesh* StaticMesh)
{
    using namespace MaterialGraphExporter::Private;

    FMaterialGraphBridgeResult Result;
    if (!StaticMesh)
    {
        Result.Error = TEXT("StaticMesh is null.");
        return Result;
    }

    UBodySetup* BodySetup = StaticMesh->GetBodySetup();
    if (!BodySetup)
    {
        Result.Error = TEXT("StaticMesh has no BodySetup.");
        return Result;
    }

    TArray<TSharedPtr<FJsonValue>> ConvexArray;
    for (const FKConvexElem& Convex : BodySetup->AggGeom.ConvexElems)
    {
        const FTransform ElemTransform = Convex.GetTransform();
        TArray<TSharedPtr<FJsonValue>> VertexArray;
        VertexArray.Reserve(Convex.VertexData.Num());
        for (const FVector& LocalPos : Convex.VertexData)
        {
            const FVector Transformed = ElemTransform.TransformPosition(LocalPos);
            VertexArray.Add(JsonArray({
                Transformed.X * 0.01,
                -Transformed.Y * 0.01,
                Transformed.Z * 0.01
            }));
        }

        TSharedPtr<FJsonObject> ConvexObj = MakeShared<FJsonObject>();
        ConvexObj->SetArrayField(TEXT("vertices"), MoveTemp(VertexArray));
        ConvexArray.Add(MakeShared<FJsonValueObject>(ConvexObj));
    }

    TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("version"), BridgeSchemaVersion);
    Root->SetStringField(TEXT("mesh"), StaticMesh->GetPathName());
    Root->SetArrayField(TEXT("convexes"), MoveTemp(ConvexArray));

    const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Result.Json);
    if (!FJsonSerializer::Serialize(Root.ToSharedRef(), Writer))
    {
        Result.Error = TEXT("Failed to serialize static mesh collision JSON.");
        Result.Json.Reset();
        return Result;
    }

    Result.bSuccess = true;
    return Result;
}
