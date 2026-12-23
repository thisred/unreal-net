#include "UnrealNetReflection.h"

#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "OrbitBridge.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetDynamicActor.h"
#include "UnrealNetDynamicClass.h"

namespace
{
using FLayoutMap = TMap<FString, FUnrealNetClassSpec>;
FLayoutMap NativeLayouts;
FLayoutMap ActiveLayouts;
TMap<FString, TUniquePtr<FUnrealNetDynamicClass>> DynamicClasses;

FString ManagedRoot()
{
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Binaries/UnrealNet/Win64/Managed"));
}

bool ReadLayouts(const FString& Path, FLayoutMap& Layouts, FString& Error)
{
    FString Source;
    TSharedPtr<FJsonObject> Data;
    if (!FFileHelper::LoadFileToString(Source, *Path) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Data) || !Data.IsValid())
    {
        Error = TEXT("Cannot load C# type descriptions. Run prepare again.");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* Actors = nullptr;
    if (!Data->TryGetArrayField(TEXT("actors"), Actors))
    {
        Error = TEXT("Invalid C# type manifest.");
        return false;
    }

    TSet<FName> Names;
    for (const auto& Entry : *Actors)
    {
        const TSharedPtr<FJsonObject>& Item = Entry->AsObject();
        FUnrealNetClassSpec Spec;
        FString Hash;
        const TArray<TSharedPtr<FJsonValue>>* Fields = nullptr;
        if (!Item.IsValid() || !Item->TryGetStringField(TEXT("nativeName"), Spec.NativeName) ||
            !Item->TryGetStringField(TEXT("managedName"), Spec.ManagedName) ||
            !Item->TryGetStringField(TEXT("schema"), Hash) || Hash.Len() != 16 ||
            !Item->TryGetArrayField(TEXT("fields"), Fields) || Spec.NativeName.Len() < 2 ||
            Spec.NativeName.Len() >= NAME_SIZE - 64 || Spec.NativeName[0] != 'A' ||
            Names.Contains(FName(*Spec.NativeName)) || Layouts.Contains(Spec.ManagedName))
        {
            Error = TEXT("Invalid or duplicate C# Actor description.");
            return false;
        }
        Names.Add(FName(*Spec.NativeName));
        Spec.Schema = FCString::Strtoui64(*Hash, nullptr, 16);
        TSet<FName> FieldNames;
        for (const auto& Value : *Fields)
        {
            const TSharedPtr<FJsonObject>& Field = Value->AsObject();
            FUnrealNetFieldSpec Member;
            FString Name;
            if (!Field.IsValid() || !Field->TryGetStringField(TEXT("name"), Name) || Name.Len() >= NAME_SIZE ||
                !Field->TryGetStringField(TEXT("kind"), Member.Kind) ||
                !Field->TryGetStringField(TEXT("defaultValue"), Member.DefaultValue) ||
                !Field->TryGetBoolField(TEXT("live"), Member.bLive) ||
                (Member.Kind != TEXT("int32") && Member.Kind != TEXT("bool") && Member.Kind != TEXT("float")))
            {
                Error = TEXT("Unsupported field on ") + Spec.ManagedName;
                return false;
            }
            Member.Name = FName(*Name);
            if (Member.Name.IsNone() || FieldNames.Contains(Member.Name) ||
                AUnrealNetDynamicActor::StaticClass()->FindPropertyByName(Member.Name) ||
                AUnrealNetDynamicActor::StaticClass()->FindFunctionByName(Member.Name))
            {
                Error = FString::Printf(TEXT("Conflicting field %s.%s"), *Spec.ManagedName, *Name);
                return false;
            }
            FieldNames.Add(Member.Name);
            Spec.Fields.Add(MoveTemp(Member));
        }
        const FString Key = Spec.ManagedName;
        Layouts.Add(Key, MoveTemp(Spec));
    }
    return true;
}

bool ValidateChanges(const FLayoutMap& Proposed, FString& Error)
{
    for (const auto& Pair : ActiveLayouts)
    {
        if (!Proposed.Contains(Pair.Key))
        {
            Error = TEXT("Removing or renaming an Actor requires prepare: ") + Pair.Key;
            return false;
        }
    }
    for (const auto& Pair : Proposed)
    {
        const FUnrealNetClassSpec* Native = NativeLayouts.Find(Pair.Key);
        if (!Native)
        {
            if (FindFirstObject<UClass>(FStringView(Pair.Value.NativeName).RightChop(1), EFindFirstObjectOptions::NativeFirst))
            {
                Error = TEXT("A UE class already uses the name ") + Pair.Value.NativeName;
                return false;
            }
            continue;
        }
        if (Native->Schema == Pair.Value.Schema || !GEditor)
            continue;
        // A map may contain instances of the old cooked class. Never silently reinterpret those instances.
        const FString Path = TEXT("/Script/OrbitBridge.") + Native->NativeName.RightChop(1);
        UClass* Old = FindObject<UClass>(nullptr, *Path);
        UWorld* World = GEditor->GetEditorWorldContext().World();
        if (Old && World && TActorIterator<AActor>(World, Old))
        {
            Error = TEXT("This level uses the native class. Run prepare to migrate: ") + Pair.Key;
            return false;
        }
    }
    return true;
}

bool ApplyLayouts(const FLayoutMap& Proposed, TSet<FString>& Created, FString& Error)
{
    for (const auto& Pair : Proposed)
    {
        const FUnrealNetClassSpec* Previous = ActiveLayouts.Find(Pair.Key);
        if (Previous && Previous->Schema == Pair.Value.Schema)
            continue;
        auto& Dynamic = DynamicClasses.FindOrAdd(Pair.Key);
        if (!Dynamic)
        {
            Created.Add(Pair.Key);
            Dynamic = MakeUnique<FUnrealNetDynamicClass>();
        }
        if (!Dynamic->Update(Pair.Value, Error))
            return false;
    }
    return true;
}

void CommitLayouts(FLayoutMap&& Proposed)
{
    for (auto& Pair : DynamicClasses)
        Pair.Value->Commit();
    ActiveLayouts = MoveTemp(Proposed);
}

void RestoreLayouts(const TSet<FString>& Created)
{
    for (auto It = DynamicClasses.CreateIterator(); It; ++It)
    {
        if (Created.Contains(It.Key()))
        {
            It.RemoveCurrent();
        }
        else
        {
            FString Error;
            if (!It.Value()->Rollback(Error))
            {
                UE_LOG(LogTemp, Error, TEXT("C# layout recovery failed: %s"), *Error);
            }
        }
    }
}
} // namespace

void FUnrealNetReflection::Initialize()
{
    FOrbitBridge::EditorActorResolver().BindStatic(&FUnrealNetReflection::Find);
    if (!FPaths::FileExists(ManagedRoot() / TEXT("NativeTypes.json")))
        return;
    FString Error;
    if (!ReadLayouts(ManagedRoot() / TEXT("NativeTypes.json"), NativeLayouts, Error))
    {
        UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
        return;
    }
    ActiveLayouts = NativeLayouts;
    FLayoutMap Saved;
    TSet<FString> Created;
    if (ReadLayouts(ManagedRoot() / TEXT("EditorTypes.json"), Saved, Error) &&
        ValidateChanges(Saved, Error) && ApplyLayouts(Saved, Created, Error))
    {
        CommitLayouts(MoveTemp(Saved));
        return;
    }
    DynamicClasses.Empty();
    UE_LOG(LogTemp, Error, TEXT("C# editor layout initialization failed: %s"), *Error);
}

void FUnrealNetReflection::Shutdown()
{
    FOrbitBridge::EditorActorResolver().Unbind();
    DynamicClasses.Empty();
    ActiveLayouts.Empty();
    NativeLayouts.Empty();
}

UClass* FUnrealNetReflection::Find(const FString& ManagedName)
{
    const auto* Dynamic = DynamicClasses.Find(ManagedName);
    return Dynamic ? (*Dynamic)->GetClass() : nullptr;
}

bool FUnrealNetReflection::Publish(const FString& Candidate, FString& Error)
{
    check(IsInGameThread());
    const FString Root = ManagedRoot();
    const FString Stage = Root / TEXT("Stage") / Candidate;
    const FString Types = TEXT("EditorTypes.json");
    const FString DLL = TEXT("Orbit.Game.dll");
    FLayoutMap Proposed;
    if (!ReadLayouts(Stage / Types, Proposed, Error) || !ValidateChanges(Proposed, Error))
        return false;
    auto& Files = IFileManager::Get();
    if (!Files.FileExists(*(Stage / DLL)) || Files.Copy(*(Stage / TEXT("Previous.json")), *(Root / Types)) != COPY_OK)
    {
        Error = TEXT("Incomplete C# candidate. Run prepare again.");
        return false;
    }
    TSet<FString> Created;
    if (!ApplyLayouts(Proposed, Created, Error))
    {
        RestoreLayouts(Created);
        return false;
    }
    if (!Files.Move(*(Root / Types), *(Stage / Types), true) ||
        !Files.Move(*(Root / DLL), *(Stage / DLL), true))
    {
        Files.Move(*(Root / Types), *(Stage / TEXT("Previous.json")), true);
        RestoreLayouts(Created);
        Error = TEXT("Could not activate the C# module. Check write access.");
        return false;
    }
    CommitLayouts(MoveTemp(Proposed));
    Files.Delete(*(Stage / TEXT("Previous.json")));
    Files.DeleteDirectory(*Stage, false, false);
    return true;
}

bool FUnrealNetReflection::Preview(const FString& ActorName, FString& Error)
{
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!World || GEditor->IsPlaySessionInProgress())
    {
        Error = TEXT("Stop PIE and open an editor level first.");
        return false;
    }
    if (World->IsPartitionedWorld())
    {
        Error = TEXT("Transient C# previews need a non-partitioned level for PIE.");
        return false;
    }
    for (const auto& Pair : ActiveLayouts)
    {
        if (Pair.Value.NativeName != ActorName)
            continue;
        UClass* Class = Find(Pair.Key);
        if (!Class)
            break;
        FActorSpawnParameters Params;
        Params.ObjectFlags = RF_Transient | RF_NonPIEDuplicateTransient | RF_Transactional;
        Params.bCreateActorPackage = false;
        AActor* Actor = World->SpawnActor<AActor>(Class, FVector::ZeroVector, FRotator::ZeroRotator, Params);
        if (!Actor)
            break;
        Actor->SetActorLabel(ActorName + TEXT(" (C# Preview)"));
        GEditor->SelectNone(false, true);
        GEditor->SelectActor(Actor, true, true);
        return true;
    }
    Error = TEXT("Enter the full C# class name of a dynamic Actor, e.g. AMyPickup.");
    return false;
}
