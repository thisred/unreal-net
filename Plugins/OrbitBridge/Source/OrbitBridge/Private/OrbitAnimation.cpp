#include "OrbitActors.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Animation/AnimSequenceBase.h"
#include "Components/SkeletalMeshComponent.h"
#include "OrbitCallFrame.h"
#include "OrbitManagedObject.h"
#include "UObject/UnrealType.h"

int32 CDECL OrbitNative::BindAnimation(uint64 Key, const TCHAR* Type, int32 Length, uint64* Out)
{
    int32 NullIndex;
    if (!IsInGameThread() || !Out || !Type || Length <= 0 || Length >= NAME_SIZE ||
        FStringView(Type, Length).FindChar(0, NullIndex)) return -2;
    *Out = 0;
    auto* Mesh = Cast<USkeletalMeshComponent>(ResolveActorComponent(Key));
    if (!Mesh || !Mesh->IsRegistered() || !Mesh->GetSkeletalMeshAsset()) return -1;
    UClass* Class = ResolveManagedFactory(EManagedFactory::Object, FString(Length, Type));
    if (!IsValid(Class) || !Class->IsChildOf<UAnimInstance>() || !Class->ImplementsInterface(UOrbitObjectBinding::StaticClass()) ||
        Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
        ResolveActorComponent(Key) != Mesh || !Class->ClassWithin || !Mesh->IsA(Class->ClassWithin)) return -4;

    // UE constructs the instance with the skeletal mesh as Outer and can run initialization synchronously.
    if (!IsValid(Mesh->GetAnimInstance()) || Mesh->GetAnimInstance()->GetClass() != Class)
        Mesh->SetAnimInstanceClass(Class);
    if (ResolveActorComponent(Key) != Mesh) return -1;
    auto* Instance = Mesh->GetAnimInstance();
    if (!IsValid(Instance) || Instance->GetClass() != Class || Instance->GetOuter() != Mesh) return -4;
    const FName Callback(TEXT("OrbitMontageEnded"));
    if (const UFunction* Function = Class->FindFunctionByName(Callback))
    {
        const auto* Signal = FindFProperty<FMulticastDelegateProperty>(UAnimInstance::StaticClass(), TEXT("OnMontageEnded"));
        if (!Signal || !Signal->SignatureFunction || !Function->IsSignatureCompatibleWith(Signal->SignatureFunction))
            return -4;
        FScriptDelegate Handler;
        Handler.BindUFunction(Instance, Callback);
        Instance->OnMontageEnded.AddUnique(Handler);
    }
    return TrackObject(Instance, Out);
}

bool FOrbitCallFrame::DispatchAnimNotify(UFunction* Function, void* Params, TFunctionRef<int32(FOrbitCallFrame&)> Invoke)
{
    // Use the event's actual mesh even when multiple animation instances share the notify object.
    // The opaque event reference belongs to the sequence evaluation stack and never crosses into C#.
    if (!IsInGameThread() || !Params || !IsValid(Function) ||
        !Function->HasAnyFunctionFlags(FUNC_BlueprintEvent)) return false;
    const FName Event = Function->GetFName();
    const FFloatProperty* Time = nullptr;
    if (Function->GetOuterUClass() == UAnimNotifyState::StaticClass())
    {
        if (Event == TEXT("Received_NotifyBegin"))
            Time = FindFProperty<FFloatProperty>(Function, TEXT("TotalDuration"));
        else if (Event == TEXT("Received_NotifyTick"))
            Time = FindFProperty<FFloatProperty>(Function, TEXT("FrameDeltaTime"));
        if (!Time && Event != TEXT("Received_NotifyEnd")) return false;
    }
    else if (Function->GetOuterUClass() != UAnimNotify::StaticClass() || Event != TEXT("Received_Notify"))
        return false;
    if (Function->NumParms != (Time ? 5 : 4)) return false;
    const auto* MeshPin = FindFProperty<FObjectProperty>(Function, TEXT("MeshComp"));
    const auto* AssetPin = FindFProperty<FObjectProperty>(Function, TEXT("Animation"));
    const auto* Result = CastField<FBoolProperty>(Function->GetReturnProperty());
    if (!MeshPin || MeshPin->PropertyClass != USkeletalMeshComponent::StaticClass() ||
        !AssetPin || AssetPin->PropertyClass != UAnimSequenceBase::StaticClass() || !Result) return false;
    auto* Mesh = Cast<USkeletalMeshComponent>(MeshPin->GetObjectPropertyValue_InContainer(Params));
    if (!IsValid(Mesh) || !Mesh->IsRegistered()) return false;
    FOrbitCallFrame Frame;
    Frame.NotifyWorld = Mesh->GetWorld();
    bool bHandled = false;
    if (!Frame.Put(0, Mesh->GetOwner()) || !Frame.Put(1, AssetPin->GetObjectPropertyValue_InContainer(Params)) ||
        (Time && !Frame.Put(2, Time->GetPropertyValue_InContainer(Params))) ||
        Invoke(Frame) != 0 || !Frame.Get(16, bHandled)) return false;
    Result->SetPropertyValue_InContainer(Params, bHandled);
    return true;
}
