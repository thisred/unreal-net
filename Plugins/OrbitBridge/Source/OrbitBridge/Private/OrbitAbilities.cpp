#include "OrbitActors.h"

#if ORBIT_WITH_GAS
#include "AbilitySystemComponent.h"
#include "Abilities/GameplayAbility.h"
#include "GameplayEffect.h"
#include "GameFramework/Actor.h"
#endif

int32 CDECL OrbitNative::AbilityCommand(uint64 Component, int32 Action, const TCHAR* Type, int32 Length,
                                        const TCHAR* Tag, int32 TagLength)
{
#if ORBIT_WITH_GAS
    if (!IsInGameThread() || Action < 0 || Action > 2 || Length < 0 || Length >= NAME_SIZE ||
        TagLength < 0 || TagLength >= NAME_SIZE) return -2;
    auto* System = Cast<UAbilitySystemComponent>(ResolveActorComponent(Component));
    if (!IsValid(System) || !System->IsRegistered()) return -4;
    auto* Owner = System->GetOwner();
    if (!IsValid(Owner) || !Owner->HasAuthority()) return 1;
    if (Action == 0)
    {
        if (System->GetAvatarActor() && System->GetAvatarActor() != Owner) return 1;
        System->InitAbilityActorInfo(Owner, Owner);
        return ResolveActorComponent(Component) == System && System->GetAvatarActor() == Owner ? 0 : 1;
    }
    int32 NullIndex;
    if (!Type || !Length || FStringView(Type, Length).FindChar(0, NullIndex) || System->GetAvatarActor() != Owner) return -2;
    UClass* Class = ResolveManagedFactory(EManagedFactory::Object, FString(Length, Type));
    if (!IsValid(Class) || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
        ResolveActorComponent(Component) != System) return -4;
    if (Action == 1)
    {
        if (!Class->IsChildOf<UGameplayAbility>()) return -4;
        const auto* Existing = System->FindAbilitySpecFromClass(Class);
        const auto Handle = Existing ? Existing->Handle : System->GiveAbility(FGameplayAbilitySpec(Class, 1));
        if (!Handle.IsValid() || ResolveActorComponent(Component) != System) return 1;
        return System->TryActivateAbility(Handle, false) ? 0 : 1;
    }
    if (!Class->IsChildOf<UGameplayEffect>()) return -4;
    FGameplayEffectSpecHandle Spec = System->MakeOutgoingSpec(Class, 1.f, System->MakeEffectContext());
    if (!Spec.IsValid()) return 1;
    if (TagLength)
    {
        if (!Tag || FStringView(Tag, TagLength).FindChar(0, NullIndex) || Spec.Data->GetDuration() == 0.f) return -2;
        const FName Name(*FString(TagLength, Tag), FNAME_Find);
        const auto Granted = FGameplayTag::RequestGameplayTag(Name, false);
        if (!Granted.IsValid() || Granted.GetTagName() != Name) return -2;
        Spec.Data->DynamicGrantedTags.AddTag(Granted);
    }
    return System->ApplyGameplayEffectSpecToSelf(*Spec.Data).WasSuccessfullyApplied() ? 0 : 1;
#else
    return -4;
#endif
}
