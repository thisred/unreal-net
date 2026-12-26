#include "OrbitActors.h"

#if ORBIT_WITH_COMMONUI
#include "CommonActivatableWidget.h"
#endif
#if ORBIT_WITH_MVVM
#include "MVVMViewModelBase.h"
#include "IFieldNotificationClassDescriptor.h"
#endif

#include "Animation/WidgetAnimation.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "MovieScene.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Components/Button.h"
#include "Components/Image.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Components/Widget.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/PackageName.h"
#include "OrbitManagedObject.h"
#include "UObject/UnrealType.h"

namespace OrbitNative
{
namespace
{
bool ValidWidgetName(const TCHAR* Text, int32 Length, int32 Limit = NAME_SIZE)
{
    int32 NullIndex;
    return Text && Length > 0 && Length < Limit && !FStringView(Text, Length).FindChar(0, NullIndex);
}

int32 CreateManagedWidget(uint32 Mount, const FString& Type, const FString& Path, uint64* Out)
{
    UWorld* World = ResolveWorld(Mount);
    if (!World)
        return -1;
    FString Package, Object;
    if (!Path.IsEmpty() && (!Path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) ||
        !Path.Split(TEXT("."), &Package, &Object) || Package.Len() >= NAME_SIZE || Object.Len() >= NAME_SIZE ||
        !Object.Equals(FPackageName::GetShortName(Package) + TEXT("_C"), ESearchCase::CaseSensitive) ||
        !FPackageName::IsValidObjectPath(Path)))
        return -4;

    UClass* Base = ResolveManagedFactory(EManagedFactory::Object, Type);
    if (ResolveWorld(Mount) != World)
        return -1;
    if (!IsValid(Base) || !Base->IsChildOf<UUserWidget>() ||
        !Base->ImplementsInterface(UOrbitObjectBinding::StaticClass()))
        return -4;

    // A newly compiled Widget Blueprint may not have been saved yet.
    UClass* Class = Path.IsEmpty() ? Base : ResolveClassValue(Path);
    if (!Class && FPackageName::DoesPackageExist(Package))
        Class = StaticLoadClass(UUserWidget::StaticClass(), nullptr, *Path, nullptr,
                                LOAD_NoWarn | LOAD_Quiet | LOAD_NoRedirects);
    if (ResolveWorld(Mount) != World)
        return -1;
    if (!IsValid(Class) || !Class->IsChildOf(Base) ||
        (Path.IsEmpty() ? !Class->HasAnyClassFlags(CLASS_Native) :
            !Cast<UWidgetBlueprintGeneratedClass>(Class) || !Class->GetPathName().Equals(Path, OrbitNative::ReflectedNameCase)) ||
        Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
        return -4;

    UGameInstance* Game = World->GetGameInstance();
    APlayerController* Owner = IsValid(Game) ? Game->GetFirstLocalPlayerController(World) : nullptr;
    if (!IsValid(Owner) || Owner->GetWorld() != World || Owner->IsActorBeingDestroyed() ||
        !Owner->IsLocalPlayerController() || !IsValid(Owner->GetLocalPlayer()))
        return -1;
    UUserWidget* Widget = CreateWidget<UUserWidget>(Owner, Class);
    // Loading and widget initialization can both enter game code and end this session.
    if (ResolveWorld(Mount) != World || !IsValid(Widget))
        return -1;
    return TrackObject(Widget, Out);
}

int32 WidgetTreeOperation(UUserWidget* Widget, int32 Op, const TCHAR* Text, int32 Count,
                          const TCHAR* ClassName, int32 Length, uint64* Out)
{
    if (!ValidWidgetName(Text, Count) || !IsValid(Widget->WidgetTree)) return -2;
    const FString Name(Count, Text);
    if (Name.Equals(TEXT("None"), ESearchCase::IgnoreCase)) return -2;
    if (Op == 16)
        return TrackObject(Widget->GetWidgetFromName(FName(*Name, FNAME_Find)), Out);
    if (Op == 17 || Op == 20)
    {
        for (auto* Class = Widget->GetClass(); Class; Class = Class->GetSuperClass())
            if (const auto* Blueprint = Cast<UWidgetBlueprintGeneratedClass>(Class))
                for (UWidgetAnimation* Animation : Blueprint->Animations)
                    if (IsValid(Animation) && IsValid(Animation->MovieScene) &&
                        Animation->MovieScene->GetName().Equals(Name, OrbitNative::ReflectedNameCase))
                    {
                        if (Op == 17) return TrackObject(Animation, Out);
                        if (Length < 0) return -2;
                        Widget->PlayAnimation(Animation, 0.f, Length);
                        *Out = IsValid(Widget) && Widget->IsAnimationPlaying(Animation);
                        return 0;
                    }
        return 0;
    }
    if (!ValidWidgetName(ClassName, Length) ||
        !FName::IsValidXName(FStringView(Text, Count), INVALID_OBJECTNAME_CHARACTERS TEXT("\\"))) return -2;
    const FString Path(Length, ClassName);
    if (!Path.StartsWith(TEXT("/Script/UMG."), ESearchCase::CaseSensitive)) return -4;
    auto* Class = FindObject<UClass>(nullptr, *Path);
    UWidgetTree* Tree = Widget->WidgetTree;
    if (!Class || !Class->HasAnyClassFlags(CLASS_Native) || !Class->IsChildOf<UWidget>() ||
        Class->IsChildOf<UUserWidget>() || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
        !Class->GetPathName().Equals(Path, OrbitNative::ReflectedNameCase) ||
        (Op == 18 && (Tree->RootWidget || Widget->GetCachedWidget().IsValid())) ||
        StaticFindObjectFast(UObject::StaticClass(), Tree, FName(*Name))) return -4;
    auto* Control = Tree->ConstructWidget<UWidget>(Class, FName(*Name));
    if (!IsValid(Control)) return -1;
    const int32 Result = TrackObject(Control, Out);
    if (!Result && Op == 18) Tree->RootWidget = Control;
    return Result;
}

int32 ReadBoundWidget(UUserWidget* Widget, UClass* Expected, const TCHAR* Name, int32 Count, uint64* Out)
{
    if (!ValidWidgetName(Name, Count))
        return -2;
    const auto* Field = FindFProperty<FObjectProperty>(Widget->GetClass(), FName(Count, Name, FNAME_Find));
    // Read the actual inherited UPROPERTY populated by UWidgetBlueprintGeneratedClass.
    // Cooked builds need the native declaration and type checks even without metadata.
    if (!Field || Field->PropertyClass != Expected || Field->ArrayDim != 1 ||
        !Field->GetOwnerClass()->HasAnyClassFlags(CLASS_Native) ||
        !Field->GetOwnerClass()->ImplementsInterface(UOrbitObjectBinding::StaticClass()))
        return -4;
#if WITH_METADATA
    if (!Field->HasMetaData(TEXT("BindWidget")) && !Field->HasMetaData(TEXT("BindWidgetOptional")))
        return -4;
#endif
    UObject* Control = Field->GetObjectPropertyValue_InContainer(Widget);
    if (Control && (!IsValid(Control) || !Control->IsA(Expected) || !Control->IsInOuter(Widget)))
        return -4;
    return TrackObject(Control, Out);
}
} // namespace

int32 CDECL BindViewField(uint64 ModelKey, uint64 WidgetKey, const TCHAR* Field, int32 Length, int32 Bind)
{
#if ORBIT_WITH_MVVM
    if (!IsInGameThread() || !ValidWidgetName(Field, Length) || (Bind != 0 && Bind != 1)) return -2;
    auto* Model = Cast<UMVVMViewModelBase>(ResolveTrackedObject(ModelKey));
    auto* Widget = Cast<UWidget>(ResolveTrackedObject(WidgetKey));
    if (!Model || !Widget || Model->GetWorld() != Widget->GetWorld()) return -1;
    const FString Requested(Length, Field);
    FName Name(*Requested, FNAME_Find);
    // Exported bool properties carry UE's b prefix, while nameof uses the CLR name.
    if (Name.IsNone() || !Model->GetClass()->FindPropertyByName(Name))
    {
        const FName Boolean(*(TEXT("b") + Requested), FNAME_Find);
        if (!FindFProperty<FBoolProperty>(Model->GetClass(), Boolean)) return -4;
        Name = Boolean;
    }
    const auto Id = Model->GetFieldNotificationDescriptor().GetField(Model->GetClass(), Name);
    if (!Id.IsValid()) return -4;
    const auto* Property = Model->GetClass()->FindPropertyByName(Name);
    if (!Property || !(Property->IsA<FBoolProperty>() ||
        (Property->IsA<FFloatProperty>() && Widget->IsA<UProgressBar>()) ||
        (Property->IsA<FIntProperty>() && Widget->IsA<UTextBlock>()))) return -4;
    // At most one connection per model, field and control. Weak delegates do
    // not keep removed screens alive, and repeated initialization is idempotent.
    Model->RemoveAllFieldValueChangedDelegates(Id, Widget);
    if (!Bind) return 0;
    auto Refresh = [Weak = TWeakObjectPtr<UWidget>(Widget), Name](UObject* Source, UE::FieldNotification::FFieldId)
    {
        UWidget* Target = Weak.Get();
        if (!Target || !IsValid(Source)) return;
        FProperty* Value = Source->GetClass()->FindPropertyByName(Name);
        if (const auto* Boolean = CastField<FBoolProperty>(Value))
            Target->SetIsEnabled(Boolean->GetPropertyValue_InContainer(Source));
        else if (const auto* Percent = CastField<FFloatProperty>(Value))
        {
            if (auto* Progress = Cast<UProgressBar>(Target))
                Progress->SetPercent(FMath::Clamp(Percent->GetPropertyValue_InContainer(Source), 0.f, 1.f));
        }
        else if (const auto* Number = CastField<FIntProperty>(Value))
        {
            if (auto* Label = Cast<UTextBlock>(Target))
                Label->SetText(FText::AsNumber(Number->GetPropertyValue_InContainer(Source)));
        }
    };
    const auto Handler = INotifyFieldValueChanged::FFieldValueChangedDelegate::CreateWeakLambda(Widget, Refresh);
    if (!Model->AddFieldValueChangedDelegate(Id, Handler).IsValid()) return -4;
    Refresh(Model, Id);
    return 0;
#else
    return -4;
#endif
}

int32 CDECL ManagedWidget(uint64 Key, int32 Op, const TCHAR* Text, int32 Count, TCHAR* Buffer, int32 Capacity,
                          uint64* Out)
{
    if (!IsInGameThread() || !Out || Op < 0 || Op > 23)
        return -2;
    *Out = 0;
    if (Op == 0 || Op == 15)
    {
        if (Key > MAX_uint32 || !ValidWidgetName(Text, Count) ||
            (Op == 0 && !ValidWidgetName(Buffer, Capacity, NAME_SIZE * 2)))
            return -2;
        return CreateManagedWidget(static_cast<uint32>(Key), FString(Count, Text), Op == 15 ? FString() : FString(Capacity, Buffer), Out);
    }

    UObject* Object = ResolveTrackedObject(Key);
    if (!Object)
        return -1;
    UWidget* Control = Cast<UWidget>(Object);
    if (!Control)
        return -4;
    if (Op <= 7 || Op >= 14)
    {
        UUserWidget* Widget = Cast<UUserWidget>(Control);
        if (!Widget || !Cast<IOrbitObjectBinding>(Widget))
            return -4;
        if (Op >= 21)
        {
#if ORBIT_WITH_COMMONUI
            auto* Screen = Cast<UCommonActivatableWidget>(Widget);
            if (!Screen) return -4;
            if (Op == 21) Screen->ActivateWidget();
            if (Op == 22) Screen->DeactivateWidget();
            if (ResolveTrackedObject(Key) != Screen) return -1;
            *Out = Screen->IsActivated() ? 1 : 0;
            return 0;
#else
            return -4;
#endif
        }
        if (Op >= 16) return WidgetTreeOperation(Widget, Op, Text, Count, Buffer, Capacity, Out);
        switch (Op)
        {
        case 1:
            if (!Widget->IsInViewport())
                Widget->AddToViewport();
            return ResolveTrackedObject(Key) == Widget && Widget->IsInViewport() ? 0 : -1;
        case 2:
            Widget->RemoveFromParent();
            return 0;
        case 3: return ReadBoundWidget(Widget, UWidget::StaticClass(), Text, Count, Out);
        case 4: return ReadBoundWidget(Widget, UTextBlock::StaticClass(), Text, Count, Out);
        case 5: return ReadBoundWidget(Widget, UButton::StaticClass(), Text, Count, Out);
        case 6: return ReadBoundWidget(Widget, UImage::StaticClass(), Text, Count, Out);
        case 7: return ReadBoundWidget(Widget, UProgressBar::StaticClass(), Text, Count, Out);
        case 14:
            *Out = Widget->IsInViewport();
            return 0;
        }
    }
    if (Op == 8)
    {
        *Out = Control->GetIsEnabled();
        return 0;
    }
    if (Op == 9)
    {
        if (Count != 0 && Count != 1)
            return -2;
        Control->SetIsEnabled(Count != 0);
        return 0;
    }
    if (Op == 10 || Op == 11)
    {
        UTextBlock* Label = Cast<UTextBlock>(Control);
        if (!Label)
            return -4;
        if (Op == 10)
        {
            if (Capacity < 0 || (Capacity && !Buffer))
                return -2;
            const FString Value = Label->GetText().ToString();
            if (Value.Len() && Value.Len() <= Capacity)
                FMemory::Memcpy(Buffer, *Value, Value.Len() * sizeof(TCHAR));
            return Value.Len();
        }
        int32 NullIndex;
        if (Count < 0 || Count > 65536 || (Count && (!Text || FStringView(Text, Count).FindChar(0, NullIndex))))
            return -2;
        Label->SetText(Count ? FText::AsCultureInvariant(FString(Count, Text)) : FText::GetEmpty());
        return 0;
    }
    UProgressBar* Progress = Cast<UProgressBar>(Control);
    if (!Progress)
        return -4;
    if (Op == 12)
    {
        *Out = FPlatformMath::AsUInt(Progress->GetPercent());
        return 0;
    }
    const float Value = FPlatformMath::AsFloat(static_cast<uint32>(Count));
    if (!FMath::IsFinite(Value) || Value < 0.f || Value > 1.f)
        return -2;
    Progress->SetPercent(Value);
    return 0;
}
} // namespace OrbitNative
