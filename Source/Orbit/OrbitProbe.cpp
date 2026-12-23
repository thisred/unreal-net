#include "OrbitPanel.h"
#include "OrbitWorldSubsystem.h"

#include "Camera/CameraComponent.h"
#include "Components/BoxComponent.h"
#include "Components/Button.h"
#include "Components/ProgressBar.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextBlock.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "OrbitBridge.h"
#include "OrbitScriptComponent.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectArray.h"
#include "UObject/UnrealType.h"
#include "UnrealClient.h"
#include "Widgets/SWindow.h"

namespace
{
bool ClickThroughSlate(UButton* Button)
{
    FSlateApplication& App = FSlateApplication::Get();
    const TSharedPtr<SWidget> Target = Button->GetCachedWidget();
    const TSharedPtr<SWindow> Window = Target ? App.FindWidgetWindow(Target.ToSharedRef()) : nullptr;
    if (!Window || !Button->GetIsEnabled())
    {
        return false;
    }

    // Route through the hidden window's own hit-test grid without moving the desktop cursor.
    const FVector2f Position = Button->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2f(.5f, .5f));
    auto Path = Window->GetHittestGrid().GetBubblePath(Position, 0.f, false, 0);
    const FWidgetPath Hit(MoveTemp(Path));
    if (!Hit.IsValid() || !Hit.ContainsWidget(Target.Get()))
    {
        return false;
    }

    const TSet<FKey> Empty;
    const TSet<FKey> Pressed{EKeys::LeftMouseButton};
    const FPointerEvent Move(0u, Position, Position, Empty, EKeys::Invalid, 0.f, FModifierKeysState());
    const FPointerEvent Down(0u, Position, Position, Pressed, EKeys::LeftMouseButton, 0.f, FModifierKeysState());
    const FPointerEvent Up(0u, Position, Position, Empty, EKeys::LeftMouseButton, 0.f, FModifierKeysState());
    App.RoutePointerMoveEvent(Hit, Move, false);
    const bool bDown = App.RoutePointerDownEvent(Hit, Down).IsEventHandled();
    const bool bUp = App.RoutePointerUpEvent(Hit, Up).IsEventHandled();
    return bDown && bUp;
}

FString QuoteText(const UTextBlock* Label)
{
    FString Value = Label->GetText().ToString();
    Value.ReplaceInline(TEXT("\""), TEXT("\"\""));
    Value.ReplaceInline(TEXT("\r"), TEXT(" "));
    Value.ReplaceInline(TEXT("\n"), TEXT(" "));
    return FString::Printf(TEXT("\"%s\""), *Value);
}

TArray<AActor*> FindManagedTargets(UWorld* World)
{
    TArray<AActor*> Targets;
    if (World)
    {
        const FName ManagedTag(TEXT("Orbit.Managed"));
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            if (It->ActorHasTag(ManagedTag) && !It->IsActorBeingDestroyed())
            {
                Targets.Add(*It);
            }
        }
    }
    return Targets;
}

bool IsEditableSetting(const FProperty* Property)
{
    return Property && Property->HasAllPropertyFlags(CPF_Edit) &&
           !Property->HasAnyPropertyFlags(CPF_DisableEditOnTemplate | CPF_DisableEditOnInstance | CPF_EditConst);
}

int32 InvokeGeneratedMethod(UOrbitScriptComponent* Script, FName Method, const int32* Amount = nullptr)
{
    if (!IsValid(Script))
        return -1;
    UFunction* Function = Script->FindFunction(Method);
    if (!Function || Function->GetOuter() != Script->GetClass() ||
        !Function->HasAllFunctionFlags(FUNC_BlueprintCallable | FUNC_Native) ||
        Function->HasAnyFunctionFlags(FUNC_Static) || Function->NumParms != (Amount ? 2 : 1))
        return -1;

    const FIntProperty* Result = CastField<FIntProperty>(Function->GetReturnProperty());
    if (!Result)
        return -1;
    FStructOnScope Args(Function);
    uint8* Data = Args.GetStructMemory();
    if (Amount)
    {
        const FIntProperty* Input = FindFProperty<FIntProperty>(Function, TEXT("Amount"));
        if (!Input || !Input->HasAllPropertyFlags(CPF_Parm) || Input->HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm))
            return -1;
        Input->SetPropertyValue_InContainer(Data, *Amount);
    }
    Script->ProcessEvent(Function, Data);
    return Result->GetPropertyValue_InContainer(Data);
}

int32 ReadLegacyTicks(UOrbitScriptComponent* Script)
{
    if (!IsValid(Script))
        return -1;
    UFunction* Event = Script->FindFunction(GET_FUNCTION_NAME_CHECKED(UOrbitScriptComponent, SendScriptEvent));
    if (!Event || !Event->HasAllFunctionFlags(FUNC_BlueprintCallable) || Event->NumParms != 3)
        return -1;
    const FStrProperty* Name = FindFProperty<FStrProperty>(Event, TEXT("Name"));
    const FIntProperty* Value = FindFProperty<FIntProperty>(Event, TEXT("Value"));
    const FIntProperty* Result = CastField<FIntProperty>(Event->GetReturnProperty());
    if (!Name || !Value || !Result)
        return -1;
    FStructOnScope Args(Event);
    uint8* Data = Args.GetStructMemory();
    Name->SetPropertyValue_InContainer(Data, FString(TEXT("QueryTicks")));
    Value->SetPropertyValue_InContainer(Data, 0);
    Script->ProcessEvent(Event, Data);
    return Result->GetPropertyValue_InContainer(Data);
}

FString ReadScriptFields(AActor* Target)
{
    if (!IsValid(Target))
        return TEXT(",MissingActor,0,0,-1,-1");
    const TInlineComponentArray<UOrbitScriptComponent*> Scripts(Target);
    if (Scripts.Num() != 1 || !IsValid(Scripts[0]))
        return TEXT(",MissingScript,0,0,-1,-1");

    UOrbitScriptComponent* Script = Scripts[0];
    const UClass* ScriptClass = Script->GetClass();
    if (ScriptClass->GetName() != TEXT("OrbitScanTargetScriptComponent"))
        return TEXT(",WrongScriptClass,0,0,-1,-1");
    const auto* MaxCharge = FindFProperty<FIntProperty>(ScriptClass, TEXT("MaxCharge"));
    const auto* ChargeScale = FindFProperty<FFloatProperty>(ScriptClass, TEXT("ChargeScale"));
    const auto* CanCharge = FindFProperty<FBoolProperty>(ScriptClass, TEXT("bCanCharge"));
    const auto* Source = FindFProperty<FStructProperty>(ScriptClass, TEXT("SignalSource"));
    if (!IsEditableSetting(MaxCharge) || !IsEditableSetting(ChargeScale) || !IsEditableSetting(CanCharge) ||
        !IsEditableSetting(Source) || !Source->Struct || Source->Struct->GetName() != TEXT("OrbitComponentReference"))
        return TEXT(",InvalidSettings,0,0,-1,-1");
    const auto* ComponentName = FindFProperty<FNameProperty>(Source->Struct.Get(), TEXT("ComponentName"));
    if (!ComponentName)
        return TEXT(",MissingComponentName,0,0,-1,-1");
    const FString SignalSource =
        ComponentName->GetPropertyValue_InContainer(Source->ContainerPtrToValuePtr<void>(Script)).ToString();

    const FString Type = Script->ScriptType;
    const uint32 Id = Script->GetUniqueID();
    const int32 Serial = GUObjectArray.AllocateSerialNumber(static_cast<int32>(Id));
    const FString Settings = FString::Printf(TEXT(",%d,%.9f,%d,%s"), MaxCharge->GetPropertyValue_InContainer(Script),
                                             static_cast<double>(ChargeScale->GetPropertyValue_InContainer(Script)),
                                             CanCharge->GetPropertyValue_InContainer(Script) ? 1 : 0, *SignalSource);
    const int32 Amount = 3;
    const int32 Charge = InvokeGeneratedMethod(Script, TEXT("Charge"), &Amount);
    const int32 Ticks = InvokeGeneratedMethod(Script, TEXT("QueryTicks"));
    if (Ticks < 0 || Ticks != ReadLegacyTicks(Script))
        return TEXT(",TickMismatch,0,0,-1,-1");
    const int32 Limit = InvokeGeneratedMethod(Script, TEXT("QueryLimit"));
    const int32 Height = InvokeGeneratedMethod(Script, TEXT("QueryHeight"));
    return FString::Printf(TEXT(",%s,%u,%d,%d,%d%s,%d,%d"), *Type, Id, Serial, Charge, Ticks, *Settings, Limit, Height);
}

FString ReadRuntimeComponentFields(AActor* Target)
{
    TInlineComponentArray<UBoxComponent*> Boxes;
    TInlineComponentArray<UCameraComponent*> Cameras;
    if (IsValid(Target))
    {
        Target->GetComponents(Boxes);
        Target->GetComponents(Cameras);
    }
    const UBoxComponent* Box = Boxes.Num() == 1 && IsValid(Boxes[0]) ? Boxes[0] : nullptr;
    const UCameraComponent* Camera = Cameras.Num() == 1 && IsValid(Cameras[0]) ? Cameras[0] : nullptr;
    const uint32 BoxId = Box ? Box->GetUniqueID() : 0;
    const uint32 CameraId = Camera ? Camera->GetUniqueID() : 0;
    const int32 BoxSerial = Box ? GUObjectArray.GetSerialNumber(static_cast<int32>(BoxId)) : 0;
    const int32 CameraSerial = Camera ? GUObjectArray.GetSerialNumber(static_cast<int32>(CameraId)) : 0;
    const bool bBoxOnRoot = Box && Target->GetRootComponent() && Box->GetAttachParent() == Target->GetRootComponent();
    const bool bCameraOnBox = Camera && Box && Camera->GetAttachParent() == Box;
    const FVector Extent = Box ? Box->GetUnscaledBoxExtent() : FVector::ZeroVector;
    return FString::Printf(TEXT(",%d,%d,%u,%d,%u,%d,%d,%d,%d,%d,%.9f,%.9f,%.9f,%.9f"), Boxes.Num(), Cameras.Num(),
                           BoxId, BoxSerial, CameraId, CameraSerial, Box && Box->IsRegistered() ? 1 : 0,
                           Camera && Camera->IsRegistered() ? 1 : 0, bBoxOnRoot ? 1 : 0, bCameraOnBox ? 1 : 0,
                           Extent.X, Extent.Y, Extent.Z, Camera ? static_cast<double>(Camera->FieldOfView) : 0.);
}

FString ReadActorFields(UWorld* World)
{
    const auto Targets = FindManagedTargets(World);
    AActor* Target = Targets.Num() == 1 ? Targets[0] : nullptr;
    const uint32 Id = Target ? Target->GetUniqueID() : 0;
    // UE can reuse an object's index after GC. The weak object serial distinguishes its next occupant.
    const int32 Serial = Target ? GUObjectArray.GetSerialNumber(static_cast<int32>(Id)) : 0;
    const FVector Position = Target ? Target->GetActorLocation() : FVector::ZeroVector;
    FString Fields = FString::Printf(TEXT(",%d,%u,%d,%.9f,%.9f,%.9f"), Targets.Num(), Id, Serial, Position.X,
                                     Position.Y, Position.Z);
    const UStaticMeshComponent* Mesh = Target ? Target->FindComponentByClass<UStaticMeshComponent>() : nullptr;
    const uint32 MeshId = Mesh ? Mesh->GetUniqueID() : 0;
    const int32 MeshSerial = Mesh ? GUObjectArray.GetSerialNumber(static_cast<int32>(MeshId)) : 0;
    const FVector Center = Mesh ? Mesh->GetComponentLocation() : FVector::ZeroVector;
    const FVector Scale = Mesh ? Mesh->GetComponentScale() : FVector::ZeroVector;
    Fields +=
        FString::Printf(TEXT(",%s,%s,%s,%u,%d,%d,%.9f,%.9f,%.9f,%.9f,%.9f,%.9f"),
                        *GetPathNameSafe(Target ? Target->GetClass() : nullptr), *GetNameSafe(Mesh),
                        *GetNameSafe(Mesh ? Mesh->GetStaticMesh() : nullptr), MeshId, MeshSerial,
                        Mesh && Mesh->IsVisible() ? 1 : 0, Center.X, Center.Y, Center.Z, Scale.X, Scale.Y, Scale.Z);
    Fields += ReadScriptFields(Target);
    Fields += ReadRuntimeComponentFields(Target);
    UMaterialInterface* Material = Mesh ? Mesh->GetMaterial(0) : nullptr;
    UTexture* Pattern = nullptr;
    if (Material)
        Material->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Pattern")), Pattern);
    Fields += FString::Printf(TEXT(",%s,%s,%s,%d"), *GetPathNameSafe(Mesh ? Mesh->GetStaticMesh() : nullptr),
                              *GetPathNameSafe(Material ? Material->GetMaterial() : nullptr), *GetPathNameSafe(Pattern),
                              IsValid(Material) && Material->IsA<UMaterialInstanceDynamic>() ? 1 : 0);
    return Fields;
}
} // namespace

void UOrbitPanel::RunPreviewProbe()
{
    // Between steps 14 and 15, keep the actor, transform and material instance fixed.
    UStaticMeshComponent *Mesh = PreviewMesh.Get();
    auto *Material = Mesh ? Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0)) : nullptr;
    if (!Material || !bShowPreview || PreviewMaterial.Get() != Material ||
        !PreviewTransform.Equals(Mesh->GetComponentTransform()))
    {
        LastResult = -106;
        PreviewStep = 5;
        return;
    }
    switch (PreviewStep++)
    {
    case 0:
        Material->SetTextureParameterValue(
            TEXT("Pattern"), LoadObject<UTexture>(nullptr, TEXT("/Game/Orbit/Signals/T_SignalA.T_SignalA")));
        break;
    case 1:
        FScreenshotRequest::RequestScreenshot(ProbeDir / TEXT("pattern-only.png"), true, false);
        break;
    case 2:
        Material->SetVectorParameterValue(TEXT("Color"), FLinearColor(1.f, .55f, .05f));
        break;
    case 3:
        FScreenshotRequest::RequestScreenshot(ProbeDir / TEXT("tint-only.png"), true, false);
        break;
    case 4:
        Material->SetTextureParameterValue(
            TEXT("Pattern"), LoadObject<UTexture>(nullptr, TEXT("/Game/Orbit/Signals/T_SignalB.T_SignalB")));
        Material->SetVectorParameterValue(TEXT("Color"), FLinearColor(.5f, .24f, 1.f));
        break;
    }
    WaitFrames = 5;
}

void UOrbitPanel::RunProbe()
{
    const int32 Index = ProbeStep / 2;
    const FString Stem = ProbeDir / FString::Printf(TEXT("%02d"), Index);
    WaitFrames = 1;
    if (ProbeStep % 2 == 0)
    {
        if (!FPaths::FileExists(Stem + TEXT(".go")))
        {
            return;
        }
        if (Index == 15 && PreviewStep < 5)
        {
            RunPreviewProbe();
            return;
        }
        if (Index == 30)
        {
            const bool bMounted = MountId && FindManagedTargets(GetWorld()).Num() == 1;
            FOrbitBridge::Unmount(MountId);
            MountId = 0;
            AActor* Borrowed = ExternalProbe.Get();
            const TWeakObjectPtr<UBoxComponent> Box =
                Borrowed ? Borrowed->FindComponentByClass<UBoxComponent>() : nullptr;
            const TWeakObjectPtr<UCameraComponent> Camera =
                Borrowed ? Borrowed->FindComponentByClass<UCameraComponent>() : nullptr;
            const TWeakObjectPtr<UStaticMeshComponent> Mesh =
                Borrowed ? Borrowed->FindComponentByClass<UStaticMeshComponent>() : nullptr;
            const TWeakObjectPtr<UOrbitScriptComponent> Script =
                Borrowed ? Borrowed->FindComponentByClass<UOrbitScriptComponent>() : nullptr;
            const bool bHadBoth = Box.IsValid() && Box->IsRegistered() && Camera.IsValid() && Camera->IsRegistered();
            if (auto* Session = GetWorld()->GetSubsystem<UOrbitWorldSubsystem>())
                Session->Stop();
            if (AActor* External = ExternalProbe.Get())
            {
                if (bHadBoth && !Box.IsValid() && !Camera.IsValid() &&
                    !External->FindComponentByClass<UBoxComponent>() && !External->FindComponentByClass<UCameraComponent>() &&
                    Mesh.IsValid() && Mesh->IsRegistered() && Script.IsValid() && Script->IsRegistered() &&
                    Script->SendScriptEvent(TEXT("Charge"), 3) < 0)
                {
                    FFileHelper::SaveStringToFile(TEXT("alive,detached,cleaned"), *(ProbeDir / TEXT("external.txt")),
                                                  FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                }
                External->Destroy();
            }
            if (bMounted && FindManagedTargets(GetWorld()).IsEmpty())
            {
                FFileHelper::SaveStringToFile(TEXT("empty"), *(ProbeDir / TEXT("unmounted.txt")),
                                              FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            }
            ProbeDir.Reset();
            FPlatformMisc::RequestExit(false);
            return;
        }

        if (Index == 11 || Index == 29)
        {
            const auto Targets = FindManagedTargets(GetWorld());
            if (Targets.Num() == 1)
            {
                ExternalProbe =
                    GetWorld()->SpawnActor<AActor>(Targets[0]->GetClass(), FVector(-2000, 0, 0), FRotator::ZeroRotator);
            }
            if (!ExternalProbe.IsValid())
                LastResult = -103;
        }
        if (Index == 17 && (!ExternalProbe.IsValid() || !ExternalProbe->Destroy()))
            LastResult = -104;
        // The V1 swaps have removed the mesh's reference to its transient V2 material.
        if (Index == 17 || Index == 21)
            GEngine->ForceGarbageCollection(true);
        if (Index == 23)
        {
            const auto Targets = FindManagedTargets(GetWorld());
            if (Targets.Num() != 1 || !Targets[0]->Destroy())
                LastResult = -102;
        }
        UButton* Target = Scan.Get();
        if (Index == 10 || Index == 23 || Index == 25)
        {
            Target = Reset.Get();
        }
        else if ((Index >= 12 && Index <= 20 && Index % 2 == 0) || Index == 24 || Index == 27 || Index == 28)
        {
            Target = Swap.Get();
            // Keep the shared tag on these live probe instances only. A reset must produce untagged components.
            const auto Targets = FindManagedTargets(GetWorld());
            AActor* Actor = Targets.Num() == 1 ? Targets[0] : nullptr;
            auto* Mesh = Actor ? Actor->FindComponentByClass<UStaticMeshComponent>() : nullptr;
            auto* Script = Actor ? Actor->FindComponentByClass<UOrbitScriptComponent>() : nullptr;
            if (IsValid(Mesh) && IsValid(Script))
            {
                const FName Tag(TEXT("Orbit.Probe.Components"));
                Mesh->ComponentTags.AddUnique(Tag);
                Script->ComponentTags.AddUnique(Tag);
            }
            else
                LastResult = -105;
        }
        if (Index != 0 && LastResult == 0 && !ClickThroughSlate(Target))
        {
            LastResult = -101;
        }
        ++ProbeStep;
        WaitFrames = 12;
        return;
    }

    FString Record = FString::Printf(
        TEXT("%u,%u,%u,%u,%u,%u,%u,%u,%d,%.6f,%d,%s,%s,%s,%s,%s,%s,%s,%s,%s"), FPlatformProcess::GetCurrentProcessId(),
        GetUniqueID(), Scan->GetUniqueID(), Reset->GetUniqueID(), Swap->GetUniqueID(), Signal->GetUniqueID(),
        PercentLabel->GetUniqueID(), CountLabel->GetUniqueID(), LastResult, static_cast<double>(Signal->GetPercent()),
        Scan->GetIsEnabled() ? 1 : 0, *QuoteText(PercentLabel.Get()), *QuoteText(CountLabel.Get()),
        *QuoteText(Headline.Get()), *QuoteText(Status.Get()), *QuoteText(Sector.Get()), *QuoteText(ScanLabel.Get()),
        *QuoteText(ResetLabel.Get()), *QuoteText(ModuleLabel.Get()), *QuoteText(SwapLabel.Get()));
    Record += ReadActorFields(GetWorld());
    if ((Index >= 11 && Index <= 16) || Index == 29)
    {
        const FString External = FString::FromInt(Index) + ReadScriptFields(ExternalProbe.Get()) +
                                 ReadRuntimeComponentFields(ExternalProbe.Get()) + TEXT("\n");
        FFileHelper::SaveStringToFile(External, *(ProbeDir / TEXT("external.csv")),
                                      FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(),
                                      FILEWRITE_Append);
    }
    FScreenshotRequest::RequestScreenshot(Stem + TEXT(".png"), true, false);
    FFileHelper::SaveStringToFile(Record, *(Stem + TEXT(".csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    ++ProbeStep;
    WaitFrames = 3;
}
