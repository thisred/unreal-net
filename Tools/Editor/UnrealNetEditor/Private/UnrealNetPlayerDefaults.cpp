#include "UnrealNetPlayerDefaults.h"

#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/Scene.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "UObject/UnrealType.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetDefaultComponents.h"

namespace UnrealNetDefaults
{
namespace
{
struct FSettingsReader
{
    const FJsonObject& Data;
    int32 Count = 0;

    TOptional<float> Float(const TCHAR* Key, float Min = -MAX_flt, float Max = MAX_flt)
    {
        float Value;
        if (!Data.HasTypedField<EJson::Number>(Key) || !Data.TryGetNumberField(Key, Value) ||
            !FMath::IsFinite(Value) || Value < Min || Value > Max)
            return {};
        ++Count;
        return Value;
    }

    TOptional<bool> Bool(const TCHAR* Key)
    {
        bool Value;
        if (!Data.HasTypedField<EJson::Boolean>(Key) || !Data.TryGetBoolField(Key, Value))
            return {};
        ++Count;
        return Value;
    }

    // Reject empty objects, unknown keys and malformed values instead of interpreting them as inheritance.
    bool Valid() const { return Count > 0 && Count == Data.Values.Num(); }
};

template <typename F>
void VisitSettings(const FCharacterSettings&, F Visit)
{
    Visit(&FCharacterSettings::CapsuleRadius);
    Visit(&FCharacterSettings::CapsuleHalfHeight);
    Visit(&FCharacterSettings::BaseEyeHeight);
    Visit(&FCharacterSettings::UseControllerRotationYaw);
    Visit(&FCharacterSettings::UseControllerRotationPitch);
    Visit(&FCharacterSettings::UseControllerRotationRoll);
    Visit(&FCharacterSettings::MaxWalkSpeed);
    Visit(&FCharacterSettings::MaxAcceleration);
    Visit(&FCharacterSettings::BrakingDecelerationWalking);
    Visit(&FCharacterSettings::MaxStepHeight);
    Visit(&FCharacterSettings::CanJump);
    Visit(&FCharacterSettings::CanCrouch);
    Visit(&FCharacterSettings::OrientRotationToMovement);
}

template <typename F>
void VisitSettings(const FCameraSettings&, F Visit)
{
    Visit(&FCameraSettings::Location);
    Visit(&FCameraSettings::UsePawnControlRotation);
    Visit(&FCameraSettings::FieldOfView);
    Visit(&FCameraSettings::ExposureMethod);
    Visit(&FCameraSettings::PhysicalExposure);
    Visit(&FCameraSettings::ExposureBias);
    Visit(&FCameraSettings::MotionBlurAmount);
    Visit(&FCameraSettings::BloomIntensity);
}

template <typename T>
void Merge(T& Base, const T& Overrides)
{
    VisitSettings(Base, [&](auto Field)
    {
        if ((Overrides.*Field).IsSet())
            Base.*Field = Overrides.*Field;
    });
}

template <typename T>
T Differences(T Current, const T& Baseline)
{
    VisitSettings(Current, [&](auto Field)
    {
        if (Current.*Field == Baseline.*Field)
            (Current.*Field).Reset();
    });
    return Current;
}

FCharacterSettings CharacterValues(ACharacter& Actor)
{
    const auto* Capsule = Actor.GetCapsuleComponent();
    const auto* Movement = Actor.GetCharacterMovement();
    const auto& Nav = Movement->GetNavAgentPropertiesRef();
    FCharacterSettings Values;
    Values.CapsuleRadius = Capsule->GetUnscaledCapsuleRadius();
    Values.CapsuleHalfHeight = Capsule->GetUnscaledCapsuleHalfHeight();
    Values.BaseEyeHeight = Actor.BaseEyeHeight;
    Values.UseControllerRotationYaw = bool(Actor.bUseControllerRotationYaw);
    Values.UseControllerRotationPitch = bool(Actor.bUseControllerRotationPitch);
    Values.UseControllerRotationRoll = bool(Actor.bUseControllerRotationRoll);
    Values.MaxWalkSpeed = Movement->MaxWalkSpeed;
    Values.MaxAcceleration = Movement->MaxAcceleration;
    Values.BrakingDecelerationWalking = Movement->BrakingDecelerationWalking;
    Values.MaxStepHeight = Movement->MaxStepHeight;
    Values.CanJump = bool(Nav.bCanJump);
    Values.CanCrouch = bool(Nav.bCanCrouch);
    Values.OrientRotationToMovement = bool(Movement->bOrientRotationToMovement);
    return Values;
}

void SetCharacterValues(ACharacter& Actor, const FCharacterSettings& Values)
{
    auto* Capsule = Actor.GetCapsuleComponent();
    const float Radius = Values.CapsuleRadius.GetValue();
    const float Height = Values.CapsuleHalfHeight.GetValue();
    if (Radius != Capsule->GetUnscaledCapsuleRadius() || Height != Capsule->GetUnscaledCapsuleHalfHeight())
    {
        if (Capsule->IsRegistered())
            Capsule->SetCapsuleSize(Radius, Height, false);
        else
            Capsule->InitCapsuleSize(Radius, Height);
    }
    Actor.BaseEyeHeight = Values.BaseEyeHeight.GetValue();
    Actor.bUseControllerRotationYaw = Values.UseControllerRotationYaw.GetValue();
    Actor.bUseControllerRotationPitch = Values.UseControllerRotationPitch.GetValue();
    Actor.bUseControllerRotationRoll = Values.UseControllerRotationRoll.GetValue();
    auto* Movement = Actor.GetCharacterMovement();
    Movement->MaxWalkSpeed = Values.MaxWalkSpeed.GetValue();
    Movement->MaxAcceleration = Values.MaxAcceleration.GetValue();
    Movement->BrakingDecelerationWalking = Values.BrakingDecelerationWalking.GetValue();
    Movement->MaxStepHeight = Values.MaxStepHeight.GetValue();
    auto& Nav = Movement->GetNavAgentPropertiesRef();
    Nav.bCanJump = Values.CanJump.GetValue();
    Nav.bCanCrouch = Values.CanCrouch.GetValue();
    Movement->bOrientRotationToMovement = Values.OrientRotationToMovement.GetValue();
}

FCameraSettings CameraValues(const UCameraComponent& Camera)
{
    FCameraSettings Values;
    Values.Location = Camera.GetRelativeLocation();
    Values.UsePawnControlRotation = bool(Camera.bUsePawnControlRotation);
    Values.FieldOfView = Camera.FieldOfView;
    const auto& Post = Camera.PostProcessSettings;
    Values.ExposureMethod.Emplace(bool(Post.bOverride_AutoExposureMethod), uint8(Post.AutoExposureMethod.GetValue()));
    Values.PhysicalExposure.Emplace(bool(Post.bOverride_AutoExposureApplyPhysicalCameraExposure),
                                    bool(Post.AutoExposureApplyPhysicalCameraExposure));
    Values.ExposureBias.Emplace(bool(Post.bOverride_AutoExposureBias), Post.AutoExposureBias);
    Values.MotionBlurAmount.Emplace(bool(Post.bOverride_MotionBlurAmount), Post.MotionBlurAmount);
    Values.BloomIntensity.Emplace(bool(Post.bOverride_BloomIntensity), Post.BloomIntensity);
    return Values;
}

void SetCameraValues(UCameraComponent& Camera, const FCameraSettings& Values)
{
    // An instance root's location is its level placement, not a camera offset.
    if (Camera.GetRelativeLocation() != Values.Location.GetValue())
    {
        if (Camera.IsTemplate())
            Camera.SetRelativeLocation_Direct(Values.Location.GetValue());
        else if (!Camera.GetOwner() || Camera.GetOwner()->GetRootComponent() != &Camera)
            Camera.SetRelativeLocation(Values.Location.GetValue());
    }
    Camera.bUsePawnControlRotation = Values.UsePawnControlRotation.GetValue();
    Camera.SetFieldOfView(Values.FieldOfView.GetValue());
    auto& Post = Camera.PostProcessSettings;
    Post.bOverride_AutoExposureMethod = Values.ExposureMethod->Key;
    Post.AutoExposureMethod = static_cast<EAutoExposureMethod>(Values.ExposureMethod->Value);
    Post.bOverride_AutoExposureApplyPhysicalCameraExposure = Values.PhysicalExposure->Key;
    Post.AutoExposureApplyPhysicalCameraExposure = Values.PhysicalExposure->Value;
    Post.bOverride_AutoExposureBias = Values.ExposureBias->Key;
    Post.AutoExposureBias = Values.ExposureBias->Value;
    Post.bOverride_MotionBlurAmount = Values.MotionBlurAmount->Key;
    Post.MotionBlurAmount = Values.MotionBlurAmount->Value;
    Post.bOverride_BloomIntensity = Values.BloomIntensity->Key;
    Post.BloomIntensity = Values.BloomIntensity->Value;
}

struct FCharacterTarget
{
    ACharacter* Target = nullptr;
    FCharacterSettings Baseline;

    bool Resolve(AActor& Actor, const FUnrealNetClassSpec& Spec, bool bDeclaringCDO, FString& Error)
    {
        UClass* Base = Actor.HasAnyFlags(RF_ClassDefaultObject) ? Actor.GetClass()->GetSuperClass() : Actor.GetClass();
        Target = Cast<ACharacter>(&Actor);
        ACharacter* Defaults = Cast<ACharacter>(Base->GetDefaultObject());
        if (!IsValid(Target) || !IsValid(Target->GetCharacterMovement()) || !IsValid(Target->GetCapsuleComponent()) ||
            !IsValid(Defaults) || !IsValid(Defaults->GetCharacterMovement()) || !IsValid(Defaults->GetCapsuleComponent()))
        {
            Error = TEXT("Missing C# character movement or capsule on ") + Actor.GetPathName();
            return false;
        }
        Baseline = CharacterValues(*Defaults);
        if (bDeclaringCDO && Spec.CharacterDefaults.IsSet())
            Merge(Baseline, Spec.CharacterDefaults.GetValue());
        return true;
    }
};

struct FCameraTarget
{
    UCameraComponent* Target = nullptr;
    FCameraSettings Baseline;

    bool Resolve(AActor& Actor, const FUnrealNetComponentSpec& Part, bool bDeclaringCDO, FString& Error)
    {
        auto* Type = Cast<UBlueprintGeneratedClass>(Actor.GetClass());
        const auto* Node = FindInherited(Type, Part.Name);
        auto* Template = Node ? Cast<UCameraComponent>(Node->GetActualComponentTemplate(Type)) : nullptr;
        const UCameraComponent* Base = nullptr;
        if (Actor.HasAnyFlags(RF_ClassDefaultObject))
        {
            // SCS components live on the node, not the actor CDO. Child Blueprints may share
            // that template or store a private override in their inheritable component handler.
            Target = Template;
            if (bDeclaringCDO)
                Base = GetDefault<UCameraComponent>();
            else if (Node)
                if (auto* Parent = Cast<UBlueprintGeneratedClass>(Type->GetSuperClass()))
                    Base = Cast<UCameraComponent>(Node->GetActualComponentTemplate(Parent));
        }
        else
        {
            Base = Template;
            const auto* Property = FindFProperty<FObjectProperty>(Actor.GetClass(), Part.Name);
            Target = Property ? Cast<UCameraComponent>(Property->GetObjectPropertyValue_InContainer(&Actor)) : nullptr;
        }
        if (!IsValid(Target) || !IsValid(Base))
        {
            Error = TEXT("Missing C# camera component on ") + Actor.GetPathName() + TEXT(".") + Part.Name.ToString();
            return false;
        }
        if (Target == Base)
        {
            Target = nullptr; // Already handled by the owning parent.
            return true;
        }
        Baseline = CameraValues(*Base);
        if (bDeclaringCDO && Part.CameraDefaults.IsSet())
            Merge(Baseline, Part.CameraDefaults.GetValue());
        return true;
    }
};

const FUnrealNetComponentSpec* FindComponent(const FUnrealNetClassSpec& Spec, FName Name)
{
    return Spec.Components.FindByPredicate([Name](const auto& Part) { return Part.Name == Name; });
}
} // namespace

bool ReadCharacter(const FJsonObject& Item, FUnrealNetClassSpec& Spec)
{
    const TSharedPtr<FJsonObject>* Data = nullptr;
    if (Spec.Kind != EUnrealNetClassKind::Actor || Spec.ActorBase != EUnrealNetActorBase::Character ||
        !Item.TryGetObjectField(TEXT("characterDefaults"), Data))
        return false;
    FSettingsReader Reader{**Data};
    auto& Out = Spec.CharacterDefaults.Emplace();
    Out.CapsuleRadius = Reader.Float(TEXT("capsuleRadius"));
    Out.CapsuleHalfHeight = Reader.Float(TEXT("capsuleHalfHeight"));
    Out.BaseEyeHeight = Reader.Float(TEXT("baseEyeHeight"));
    Out.UseControllerRotationYaw = Reader.Bool(TEXT("useControllerRotationYaw"));
    Out.UseControllerRotationPitch = Reader.Bool(TEXT("useControllerRotationPitch"));
    Out.UseControllerRotationRoll = Reader.Bool(TEXT("useControllerRotationRoll"));
    Out.MaxWalkSpeed = Reader.Float(TEXT("maxWalkSpeed"), 0.f);
    Out.MaxAcceleration = Reader.Float(TEXT("maxAcceleration"), 0.f);
    Out.BrakingDecelerationWalking = Reader.Float(TEXT("brakingDecelerationWalking"), 0.f);
    Out.MaxStepHeight = Reader.Float(TEXT("maxStepHeight"), 0.f);
    Out.CanJump = Reader.Bool(TEXT("canJump"));
    Out.CanCrouch = Reader.Bool(TEXT("canCrouch"));
    Out.OrientRotationToMovement = Reader.Bool(TEXT("orientRotationToMovement"));
    return Reader.Valid() && Out.CapsuleRadius.Get(1.f) > 0.f && Out.CapsuleHalfHeight.Get(1.f) > 0.f &&
           Out.CapsuleHalfHeight.Get(MAX_flt) >= Out.CapsuleRadius.Get(0.f);
}

bool ReadCamera(const FJsonObject& Item, FUnrealNetComponentSpec& Component)
{
    const TSharedPtr<FJsonObject>* Data = nullptr;
    if (!Component.bScene || !Component.Type.Equals(TEXT("UCameraComponent"), ESearchCase::CaseSensitive) ||
        !Item.TryGetObjectField(TEXT("cameraDefaults"), Data))
        return false;
    FSettingsReader Reader{**Data};
    auto& Out = Component.CameraDefaults.Emplace();
    const auto X = Reader.Float(TEXT("x"));
    const auto Y = Reader.Float(TEXT("y"));
    const auto Z = Reader.Float(TEXT("z"));
    if (X.IsSet() || Y.IsSet() || Z.IsSet())
        Out.Location.Emplace(X.Get(0.f), Y.Get(0.f), Z.Get(0.f));
    Out.UsePawnControlRotation = Reader.Bool(TEXT("usePawnControlRotation"));
    Out.FieldOfView = Reader.Float(TEXT("fieldOfView"), .001f, 360.f);
    if (const auto Manual = Reader.Bool(TEXT("manualExposure")); Manual.IsSet())
    {
        const auto Default = GetDefault<UCameraComponent>()->PostProcessSettings.AutoExposureMethod.GetValue();
        Out.ExposureMethod.Emplace(Manual.GetValue(), uint8(Manual.GetValue() ? AEM_Manual : Default));
    }
    if (const auto Physical = Reader.Bool(TEXT("applyPhysicalCameraExposure")); Physical.IsSet())
        Out.PhysicalExposure.Emplace(true, Physical.GetValue());
    if (const auto Bias = Reader.Float(TEXT("exposureBias")); Bias.IsSet())
        Out.ExposureBias.Emplace(true, Bias.GetValue());
    if (const auto Blur = Reader.Float(TEXT("motionBlurAmount"), 0.f); Blur.IsSet())
        Out.MotionBlurAmount.Emplace(true, Blur.GetValue());
    if (const auto Bloom = Reader.Float(TEXT("bloomIntensity"), 0.f); Bloom.IsSet())
        Out.BloomIntensity.Emplace(true, Bloom.GetValue());
    return Reader.Valid();
}

bool InheritsCharacter(const FUnrealNetClassSpec& Spec, const FUnrealNetClassSpec& Parent)
{
    if (!Parent.CharacterDefaults.IsSet())
        return true;
    if (!Spec.CharacterDefaults.IsSet())
        return false;
    bool bComplete = true;
    VisitSettings(Parent.CharacterDefaults.GetValue(), [&](auto Field)
    {
        if ((Parent.CharacterDefaults.GetValue().*Field).IsSet() && !(Spec.CharacterDefaults.GetValue().*Field).IsSet())
            bComplete = false;
    });
    return bComplete;
}

bool FPlayerOverrides::Capture(AActor& Actor, const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next,
                               bool bDeclaringCDO, FString& Error)
{
    if (Previous.CharacterDefaults.IsSet() || Next.CharacterDefaults.IsSet())
    {
        FCharacterTarget Old;
        if (!Old.Resolve(Actor, Previous, bDeclaringCDO, Error))
            return false;
        Character = Differences(CharacterValues(*Old.Target), Old.Baseline);
    }
    // A setting added or removed during this edit still needs a snapshot for rollback.
    for (const auto* Spec : {&Previous, &Next})
        for (const auto& Part : Spec->Components)
            if (Part.CameraDefaults.IsSet())
                Cameras.FindOrAdd(Part.Name);
    for (auto& Pair : Cameras)
    {
        const auto* Part = FindComponent(Previous, Pair.Key);
        if (!Part)
            continue; // New SCS component.
        FCameraTarget Old;
        if (!Old.Resolve(Actor, *Part, bDeclaringCDO, Error))
            return false;
        if (Old.Target)
            Pair.Value = Differences(CameraValues(*Old.Target), Old.Baseline);
    }
    return true;
}

bool FPlayerOverrides::Apply(AActor& Actor, const FUnrealNetClassSpec& Next, bool bDeclaringCDO, FString& Error) const
{
    if (Character.IsSet())
    {
        FCharacterTarget Updated;
        if (!Updated.Resolve(Actor, Next, bDeclaringCDO, Error))
            return false;
        Merge(Updated.Baseline, Character.GetValue());
        SetCharacterValues(*Updated.Target, Updated.Baseline);
    }
    for (const auto& Pair : Cameras)
    {
        const auto* Part = FindComponent(Next, Pair.Key);
        if (!Part)
            continue; // New SCS component removed during rollback.
        FCameraTarget Updated;
        if (!Updated.Resolve(Actor, *Part, bDeclaringCDO, Error))
            return false;
        if (Updated.Target)
        {
            Merge(Updated.Baseline, Pair.Value);
            SetCameraValues(*Updated.Target, Updated.Baseline);
        }
    }
    return true;
}
} // namespace UnrealNetDefaults
