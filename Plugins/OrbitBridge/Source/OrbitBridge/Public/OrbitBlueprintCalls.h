#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "OrbitBlueprintCalls.generated.h"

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
    FVector Vector = FVector::ZeroVector;

    bool Put(struct FOrbitCallFrame& Frame, int32 Index) const;
    bool Get(const struct FOrbitCallFrame& Frame, int32 Index, FName Type);
};

USTRUCT(BlueprintType)
struct ORBITBRIDGE_API FOrbitBlueprintPacket
{
    GENERATED_BODY()

    UPROPERTY()
    TArray<FOrbitBlueprintValue> Values;

    const FOrbitBlueprintValue* Find(int32 Index, FName Kind) const;
};

UCLASS()
class ORBITBRIDGE_API UOrbitBlueprintCalls : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

  public:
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
};
