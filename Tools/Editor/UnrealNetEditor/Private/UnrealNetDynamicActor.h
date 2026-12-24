#pragma once

#include "CoreMinimal.h"

class UBlueprint;
class UUserDefinedEnum;
class UUserDefinedStruct;
struct FUnrealNetClassSpec;

namespace UnrealNetAssets
{
FString ParentPath(const FUnrealNetClassSpec& Spec);
FString ChildPath(const FUnrealNetClassSpec& Spec);
FString DescriptionPath(const FUnrealNetClassSpec& Spec);
bool Exists(const FString& Package);
UBlueprint* OpenParent(const FUnrealNetClassSpec& Saved, FString& Error);
}

// A failed compile or DLL promotion must not leave a newer parent asset on disk.
class FUnrealNetAssetWrites
{
  public:
    ~FUnrealNetAssetWrites();
    UPackage* NewPackage(const FString& Name);
    void OnFinish(TFunction<void(bool)> Callback) { Completion.Add(MoveTemp(Callback)); }
    UBlueprint* Create(const FString& Package, UClass* Parent, FString& Error);
    bool Prepare(UBlueprint* Blueprint, const FUnrealNetClassSpec& Spec, FString& Error);
    bool PrepareEnum(UUserDefinedEnum* Enum, TFunction<void()> Restore, FString& Error);
    bool CanMigrate(UUserDefinedEnum* Enum) const { return Enums.Contains(Enum); }
    bool PrepareStruct(UUserDefinedStruct* Struct, FString& Error);
    bool CanMigrate(const UUserDefinedStruct* Struct) const;
    bool RebuildStruct(UUserDefinedStruct* Struct, FString& Error);
    bool HasMigrations() const { return !Structures.IsEmpty() || !Enums.IsEmpty(); }
    void OnRestoreStruct(TFunction<UUserDefinedStruct*()> Restore) { RestoreStructures.Add(MoveTemp(Restore)); }
    void RollbackTypes();
    bool SaveStructs(FString& Error);
    bool Save(UObject* Asset, const FUnrealNetClassSpec* Spec, FString& Error);
    void Commit();

  private:
    bool PrepareType(UObject* Asset, FString& Error);
    bool Snapshot(const FString& Path, FString& Error);
    TMap<FString, TArray<uint8>> Originals;
    TSet<FString> Written;
    TArray<TWeakObjectPtr<UPackage>> CleanPackages;
    TArray<TWeakObjectPtr<UPackage>> NewPackages;
    TMap<UUserDefinedEnum*, TFunction<void()>> Enums;
    TArray<TWeakObjectPtr<UUserDefinedStruct>> Structures;
    TArray<TFunction<UUserDefinedStruct*()>> RestoreStructures;
    TArray<TFunction<void(bool)>> Completion;
    TArray<TWeakObjectPtr<UObject>> NewAssets;
};
