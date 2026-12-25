#include "CoreMinimal.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "OrbitBlueprintInspection.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UnrealType.h"

namespace UnrealNetBlueprintScan
{
using namespace OrbitNative::BlueprintProxy;
using FValues = TArray<TSharedPtr<FJsonValue>>;

static TSharedRef<FJsonObject> Describe(const FString& Name, const FString& Type)
{
    auto Result = MakeShared<FJsonObject>();
    Result->SetStringField(TEXT("name"), Name);
    Result->SetStringField(TEXT("type"), Type);
    return Result;
}

static void ReadMembers(UClass* Class, FValues& Members)
{
    // Include inherited gameplay declarations but not the full Engine hierarchy.
    TSet<FName> Seen;
    for (UClass* Owner = Class; Owner && Owner->GetOuterUPackage()->GetName() != TEXT("/Script/Engine") &&
        Owner != UObject::StaticClass(); Owner = Owner->GetSuperClass())
    {
        for (TFieldIterator<FProperty> It(Owner, EFieldIterationFlags::None); It; ++It)
        {
            const auto& Field = **It;
            if (Seen.Contains(Field.GetFName())) continue;
            Seen.Add(Field.GetFName());
            if (!Accessible(Field, false) || Field.HasMetaData(TEXT("BlueprintInternalUseOnly"))) continue;
            auto Item = Describe(Field.GetName(), InspectType(Field));
            Item->SetBoolField(TEXT("writable"), Accessible(Field, true) && !Field.HasMetaData(TEXT("FieldNotify")));
            Members.Add(MakeShared<FJsonValueObject>(Item));
        }
        for (TFieldIterator<UFunction> It(Owner, EFieldIterationFlags::None); It; ++It)
        {
            UFunction* Function = *It;
            if (Seen.Contains(Function->GetFName())) continue;
            Seen.Add(Function->GetFName());
            if (!Callable(Function, false) || Function->HasMetaData(TEXT("DeprecatedFunction")) ||
                Function->HasMetaData(TEXT("DevelopmentOnly")) || Function->HasMetaData(TEXT("WorldContext"))) continue;
            const FProperty* Return = Function->GetReturnProperty();
            auto Item = Describe(Function->GetName(), Return ? InspectType(*Return) : FString(TEXT("void")));
            FValues Parameters;
            for (TFieldIterator<FProperty> Pin(Function, EFieldIterationFlags::IncludeDeprecated); Pin; ++Pin)
            {
                const FProperty& Field = **Pin;
                if (!Field.HasAnyPropertyFlags(CPF_Parm) || Field.HasAnyPropertyFlags(CPF_ReturnParm)) continue;
                auto Arg = Describe(Field.GetName(), InspectType(Field));
                if (!Field.HasAnyPropertyFlags(CPF_ConstParm))
                {
                    if (Field.HasAnyPropertyFlags(CPF_OutParm))
                        Arg->SetStringField(TEXT("direction"), Field.HasAnyPropertyFlags(CPF_ReferenceParm) ? TEXT("ref") : TEXT("out"));
                    else if (Field.HasAnyPropertyFlags(CPF_ReferenceParm))
                        Arg->SetStringField(TEXT("type"), TEXT(""));
                }
                Parameters.Add(MakeShared<FJsonValueObject>(Arg));
            }
            Item->SetArrayField(TEXT("parameters"), Parameters);
            Members.Add(MakeShared<FJsonValueObject>(Item));
        }
    }
}

static void Scan()
{
    FString Request;
    FGuid Id;
    if (!FParse::Value(FCommandLine::Get(), TEXT("OrbitScan="), Request) ||
        !FGuid::ParseExact(Request, EGuidFormats::Digits, Id)) return;
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    Registry.SearchAllAssets(true);
    FARFilter Filter;
    Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
    Filter.PackagePaths.Add(TEXT("/Game"));
    Filter.bRecursiveClasses = Filter.bRecursivePaths = Filter.bIncludeOnlyOnDiskAssets = true;
    TArray<FAssetData> Assets;
    if (!Registry.GetAssets(Filter, Assets))
    {
        UE_LOG(LogTemp, Error, TEXT("Cannot query the project Blueprint registry."));
        return;
    }
    FValues Classes;
    for (const FAssetData& Asset : Assets)
    {
        UBlueprint* Blueprint = Cast<UBlueprint>(Asset.GetAsset());
        if (Blueprint && (Blueprint->IsEditorOnly() ||
            (Blueprint->BlueprintType != BPTYPE_Normal && Blueprint->BlueprintType != BPTYPE_Const))) continue;
        if (!Blueprint || !Blueprint->GeneratedClass || Blueprint->Status == BS_Error)
        {
            UE_LOG(LogTemp, Error, TEXT("UnrealNet cannot inspect %s. Fix asset errors before regenerating."), *Asset.GetObjectPathString());
            return;
        }
        FValues Members;
        ReadMembers(Blueprint->GeneratedClass, Members);
        auto Entry = MakeShared<FJsonObject>();
        Entry->SetStringField(TEXT("path"), Blueprint->GeneratedClass->GetPathName());
        Entry->SetArrayField(TEXT("members"), Members);
        Classes.Add(MakeShared<FJsonValueObject>(Entry));
    }
    FString Text;
    auto Writer = TJsonWriterFactory<>::Create(&Text);
    const FString File = FPaths::ProjectIntermediateDir() / TEXT("UnrealNet") / (TEXT("Scan-") + Request + TEXT(".json"));
    if (!FJsonSerializer::Serialize(Classes, Writer) ||
        !FFileHelper::SaveStringToFile(Text, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        UE_LOG(LogTemp, Error, TEXT("Cannot export Blueprint metadata to %s"), *File);
}

static FAutoConsoleCommand ScanCommand(TEXT("UnrealNet.ScanBlueprints"), TEXT("Export project Blueprint signatures for unreal-net blueprints."),
    FConsoleCommandDelegate::CreateStatic(&Scan));
}
