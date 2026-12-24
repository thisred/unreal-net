#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "OrbitBlueprintCalls.generated.h"

struct FOrbitCallFrame;

USTRUCT()
struct ORBITBRIDGE_API FOrbitBlueprintEnum
{
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UEnum> Type;

    // A UUserDefinedEnum is renumbered on load. The managed byte values may be sparse.
    UPROPERTY()
    TArray<uint8> Values;

    bool Put(FOrbitCallFrame& Frame, int32 Index, uint8 Ordinal) const;
    bool Get(const FOrbitCallFrame& Frame, int32 Index, uint8& Ordinal) const;
};

USTRUCT()
struct ORBITBRIDGE_API FOrbitBlueprintParameter
{
    GENERATED_BODY()

    UPROPERTY()
    FName Name;

    UPROPERTY()
    FName Type;

    UPROPERTY()
    FName Direction;

    UPROPERTY()
    FOrbitBlueprintEnum Enum;

    UPROPERTY()
    TObjectPtr<UScriptStruct> Structure;

    // Concrete pin type (or collection element type). A display name cannot
    // distinguish a temporary generated class from the persisted replacement.
    UPROPERTY()
    TObjectPtr<UClass> ReferenceClass;
};

USTRUCT(BlueprintType)
struct ORBITBRIDGE_API FOrbitBlueprintValue
{
    GENERATED_BODY()

    UPROPERTY()
    FName Kind;

    UPROPERTY()
    int32 Integer = 0;

    UPROPERTY()
    float Number = 0;

    UPROPERTY()
    bool Boolean = false;

    UPROPERTY()
    FString String;

    UPROPERTY()
    FName NameValue;

    UPROPERTY()
    FText TextValue;

    UPROPERTY()
    FVector Vector = FVector::ZeroVector;

    UPROPERTY()
    TObjectPtr<AActor> Actor;

    UPROPERTY()
    TObjectPtr<UObject> Object;

    UPROPERTY()
    TObjectPtr<UClass> ReferenceClass;

    UPROPERTY()
    TArray<int32> Array;

    UPROPERTY()
    TMap<int32, int32> Map;

    UPROPERTY()
    TSet<int32> Set;

    UPROPERTY()
    uint8 Byte = 0;

    UPROPERTY()
    TObjectPtr<UScriptStruct> Structure;

    UPROPERTY()
    TArray<uint8> Payload;

    bool Put(FOrbitCallFrame& Frame, int32 Index, const FOrbitBlueprintParameter& Param) const;
    bool Get(const FOrbitCallFrame& Frame, int32 Index, FName Type, const FOrbitBlueprintEnum& Enum,
             UScriptStruct* Expected);
};

USTRUCT(BlueprintType)
struct ORBITBRIDGE_API FOrbitBlueprintPacket
{
    GENERATED_BODY()

    // K2 reads by signature index (16 for the return). Values stores only populated outputs in index order.
    UPROPERTY()
    uint32 OutputMask = 0;

    UPROPERTY()
    TArray<FOrbitBlueprintValue> Values;

    const FOrbitBlueprintValue* Find(int32 Index, FName Kind) const;
};

UCLASS()
class ORBITBRIDGE_API UOrbitBlueprintCalls : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

  public:
    UFUNCTION(BlueprintPure, CustomThunk, Category = "C#",
              meta = (BlueprintInternalUseOnly = "true", CustomStructureParam = "Value"))
    static FOrbitBlueprintValue PackStruct(const int32& Value);
    DECLARE_FUNCTION(execPackStruct);

    UFUNCTION(BlueprintPure, CustomThunk, Category = "C#",
              meta = (BlueprintInternalUseOnly = "true", CustomStructureParam = "Value"))
    static void ReadStruct(const FOrbitBlueprintPacket& Packet, int32 Index, int32& Value);
    DECLARE_FUNCTION(execReadStruct);

    UFUNCTION(BlueprintCallable, CustomThunk, Category = "C#",
              meta = (BlueprintInternalUseOnly = "true", CustomStructureParam = "Target"))
    static void AssignStruct(UPARAM(ref) int32& Target, const FOrbitBlueprintPacket& Packet, int32 Index);
    DECLARE_FUNCTION(execAssignStruct);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FOrbitBlueprintValue PackInt(int32 Value);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static int32 ReadInt(const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static void AssignInt(UPARAM(ref) int32& Target, const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FOrbitBlueprintValue PackFloat(float Value);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static float ReadFloat(const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static void AssignFloat(UPARAM(ref) float& Target, const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FOrbitBlueprintValue PackBool(bool Value);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static bool ReadBool(const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static void AssignBool(UPARAM(ref) bool& Target, const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FOrbitBlueprintValue PackString(const FString& Value);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FString ReadString(const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static void AssignString(UPARAM(ref) FString& Target, const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FOrbitBlueprintValue PackVector(const FVector& Value);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FVector ReadVector(const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static void AssignVector(UPARAM(ref) FVector& Target, const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FOrbitBlueprintValue PackActor(AActor* Value);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static AActor* ReadActor(const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static void AssignActor(UPARAM(ref) AActor*& Target, const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FOrbitBlueprintValue PackObject(UObject* Value);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static UObject* ReadObject(const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static void AssignObject(UPARAM(ref) UObject*& Target, const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FOrbitBlueprintValue PackArray(const TArray<int32>& Value);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static TArray<int32> ReadArray(const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static void AssignArray(UPARAM(ref) TArray<int32>& Target, const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FOrbitBlueprintValue PackMap(const TMap<int32, int32>& Value);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static TMap<int32, int32> ReadMap(const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static void AssignMap(UPARAM(ref) TMap<int32, int32>& Target, const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FOrbitBlueprintValue PackSet(const TSet<int32>& Value);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static TSet<int32> ReadSet(const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static void AssignSet(UPARAM(ref) TSet<int32>& Target, const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static FOrbitBlueprintValue PackEnum(uint8 Value);

    UFUNCTION(BlueprintPure, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static uint8 ReadEnum(const FOrbitBlueprintPacket& Packet, int32 Index);

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    static void AssignEnum(UPARAM(ref) uint8& Target, const FOrbitBlueprintPacket& Packet, int32 Index);
};
