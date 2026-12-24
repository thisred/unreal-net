#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetClassSpec.h"
#include "UnrealNetDynamicActor.h"
#include "UnrealNetReflection.h"

#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetReferenceFixture
{
UClass* Lookup(const TCHAR* Name)
{
    return FUnrealNetReflection::Find(FString(FApp::GetProjectName()) + TEXT(".") + Name);
}

bool IsTyped(const FProperty* Field, UClass* Target)
{
    const auto* Reference = CastField<FObjectProperty>(Field);
    return Reference && Reference->PropertyClass == Target;
}

// Reacquire all five UClasses after persistence and again after a cold editor
// startup. A pin pointing at an obsolete transient class must fail this check.
FString CheckLayout(UClass* Hub)
{
    UClass* Unit = Lookup(TEXT("ADrUnit"));
    UClass* Record = Lookup(TEXT("UDrRecord"));
    UClass* Cell = Lookup(TEXT("UDrCell"));
    UClass* Mount = Lookup(TEXT("UDrMount"));
    if (!IsValid(Hub) || Hub != Lookup(TEXT("UDrHub")) || !IsValid(Record) ||
        !IsValid(Unit) || !Unit->IsChildOf<AActor>() || !IsValid(Cell) || !Cell->IsChildOf<UActorComponent>() ||
        !IsValid(Mount) || !Mount->IsChildOf<USceneComponent>())
        return TEXT("The five dynamic C# classes were not registered.");
    if (!IsTyped(Hub->FindPropertyByName(TEXT("Peer")), Hub) ||
        !IsTyped(Hub->FindPropertyByName(TEXT("Unit")), Unit) ||
        !IsTyped(Hub->FindPropertyByName(TEXT("Contact")), Record) ||
        !IsTyped(Hub->FindPropertyByName(TEXT("Cell")), Cell) ||
        !IsTyped(Hub->FindPropertyByName(TEXT("Mount")), Mount) ||
        !IsTyped(Record->FindPropertyByName(TEXT("Hub")), Hub))
        return TEXT("The hub's typed properties, self link or reciprocal record link have the wrong class.");

    const auto* Units = FindFProperty<FArrayProperty>(Hub, TEXT("Units"));
    const auto* Contacts = FindFProperty<FMapProperty>(Hub, TEXT("Contacts"));
    const auto* Cells = FindFProperty<FSetProperty>(Hub, TEXT("Cells"));
    if (!Units || !IsTyped(Units->Inner, Unit) || !Cells || !IsTyped(Cells->ElementProp, Cell) ||
        !Contacts || !Contacts->KeyProp->IsA<FIntProperty>() || !IsTyped(Contacts->ValueProp, Record))
        return TEXT("The typed array, map or set lost its element class.");

    UFunction* Select = Hub->FindFunctionByName(TEXT("SelectUnit"));
    const auto* Selected = Select ? FindFProperty<FObjectProperty>(Select, TEXT("Selected")) : nullptr;
    const auto* Socket = Select ? FindFProperty<FObjectProperty>(Select, TEXT("Socket")) : nullptr;
    if (!Select || !IsTyped(Select->FindPropertyByName(TEXT("Candidate")), Unit) ||
        !IsTyped(Selected, Record) || !Selected->HasAllPropertyFlags(CPF_OutParm | CPF_ReferenceParm) ||
        !IsTyped(Socket, Mount) || !Socket->HasAnyPropertyFlags(CPF_OutParm) || !IsTyped(Select->GetReturnProperty(), Unit))
        return TEXT("SelectUnit has incorrect typed input, ref, out or return pins.");
    UFunction* Route = Hub->FindFunctionByName(TEXT("Route"));
    const auto* Choices = Route ? FindFProperty<FArrayProperty>(Route, TEXT("Choices")) : nullptr;
    if (!Choices || !IsTyped(Choices->Inner, Unit) || !IsTyped(Route->FindPropertyByName(TEXT("Selected")), Mount) ||
        !IsTyped(Route->FindPropertyByName(TEXT("Result")), Record) || !IsTyped(Route->GetReturnProperty(), Cell))
        return TEXT("Route has incorrect typed BlueprintNativeEvent pins.");
    const auto* Signal = FindFProperty<FMulticastDelegateProperty>(Hub, TEXT("Linked"));
    const UFunction* Handler = Hub->FindFunctionByName(TEXT("ReceiveLink"));
    if (!Signal || !Signal->SignatureFunction || !Handler || !Handler->IsSignatureCompatibleWith(Signal->SignatureFunction) ||
        !IsTyped(Handler->FindPropertyByName(TEXT("Target")), Unit) || !IsTyped(Handler->FindPropertyByName(TEXT("Source")), Cell))
        return TEXT("The typed Linked multicast signature does not match ReceiveLink.");
    return {};
}
} // namespace UnrealNetReferenceFixture

FString CheckDynamicReferences(UObject* Hub, int32 Revision, int32 Visit)
{
    using namespace UnrealNetReferenceFixture;
    if (!IsValid(Hub)) return TEXT("The Beacon did not retain a dynamic hub.");
    UClass* Type = Hub->GetClass();
    FString Error = CheckLayout(Type);
    if (!Error.IsEmpty()) return Error;
    const auto Read = [Hub, Type](FName Name)
    {
        const auto* Field = FindFProperty<FObjectProperty>(Type, Name);
        UObject* Value = Field->GetObjectPropertyValue_InContainer(Hub);
        return IsValid(Value) && Value->GetClass() == Field->PropertyClass ? Value : nullptr;
    };
    UObject* Unit = Read(TEXT("Unit"));
    UObject* Record = Read(TEXT("Contact"));
    UObject* Mount = Read(TEXT("Mount"));
    if (Read(TEXT("Peer")) != Hub || !Unit || !Record || !Mount || !Read(TEXT("Cell")) ||
        FindFProperty<FObjectProperty>(Record->GetClass(), TEXT("Hub"))->GetObjectPropertyValue_InContainer(Record) != Hub)
        return TEXT("A live typed reference or reciprocal UObject link was lost.");

    const auto* Signal = FindFProperty<FMulticastDelegateProperty>(Type, TEXT("Linked"));
    const auto* Receipt = FindFProperty<FIntProperty>(Type, TEXT("Receipt"));
    const auto* Coins = FindFProperty<FIntProperty>(Type, TEXT("Coins"));
    if (!Receipt || !Coins || Coins->GetPropertyValue_InContainer(Hub) != 17 + Visit)
        return TEXT("The active DLL lost the hub's state.");
    FScriptDelegate Listener;
    Listener.BindUFunction(Hub, TEXT("ReceiveLink"));
    if (Visit == 1)
        Signal->AddDelegate(Listener, Hub);
    Receipt->SetPropertyValue_InContainer(Hub, 0);
    UFunction* Select = Hub->FindFunction(TEXT("SelectUnit"));
    FStructOnScope Args(Select);
    uint8* Data = Args.GetStructMemory();
    FindFProperty<FObjectProperty>(Select, TEXT("Candidate"))->SetObjectPropertyValue_InContainer(Data, Unit);
    Hub->ProcessEvent(Select, Data);
    if (Visit == 3)
        Signal->RemoveDelegate(Listener, Hub);
    if (FindFProperty<FObjectProperty>(Select, TEXT("Selected"))->GetObjectPropertyValue_InContainer(Data) != Record ||
        FindFProperty<FObjectProperty>(Select, TEXT("Socket"))->GetObjectPropertyValue_InContainer(Data) != Mount ||
        CastFieldChecked<FObjectProperty>(Select->GetReturnProperty())->GetObjectPropertyValue_InContainer(Data) != Unit)
        return TEXT("Typed ProcessEvent did not return the original Actor, record and mount.");
    if (Receipt->GetPropertyValue_InContainer(Hub) != Revision)
        return TEXT("The original typed multicast listener did not reach the active DLL.");
    return {};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetNativeReferenceTest, "UnrealNet.Editor.NativeReferenceGuard",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetNativeReferenceTest::RunTest(const FString&)
{
    using namespace UnrealNetReferenceFixture;
    FString Candidate;
    FGuid Id;
    if (!FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicReferences")) ||
        !FParse::Value(FCommandLine::Get(), TEXT("UnrealNetGuardCandidate="), Candidate) ||
        !FGuid::ParseExact(Candidate, EGuidFormats::Digits, Id))
    {
        AddInfo(TEXT("Skipped. Run Test-DynamicReferences.ps1 -WithNativeTarget."));
        return true;
    }
    // ADrUnit itself has not changed. The new hub holding a reference to it
    // still requires a different UClass, so an existing level instance must block the switch.
    UClass* Native = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.DrUnit"));
    UWorld* World = GEditor->GetEditorWorldContext().World();
    FActorSpawnParameters Params;
    Params.ObjectFlags = RF_Transient;
    Params.bCreateActorPackage = false;
    auto* Unit = World && Native ? World->SpawnActor<AActor>(Native, Params) : nullptr;
    if (!Unit)
    {
        AddError(TEXT("Missing native ADrUnit baseline."));
        return false;
    }
    FString Error;
    const bool bPublished = FUnrealNetReflection::Publish(Candidate, Error);
    Unit->Destroy();
    if (bPublished || !Error.Contains(TEXT("uses the native class")) || !Error.EndsWith(TEXT(".ADrUnit")) ||
        Lookup(TEXT("ADrUnit")) || Lookup(TEXT("UDrHub")))
    {
        AddError(TEXT("Expected the unchanged native target to block publication. ") + Error);
        return false;
    }
    AddInfo(TEXT("Protected the existing native target."));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetSavedReferencesTest, "UnrealNet.Editor.SavedReferences",
                                EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetSavedReferencesTest::RunTest(const FString&)
{
    using namespace UnrealNetReferenceFixture;
    if (!FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicReferences")))
    {
        AddInfo(TEXT("Skipped. Supply -UnrealNetDynamicReferences on the temporary typed reference fixture."));
        return true;
    }
    const bool bReopen = FParse::Param(FCommandLine::Get(), TEXT("UnrealNetReopenReferences"));
    const bool bUnitChild = FParse::Param(FCommandLine::Get(), TEXT("UnrealNetUnitChild"));
    FString Error = CheckLayout(Lookup(TEXT("UDrHub")));
    if (!Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    UClass* Created = nullptr;
    if (!bReopen)
    {
        // Abandon a successful write before commit. The real save must be able
        // to reuse the same package immediately, without a GC or editor restart.
        {
            FUnrealNetAssetWrites Aborted;
            FUnrealNetClassSpec Spec;
            Spec.NativeName = TEXT("UDrHub");
            Spec.Kind = EUnrealNetClassKind::Object;
            auto* Temporary = Aborted.Create(UnrealNetAssets::ChildPath(Spec), Spec.NativeRoot(), Error);
            if (!Temporary || !Aborted.Save(Temporary, nullptr, Error))
            {
                AddError(Error);
                return false;
            }
        }
        Created = FUnrealNetReflection::Persist(TEXT("UDrHub"), Error);
        if (!Created)
        {
            AddError(Error);
            return false;
        }
    }
    UClass* Hub = Lookup(TEXT("UDrHub"));
    Error = CheckLayout(Hub);
    if (!Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    for (const TCHAR* Name : {TEXT("UDrHub"), TEXT("ADrUnit"), TEXT("UDrRecord"), TEXT("UDrCell"), TEXT("UDrMount"),
                              TEXT("UDrObserver"), TEXT("UDrMonitor")})
    {
        FUnrealNetClassSpec Spec;
        Spec.NativeName = Name;
        UClass* Type = Lookup(Name);
        const FString Path = UnrealNetAssets::ParentPath(Spec);
        if (!IsValid(Type) || Type->GetOutermost()->GetName() != Path || !FPackageName::DoesPackageExist(Path) ||
            !FPaths::FileExists(UnrealNetAssets::DescriptionPath(Spec)) ||
            (Type != Hub && UnrealNetAssets::Exists(UnrealNetAssets::ChildPath(Spec)) !=
                (bReopen && bUnitChild && Spec.NativeName == TEXT("ADrUnit"))))
        {
            AddError(TEXT("Missing required generated parent or unexpected editable child for ") + Spec.NativeName);
            return false;
        }
    }
    // First verify that saving only the hub did not create any other user assets.
    // The Shipping probe then exercises an explicitly requested child alongside its CS_ parent.
    if (bUnitChild && !bReopen && !FUnrealNetReflection::Persist(TEXT("ADrUnit"), Error))
    {
        AddError(Error);
        return false;
    }
    auto* Child = LoadObject<UBlueprint>(nullptr, TEXT("/Game/UnrealNet/BP_DrHub.BP_DrHub"), nullptr, LOAD_NoWarn);
    if (!IsValid(Child) || Child->Status == BS_Error || Child->ParentClass != Hub || !Child->GeneratedClass ||
        Child->GeneratedClass->GetSuperClass() != Hub || (Created && Child->GeneratedClass != Created))
    {
        AddError(TEXT("BP_DrHub did not inherit the saved holder class."));
        return false;
    }
    AddInfo(TEXT("Verified saved typed references on BP_DrHub."));
    return true;
}

#endif
