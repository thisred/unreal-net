#include "OrbitActors.h"

#include "Blueprint/UserWidget.h"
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
    if (!Path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) ||
        !Path.Split(TEXT("."), &Package, &Object) || Package.Len() >= NAME_SIZE || Object.Len() >= NAME_SIZE ||
        !Object.Equals(FPackageName::GetShortName(Package) + TEXT("_C"), ESearchCase::CaseSensitive) ||
        !FPackageName::IsValidObjectPath(Path))
        return -4;

    UClass* Base = ResolveManagedFactory(EManagedFactory::Object, Type);
    if (ResolveWorld(Mount) != World)
        return -1;
    if (!IsValid(Base) || !Base->IsChildOf<UUserWidget>() ||
        !Base->ImplementsInterface(UOrbitObjectBinding::StaticClass()))
        return -4;

    // A newly compiled Widget Blueprint may not have been saved yet.
    UClass* Class = ResolveClassValue(Path);
    if (!Class && FPackageName::DoesPackageExist(Package))
        Class = StaticLoadClass(UUserWidget::StaticClass(), nullptr, *Path, nullptr,
                                LOAD_NoWarn | LOAD_Quiet | LOAD_NoRedirects);
    if (ResolveWorld(Mount) != World)
        return -1;
    if (!IsValid(Class) || !Cast<UWidgetBlueprintGeneratedClass>(Class) || !Class->IsChildOf(Base) ||
        !Class->GetPathName().Equals(Path, ESearchCase::CaseSensitive) ||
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

int32 CDECL ManagedWidget(uint64 Key, int32 Op, const TCHAR* Text, int32 Count, TCHAR* Buffer, int32 Capacity,
                          uint64* Out)
{
    if (!IsInGameThread() || !Out || Op < 0 || Op > 14)
        return -2;
    *Out = 0;
    if (Op == 0)
    {
        if (Key > MAX_uint32 || !ValidWidgetName(Text, Count) || !ValidWidgetName(Buffer, Capacity, NAME_SIZE * 2))
            return -2;
        return CreateManagedWidget(static_cast<uint32>(Key), FString(Count, Text), FString(Capacity, Buffer), Out);
    }

    UObject* Object = ResolveTrackedObject(Key);
    if (!Object)
        return -1;
    UWidget* Control = Cast<UWidget>(Object);
    if (!Control)
        return -4;
    if (Op <= 7 || Op == 14)
    {
        UUserWidget* Widget = Cast<UUserWidget>(Control);
        if (!Widget || !Cast<IOrbitObjectBinding>(Widget))
            return -4;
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
