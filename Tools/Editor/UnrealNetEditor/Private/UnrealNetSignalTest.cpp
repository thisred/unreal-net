#include "UnrealNetSignalTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Curves/CurveFloat.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/UserDefinedEnum.h"
#include "GameFramework/Actor.h"
#include "K2Node_AddDelegate.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallParentFunction.h"
#include "K2Node_CustomEvent.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/EnumProperty.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetSignalTest
{
namespace
{
using K2 = UEdGraphSchema_K2;
const FName SignalName(TEXT("LootSignal"));
const FName ReceiverName(TEXT("ReceiveLootSignal"));
const FName BeginName(TEXT("ReceiveBeginPlay"));
constexpr int32 BindRow = 1792;

bool Connect(UEdGraphNode* From, FName Output, UEdGraphNode* To, FName Input)
{
    UEdGraphPin* Out = From->FindPin(Output, EGPD_Output);
    UEdGraphPin* In = To->FindPin(Input, EGPD_Input);
    return Out && In && From->GetSchema()->TryCreateConnection(Out, In);
}

UEdGraphNode* BeginPlayTail(UBlueprint* Child, UEdGraph* Events)
{
    UK2Node_Event* Begin = FBlueprintEditorUtils::FindOverrideForFunction(Child, AActor::StaticClass(), BeginName);
    if (!Begin)
    {
        FGraphNodeCreator<UK2Node_Event> Creator(*Events);
        Begin = Creator.CreateNode();
        Begin->EventReference.SetExternalMember(BeginName, AActor::StaticClass());
        Begin->bOverrideFunction = true;
        Begin->NodePosY = BindRow;
        Creator.Finalize();
    }
    UEdGraphPin* Then = Begin->FindPin(K2::PN_Then, EGPD_Output);
    if (Begin->GetGraph() != Events || !Then)
        return nullptr;
    // New Blueprints may already contain a disabled BeginPlay and a generated parent call.
    UEdGraphNode* Tail = Begin;
    if (!Then->LinkedTo.IsEmpty())
    {
        auto* Call = Cast<UK2Node_CallParentFunction>(Then->LinkedTo[0]->GetOwningNode());
        if (Then->LinkedTo.Num() != 1 || !Call || Call->GetFunctionName() != BeginName)
            return nullptr;
        UEdGraphPin* Next = Call->FindPin(K2::PN_Then, EGPD_Output);
        if (!Next || !Next->LinkedTo.IsEmpty())
            return nullptr;
        Tail = Call;
    }
    if (Begin->IsAutomaticallyPlacedGhostNode())
    {
        Begin->NodePosY = BindRow;
        Tail->NodePosY = BindRow;
    }
    Begin->SetEnabledState(ENodeEnabledState::Enabled);
    Tail->SetEnabledState(ENodeEnabledState::Enabled);
    return Tail;
}

bool CheckSignature(const FMulticastDelegateProperty* Signal, bool bMigrated, FString& Error)
{
    UFunction* Signature = Signal ? Signal->SignatureFunction.Get() : nullptr;
    if (!Signature || !Signal->HasAllPropertyFlags(CPF_BlueprintAssignable) || Signature->NumParms != 4 ||
        Signature->GetReturnProperty())
    {
        Error = TEXT("Expected an assignable LootSignal with four inputs and no return value.");
        return false;
    }
    const auto* Source = FindFProperty<FObjectProperty>(Signature, TEXT("Source"));
    const auto* Asset = FindFProperty<FObjectProperty>(Signature, TEXT("Asset"));
    const auto* Tier = FindFProperty<FProperty>(Signature, TEXT("Tier"));
    const auto* Items = FindFProperty<FArrayProperty>(Signature, TEXT("Items"));
    const auto* Byte = CastField<FByteProperty>(Tier);
    const auto* Enum = CastField<FEnumProperty>(Tier);
    const UEnum* Type = Byte ? Byte->GetIntPropertyEnum() : Enum ? Enum->GetEnum() : nullptr;
    if (!Source || Source->PropertyClass != AActor::StaticClass() || !Asset ||
        Asset->PropertyClass != UObject::StaticClass() || !CheckTier(Type, bMigrated) || !Items ||
        !Items->Inner || !Items->Inner->IsA<FIntProperty>())
    {
        Error = TEXT("LootSignal requires AActor Source, UObject Asset, saved enum Tier and int array Items.");
        return false;
    }
    return true;
}

bool CheckEcho(AActor* Actor, UObject* Value, FString& Error)
{
    UFunction* Echo = Actor->GetClass()->FindFunctionByName(TEXT("EchoObject"));
    const auto* Item = Echo ? FindFProperty<FObjectProperty>(Echo, TEXT("Item")) : nullptr;
    const auto* Result = Echo ? CastField<FObjectProperty>(Echo->GetReturnProperty()) : nullptr;
    if (!Item || !Result || Echo->NumParms != 2 || Item->PropertyClass != UObject::StaticClass() ||
        Result->PropertyClass != UObject::StaticClass())
    {
        Error = TEXT("Expected UObject EchoObject(UObject Item).");
        return false;
    }
    FStructOnScope Parameters(Echo);
    uint8* Data = Parameters.GetStructMemory();
    Item->SetObjectPropertyValue_InContainer(Data, Value);
    Actor->ProcessEvent(Echo, Data);
    if (Result->GetObjectPropertyValue_InContainer(Data) != Value)
    {
        Error = FString::Printf(TEXT("%s.EchoObject did not preserve object identity."), *Actor->GetName());
        return false;
    }
    Item->SetObjectPropertyValue_InContainer(Data, nullptr);
    Actor->ProcessEvent(Echo, Data);
    if (Result->GetObjectPropertyValue_InContainer(Data))
    {
        Error = FString::Printf(TEXT("%s.EchoObject did not clear the previous result for null."), *Actor->GetName());
        return false;
    }
    return true;
}
} // namespace

bool CheckTier(const UEnum* Type, bool bMigrated)
{
    const int32 Count = bMigrated ? 4 : 3;
    const TCHAR* Signature = bMigrated ? TEXT("v1/ELootTier/Common=0/Rare=7/Epic=42/Mythic=231")
                                       : TEXT("v1/ELootTier/Common=0/Rare=7/Epic=42");
    if (!IsValid(Type) || !Type->IsA<UUserDefinedEnum>() ||
        Type->GetPathName() != TEXT("/Game/UnrealNet/Generated/Enums/UE_ELootTier.UE_ELootTier") ||
        Type->NumEnums() != Count + 1 || Type->GetValueByIndex(Count) != Count ||
        !Type->GetMetaData(TEXT("UnrealNetEnumSignature"), INDEX_NONE, false)
             .Equals(Signature, ESearchCase::CaseSensitive))
        return false;
    const TCHAR* Names[] = {TEXT("Common"), TEXT("Rare"), TEXT("Epic"), TEXT("Mythic")};
    for (int32 Index = 0; Index < Count; ++Index)
        if (Type->GetValueByIndex(Index) != Index ||
            !Type->GetNameStringByIndex(Index).Equals(Names[Index], ESearchCase::CaseSensitive) ||
            !Type->GetDisplayNameTextByIndex(Index).ToString().Equals(Names[Index], ESearchCase::CaseSensitive))
            return false;
    return true;
}

bool AddBindings(UClass* Parent, UBlueprint* Child, FString& Error)
{
    if (!IsValid(Parent) || !IsValid(Child) || Child->ParentClass != Parent ||
        FBlueprintEditorUtils::FindCustomEventNode(Child, ReceiverName) ||
        (Child->GeneratedClass && Child->GeneratedClass->FindFunctionByName(ReceiverName)))
    {
        Error = TEXT("Expected a derived Blueprint without a ReceiveLootSignal member.");
        return false;
    }
    const auto* Signal = FindFProperty<FMulticastDelegateProperty>(Parent, SignalName);
    if (!CheckSignature(Signal, false, Error))
        return false;
    UEdGraph* Events = FBlueprintEditorUtils::FindEventGraph(Child);
    UFunction* Capture = Parent->FindFunctionByName(TEXT("CaptureSignal"));
    if (!Events || !Capture)
    {
        Error = TEXT("Missing child EventGraph or parent CaptureSignal.");
        return false;
    }
    Child->Modify();
    Events->Modify();
    UEdGraphNode* Tail = BeginPlayTail(Child, Events);
    if (!Tail)
    {
        Error = TEXT("Refusing to replace existing BeginPlay logic.");
        return false;
    }
    FGraphNodeCreator<UK2Node_AddDelegate> Binder(*Events);
    UK2Node_AddDelegate* Bind = Binder.CreateNode();
    Bind->SetFromProperty(Signal, true, Parent);
    Bind->NodePosX = Tail->NodePosX + 384;
    Bind->NodePosY = Tail->NodePosY;
    Binder.Finalize();
    UK2Node_CustomEvent* Receiver =
        UK2Node_CustomEvent::CreateFromFunction(FVector2D(Tail->NodePosX, Tail->NodePosY + 320), Events,
                                                ReceiverName.ToString(), Signal->SignatureFunction, false);
    if (!Receiver || !Bind->GetDelegatePin() || !Connect(Tail, K2::PN_Then, Bind, K2::PN_Execute) ||
        !Connect(Receiver, UK2Node_Event::DelegateOutputName, Bind, Bind->GetDelegatePin()->PinName))
    {
        Error = TEXT("Cannot bind ReceiveLootSignal to LootSignal on BeginPlay.");
        return false;
    }
    FGraphNodeCreator<UK2Node_CallFunction> Handler(*Events);
    UK2Node_CallFunction* Call = Handler.CreateNode();
    Call->SetFromFunction(Capture);
    Call->NodePosX = Receiver->NodePosX + 448;
    Call->NodePosY = Receiver->NodePosY;
    Handler.Finalize();
    if (!Connect(Receiver, K2::PN_Then, Call, K2::PN_Execute) ||
        !Connect(Receiver, TEXT("Source"), Call, TEXT("Source")) ||
        !Connect(Receiver, TEXT("Asset"), Call, TEXT("Asset")) ||
        !Connect(Receiver, TEXT("Tier"), Call, TEXT("Tier")) || !Connect(Receiver, TEXT("Items"), Call, TEXT("Items")))
    {
        Error = TEXT("Cannot forward ReceiveLootSignal(Source, Asset, Tier, Items) to CaptureSignal.");
        return false;
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Child);
    return true;
}

bool Verify(AActor* BaseActor, AActor* ChildActor, int32 Revision, bool bMigrated, FString& Error)
{
    if (!IsValid(BaseActor) || !IsValid(ChildActor) || ChildActor->GetClass()->GetSuperClass() != BaseActor->GetClass())
    {
        Error = TEXT("Expected live actors of the C# parent and the derived Blueprint.");
        return false;
    }
    UClass* Parent = BaseActor->GetClass();
    const auto* Signal = FindFProperty<FMulticastDelegateProperty>(Parent, SignalName);
    if (!CheckSignature(Signal, bMigrated, Error))
        return false;
    const auto* Base = Signal->GetMulticastDelegate(Signal->ContainerPtrToValuePtr<void>(BaseActor));
    const auto* Child = Signal->GetMulticastDelegate(Signal->ContainerPtrToValuePtr<void>(ChildActor));
    UFunction* Receiver = ChildActor->GetClass()->FindFunctionByName(ReceiverName);
    if ((Base && Base->IsBound()) || !Child || Child->GetAllObjects().Num() != 1 ||
        !Child->Contains(ChildActor, ReceiverName) || !Receiver ||
        !Signal->SignatureFunction->IsSignatureCompatibleWith(Receiver))
    {
        Error = TEXT("Expected no parent listener and exactly one matching child ReceiveLootSignal binding.");
        return false;
    }
    const auto* Count = FindFProperty<FIntProperty>(Parent, TEXT("SignalCount"));
    const auto* Value = FindFProperty<FIntProperty>(Parent, TEXT("SignalValue"));
    if (!Count || !Value || Count->GetPropertyValue_InContainer(BaseActor) != 0 ||
        Value->GetPropertyValue_InContainer(BaseActor) != 0 || Count->GetPropertyValue_InContainer(ChildActor) < 1 ||
        Value->GetPropertyValue_InContainer(ChildActor) != 42 + 1000 * Revision)
    {
        Error = FString::Printf(TEXT("Unexpected LootSignal result for revision %d."), Revision);
        return false;
    }
    // Use a concrete type with no specialized managed wrapper.
    UObject* Unknown = NewObject<UObject>(GetTransientPackage(), UCurveFloat::StaticClass());
    return CheckEcho(BaseActor, Unknown, Error) && CheckEcho(ChildActor, Unknown, Error);
}
} // namespace UnrealNetSignalTest

#endif
