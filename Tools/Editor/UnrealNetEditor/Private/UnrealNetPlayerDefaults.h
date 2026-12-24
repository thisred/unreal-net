#pragma once

#include "CoreMinimal.h"

class AActor;
class FJsonObject;
struct FUnrealNetClassSpec;
struct FUnrealNetComponentSpec;

namespace UnrealNetDefaults
{
// Omitted settings inherit from UE. Explicit false and zero are meaningful.
struct FCharacterSettings
{
    TOptional<float> CapsuleRadius, CapsuleHalfHeight, BaseEyeHeight;
    TOptional<bool> UseControllerRotationYaw, UseControllerRotationPitch, UseControllerRotationRoll;
    TOptional<float> MaxWalkSpeed, MaxAcceleration, BrakingDecelerationWalking, MaxStepHeight;
    TOptional<bool> CanJump, CanCrouch, OrientRotationToMovement;
};

struct FCameraSettings
{
    TOptional<FVector> Location;
    TOptional<bool> UsePawnControlRotation;
    TOptional<float> FieldOfView;
    // Preserve the override switch together with the actual post-process value.
    TOptional<TPair<bool, uint8>> ExposureMethod;
    TOptional<TPair<bool, bool>> PhysicalExposure;
    TOptional<TPair<bool, float>> ExposureBias, MotionBlurAmount, BloomIntensity;

    bool operator==(const FCameraSettings&) const = default;
};

bool ReadCharacter(const FJsonObject& Item, FUnrealNetClassSpec& Spec);
bool ReadCamera(const FJsonObject& Item, FUnrealNetComponentSpec& Component);
bool InheritsCharacter(const FUnrealNetClassSpec& Spec, const FUnrealNetClassSpec& Parent);

struct FPlayerOverrides
{
    TOptional<FCharacterSettings> Character;
    TMap<FName, FCameraSettings> Cameras;

    bool Capture(AActor& Actor, const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next,
                 bool bDeclaringCDO, FString& Error);
    bool Apply(AActor& Actor, const FUnrealNetClassSpec& Next, bool bDeclaringCDO, FString& Error) const;
};
} // namespace UnrealNetDefaults
