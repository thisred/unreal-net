#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetFunctionTest.h"
#include "UnrealNetReflection.h"

#include "Editor.h"
#include "Components/SceneComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "OrbitManagedActor.h"
#include "OrbitBlueprintObject.h"
#include "OrbitScriptComponent.h"
#include "Tests/AutomationEditorCommon.h"
#include "ToolMenus.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

FString CheckDynamicHierarchy(AActor* Owner, int32 Revision, int32 Visit);
FString CheckDynamicPlayers(UWorld* World, int32 Revision, int32 Visit);
FString CheckPlayerLayouts(bool bUpdated, bool bSaved);
FString CheckDynamicReferences(UObject* Hub, int32 Revision, int32 Visit);
namespace UnrealNetReferenceFixture { bool CheckPreviewStruct(UObject* Hub, bool bAfter); }
namespace UnrealNetSavedComponents { bool CheckMetadata(UClass* Type, bool bScene, bool bUpdated); }

namespace
{
bool CheckUnrealNetMenu(FAutomationTestBase& Test)
{
    if (!UToolMenus::IsToolMenuUIEnabled())
    {
        Test.AddInfo(TEXT("ToolMenus UI disabled. Checking C# actions directly."));
        return true;
    }
    UToolMenu* Menu = UToolMenus::Get()->FindMenu(TEXT("LevelEditor.MainMenu.Tools"));
    const FToolMenuSection* Section = Menu ? Menu->FindSection(TEXT("UnrealNet")) : nullptr;
    if (!Section)
    {
        Test.AddError(TEXT("Missing UnrealNet section in LevelEditor.MainMenu.Tools."));
        return false;
    }
    for (const TCHAR* Name :
         {TEXT("UnrealNet.CreateActor"), TEXT("UnrealNet.OpenProject"), TEXT("UnrealNet.Compile"),
          TEXT("UnrealNet.Manual"), TEXT("UnrealNet.Restore"), TEXT("UnrealNet.Preview"), TEXT("UnrealNet.Persist"),
          TEXT("UnrealNet.Browser"), TEXT("UnrealNet.AutoCompile")})
    {
        if (!Section->FindEntry(Name))
        {
            Test.AddError(FString::Printf(TEXT("Missing menu entry %s"), Name));
            return false;
        }
    }
    UToolMenu* Manual = UToolMenus::Get()->FindMenu(TEXT("LevelEditor.MainMenu.Tools.UnrealNet.Manual"));
    const FToolMenuSection* Overrides = Manual ? Manual->FindSection(TEXT("UnrealNet")) : nullptr;
    if (!Overrides || !Overrides->FindEntry(TEXT("UnrealNet.Methods")) || !Overrides->FindEntry(TEXT("UnrealNet.Patch")) ||
        Section->FindEntry(TEXT("UnrealNet.Methods")) || Section->FindEntry(TEXT("UnrealNet.Patch")))
    {
        Test.AddError(TEXT("Expected both C# update overrides in the Manual submenu only."));
        return false;
    }
    Test.AddInfo(TEXT("Found all ten C# actions in the Tools menu."));
    return true;
}

// Use reflection only. Ordinary editor projects do not declare the optional test classes.
FString CheckBeaconInheritance(AActor* Owner, int32 Revision, int32 Visit)
{
    UClass* Parent = Owner->GetClass()->GetSuperClass();
    UClass* Root = Parent ? Parent->GetSuperClass() : nullptr;
    if (!Root || Root->GetName() != TEXT("BeaconBase") || !Root->HasAnyClassFlags(CLASS_Abstract) ||
        Parent->GetName() != TEXT("BeaconUnit") || FKismetEditorUtilities::CanCreateBlueprintOfClass(Root) ||
        !FKismetEditorUtilities::CanCreateBlueprintOfClass(Parent))
        return TEXT("Expected a Blueprintable BeaconUnit derived from an abstract BeaconBase.");

    UFunction* Read = Owner->FindFunction(TEXT("ReadBeacon"));
    if (!Read || Read->GetOuter() != Root || Read->NumParms != 2 || !Read->HasAnyFunctionFlags(FUNC_BlueprintCallable))
        return TEXT("ReadBeacon must be declared only on the abstract C# base.");
    const auto* Bonus = FindFProperty<FIntProperty>(Read, TEXT("Bonus"));
    const auto* Value = CastField<FIntProperty>(Read->GetReturnProperty());
    if (!Bonus || !Value)
        return TEXT("Incorrect ReadBeacon parameter or return type.");
    FStructOnScope Args(Read);
    Bonus->SetPropertyValue_InContainer(Args.GetStructMemory(), 7);
    Owner->ProcessEvent(Read, Args.GetStructMemory());
    if (Value->GetPropertyValue_InContainer(Args.GetStructMemory()) != 29 + Visit + 7 + 100 * Revision)
        return TEXT("ReadBeacon did not dispatch through the derived C# overrides in the active DLL.");
    return {};
}

FString CheckBatteryEvent(UActorComponent* Battery, int32 Revision, int32 Visit)
{
    UFunction* Read = Battery->FindFunction(TEXT("ReadPowerLabel"));
    if (!Read || Read->GetOuter()->GetFName() != TEXT("PowerSource") || !Read->HasAnyFunctionFlags(FUNC_BlueprintEvent))
        return TEXT("Missing inherited BlueprintNativeEvent on the battery.");
    const auto* Prefix = FindFProperty<FStrProperty>(Read, TEXT("Prefix"));
    const auto* Amount = FindFProperty<FIntProperty>(Read, TEXT("Amount"));
    const auto* Label = CastField<FStrProperty>(Read->GetReturnProperty());
    if (!Prefix || !Amount || !Amount->HasAllPropertyFlags(CPF_OutParm | CPF_ReferenceParm) || !Label)
        return TEXT("Incorrect ReadPowerLabel signature.");
    FStructOnScope Args(Read);
    Prefix->SetPropertyValue_InContainer(Args.GetStructMemory(), TEXT("test"));
    Amount->SetPropertyValue_InContainer(Args.GetStructMemory(), 9);
    Battery->ProcessEvent(Read, Args.GetStructMemory());
    const int32 Charge = 17 + Visit;
    const int32 Gain = 3 + Visit;
    if (Label->GetPropertyValue_InContainer(Args.GetStructMemory()) != FString::Printf(TEXT("test/%d/battery"), Charge) ||
        Amount->GetPropertyValue_InContainer(Args.GetStructMemory()) != 9 + Charge + Gain + 100 * Revision)
        return TEXT("The component event did not dispatch to the active C# override.");
    return {};
}

FString CheckComponentPicker(UActorComponent* Child, UActorComponent* Display)
{
    UFunction* Request = Child->FindFunction(TEXT("RequestPart"));
    const auto* Candidate = Request ? FindFProperty<FObjectProperty>(Request, TEXT("Candidate")) : nullptr;
    const auto* Result = Request ? CastField<FObjectProperty>(Request->GetReturnProperty()) : nullptr;
    if (!Candidate || !Result || Candidate->PropertyClass != Display->GetClass()->GetSuperClass() ||
        Result->PropertyClass != Candidate->PropertyClass)
        return TEXT("Expected the abstract BeaconPart type for both RequestPart pins.");
    FStructOnScope Args(Request);
    Candidate->SetObjectPropertyValue_InContainer(Args.GetStructMemory(), Display);
    Child->ProcessEvent(Request, Args.GetStructMemory());
    if (Result->GetObjectPropertyValue_InContainer(Args.GetStructMemory()) != Display)
        return TEXT("Typed component identity was lost in the C# -> Blueprint array -> C# call.");
    return {};
}

FString CheckComponentDelegate(UActorComponent* Battery, UActorComponent* Display, int32 Revision, int32 Visit)
{
    const auto* Event = FindFProperty<FMulticastDelegateProperty>(Battery->GetClass(), TEXT("PowerRouted"));
    const auto* Receipt = FindFProperty<FIntProperty>(Battery->GetClass(), TEXT("LastRoute"));
    UFunction* Handler = Battery->FindFunction(TEXT("ReceiveRoute"));
    if (!Event || !Event->HasAnyPropertyFlags(CPF_BlueprintAssignable) || !Event->SignatureFunction ||
        !Handler || !Handler->IsSignatureCompatibleWith(Event->SignatureFunction) || !Receipt)
        return TEXT("Missing PowerRouted delegate or compatible listener.");
    const auto* Supply = FindFProperty<FObjectProperty>(Event->SignatureFunction, TEXT("Supply"));
    const auto* Part = FindFProperty<FObjectProperty>(Event->SignatureFunction, TEXT("Part"));
    if (!Supply || Supply->PropertyClass != Battery->GetClass()->GetSuperClass() ||
        !Part || Part->PropertyClass != Display->GetClass()->GetSuperClass())
        return TEXT("PowerRouted lost an abstract component pin.");
    FScriptDelegate Listener;
    Listener.BindUFunction(Battery, Handler->GetFName());
    if (Visit == 1) Event->AddDelegate(Listener, Battery);
    Receipt->SetPropertyValue_InContainer(Battery, 0);
    const FString Error = CheckBatteryEvent(Battery, Revision, Visit);
    if (Visit == 3) Event->RemoveDelegate(Listener, Battery);
    if (!Error.IsEmpty()) return Error;
    if (Receipt->GetPropertyValue_InContainer(Battery) != Revision)
        return TEXT("The retained component delegate did not reach the current DLL with both scripts.");
    return {};
}

FString CheckManagedComponents(AActor* Owner, int32 Revision, int32 Visit)
{
    auto FindDefault = [Owner](const TCHAR* Name)
    {
        const auto* Property = FindFProperty<FObjectProperty>(Owner->GetClass(), Name);
        return Property ? Cast<UActorComponent>(Property->GetObjectPropertyValue_InContainer(Owner)) : nullptr;
    };
    UActorComponent* Battery = FindDefault(TEXT("Battery"));
    UActorComponent* Display = FindDefault(TEXT("Display"));
    if (!IsValid(Battery) || !IsValid(Display) || Battery->IsA<USceneComponent>() || !Display->IsA<USceneComponent>())
        return TEXT("Expected a logic component and a scene component on the Beacon.");
    for (UActorComponent* Component : {Battery, Display})
    {
        UClass* Class = Component->GetClass();
        if (Component->GetOwner() != Owner || !Class->HasMetaData(TEXT("BlueprintSpawnableComponent")) ||
            !FKismetEditorUtilities::CanCreateBlueprintOfClass(Class))
            return TEXT("Expected Blueprintable, spawnable components on the current Actor.");
        if (Visit == 1)
        {
            UPackage* Outer = GetTransientPackage();
            const auto Name = MakeUniqueObjectName(Outer, UBlueprint::StaticClass(), TEXT("BP_ManagedPart"));
            TStrongObjectPtr<UBlueprint> Child(FKismetEditorUtilities::CreateBlueprint(Class, Outer, Name, BPTYPE_Normal));
            if (!Child.IsValid()) return TEXT("Could not create a Blueprint derived from a managed component.");
            Child->SetFlags(RF_Transient);
            Child->ClearFlags(RF_Standalone);
            FString Error;
            if (Component == Battery && !UnrealNetFunctionTest::AddComponentPicker(Class, Child.Get(), Error))
                return Error;
            FKismetEditorUtilities::CompileBlueprint(Child.Get(), EBlueprintCompileOptions::SkipSave);
            if (Child->Status == BS_Error || !Child->GeneratedClass || Child->GeneratedClass->GetSuperClass() != Class)
                return TEXT("Could not compile the managed component Blueprint.");

            // Enter through UE registration, independently of the managed AddComponent path.
            auto* Instance = NewObject<UActorComponent>(Owner, Child->GeneratedClass, NAME_None, RF_Transient);
            Owner->AddInstanceComponent(Instance);
            if (auto* Scene = Cast<USceneComponent>(Instance))
                Scene->SetupAttachment(Owner->GetRootComponent());
            Instance->RegisterComponent();
            const auto* Binding = FOrbitComponentBinding::From(Instance);
            if (!Instance->HasBegunPlay() || !Binding || !Binding->IsScriptBound())
                Error = TEXT("The Blueprint component did not start its inherited C# script.");
            else if (Component == Battery)
            {
                Error = CheckBatteryEvent(Instance, Revision, 0);
                if (Error.IsEmpty()) Error = CheckComponentPicker(Instance, Display);
            }
            Instance->DestroyComponent();
            if (!Error.IsEmpty()) return Error;
        }
    }
    return CheckComponentDelegate(Battery, Display, Revision, Visit);
}

UClass* DynamicFixtureClass(const TCHAR* Name)
{
    return FUnrealNetReflection::Find(FString(FApp::GetProjectName()) + TEXT(".") + Name);
}

FString CheckDynamicCalls(UObject* Receiver, FName Method, FName Signal, FName HandlerName, int32 Revision, int32 Visit)
{
    UClass* Class = Receiver->GetClass();
    const auto* Event = FindFProperty<FMulticastDelegateProperty>(Class, Signal);
    const auto* Receipt = FindFProperty<FIntProperty>(Class, TEXT("LastReceipt"));
    UFunction* Handler = Receiver->FindFunction(HandlerName);
    UFunction* Add = Receiver->FindFunction(Method);
    const auto* Delta = Add ? FindFProperty<FIntProperty>(Add, TEXT("Delta")) : nullptr;
    const auto* Result = Add ? CastField<FIntProperty>(Add->GetReturnProperty()) : nullptr;
    if (!Delta || !Result || !Receipt || !Event || !Event->SignatureFunction ||
        !Handler || !Handler->IsSignatureCompatibleWith(Event->SignatureFunction))
        return TEXT("Missing dynamic UFunction or multicast signature.");
    FScriptDelegate Listener;
    Listener.BindUFunction(Receiver, Handler->GetFName());
    if (Visit == 1) Event->AddDelegate(Listener, Receiver);
    FStructOnScope Args(Add);
    Delta->SetPropertyValue_InContainer(Args.GetStructMemory(), 1);
    Receiver->ProcessEvent(Add, Args.GetStructMemory());
    if (Visit == 3) Event->RemoveDelegate(Listener, Receiver);
    if (Result->GetPropertyValue_InContainer(Args.GetStructMemory()) != 17 + Visit + 100 * Revision ||
        Receipt->GetPropertyValue_InContainer(Receiver) != 17 + Visit)
        return TEXT("Dynamic calls or delegate did not reach the active DLL.");
    return {};
}

FString CheckDynamicComponents(AActor* Owner, int32 Revision, int32 Visit)
{
    UClass* Class = DynamicFixtureClass(TEXT("UDcBattery"));
    UClass* MountClass = DynamicFixtureClass(TEXT("UDcMount"));
    if (!Class || !MountClass) return TEXT("Missing dynamic component classes.");
    UActorComponent* Battery = Owner->FindComponentByClass(Class);
    USceneComponent* Mount = Cast<USceneComponent>(Owner->FindComponentByClass(MountClass));
    if (!Battery || Battery->IsA<USceneComponent>() || !Mount || Mount->GetAttachParent() != Owner->GetRootComponent())
        return TEXT("The dynamic components were not registered on the Beacon.");
    return CheckDynamicCalls(Battery, TEXT("AddCharge"), TEXT("ChargeChanged"), TEXT("ReceiveCharge"), Revision, Visit);
}

UObject* RetainedObject(AActor* Owner)
{
    const auto* State = Owner ? FindFProperty<FObjectProperty>(Owner->GetClass(), TEXT("RetainedState")) : nullptr;
    return State ? State->GetObjectPropertyValue_InContainer(Owner) : nullptr;
}

FString CheckFriendCalls(AActor* Owner, int32 Revision, int32 Visit)
{
    const auto* State = FindFProperty<FObjectProperty>(Owner->GetClass(), TEXT("RetainedState"));
    UObject* Friend = State ? State->GetObjectPropertyValue_InContainer(Owner) : nullptr;
    if (!IsValid(Friend))
        return TEXT("Missing the retained UObject for ProcessEvent.");
    UClass* Parent = State->PropertyClass;
    UClass* Root = Parent->GetSuperClass();
    if (Friend->GetClass()->GetSuperClass() != Parent || !Root || !Root->HasAnyClassFlags(CLASS_Abstract) ||
        Root->GetName() != TEXT("Relationship") || FKismetEditorUtilities::CanCreateBlueprintOfClass(Root))
        return TEXT("Expected PriorityFriend : FriendState : abstract Relationship.");

    UFunction* Score = Friend->FindFunction(TEXT("FriendScore"));
    UFunction* Describe = Friend->FindFunction(TEXT("DescribeFriend"));
    if (!Score || Score->NumParms != 2 || !Score->HasAnyFunctionFlags(FUNC_BlueprintCallable) ||
        !Describe || Describe->NumParms != 4 || !Describe->HasAnyFunctionFlags(FUNC_BlueprintCallable))
        return TEXT("Missing simple or framed BlueprintCallable UFunction on UFriendState.");

    const auto* Bonus = FindFProperty<FIntProperty>(Score, TEXT("Bonus"));
    const auto* Points = CastField<FIntProperty>(Score->GetReturnProperty());
    if (!Bonus || !Points || Score->GetOuter() != Root || Describe->GetOuter() != Parent)
        return TEXT("Inherited functions must be declared once, on their original classes.");
    const int32 Expected = 1000 * Revision + 100 + Visit + 25;
    FStructOnScope ScoreArgs(Score);
    Bonus->SetPropertyValue_InContainer(ScoreArgs.GetStructMemory(), 7);
    Friend->ProcessEvent(Score, ScoreArgs.GetStructMemory());
    if (Points->GetPropertyValue_InContainer(ScoreArgs.GetStructMemory()) != Expected + 7)
        return TEXT("FriendScore failed to call the active DLL on the retained UObject.");

    const auto* Prefix = FindFProperty<FStrProperty>(Describe, TEXT("Prefix"));
    const auto* Total = FindFProperty<FIntProperty>(Describe, TEXT("Total"));
    const auto* Peer = FindFProperty<FObjectProperty>(Describe, TEXT("Peer"));
    const auto* Summary = CastField<FStrProperty>(Describe->GetReturnProperty());
    if (!Prefix || !Total || !Total->HasAllPropertyFlags(CPF_OutParm | CPF_ReferenceParm) ||
        !Peer || Peer->PropertyClass != State->PropertyClass || !Peer->HasAnyPropertyFlags(CPF_OutParm) ||
        Peer->HasAnyPropertyFlags(CPF_ReferenceParm) || !Summary)
        return TEXT("Incorrect DescribeFriend signature or ref/out flags.");

    const auto* Signal = FindFProperty<FMulticastDelegateProperty>(Friend->GetClass(), TEXT("FriendScored"));
    const auto* Receipt = FindFProperty<FIntProperty>(Friend->GetClass(), TEXT("LastSignal"));
    UFunction* Handler = Friend->FindFunction(TEXT("ReceiveScore"));
    if (!Signal || !Signal->HasAnyPropertyFlags(CPF_BlueprintAssignable) || !Signal->SignatureFunction ||
        !Handler || !Handler->IsSignatureCompatibleWith(Signal->SignatureFunction) || !Receipt)
        return TEXT("Missing the assignable FriendScored delegate or compatible ReceiveScore listener.");
    const auto* Source = FindFProperty<FObjectProperty>(Signal->SignatureFunction, TEXT("Source"));
    const auto* Witness = FindFProperty<FObjectProperty>(Signal->SignatureFunction, TEXT("Witness"));
    if (!Witness || !Witness->PropertyClass || Witness->PropertyClass->GetName() != TEXT("BeaconBase") ||
        !Owner->IsA(Witness->PropertyClass))
        return TEXT("Missing the abstract BeaconBase pin on the multicast delegate.");
    if (!Source || Source->PropertyClass != State->PropertyClass || State->PropertyClass == UObject::StaticClass())
        return TEXT("Expected a concrete FriendState pin on the event, listener and delegate.");

    FStructOnScope DescribeArgs(Describe);
    uint8* Data = DescribeArgs.GetStructMemory();
    const FString Label(TEXT("\u597D\u53CB"));
    Prefix->SetPropertyValue_InContainer(Data, Label);
    Total->SetPropertyValue_InContainer(Data, -9);
    Receipt->SetPropertyValue_InContainer(Friend, 0);
    FScriptDelegate Listener;
    Listener.BindUFunction(Friend, Handler->GetFName());
    // Bind once. The same native subscription must invoke the new DLL after each replacement.
    if (Visit == 1)
        Signal->AddDelegate(Listener, Friend);
    Friend->ProcessEvent(Describe, Data);
    if (Visit == 3)
        Signal->RemoveDelegate(Listener, Friend);
    if (Total->GetPropertyValue_InContainer(Data) != Expected - 9 + 5 ||
        Peer->GetObjectPropertyValue_InContainer(Data) != Friend ||
        Summary->GetPropertyValue_InContainer(Data) != TEXT("VIP/") + Label + FString::Printf(TEXT("/%d/ok"), Visit))
        return TEXT("DescribeFriend lost its return value, ref/out arguments or managed proxy.");
    if (Receipt->GetPropertyValue_InContainer(Friend) != Expected - 9 + 5)
        return TEXT("FriendScored did not reach the current DLL with the original UObject.");
    return {};
}

class FUnrealNetPlayReloadCommand final : public IAutomationLatentCommand
{
    enum class EPhase
    {
        Compile,
        Recompile,
        BeginPlay,
        Patch,
        Restore,
        Stop,
        Restart,
        Finish,
        Create
    };

    FAutomationTestBase& Test;
    UClass* BeaconClass;
    UClass* ProbeClass;
    FString CreateName;
    TWeakObjectPtr<AActor> Beacon;
    TWeakObjectPtr<AActor> Probe;
    TWeakObjectPtr<AActor> CollectedFor;
    TStrongObjectPtr<UBlueprint> RulesBlueprint;
    TWeakObjectPtr<AActor> PreviewOwner;
    const bool bReferences = FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicReferences"));
    const bool bPlayers = FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicPlayers"));
    EPhase Phase = EPhase::Compile;
    double Deadline = FPlatformTime::Seconds() + 90.0;

    bool RecompileFixture(bool bObject, bool bHierarchy, UClass* Class, const FIntProperty* Value)
    {
        if (!Value || Class->FindPropertyByName(TEXT("Capacity")) ||
            Value->GetPropertyValue_InContainer(Class->GetDefaultObject()) != 17)
            return Fail(TEXT("The first editor compile did not register the initial class layout."));
        FActorSpawnParameters Params;
        Params.ObjectFlags = RF_Transient;
        Params.bCreateActorPackage = false;
        UWorld* World = GEditor->GetEditorWorldContext().World();
        PreviewOwner = World->SpawnActor<AActor>(bObject ? BeaconClass : AActor::StaticClass(), Params);
        if (!PreviewOwner.IsValid()) return Fail(TEXT("Could not spawn the preview owner."));
        if (bObject)
        {
            const auto* State = FindFProperty<FObjectProperty>(BeaconClass, TEXT("RetainedState"));
            if (!Class->IsChildOf<UOrbitBlueprintObject>() || !State || State->PropertyClass != UObject::StaticClass())
                return Fail(TEXT("Expected an editor-created wallet and a generic UObject reference."));
            auto* Wallet = NewObject<UObject>(PreviewOwner.Get(), Class, TEXT("PreviewWallet"), RF_Transient);
            Value->SetPropertyValue_InContainer(Wallet, 73);
            if (bReferences)
            {
                const auto* Peer = FindFProperty<FObjectProperty>(Class, TEXT("Peer"));
                if (!Peer || Peer->PropertyClass != Class) return Fail(TEXT("Missing typed self reference."));
                Peer->SetObjectPropertyValue_InContainer(Wallet, Wallet);
                if (!UnrealNetReferenceFixture::CheckPreviewStruct(Wallet, false))
                    return Fail(TEXT("Missing typed preview struct before migration."));
            }
            if (bHierarchy)
            {
                auto* Bonus = FindFProperty<FIntProperty>(Class, TEXT("Bonus"));
                if (!Bonus || Bonus->GetOwnerClass() != Class || Value->GetOwnerClass() != Class->GetSuperClass())
                    return Fail(TEXT("The child must declare Bonus and inherit Points."));
                Bonus->SetPropertyValue_InContainer(Wallet, 29);
                auto* History = FindFProperty<FArrayProperty>(Class, TEXT("History"));
                if (!History || !History->Inner->IsA<FIntProperty>())
                    return Fail(TEXT("Missing the array declared on the child."));
                FScriptArrayHelper Values(History, History->ContainerPtrToValuePtr<void>(Wallet));
                const int32 Entry = Values.AddValue();
                CastFieldChecked<FIntProperty>(History->Inner)->SetPropertyValue(Values.GetRawPtr(Entry), 91);
            }
            State->SetObjectPropertyValue_InContainer(PreviewOwner.Get(), Wallet);
        }
        else
        {
            UClass* Mount = DynamicFixtureClass(TEXT("UDcMount"));
            if (!Mount || !Mount->IsChildOf<UOrbitScriptSceneComponent>() || !Class->IsChildOf<UOrbitScriptComponent>())
                return Fail(TEXT("The first editor compile did not register both component classes."));
            auto* Battery = NewObject<UActorComponent>(PreviewOwner.Get(), Class, TEXT("PreviewBattery"), RF_Transient);
            PreviewOwner->AddInstanceComponent(Battery);
            Battery->RegisterComponent();
            Value->SetPropertyValue_InContainer(Battery, 73);
        }
        return RecompileSource(bReferences ? TEXT("DynamicReferences.cs") : bHierarchy ? TEXT("DynamicHierarchy.cs") :
                               bObject ? TEXT("DynamicObjects.cs") : TEXT("DynamicComponents.cs"));
    }

    bool RecompileSource(const TCHAR* Filename)
    {
        const FString Source = FPaths::ProjectDir() / TEXT("Managed") / Filename;
        if (IFileManager::Get().Copy(*Source, *(Source + TEXT(".next"))) != COPY_OK ||
            !FUnrealNetActions::Start(TEXT("compile")))
            return Fail(TEXT("The dynamic recompile did not start."));
        return Advance(EPhase::Recompile);
    }

    bool PrepareObjectOverrides(FString& Error)
    {
        UClass* Parent = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.FriendRules"));
        if (!Parent || !FKismetEditorUtilities::CanCreateBlueprintOfClass(Parent))
        {
            Error = TEXT("UFriendRules must be a Blueprintable UObject.");
            return false;
        }
        UPackage* Outer = GetTransientPackage();
        FName Name = MakeUniqueObjectName(Outer, UBlueprint::StaticClass(), TEXT("BP_OrbitFriendRules"));
        RulesBlueprint.Reset(FKismetEditorUtilities::CreateBlueprint(Parent, Outer, Name, BPTYPE_Normal));
        if (!RulesBlueprint.IsValid())
        {
            Error = TEXT("Could not create the UObject child Blueprint.");
            return false;
        }
        RulesBlueprint->SetFlags(RF_Transient);
        RulesBlueprint->ClearFlags(RF_Standalone);
        if (!UnrealNetFunctionTest::AddOverrides(Parent, RulesBlueprint.Get(), Error) ||
            !UnrealNetFunctionTest::AddRulePicker(Parent, RulesBlueprint.Get(), Error))
            return false;
        FKismetEditorUtilities::CompileBlueprint(RulesBlueprint.Get(), EBlueprintCompileOptions::SkipSave);
        if (!RulesBlueprint->GeneratedClass || RulesBlueprint->Status == BS_Error)
        {
            Error = TEXT("Could not compile UObject event overrides.");
            return false;
        }
        return true;
    }

    bool CheckObjectOverrides(AActor* Owner, int32 Revision, int32 Visit, FString& Error)
    {
        const auto* Base = FindFProperty<FObjectProperty>(BeaconClass, TEXT("BaseRules"));
        const auto* Child = FindFProperty<FObjectProperty>(BeaconClass, TEXT("ChildRules"));
        if (!RulesBlueprint.IsValid() || !Base || !Child ||
            Base->PropertyClass != RulesBlueprint->ParentClass || Child->PropertyClass != RulesBlueprint->ParentClass)
        {
            Error = TEXT("Missing typed UFriendRules properties.");
            return false;
        }
        if (Visit == 1)
        {
            // Enter the managed registry through a UE call, without C# NewObject or a prior property read.
            Base->SetObjectPropertyValue_InContainer(Owner, NewObject<UObject>(Owner, Base->PropertyClass, NAME_None, RF_Transient));
            Child->SetObjectPropertyValue_InContainer(Owner, NewObject<UObject>(Owner, RulesBlueprint->GeneratedClass, NAME_None, RF_Transient));
        }
        UObject* Original = Base->GetObjectPropertyValue_InContainer(Owner);
        UObject* Derived = Child->GetObjectPropertyValue_InContainer(Owner);
        if (!UnrealNetFunctionTest::Verify(Original, Derived, Revision, Error))
            return false;
        UFunction* Request = Derived->FindFunction(TEXT("RequestRule"));
        const auto* Input = Request ? FindFProperty<FObjectProperty>(Request, TEXT("Alternative")) : nullptr;
        const auto* Output = Request ? CastField<FObjectProperty>(Request->GetReturnProperty()) : nullptr;
        if (!Input || Input->PropertyClass != Base->PropertyClass || !Output || Output->PropertyClass != Base->PropertyClass)
        {
            Error = TEXT("Expected concrete FriendRules input and result on RequestRule.");
            return false;
        }
        FStructOnScope Arguments(Request);
        Input->SetObjectPropertyValue_InContainer(Arguments.GetStructMemory(), Original);
        Derived->ProcessEvent(Request, Arguments.GetStructMemory());
        if (Output->GetObjectPropertyValue_InContainer(Arguments.GetStructMemory()) != (Revision == 1 ? Derived : Original))
        {
            Error = TEXT("The typed Blueprint array did not return the expected rule for the active DLL.");
            return false;
        }
        UFunction* RequestBeacon = Derived->FindFunction(TEXT("RequestBeacon"));
        const auto* Candidate = RequestBeacon ? FindFProperty<FObjectProperty>(RequestBeacon, TEXT("Candidate")) : nullptr;
        const auto* Result = RequestBeacon ? CastField<FObjectProperty>(RequestBeacon->GetReturnProperty()) : nullptr;
        UClass* BeaconBase = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.BeaconBase"));
        if (!Candidate || !Result || !BeaconBase || Candidate->PropertyClass != BeaconBase ||
            Result->PropertyClass != BeaconBase || !Owner->IsA(BeaconBase))
        {
            Error = TEXT("Expected BeaconBase input and result on RequestBeacon.");
            return false;
        }
        FStructOnScope BeaconArgs(RequestBeacon);
        Candidate->SetObjectPropertyValue_InContainer(BeaconArgs.GetStructMemory(), Owner);
        Derived->ProcessEvent(RequestBeacon, BeaconArgs.GetStructMemory());
        if (Result->GetObjectPropertyValue_InContainer(BeaconArgs.GetStructMemory()) != Owner)
        {
            Error = TEXT("The Blueprint Actor array did not return the original derived Beacon.");
            return false;
        }
        return true;
    }

    bool Advance(EPhase Next)
    {
        Phase = Next;
        Deadline = FPlatformTime::Seconds() + 90.0;
        return false;
    }

    bool Fail(const FString& Reason)
    {
        Test.AddError(Reason);
        if (GEditor->IsPlaySessionInProgress())
        {
            FEndPlayMapCommand().Update();
        }
        return true;
    }

    bool ObserveBeacon(UWorld* World)
    {
        if (!World || World->WorldType != EWorldType::PIE || !World->HasBegunPlay())
        {
            return false;
        }
        TActorIterator<AActor> It(World, BeaconClass);
        if (!It)
        {
            return Fail(TEXT("The sample entry did not spawn its Beacon."));
        }
        AActor* Current = *It;
        if (FParse::Param(FCommandLine::Get(), TEXT("UnrealNetManagedSpawn")))
        {
            const auto* Energy = FindFProperty<FIntProperty>(BeaconClass, TEXT("EditorEnergy"));
            if (!Energy || Energy->GetPropertyValue_InContainer(Current) != 13)
                return Fail(TEXT("The spawned Beacon did not inherit EditorEnergy=13."));
        }
        ++It;
        if (It)
        {
            return Fail(TEXT("Unexpected duplicate Beacon in PIE."));
        }
        if (Phase == EPhase::BeginPlay)
        {
            Beacon = Current;
        }
        else if (Phase == EPhase::Restart)
        {
            if (Beacon.HasSameIndexAndSerialNumber(TWeakObjectPtr<AActor>(Current)))
            {
                return Fail(TEXT("Second PIE session reused the original Beacon."));
            }
        }
        else if (Current != Beacon.Get())
        {
            return Fail(TEXT("Reload replaced the native Beacon."));
        }

        const FIntProperty* Distance = FindFProperty<FIntProperty>(BeaconClass, TEXT("DistanceMoved"));
        if (!Distance)
        {
            return Fail(TEXT("Missing reflected DistanceMoved property."));
        }
        const int32 Expected = Phase == EPhase::Patch ? 35 : Phase == EPhase::Restore ? 45 : 10;
        const int32 Moved = Distance->GetPropertyValue_InContainer(Current);
        const double X = Current->GetActorLocation().X;
        if (FParse::Param(FCommandLine::Get(), TEXT("UnrealNetObjectGC")) && CollectedFor.Get() != Current)
        {
            const auto* State = FindFProperty<FObjectProperty>(BeaconClass, TEXT("RetainedState"));
            if (!State)
                return Fail(TEXT("Missing the reflected UObject retention property."));
            TWeakObjectPtr<UObject> Friend = State->GetObjectPropertyValue_InContainer(Current);
            if (!Friend.IsValid())
                return false;
            CollectedFor = Current;
            CollectGarbage(RF_NoFlags, true);
            if (!Friend.IsValid() || State->GetObjectPropertyValue_InContainer(Current) != Friend.Get())
                return Fail(TEXT("A live UPROPERTY failed to retain its UObject across collection."));
            Test.AddInfo(TEXT("Collected unowned objects while the Beacon retained its UObject."));
            return false;
        }
        // The sample awaits the next UE frame before writing either value.
        const int32 Previous = Phase == EPhase::Patch ? 10 : Phase == EPhase::Restore ? 35 : 0;
        if (Moved == Previous && X == 100.0 + Previous)
        {
            return false;
        }
        if (Moved != Expected || X != 100.0 + Expected)
        {
            return Fail(FString::Printf(TEXT("Beacon expected X=%d DistanceMoved=%d, observed X=%g DistanceMoved=%d"),
                                        100 + Expected, Expected, X, Moved));
        }
        Test.AddInfo(FString::Printf(TEXT("PIE %s Beacon %u X=%g DistanceMoved=%d"),
                                     Phase == EPhase::Restart ? TEXT("restarted") : TEXT("running"),
                                     Current->GetUniqueID(), X, Moved));

        const int32 Revision = Phase == EPhase::Patch ? 2 : 1;
        const int32 Visit = Phase == EPhase::Patch ? 2 : Phase == EPhase::Restore ? 3 : 1;
        if (bPlayers)
        {
            const FString Error = CheckDynamicPlayers(World, Revision, Visit);
            if (!Error.IsEmpty()) return Fail(Error);
            Test.AddInfo(FString::Printf(TEXT("Dynamic players V%d visit %d"), Revision, Visit));
        }
        if (bReferences)
        {
            const FString Error = CheckDynamicReferences(RetainedObject(Current), Revision, Visit);
            if (!Error.IsEmpty()) return Fail(Error);
            Test.AddInfo(FString::Printf(TEXT("Dynamic references V%d visit %d"), Revision, Visit));
        }
        if (FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicHierarchy")))
        {
            const FString Error = CheckDynamicHierarchy(Current, Revision, Visit);
            if (!Error.IsEmpty()) return Fail(Error);
            Test.AddInfo(FString::Printf(TEXT("Dynamic hierarchy V%d visit %d"), Revision, Visit));
        }
        if (FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicObjects")))
        {
            UObject* Wallet = RetainedObject(Current);
            if (!IsValid(Wallet) || Wallet->GetClass() != DynamicFixtureClass(TEXT("UOdWallet")) ||
                Wallet->GetWorld() != World)
                return Fail(TEXT("World.NewObject did not retain the registered dynamic UObject in the PIE world."));
            const FString Error = CheckDynamicCalls(Wallet, TEXT("Deposit"), TEXT("CoinsChanged"), TEXT("ReceiveCoins"),
                                                    Revision, Visit);
            if (!Error.IsEmpty()) return Fail(Error);
            Test.AddInfo(FString::Printf(TEXT("Dynamic UObject V%d visit %d"), Revision, Visit));
        }
        if (FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicComponents")))
        {
            const FString Error = CheckDynamicComponents(Current, Revision, Visit);
            if (!Error.IsEmpty()) return Fail(Error);
            Test.AddInfo(FString::Printf(TEXT("Dynamic components V%d visit %d"), Revision, Visit));
        }
        if (FParse::Param(FCommandLine::Get(), TEXT("UnrealNetManagedComponents")))
        {
            const FString Error = CheckManagedComponents(Current, Revision, Visit);
            if (!Error.IsEmpty()) return Fail(Error);
            Test.AddInfo(FString::Printf(TEXT("Managed component ProcessEvent, typed Blueprint array and multicast V%d visit %d"), Revision, Visit));
        }
        if (FParse::Param(FCommandLine::Get(), TEXT("UnrealNetObjectCalls")))
        {
            FString Error = CheckBeaconInheritance(Current, Revision, Visit);
            if (!Error.IsEmpty()) return Fail(Error);
            Error = CheckFriendCalls(Current, Revision, Visit);
            if (!Error.IsEmpty() || !CheckObjectOverrides(Current, Revision, Visit, Error))
                return Fail(Error);
            Test.AddInfo(FString::Printf(TEXT("UObject ProcessEvent, typed Actor and UObject Blueprint arrays and multicast V%d visit %d"), Revision, Visit));
        }

        if (ProbeClass && Phase != EPhase::Restart)
        {
            if (Phase == EPhase::BeginPlay)
            {
                if (FParse::Param(FCommandLine::Get(), TEXT("UnrealNetManagedSpawn")))
                {
                    TActorIterator<AActor> Spawned(World, ProbeClass);
                    if (!Spawned)
                        return Fail(TEXT("C# did not spawn the new dynamic class."));
                    Probe = *Spawned;
                    Test.AddInfo(TEXT("C# SpawnActor resolved the dynamic Actor created by the previous editor session."));
                }
                else
                    Probe = World->SpawnActor<AActor>(ProbeClass);
            }
            const FIntProperty* Count = FindFProperty<FIntProperty>(ProbeClass, TEXT("ActivationCount"));
            const int32 Activations = Phase == EPhase::BeginPlay ? 1 : Phase == EPhase::Patch ? 2 : 3;
            if (!Probe.IsValid() || !Count || Count->GetPropertyValue_InContainer(Probe.Get()) != Activations)
            {
                return Fail(
                    FString::Printf(TEXT("Expected %s.ActivationCount=%d"), *ProbeClass->GetName(), Activations));
            }
            Test.AddInfo(FString::Printf(TEXT("PIE %s ActivationCount=%d"), *ProbeClass->GetName(), Activations));
        }

        if (Phase == EPhase::BeginPlay)
        {
            return FUnrealNetActions::Start(TEXT("patch")) ? Advance(EPhase::Patch)
                                                           : Fail(TEXT("Patch failed to start."));
        }
        if (Phase == EPhase::Patch)
        {
            return FUnrealNetActions::Start(TEXT("restore")) ? Advance(EPhase::Restore) : Fail(TEXT("Restore failed."));
        }
        FEndPlayMapCommand().Update();
        return Advance(Phase == EPhase::Restart ? EPhase::Finish : EPhase::Stop);
    }

  public:
    FUnrealNetPlayReloadCommand(FAutomationTestBase& InTest, UClass* InBeacon, UClass* InProbe, FString InCreateName)
        : Test(InTest), BeaconClass(InBeacon), ProbeClass(InProbe), CreateName(MoveTemp(InCreateName))
    {
    }

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
        {
            return Fail(FString::Printf(TEXT("Timed out in PIE test phase %d."), static_cast<int32>(Phase)));
        }
        if (FUnrealNetActions::IsBusy())
        {
            return false;
        }
        if (!FUnrealNetActions::Succeeded())
        {
            return Fail(TEXT("C# editor action failed. See the preceding build or reload log."));
        }
        if (Phase == EPhase::Compile || Phase == EPhase::Recompile)
        {
            FString Error;
            if (FParse::Param(FCommandLine::Get(), TEXT("UnrealNetObjectCalls")) && !PrepareObjectOverrides(Error))
                return Fail(Error);
            const FString Project(FApp::GetProjectName());
            if (UClass* Current = FUnrealNetReflection::Find(Project + TEXT(".A") + Project + TEXT("Beacon")))
                BeaconClass = Current;
            if (bPlayers)
            {
                Error = CheckPlayerLayouts(Phase == EPhase::Recompile, false);
                if (!Error.IsEmpty()) return Fail(Error);
                if (Phase == EPhase::Compile)
                    return RecompileSource(TEXT("DynamicPlayers.cs"));
            }
            const bool bHierarchy = FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicHierarchy"));
            const bool bObject = bReferences || bHierarchy || FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicObjects"));
            if (bObject || FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicComponents")))
            {
                UClass* Class = DynamicFixtureClass(bReferences ? TEXT("UDrHub") : bHierarchy ? TEXT("UHiWallet") :
                    bObject ? TEXT("UOdWallet") : TEXT("UDcBattery"));
                if (!Class) return Fail(TEXT("The editor did not register the dynamic class."));
                if (!bObject)
                {
                    const bool bUpdated = Phase == EPhase::Recompile;
                    if (!UnrealNetSavedComponents::CheckMetadata(Class, false, bUpdated) ||
                        !UnrealNetSavedComponents::CheckMetadata(DynamicFixtureClass(TEXT("UDcMount")), true, bUpdated))
                        return Fail(TEXT("Unexpected reflected component metadata or edit flags."));
                }
                const auto* Value = FindFProperty<FIntProperty>(Class, bHierarchy ? TEXT("Points") :
                    bObject ? TEXT("Coins") : TEXT("Charge"));
                if (Phase == EPhase::Compile)
                    return RecompileFixture(bObject, bHierarchy, Class, Value);
                if (!PreviewOwner.IsValid()) return Fail(TEXT("Recompile lost the preview owner."));
                const auto* Capacity = FindFProperty<FIntProperty>(Class, TEXT("Capacity"));
                UObject* Instance = bObject ? RetainedObject(PreviewOwner.Get()) : PreviewOwner->FindComponentByClass(Class);
                if (!Value || !Capacity || !IsValid(Instance) || !Instance->IsA(Class) ||
                    Value->GetPropertyValue_InContainer(Instance) != 73 ||
                    Capacity->GetPropertyValue_InContainer(Instance) != 30)
                    return Fail(TEXT("Reinstancing lost the edited property or the new Capacity default."));
                if (bReferences)
                {
                    const auto* Peer = FindFProperty<FObjectProperty>(Class, TEXT("Peer"));
                    if (!Peer || Peer->PropertyClass != Class || Peer->GetObjectPropertyValue_InContainer(Instance) != Instance)
                        return Fail(TEXT("Reinstancing lost the typed self reference."));
                    if (!UnrealNetReferenceFixture::CheckPreviewStruct(Instance, true))
                        return Fail(TEXT("Recompiling a nested struct lost its self reference or new default."));
                }
                const auto* Bonus = FindFProperty<FIntProperty>(Class, TEXT("Bonus"));
                if (bHierarchy && (!Bonus || Bonus->GetPropertyValue_InContainer(Instance) != 29))
                    return Fail(TEXT("Recompiling a parent lost the value declared on its child."));
                if (bHierarchy)
                {
                    auto* History = FindFProperty<FArrayProperty>(Class, TEXT("History"));
                    auto* Added = Class->FindFunctionByName(TEXT("Available"));
                    if (!History || !History->Inner->IsA<FIntProperty>() || !Added || Added->GetOuter() != Class->GetSuperClass())
                        return Fail(TEXT("Missing child array or the new inherited function."));
                    FScriptArrayHelper Values(History, History->ContainerPtrToValuePtr<void>(Instance));
                    if (Values.Num() != 1 ||
                        CastFieldChecked<FIntProperty>(History->Inner)->GetPropertyValue(Values.GetRawPtr(0)) != 91)
                        return Fail(TEXT("Recompiling a parent lost its child's array contents."));
                }
                PreviewOwner->Destroy();
                Test.AddInfo(bReferences ? TEXT("Recompiled UDrHub with its self reference, Coins=73 and Capacity=30.") :
                             bHierarchy ? TEXT("Recompiled UHiBase with Points=73, Bonus=29 and Capacity=30.") :
                             bObject ? TEXT("Recompiled UOdWallet with Coins=73 and Capacity=30.")
                                     : TEXT("Recompiled UDcBattery with Charge=73 and Capacity=30."));
            }
            if (FParse::Param(FCommandLine::Get(), TEXT("UnrealNetManagedSpawn")))
            {
                auto* Added = FindFProperty<FIntProperty>(BeaconClass, TEXT("EditorEnergy"));
                if (!Added || Added->GetPropertyValue_InContainer(BeaconClass->GetDefaultObject()) != 13)
                    return Fail(TEXT("The original native Beacon did not acquire the new reflected field."));
                Test.AddInfo(TEXT("The native Beacon now uses an editor class with EditorEnergy=13."));
            }
            FStartPIECommand(false).Update();
            return Advance(EPhase::BeginPlay);
        }
        if (Phase == EPhase::Stop || Phase == EPhase::Finish)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
            {
                return false;
            }
            if (Phase == EPhase::Stop)
            {
                FStartPIECommand(false).Update();
                return Advance(EPhase::Restart);
            }
            if (CreateName.IsEmpty())
            {
                return true;
            }
            return FUnrealNetActions::Start(TEXT("actor"), CreateName) ? Advance(EPhase::Create)
                                                                       : Fail(TEXT("Create Actor failed to start."));
        }
        if (Phase == EPhase::Create)
        {
            const FString Source = FPaths::ProjectDir() / TEXT("Managed") / (CreateName + TEXT(".cs"));
            if (!FPaths::FileExists(Source))
            {
                return Fail(FString::Printf(TEXT("Missing C# Actor source %s"), *Source));
            }
            Test.AddInfo(FString::Printf(TEXT("Created C# Actor %s"), *Source));
            return true;
        }
        return ObserveBeacon(GEditor->PlayWorld);
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetPlayReloadTest, "UnrealNet.Editor.PlayReload",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetPlayReloadTest::RunTest(const FString&)
{
    if (!GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !CheckUnrealNetMenu(*this))
    {
        AddError(TEXT("The sample test requires an idle C# editor."));
        return false;
    }
    const FString Path = FString::Printf(TEXT("/Script/OrbitBridge.%sBeacon"), FApp::GetProjectName());
    UClass* Beacon = FindObject<UClass>(nullptr, *Path);
    if (!Beacon || !Beacon->IsChildOf(AOrbitManagedActor::StaticClass()))
    {
        AddError(FString::Printf(TEXT("Expected the sample Beacon class %s."), *Path));
        return false;
    }
    FString CreateName;
    FParse::Value(FCommandLine::Get(), TEXT("UnrealNetCreateActor="), CreateName);
    FString ProbeName;
    UClass* Probe = nullptr;
    if (FParse::Value(FCommandLine::Get(), TEXT("UnrealNetTestActor="), ProbeName))
    {
        const FString ProbePath = TEXT("/Script/OrbitBridge.") + ProbeName.RightChop(1);
        Probe = FUnrealNetReflection::Find(FString(FApp::GetProjectName()) + TEXT(".") + ProbeName);
        if (!Probe)
            Probe = FindObject<UClass>(nullptr, *ProbePath);
        if (!Probe || !Probe->IsChildOf(AOrbitManagedActor::StaticClass()))
        {
            AddError(FString::Printf(TEXT("Missing generated Actor %s."), *ProbePath));
            return false;
        }
    }
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (!Dirty.IsEmpty() || !FAutomationEditorCommonUtils::CreateNewMap())
    {
        AddError(TEXT("A clean editor map is required to run the sample PIE test."));
        return false;
    }
    if (!FUnrealNetActions::Start(TEXT("compile")))
    {
        AddError(TEXT("C# compile failed to start."));
        return false;
    }
    AddCommand(new FUnrealNetPlayReloadCommand(*this, Beacon, Probe, CreateName));
    return true;
}

namespace
{
// The template moves X only in BeginPlay and OnReload. A cached delegate reports each
// distinct method result through DistanceMoved, with the private change count in the hundreds.
class FUnrealNetMethodCommand final : public IAutomationLatentCommand
{
    enum class EPhase
    {
        Setup, Compile, Original, First, Second, NoOp, ReflectedField, NativeSelector, Cancel, Patch, Restore, Stop, Finish
    };
    using EResult = EUnrealNetCompileResult;
    FAutomationTestBase& Test;
    const FString Source;
    FString LastWritten;
    TWeakObjectPtr<AActor> Beacon;
    EPhase Phase = EPhase::Setup;
    EResult ExpectedResult = EResult::None;
    double Deadline = FPlatformTime::Seconds() + 90.0;

    bool OwnsFixture() const
    {
        FString Current;
        return !LastWritten.IsEmpty() && FFileHelper::LoadFileToString(Current, *Source) &&
               Current.Equals(LastWritten, ESearchCase::CaseSensitive);
    }

    bool Fail(const TCHAR* Reason)
    {
        Test.AddError(FString::Printf(TEXT("Method update phase %d: %s"), static_cast<int32>(Phase), Reason));
        if (GEditor->IsPlaySessionInProgress())
            FEndPlayMapCommand().Update();
        if (OwnsFixture())
            IFileManager::Get().Delete(*Source);
        return true;
    }

    bool Advance(EPhase Next, EResult Expected = EResult::None)
    {
        Phase = Next;
        ExpectedResult = Expected;
        Deadline = FPlatformTime::Seconds() + 90.0;
        if (Next == EPhase::Restore)
            return FUnrealNetActions::Start(TEXT("restore")) ? false : Fail(TEXT("Restore did not start."));
        if (Expected != EResult::None && !FUnrealNetActions::Start(TEXT("compile")))
            return Fail(TEXT("Compile C# did not start."));
        return false;
    }

    bool Edit(EPhase Next, EResult Expected, const TCHAR* Expression, const TCHAR* Member = TEXT(""))
    {
        const FString Body = FString::Printf(
            TEXT("namespace PlayLab;\n")
            TEXT("public sealed partial class APlayLabBeacon\n{\n")
            TEXT("    private int _last, _changes;\n")
            TEXT("    private System.Func<int>? _bound;\n")
            TEXT("    private int Value() { return %s; }\n")
            TEXT("%s")
            TEXT("    public override void Tick(float dt)\n    {\n")
            TEXT("        if (_bound == null) _bound = Value;\n")
            TEXT("        int current = _bound();\n")
            TEXT("        if (current != _last) { ++_changes; _last = current; }\n")
            TEXT("        DistanceMoved = 100 * _changes + current;\n")
            TEXT("    }\n}\n"), Expression, Member);
        if ((!LastWritten.IsEmpty() && !OwnsFixture()) ||
            !FFileHelper::SaveStringToFile(Body, *Source, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
                                          &IFileManager::Get(), LastWritten.IsEmpty() ? FILEWRITE_NoReplaceExisting : FILEWRITE_None))
            return Fail(TEXT("Cannot write fixture or it was changed externally."));
        LastWritten = Body;
        return Advance(Next, Expected);
    }

  public:
    FUnrealNetMethodCommand(FAutomationTestBase& InTest, FString InSource) : Test(InTest), Source(MoveTemp(InSource)) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out waiting for the expected action or Beacon state."));
        if (FUnrealNetActions::IsBusy())
            return false;
        if (Phase == EPhase::Setup)
            return Edit(EPhase::Compile, EResult::Compiled, TEXT("11"));
        const bool bRejected = ExpectedResult == EResult::StopPIE || ExpectedResult == EResult::Prepare ||
                               ExpectedResult == EResult::Cancelled;
        if (FUnrealNetActions::Succeeded() == bRejected ||
            (ExpectedResult != EResult::None && FUnrealNetActions::LastResult() != ExpectedResult))
            return Fail(TEXT("Unexpected compile result. See LogUnrealNetEditor."));
        if (Phase == EPhase::Compile)
        {
            FStartPIECommand(false).Update();
            return Advance(EPhase::Original);
        }
        if (Phase == EPhase::Stop)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            if (!OwnsFixture() || !IFileManager::Get().Delete(*Source, true))
                return Fail(TEXT("Could not remove the test fixture."));
            return Advance(EPhase::Finish, EResult::Compiled);
        }
        if (Phase == EPhase::Finish)
        {
            Test.AddInfo(TEXT("Verified unified compile with two method edits, no-op, StopPIE, Prepare, DLL cancellation, replacement and restore."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        if (Phase == EPhase::Original)
        {
            UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.PlayLabBeacon"));
            if (!Type)
                return Fail(TEXT("Missing template Beacon class."));
            TActorIterator<AActor> It(World, Type);
            if (!It)
                return Fail(TEXT("Missing template Beacon."));
            Beacon = *It;
        }
        if (!Beacon.IsValid() || Beacon->GetWorld() != World)
            return Fail(TEXT("The original Beacon was replaced."));
        const auto* Property = FindFProperty<FIntProperty>(Beacon->GetClass(), TEXT("DistanceMoved"));
        if (!Property)
            return Fail(TEXT("Missing DistanceMoved."));
        const int32 Expected = Phase == EPhase::Original || Phase == EPhase::Restore ? 111 :
                               Phase == EPhase::First ? 222 : Phase == EPhase::Patch ? 144 : 333;
        const int32 X = Phase == EPhase::Patch ? 135 : Phase == EPhase::Restore ? 145 : 110;
        if (Property->GetPropertyValue_InContainer(Beacon.Get()) != Expected || Beacon->GetActorLocation().X != X)
        {
            if (bRejected || Phase == EPhase::NoOp)
                return Fail(TEXT("A rejected or empty compile changed the live script state."));
            return false; // The template's async move and the next Tick may occur on separate frames.
        }
        if (Beacon->GetClass()->FindPropertyByName(TEXT("ExtraValue")))
            return Fail(TEXT("The live class gained a field while PIE was running."));
        Test.AddInfo(FString::Printf(TEXT("PIE Beacon %u X=%d DistanceMoved=%d"), Beacon->GetUniqueID(), X, Expected));
        if (Phase == EPhase::Original)
            return Edit(EPhase::First, EResult::MethodsUpdated, TEXT("22"));
        if (Phase == EPhase::First)
            return Edit(EPhase::Second, EResult::MethodsUpdated, TEXT("33"));
        if (Phase == EPhase::Second)
            return Advance(EPhase::NoOp, EResult::Unchanged);
        // Each rejected edit also changes Value. The cached delegate must still return 33.
        if (Phase == EPhase::NoOp)
            return Edit(EPhase::ReflectedField, EResult::StopPIE, TEXT("55"),
                        TEXT("    [Orbit.Contracts.UProperty(17, BlueprintReadWrite = true, ClampMin = 0)] public partial int ExtraValue { get; set; }\n"));
        if (Phase == EPhase::ReflectedField)
            return Edit(EPhase::NativeSelector, EResult::Prepare, TEXT("66"),
                        TEXT("    [Orbit.Bindings.ActorClassProperty] public Orbit.Bindings.ActorClass? ExtraValue { get; private set; }\n"));
        if (Phase == EPhase::NativeSelector)
        {
            FUnrealNetActions::SetNextReplacementDecision(false);
            return Edit(EPhase::Cancel, EResult::Cancelled, TEXT("((System.Func<int>)(() => 44))()"));
        }
        if (Phase == EPhase::Cancel)
        {
            FUnrealNetActions::SetNextReplacementDecision(true);
            return Advance(EPhase::Patch, EResult::DllReplaced);
        }
        if (Phase == EPhase::Patch)
            return Advance(EPhase::Restore);
        FEndPlayMapCommand().Update();
        return Advance(EPhase::Stop);
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetMethodTest, "UnrealNet.Editor.MethodUpdates",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetMethodTest::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("UnrealNetMethodFixture")))
    {
        AddInfo(TEXT("Skipped. Supply -UnrealNetMethodFixture in a fresh temporary PlayLab project."));
        return true;
    }
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    const FString Source = Folder / TEXT("Managed/MethodFixture.cs");
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (!GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !Folder.Contains(TEXT("/out/")) || FCString::Strcmp(FApp::GetProjectName(), TEXT("PlayLab")) != 0 ||
        FPaths::FileExists(Source) || !FAutomationEditorCommonUtils::CreateNewMap())
    {
        AddError(TEXT("Expected a new temporary out/.../PlayLab fixture and idle editor."));
        return false;
    }
    AddCommand(new FUnrealNetMethodCommand(*this, Source));
    return true;
}

#endif
