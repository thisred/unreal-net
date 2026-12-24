#include "UnrealNetFrameGraphs.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_MakeArray.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "OrbitBlueprintCalls.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetContainers.h"
#include "UnrealNetEnums.h"
#include "UnrealNetReflection.h"
#include "UnrealNetStructs.h"

namespace UnrealNetFrames
{
UClass* ReferenceClass(const FString& Name)
{
    if (!FUnrealNetClassSpec::ClassConstraint(Name).IsEmpty())
        return FUnrealNetReflection::ResolveClassConstraint(Name);
    UnrealNetContainers::FType Container;
    const FString& Item = Container.Parse(Name)
                              ? (Container.Kind == EPinContainerType::Map ? Container.Value : Container.Element)
                              : Name;
    if (Item == TEXT("AActor*") || Item == TEXT("UObject*") || Item == TEXT("TObjectPtr<AActor>") ||
        Item == TEXT("TObjectPtr<UObject>") || (!Item.EndsWith(TEXT("*")) && !Item.StartsWith(TEXT("TObjectPtr<"))))
        return nullptr;
    return FUnrealNetReflection::ResolveReference(Item);
}

namespace
{
using K2 = UEdGraphSchema_K2;
constexpr int32 ReturnIndex = 16;

struct FFrameType
{
    const TCHAR* Name;
    const TCHAR* Suffix;
    FName Category;
    bool bWildcard = false;

    FEdGraphPinType PinType(const FString& TypeName, bool bRef = false) const
    {
        FEdGraphPinType Pin;
        UnrealNetContainers::FType Container;
        if (Container.Parse(TypeName))
        {
            if (!Container.MakePin(Pin))
                return {};
            Pin.bIsReference = bRef;
            return Pin;
        }
        Pin.PinCategory = Category;
        Pin.bIsReference = bRef;
        if (Category == K2::PC_Object || Category == K2::PC_Class ||
            Category == K2::PC_SoftObject || Category == K2::PC_SoftClass)
        {
            UClass* Class = Category == K2::PC_Object ? FUnrealNetReflection::ResolveReference(TypeName)
                                                     : FUnrealNetReflection::ResolveClassConstraint(TypeName);
            if (!Class)
                return {};
            Pin.PinSubCategoryObject = Class;
        }
        else if (bWildcard && Category == K2::PC_Struct)
            Pin.PinSubCategoryObject = UnrealNetStructs::Find(TypeName);
        else if (Category == K2::PC_Real)
            Pin.PinSubCategory = K2::PC_Float;
        else if (Category == K2::PC_Byte)
            Pin.PinSubCategoryObject = UnrealNetEnums::Find(TypeName);
        else if (Category == K2::PC_Struct)
            Pin.PinSubCategoryObject = TBaseStructure<FVector>::Get();
        return Pin;
    }
};

const FFrameType* FindType(const FString& Name)
{
    static const FFrameType Types[] = {{TEXT("int32"), TEXT("Int"), K2::PC_Int},
                                       {TEXT("float"), TEXT("Float"), K2::PC_Real},
                                       {TEXT("bool"), TEXT("Bool"), K2::PC_Boolean},
                                       {TEXT("FString"), TEXT("String"), K2::PC_String},
                                       {TEXT("FName"), TEXT("Struct"), K2::PC_Name, true},
                                       {TEXT("FText"), TEXT("Struct"), K2::PC_Text, true},
                                       {TEXT("AActor*"), TEXT("Actor"), K2::PC_Object},
                                       {TEXT("UObject*"), TEXT("Object"), K2::PC_Object},
                                       {TEXT("TMap<int32,int32>"), TEXT("Map"), K2::PC_Int},
                                       {TEXT("TSet<int32>"), TEXT("Set"), K2::PC_Int},
                                       {TEXT("TArray<int32>"), TEXT("Array"), K2::PC_Int},
                                       {TEXT("FVector"), TEXT("Vector"), K2::PC_Struct}};
    for (const FFrameType& Type : Types)
        if (Name == Type.Name)
            return &Type;
    // The same wildcard thunks can read/write a concrete FObjectProperty,
    // keeping the generated type even for a null argument or writable ref.
    static const FFrameType ReferenceType{TEXT(""), TEXT("Struct"), K2::PC_Object, true};
    static const FFrameType ClassType{TEXT(""), TEXT("Struct"), K2::PC_Class, true};
    static const FFrameType SoftObjectType{TEXT(""), TEXT("Struct"), K2::PC_SoftObject, true};
    static const FFrameType SoftClassType{TEXT(""), TEXT("Struct"), K2::PC_SoftClass, true};
    if (!FUnrealNetClassSpec::ClassConstraint(Name).IsEmpty() && ReferenceClass(Name))
    {
        if (Name.StartsWith(TEXT("TSoftObjectPtr<")))
            return &SoftObjectType;
        if (Name.StartsWith(TEXT("TSoftClassPtr<")))
            return &SoftClassType;
        return &ClassType;
    }
    if ((Name.EndsWith(TEXT("*")) || Name.StartsWith(TEXT("TObjectPtr<"))) && ReferenceClass(Name))
        return &ReferenceType;
    static const FFrameType WildcardType{TEXT(""), TEXT("Struct"), K2::PC_Struct, true};
    UnrealNetContainers::FType Container;
    if (Container.Parse(Name) || UnrealNetStructs::Find(Name))
        return &WildcardType;
    static const FFrameType EnumType{TEXT(""), TEXT("Enum"), K2::PC_Byte};
    return UnrealNetEnums::Find(Name) ? &EnumType : nullptr;
}

UK2Node_CallFunction* Call(UEdGraph& Graph, UClass* Owner, FName Name, int32 X, int32 Y)
{
    UFunction* Function = Owner->FindFunctionByName(Name);
    if (!Function)
        return nullptr;
    FGraphNodeCreator<UK2Node_CallFunction> Creator(Graph);
    UK2Node_CallFunction* Node = Creator.CreateNode();
    Node->SetFromFunction(Function);
    Node->NodePosX = X;
    Node->NodePosY = Y;
    Creator.Finalize();
    return Node;
}

bool Connect(UEdGraphNode* From, FName Output, UEdGraphNode* To, FName Input)
{
    UEdGraphPin* Out = From->FindPin(Output, EGPD_Output);
    UEdGraphPin* In = To->FindPin(Input, EGPD_Input);
    return Out && In && From->GetSchema()->TryCreateConnection(Out, In);
}

bool SetLiteral(UK2Node_CallFunction* Node, FName Name, const FString& Value)
{
    UEdGraphPin* Pin = Node->FindPin(Name, EGPD_Input);
    if (!Pin)
        return false;
    Node->GetSchema()->TrySetDefaultValue(*Pin, Value, false);
    return Pin->DefaultValue == Value;
}

bool PackInputs(UEdGraph& Graph, UK2Node_FunctionEntry* Entry, UK2Node_CallFunction* Dispatch,
                const FUnrealNetFunctionSpec& Fn, int32 InputCount)
{
    FGraphNodeCreator<UK2Node_MakeArray> Creator(Graph);
    UK2Node_MakeArray* Array = Creator.CreateNode();
    Array->NumInputs = InputCount;
    Array->NodePosX = 672;
    Array->NodePosY = 192;
    Creator.Finalize();

    int32 Input = 0;
    for (const FUnrealNetParameterSpec& Param : Fn.Parameters)
    {
        if (Param.Direction == TEXT("out"))
            continue;
        const FName Name(*(FString(TEXT("Pack")) + FindType(Param.Type)->Suffix));
        UK2Node_CallFunction* Pack = Call(Graph, UOrbitBlueprintCalls::StaticClass(), Name, 320, 192 + Input * 144);
        if (!Pack || !Connect(Entry, Param.Name, Pack, TEXT("Value")) ||
            !Connect(Pack, K2::PN_ReturnValue, Array, Array->GetPinName(Input)))
            return false;
        ++Input;
    }
    UEdGraphPin* Out = Array->GetOutputPin();
    UEdGraphPin* Inputs = Dispatch->FindPin(TEXT("Inputs"), EGPD_Input);
    return Out && Inputs && Graph.GetSchema()->TryCreateConnection(Out, Inputs);
}

UK2Node_CallFunction* AccessPacket(UEdGraph& Graph, UK2Node_CallFunction* Dispatch, const FFrameType& Type, int32 Index,
                                   bool bAssign, int32 X, int32 Y)
{
    const FName Name(*(FString(bAssign ? TEXT("Assign") : TEXT("Read")) + Type.Suffix));
    UK2Node_CallFunction* Node = Call(Graph, UOrbitBlueprintCalls::StaticClass(), Name, X, Y);
    if (!Node || !SetLiteral(Node, TEXT("Index"), FString::FromInt(Index)) ||
        !Connect(Dispatch, K2::PN_ReturnValue, Node, TEXT("Packet")))
        return nullptr;
    return Node;
}

bool AddOutput(UEdGraph& Graph, UK2Node_CallFunction* Dispatch, UK2Node_FunctionResult* Result, const FString& TypeName,
               FName Name, int32 Index, int32 Row)
{
    const FFrameType* Type = FindType(TypeName);
    if (!Type)
        return false;
    const FEdGraphPinType OutputType = Type->PinType(TypeName);
    if (OutputType.PinCategory.IsNone())
        return false;
    UEdGraphPin* Pin = Result->FindPin(Name) ? nullptr : Result->CreateUserDefinedPin(Name, OutputType, EGPD_Input, false);
    if (!Pin || Pin->PinName != Name)
        return false;
    if (!Dispatch)
    {
        GetDefault<K2>()->SetPinAutogeneratedDefaultValueBasedOnType(Pin);
        return true;
    }
    auto* Read = AccessPacket(Graph, Dispatch, *Type, Index, false, Result->NodePosX - 368, 224 + 176 * Row);
    // A custom thunk exposes its wildcard result as an out pin, resolved from this typed return node.
    return Read && Connect(Read, Type->bWildcard ? FName(TEXT("Value")) : K2::PN_ReturnValue, Result, Name);
}
} // namespace

bool PinType(const FString& Name, bool bRef, FEdGraphPinType& Out)
{
    if (Name == TEXT("TObjectPtr<AActor>"))
        return PinType(TEXT("AActor*"), bRef, Out);
    if (Name == TEXT("TObjectPtr<UObject>"))
        return PinType(TEXT("UObject*"), bRef, Out);
    const FFrameType* Type = FindType(Name);
    if (!Type)
        return false;
    Out = Type->PinType(Name, bRef);
    return !Out.PinCategory.IsNone();
}

bool Build(UEdGraph& Graph, UClass* Parent, UK2Node_FunctionEntry* Entry, const FUnrealNetFunctionSpec& Fn)
{
    if (Fn.Parameters.Num() > ReturnIndex)
        return false;
    bool bNeedsResult = Fn.Result != TEXT("void");
    int32 InputCount = 0;
    for (const FUnrealNetParameterSpec& Param : Fn.Parameters)
    {
        if (Param.Direction == TEXT("out"))
        {
            bNeedsResult = true;
            continue;
        }
        const FFrameType* Type = FindType(Param.Type);
        if (!Type)
            return false;
        // UE event stubs copy reference pins. Function overrides keep the caller's writable references.
        if (Param.Direction == TEXT("ref") && Fn.Kind != TEXT("Callable"))
            Entry->MetaData.SetMetaData(FBlueprintMetadata::MD_ForceAsFunction, FString(TEXT("true")));
        FEdGraphPinType PinType = Type->PinType(Param.Type, Param.Direction == TEXT("ref"));
        if (PinType.PinCategory.IsNone())
            return false;
        if (PinType.IsContainer() && Param.Direction == TEXT("in"))
        {
            PinType.bIsReference = true;
            PinType.bIsConst = true;
        }
        UEdGraphPin* Pin = Entry->FindPin(Param.Name) ? nullptr :
            Entry->CreateUserDefinedPin(Param.Name, PinType, EGPD_Output, false);
        if (!Pin || Pin->PinName != Param.Name)
            return false;
        ++InputCount;
    }

    UK2Node_CallFunction* Dispatch = nullptr;
    UEdGraphNode* Tail = Entry;
    if (Fn.Kind != TEXT("BlueprintImplementableEvent"))
    {
        Dispatch = Call(Graph, Parent, TEXT("DispatchManagedFrame"), 1024, 0);
        if (!Dispatch || !SetLiteral(Dispatch, TEXT("Method"), Fn.Name.ToString()) ||
            !Connect(Entry, K2::PN_Then, Dispatch, K2::PN_Execute) ||
            !PackInputs(Graph, Entry, Dispatch, Fn, InputCount))
            return false;
        Tail = Dispatch;
        // Inputs are packed densely. The returned packet uses the original signature indices, including out slots.
        for (int32 Index = 0; Index < Fn.Parameters.Num(); ++Index)
        {
            const FUnrealNetParameterSpec& Param = Fn.Parameters[Index];
            if (Param.Direction != TEXT("ref"))
                continue;
            auto* Assign = AccessPacket(Graph, Dispatch, *FindType(Param.Type), Index, true, Tail->NodePosX + 432, 0);
            if (!Assign || !Connect(Entry, Param.Name, Assign, TEXT("Target")) ||
                !Connect(Tail, K2::PN_Then, Assign, K2::PN_Execute))
                return false;
            Tail = Assign;
        }
    }
    if (!bNeedsResult)
        return true;

    UK2Node_FunctionResult* Result = FBlueprintEditorUtils::FindOrCreateFunctionResultNode(Entry);
    if (!Result)
        return false;
    Result->FunctionReference = Entry->FunctionReference;
    Result->NodePosX = Tail->NodePosX + (Dispatch ? 832 : 352);
    Result->NodePosY = 0;
    // With no parent implementation K2 already connects the entry to this result, leaving reference inputs untouched.
    if (Dispatch && !Connect(Tail, K2::PN_Then, Result, K2::PN_Execute))
        return false;
    int32 Row = 0;
    for (int32 Index = 0; Index < Fn.Parameters.Num(); ++Index)
    {
        const FUnrealNetParameterSpec& Param = Fn.Parameters[Index];
        if (Param.Direction == TEXT("out") && !AddOutput(Graph, Dispatch, Result, Param.Type, Param.Name, Index, Row++))
            return false;
    }
    return Fn.Result == TEXT("void") ||
           AddOutput(Graph, Dispatch, Result, Fn.Result, K2::PN_ReturnValue, ReturnIndex, Row);
}
} // namespace UnrealNetFrames
