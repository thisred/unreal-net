#include "UnrealNetBlueprintScan.h"
#include "UnrealNetActions.h"
#include "UnrealNetComponentCompiler.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/MonitoredProcess.h"
#include "Misc/PackageName.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/UserDefinedEnum.h"
#include "GameFramework/Actor.h"
#include "StructUtils/UserDefinedStruct.h"
#include "Components/ActorComponent.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "OrbitBlueprintInspection.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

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

static bool IsManagedClass(const UClass* Class)
{
    // OrbitBridge is intentionally excluded from the UHT surface. Only the
    // game's exported UClasses live in this generated header.
    return Class->HasAnyClassFlags(CLASS_Native) &&
           !Class->HasAnyClassFlags(CLASS_Interface | CLASS_NewerVersionExists | CLASS_Deprecated) &&
           Class->GetOutermost()->GetFName() == TEXT("/Script/OrbitBridge") &&
           Class->GetMetaData(TEXT("IncludePath")) == TEXT("OrbitScriptTypes.h");
}

static void ReadMembers(UClass* Class, FValues& Members, bool bManaged = false)
{
    // Include inherited gameplay declarations but not the full Engine hierarchy.
    TSet<FName> Seen;
    for (UClass* Owner = Class; Owner && Owner->GetOuterUPackage()->GetName() != TEXT("/Script/Engine") &&
        Owner != UObject::StaticClass(); Owner = Owner->GetSuperClass())
    {
        if (bManaged && !IsManagedClass(Owner)) break;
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

static void AppendManagedClasses(FValues& Classes)
{
    // Keep the catalog inside the scan so recovery does not need a game DLL,
    // an editor process or a second pass over the project's C# declarations.
    TArray<UClass*> Managed;
    for (TObjectIterator<UClass> It; It; ++It)
        if (IsManagedClass(*It)) Managed.Add(*It);
    Managed.Sort([](const UClass& A, const UClass& B) { return A.GetName() < B.GetName(); });
    for (UClass* Class : Managed)
    {
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("path"), Class->GetPathName());
        Row->SetBoolField(TEXT("managed"), true);
        Row->SetStringField(TEXT("kind"), Class->IsChildOf<UActorComponent>() ? TEXT("component") :
            Class->IsChildOf<AActor>() ? TEXT("actor") : TEXT("object"));
        FValues Members;
        ReadMembers(Class, Members, true);
        Row->SetArrayField(TEXT("members"), Members);
        Classes.Add(MakeShared<FJsonValueObject>(Row));
    }
}

struct FEntry
{
    TSet<FName> Packages;
    TSharedPtr<FJsonValue> Description;
};

// UE moved UUserDefinedStruct into CoreUObject. The interactive editor can
// retain the original on-disk class path until an old asset is resaved.
// Match both names without loading or modifying every asset in the project.
static const FTopLevelAssetPath LegacyStructPath(TEXT("/Script/Engine"), TEXT("UserDefinedStruct"));

static bool IsScannedAsset(const FAssetData& Data)
{
    return Data.IsInstanceOf(UBlueprint::StaticClass()) || Data.IsInstanceOf(UUserDefinedEnum::StaticClass()) ||
           Data.AssetClassPath == LegacyStructPath || Data.IsInstanceOf(UUserDefinedStruct::StaticClass());
}

// A value definition is emitted once, even when several classes and containers reference it.
static TSharedPtr<FJsonValue> DescribeValue(UObject* Asset, TSet<FName>& Dependencies)
{
    auto Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("path"), Asset->GetPathName());
    FValues Items;
    if (const auto* Enum = Cast<UUserDefinedEnum>(Asset))
    {
        Row->SetStringField(TEXT("kind"), TEXT("enum"));
        // Skip the synthetic MAX. Authored names are independent of the editor's display culture.
        for (int32 I = 0; I < Enum->NumEnums() - 1; ++I)
        {
            auto Item = MakeShared<FJsonObject>();
            Item->SetStringField(TEXT("name"), Enum->GetAuthoredNameStringByIndex(I));
            Item->SetNumberField(TEXT("value"), Enum->GetValueByIndex(I));
            Items.Add(MakeShared<FJsonValueObject>(Item));
        }
        Row->SetArrayField(TEXT("values"), Items);
    }
    else if (auto* Struct = Cast<UUserDefinedStruct>(Asset))
    {
        Row->SetStringField(TEXT("kind"), TEXT("struct"));
        TArray<const FProperty*> Fields;
        for (TFieldIterator<FProperty> It(Struct); It; ++It) Fields.Add(*It);
        // Match the native packet layout in OrbitStructBuffer, including the GUID suffixes.
        Fields.Sort([](const FProperty& A, const FProperty& B) { return A.GetName().ToUpper() < B.GetName().ToUpper(); });
        for (const FProperty* Field : Fields)
            Items.Add(MakeShared<FJsonValueObject>(Describe(Struct->GetAuthoredNameForField(Field), InspectType(*Field, true))));
        Row->SetArrayField(TEXT("fields"), Items);
    }
    else return nullptr;
    Row->SetStringField(TEXT("layout"), ValueLayout(Asset, &Dependencies));
    return MakeShared<FJsonValueObject>(Row);
}

static TMap<FName, FEntry> Cache;
static TSet<FName> Dirty;
static bool bRefresh = false;
static double Deadline = 0;
static FTSTicker::FDelegateHandle TickHandle;
static FDelegateHandle SavedHandle, DeletedHandle, RenamedHandle, UpdatedHandle;
static TUniquePtr<FMonitoredProcess> Generator;
static FString RequestFile;

static bool Export(IAssetRegistry& Registry, const FString& File, const TSet<FName>& Changed)
{
    FARFilter Filter;
    Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
    Filter.ClassPaths.Add(UUserDefinedEnum::StaticClass()->GetClassPathName());
    Filter.ClassPaths.Add(UUserDefinedStruct::StaticClass()->GetClassPathName());
    Filter.ClassPaths.AddUnique(LegacyStructPath);
    Filter.PackagePaths.Add(TEXT("/Game"));
    Filter.bRecursiveClasses = Filter.bRecursivePaths = Filter.bIncludeOnlyOnDiskAssets = true;
    TArray<FAssetData> Assets;
    if (!Registry.GetAssets(Filter, Assets))
        return false;
    // Enumerate registry metadata to catch moves and deletions. Only reload the
    // changed assets and those that inherit members from a changed Blueprint.
    TMap<FName, FEntry> Next;
    FValues Classes;
    int32 Inspected = 0;
    for (const FAssetData& Asset : Assets)
    {
        auto& Entry = Next.Add(Asset.PackageName);
        const auto* Old = Cache.Find(Asset.PackageName);
        bool bReuse = Old != nullptr;
        if (Old)
            for (FName Package : Old->Packages)
                if (Changed.Contains(Package))
                {
                    bReuse = false;
                    break;
                }
        if (bReuse)
            Entry = *Old;
        else
        {
            ++Inspected;
            Entry.Packages.Add(Asset.PackageName);
            UObject* Loaded = Asset.GetAsset();
            if (Loaded && !Loaded->IsA<UBlueprint>())
            {
                Entry.Description = DescribeValue(Loaded, Entry.Packages);
                if (Entry.Description) Classes.Add(Entry.Description);
                continue;
            }
            UBlueprint* Blueprint = Cast<UBlueprint>(Loaded);
            if (Blueprint && (Blueprint->IsEditorOnly() ||
                (Blueprint->BlueprintType != BPTYPE_Normal && Blueprint->BlueprintType != BPTYPE_Const)))
                continue;
            if (!Blueprint || !Blueprint->GeneratedClass || Blueprint->Status == BS_Error)
            {
                UE_LOG(LogTemp, Error, TEXT("UnrealNet cannot inspect %s. Fix asset errors before regenerating."), *Asset.GetObjectPathString());
                return false;
            }
            UClass* Class = Blueprint->GeneratedClass.Get();
            // A scan may load an already compiled asset without invoking the compiler extension.
            const FString BindingError = UUnrealNetComponentCompiler::CheckBindings(Blueprint);
            if (!BindingError.IsEmpty())
            {
                UE_LOG(LogTemp, Error, TEXT("%s"), *BindingError);
                return false;
            }
            for (UClass* Parent = Class->GetSuperClass(); Parent; Parent = Parent->GetSuperClass())
                Entry.Packages.Add(Parent->GetOutermost()->GetFName());
            FValues Members;
            ReadMembers(Class, Members);
            auto Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("path"), Class->GetPathName());
            if (!Class->IsChildOf<UActorComponent>())
                Row->SetStringField(TEXT("kind"), Class->IsChildOf<AActor>() ? TEXT("actor") : TEXT("object"));
            Row->SetArrayField(TEXT("members"), Members);
            Entry.Description = MakeShared<FJsonValueObject>(Row);
        }
        if (Entry.Description)
            Classes.Add(Entry.Description);
    }
    AppendManagedClasses(Classes);
    FString Text;
    auto Writer = TJsonWriterFactory<>::Create(&Text);
    if (!FJsonSerializer::Serialize(Classes, Writer) ||
        !FFileHelper::SaveStringToFile(Text, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        return false;
    UE_LOG(LogTemp, Display, TEXT("UnrealNet Blueprint sync inspected %d of %d assets."), Inspected, Assets.Num());
    Cache = MoveTemp(Next);
    return true;
}

static void Scan()
{
    FString Request;
    FGuid Id;
    if (!FParse::Value(FCommandLine::Get(), TEXT("OrbitScan="), Request) ||
        !FGuid::ParseExact(Request, EGuidFormats::Digits, Id)) return;
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    Registry.SearchAllAssets(true);
    Cache.Reset();
    const FString File = FPaths::ProjectIntermediateDir() / TEXT("UnrealNet") / (TEXT("Scan-") + Request + TEXT(".json"));
    if (!Export(Registry, File, {}))
        UE_LOG(LogTemp, Error, TEXT("Cannot export Blueprint metadata to %s"), *File);
}

static void Queue(FName Package)
{
    // A tracked snapshot still opts in when the local generated source is missing.
    if (!IsInGameThread() || !Package.ToString().StartsWith(TEXT("/Game/")) ||
        (!bRefresh && !Generator && !FPaths::FileExists(FPaths::ProjectDir() / TEXT("Managed/UnrealNetBlueprints.g.cs")) &&
         !FPaths::FileExists(FPaths::ProjectDir() / TEXT("Managed/UnrealNetBlueprints.snapshot.zip"))))
        return;
    Dirty.Add(Package);
    Deadline = FPlatformTime::Seconds() + 0.45;
}

static void Changed(const FAssetData& Data)
{
    if (IsInGameThread() && IsScannedAsset(Data))
        Queue(Data.PackageName);
}

void Refresh()
{
    bRefresh = true;
    Deadline = 0;
}

static void ClearRequest()
{
    Generator.Reset();
    if (!RequestFile.IsEmpty())
        IFileManager::Get().Delete(*RequestFile);
    RequestFile.Reset();
}

static bool PollGenerator()
{
    if (!Generator) return false;
    if (Generator->Update()) return true;
    if (Generator->GetReturnCode() != 0)
        UE_LOG(LogTemp, Error, TEXT("Blueprint proxy generation failed: %s"), *Generator->GetFullOutputWithoutDelegate());
    ClearRequest();
    return false;
}

static bool Tick(float)
{
    if (PollGenerator()) return true;
    if ((!bRefresh && Dirty.IsEmpty()) || FPlatformTime::Seconds() < Deadline ||
        FUnrealNetActions::IsBusy() || !GEditor || GEditor->PlayWorld || GEditor->IsPlaySessionInProgress() ||
        IsGarbageCollecting() || UE::IsSavingPackage())
        return true;
    IAssetRegistry& Registry = FModuleManager::GetModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    if (Registry.IsLoadingAssets())
        return true;
    if (bRefresh)
        Cache.Reset();
    bRefresh = false;
    const auto Batch = MoveTemp(Dirty);
    Dirty.Reset();
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    const FString Work = Root / TEXT("Intermediate/UnrealNet");
    FString Tool;
    if (!FFileHelper::LoadFileToString(Tool, *(Work / TEXT("EditorGenerator.txt"))))
        Tool = Work / TEXT("Build/bin/Orbit.Generator/release/Orbit.Generator.dll");
    FPaths::NormalizeFilename(Tool);
    RequestFile = Work / (TEXT("Scan-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".json"));
    if (Tool.Contains(TEXT("\"")) || !FPaths::IsUnderDirectory(Tool, Work / TEXT("Build")) ||
        FPaths::GetCleanFilename(Tool) != TEXT("Orbit.Generator.dll") ||
        !FPaths::FileExists(Tool) || !Export(Registry, RequestFile, Batch))
    {
        Cache.Reset();
        ClearRequest();
        UE_LOG(LogTemp, Error, TEXT("Cannot sync Blueprint proxies. Check assets and run prepare if the generator is missing."));
        return true;
    }
    // Same publisher as the CLI. It also refreshes an existing scan snapshot.
    const FString Args = FString::Printf(TEXT("\"%s\" \"%s\" --blueprints \"%s\""), *Tool, *(Root / TEXT(".")), *RequestFile);
    Generator = MakeUnique<FMonitoredProcess>(TEXT("dotnet"), Args, Root, true);
    if (!Generator->Launch())
    {
        ClearRequest();
        UE_LOG(LogTemp, Error, TEXT("Cannot start dotnet to generate Blueprint proxies."));
    }
    return true;
}

void Initialize()
{
    if (IsRunningCommandlet() || (FApp::IsUnattended() &&
        !FParse::Param(FCommandLine::Get(), TEXT("OrbitWatchTest"))))
        return;
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    SavedHandle = UPackage::PackageSavedWithContextEvent.AddLambda(
        [](const FString&, UPackage* Package, FObjectPostSaveContext Context)
        {
            if (IsInGameThread() && Package && !Context.IsCooking() && !Context.IsProceduralSave())
            {
                const UObject* Asset = FindObject<UObject>(Package, *FPackageName::GetShortName(Package));
                if (Asset && (Asset->IsA<UBlueprint>() || Asset->IsA<UUserDefinedStruct>() || Asset->IsA<UUserDefinedEnum>()))
                    Queue(Package->GetFName());
            }
        });
    DeletedHandle = Registry.OnAssetRemoved().AddStatic(&Changed);
    UpdatedHandle = Registry.OnAssetUpdatedOnDisk().AddStatic(&Changed);
    RenamedHandle = Registry.OnAssetRenamed().AddLambda([](const FAssetData& Asset, const FString& Old)
    {
        if (IsInGameThread() && IsScannedAsset(Asset))
        {
            Queue(FName(*FPackageName::ObjectPathToPackageName(Old)));
            Queue(Asset.PackageName);
        }
    });
    TickHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("UnrealNet.SyncBlueprints"), 0.15f, &Tick);
}

void Shutdown()
{
    if (TickHandle.IsValid())
        FTSTicker::RemoveTicker(TickHandle);
    UPackage::PackageSavedWithContextEvent.Remove(SavedHandle);
    if (auto* Module = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
    {
        Module->Get().OnAssetRemoved().Remove(DeletedHandle);
        Module->Get().OnAssetUpdatedOnDisk().Remove(UpdatedHandle);
        Module->Get().OnAssetRenamed().Remove(RenamedHandle);
    }
    // A normal editor shutdown should let the paired file replacement finish.
    const double End = FPlatformTime::Seconds() + 5.0;
    while (PollGenerator() && FPlatformTime::Seconds() < End)
        FPlatformProcess::Sleep(0.01f);
    if (Generator)
    {
        UE_LOG(LogTemp, Warning, TEXT("Blueprint sync timed out during shutdown. Run blueprints before the next build."));
        Generator->Cancel(true);
    }
    ClearRequest();
    Cache.Reset();
    Dirty.Reset();
    bRefresh = false;
}

static FAutoConsoleCommand ScanCommand(TEXT("UnrealNet.ScanBlueprints"), TEXT("Export project Blueprint signatures for unreal-net blueprints."),
    FConsoleCommandDelegate::CreateStatic(&Scan));
}
