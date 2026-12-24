#pragma once

#include "CoreMinimal.h"

class UBlueprint;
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
    bool Save(UObject* Asset, const FUnrealNetClassSpec* Spec, FString& Error);
    void Commit();

  private:
    bool Snapshot(const FString& Path, FString& Error);
    TMap<FString, TArray<uint8>> Originals;
    TArray<FString> NewFiles;
    TArray<TWeakObjectPtr<UPackage>> CleanPackages;
    TArray<TWeakObjectPtr<UPackage>> NewPackages;
    TArray<TFunction<void(bool)>> Completion;
    TArray<TWeakObjectPtr<UObject>> NewAssets;
};
