#include "OrbitScriptBuffer.h"

#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "UObject/PrimaryAssetId.h"
#include "StructUtils/InstancedStruct.h"
#include "Internationalization/StringTableRegistry.h"
#include "Internationalization/Text.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "OrbitActors.h"
#include "OrbitCallFrame.h"
#include "OrbitElementCodec.h"
#include "OrbitManagedObject.h"
#include "UObject/EnumProperty.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace
{
constexpr int32 MaxStructBytes = OrbitElements::MaxBytes;
static_assert(PLATFORM_LITTLE_ENDIAN && sizeof(TCHAR) == 2);

bool IsManagedReference(const FObjectProperty* Field)
{
    return Field->PropertyClass && Field->PropertyClass->ImplementsInterface(UOrbitObjectBinding::StaticClass());
}

bool IsActorReference(const FObjectProperty* Field)
{
    return Field->PropertyClass == AActor::StaticClass() || FOrbitScriptBuffer::IsManagedActorClass(Field->PropertyClass);
}

FString ObjectName(const FProperty* Field)
{
    if (const auto* Object = CastField<FObjectProperty>(Field))
    {
        if (IsActorReference(Object))
            return TEXT("A") + Object->PropertyClass->GetName() + TEXT("*");
        if (Object->PropertyClass == UObject::StaticClass())
            return TEXT("UObject*");
        if (IsManagedReference(Object) || FOrbitScriptBuffer::IsManagedComponentClass(Object->PropertyClass))
            return TEXT("U") + Object->PropertyClass->GetName() + TEXT("*");
    }
    return {};
}

FString KeyName(const FProperty* Field)
{
    if (Field->IsA<FIntProperty>())
        return TEXT("int32");
    if (Field->IsA<FStrProperty>())
        return TEXT("FString");
    if (Field->IsA<FNameProperty>())
        return TEXT("FName");
    if (const auto* Struct = CastField<FStructProperty>(Field);
        Struct && Struct->Struct == FGameplayTag::StaticStruct())
        return TEXT("FGameplayTag");
    const UEnum* Type = nullptr;
    if (const auto* Enum = CastField<FEnumProperty>(Field))
        Type = Enum->GetEnum();
    else if (const auto* Byte = CastField<FByteProperty>(Field))
        Type = Byte->Enum;
    if (!Type)
        return {};
    FString Name = Type->GetName();
    Name.RemoveFromStart(TEXT("UE_"));
    return Name;
}

FString ContainerName(const FProperty* Property)
{
    if (!Property || Property->ArrayDim != 1)
        return {};
    if (const auto* Map = CastField<FMapProperty>(Property))
    {
        FString Key = KeyName(Map->KeyProp);
        if (Key.IsEmpty())
            return {};
        FString Value;
        if (Map->ValueProp->IsA<FIntProperty>())
        {
            if (Map->KeyProp->IsA<FIntProperty>())
                return {};
            Value = TEXT("int32");
        }
        else if (Map->ValueProp->IsA<FNameProperty>())
            Value = TEXT("FName");
        else if (Map->ValueProp->IsA<FTextProperty>())
            Value = TEXT("FText");
        else if (const auto* Field = CastField<FStructProperty>(Map->ValueProp))
        {
            if (!Field->Struct || Field->Struct == TBaseStructure<FVector>::Get())
                return {};
            Value = Field->Struct->GetName();
            if (!Value.RemoveFromStart(TEXT("UE_")))
                Value = TEXT("F") + Value;
        }
        else
            Value = ObjectName(Map->ValueProp);
        if (!Value.IsEmpty())
            return FString::Printf(TEXT("TMap<%s,%s>"), *Key, *Value);
    }
    if (const auto* Set = CastField<FSetProperty>(Property))
    {
        if (Set->ElementProp->IsA<FIntProperty>())
            return {};
        FString Element = KeyName(Set->ElementProp);
        if (Element.IsEmpty())
            Element = ObjectName(Set->ElementProp);
        if (!Element.IsEmpty())
            return FString::Printf(TEXT("TSet<%s>"), *Element);
    }
    if (const auto* Array = CastField<FArrayProperty>(Property))
    {
        if (Array->Inner->IsA<FNameProperty>())
            return TEXT("TArray<FName>");
        if (Array->Inner->IsA<FTextProperty>())
            return TEXT("TArray<FText>");
        const FString Element = ObjectName(Array->Inner);
        if (!Element.IsEmpty())
            return FString::Printf(TEXT("TArray<%s>"), *Element);
    }
    return {};
}

// Weak identity rejects recycled UObject addresses. Kismet can also replace every FProperty on
// the same owner, which is why FFieldPath checks the editor serial.
template <typename T, uint32 BucketCount>
T& CachedField(UStruct* Owner, FName Name = NAME_None)
{
    check(IsInGameThread());
    struct FEntry
    {
        TWeakObjectPtr<UStruct> Type;
        FName FieldName;
#if WITH_EDITORONLY_DATA
        int32 Serial = 0;
#endif
        T Value{};

        bool Matches(UStruct* Current, FName Field) const
        {
            if (FieldName != Field || Type.Get() != Current)
                return false;
#if WITH_EDITORONLY_DATA
            return Serial == Current->FieldPathSerialNumber;
#else
            return true;
#endif
        }
    };
    // Two slots keep a colliding parent and child layout from evicting one another on every traversal.
    struct FBucket
    {
        FEntry Entries[2];
        uint8 Next = 0;
    };
    static FBucket Buckets[BucketCount];
    auto& Bucket = Buckets[PointerHash(Owner, GetTypeHash(Name)) % BucketCount];
    for (auto& Entry : Bucket.Entries)
        if (Entry.Matches(Owner, Name))
            return Entry.Value;

    auto& Entry = Bucket.Entries[Bucket.Next];
    Bucket.Next ^= 1;
    Entry.Type = Owner;
    Entry.FieldName = Name;
#if WITH_EDITORONLY_DATA
    Entry.Serial = Owner->FieldPathSerialNumber;
#endif
    Entry.Value = T{};
    return Entry.Value;
}

struct FOrbitMember
{
    FString Name;
    const FProperty* Field;
};

template <uint8 Kind>
struct TOrbitPathValue
{
    FString Path;
};

// A DLC mount may not exist yet. Validate names before FSoftObjectPath interns
// them, leaving room for UE's UEDPIE_<instance>_ package prefix at resolve time.
bool ValidSoftPath(const FString& Path, bool bClass)
{
    constexpr int32 MaxPathLength = (MaxStructBytes - 6) / sizeof(TCHAR);
    constexpr int32 PiePrefixLength = 18;
    int32 Dot;
    if (Path.Len() > MaxPathLength || !Path.FindChar('.', Dot) || Dot >= NAME_SIZE - PiePrefixLength)
        return false;
    const FStringView Package = FStringView(Path).Left(Dot);
    if (!FPackageName::IsValidTextForLongPackageName(Package) || !Package.RightChop(1).Contains(TEXT("/")))
        return false;
    if (bClass && !Path.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive) &&
        !Path.EndsWith(TEXT("_C"), ESearchCase::CaseSensitive))
        return false;
    for (TCHAR Ch : Path)
        if (Ch < 32 || (Ch >= 127 && Ch < 160))
            return false;

    // Only the first subobject uses ':'. Remaining names use '.', for example
    // /Game/Maps/Test.Test:PersistentLevel.Door.Handle.
    static const FString InvalidChars(INVALID_OBJECTNAME_CHARACTERS TEXT("\\?*<>"));
    int32 Start = Dot + 1;
    for (int32 End = Start; End <= Path.Len(); ++End)
    {
        if (End != Path.Len())
        {
            if (Path[End] != ':' && Path[End] != '.')
                continue;
            if (bClass || Path[End] != (Start == Dot + 1 ? ':' : '.'))
                return false;
        }
        const FStringView Part = FStringView(Path).Mid(Start, End - Start);
        if (Part.IsEmpty() || Part.Len() >= NAME_SIZE || !FName::IsValidXName(Part, InvalidChars) ||
            FName(Part).IsNone())
            return false;
        Start = End + 1;
    }
    return true;
}

// UE can recursively parse formatting expressions and load LOCTABLE assets. Only
// replay bounded histories referring to string tables already known to this process.
bool ValidTextHistory(const FString& History)
{
    int32 Depth = 0;
    for (const TCHAR* It = *History; *It; ++It)
    {
        if (*It == '"')
        {
            FString Literal;
            int32 Count = 0;
            if (!FParse::QuotedString(It, Literal, &Count) || Count < 2)
                return false;
            It += Count - 1;
        }
        else if (*It == '(' && ++Depth > 32)
            return false;
        else if (*It == ')' && --Depth < 0)
            return false;
        else if (FCString::Strnicmp(It, TEXT("LOCTABLE"), 8) == 0)
        {
            FString Id;
            if (It[8] != '(' || It[9] != '"' || !FParse::QuotedString(It + 9, Id) ||
                Id.IsEmpty() || Id.Len() >= NAME_SIZE ||
                !FStringTableRegistry::Get().FindStringTable(FName(*Id, FNAME_Find)).IsValid())
                return false;
        }
    }
    return Depth == 0;
}

// ScriptStruct.cs sends fields in ordinal name order, independent of UE offsets, alignment and Blueprint GUIDs.
class FOrbitStructTransfer
{
    const uint8* Source;
    int32 Remaining;
    const bool bNativePacket;
    TArray<uint8> Encoded;

    bool Bytes(void* Address, int32 Size)
    {
        if (Size < 0 || Size > Remaining)
            return false;
        if (Size > 0)
        {
            if (Source)
            {
                FMemory::Memcpy(Address, Source, Size);
                Source += Size;
            }
            else
                Encoded.Append(static_cast<const uint8*>(Address), Size);
        }
        Remaining -= Size;
        return true;
    }

    bool Tag(uint8 Expected)
    {
        uint8 Actual = Expected;
        return Bytes(&Actual, 1) && Actual == Expected;
    }

    bool TransferString(FString& Value)
    {
        int32 Length = Value.Len();
        if (!Tag(1) || !Bytes(&Length, sizeof(Length)) || Length < 0 || Length > Remaining / int32(sizeof(TCHAR)))
            return false;
        if (Source)
        {
            TArray<TCHAR, TInlineAllocator<64>> Text;
            Text.SetNumUninitialized(Length);
            return Bytes(Text.GetData(), Length * sizeof(TCHAR)) &&
                   FOrbitScriptBuffer::Transfer(Value, 1, Text.GetData(), Length, true) == 0;
        }
        return FOrbitScriptBuffer::Transfer(Value, 1, nullptr, 0, false) == Length &&
               Bytes(Value.GetCharArray().GetData(), Length * sizeof(TCHAR));
    }

    template <uint8 Kind>
    bool Packet(TOrbitPathValue<Kind>& Value)
    {
        return Tag(Kind) && TransferString(Value.Path);
    }

    bool Packet(FName& Value)
    {
        FString Name;
        if (!Source && !Value.IsNone())
            Name = Value.ToString();
        if (!Tag(FOrbitScriptBuffer::NameKind) || !TransferString(Name) || Name.Len() >= NAME_SIZE)
            return false;
        if (Source)
            Value = Name.IsEmpty() ? NAME_None : FName(*Name);
        return true;
    }

    bool Packet(FText& Value)
    {
        FString Display, History;
        if (!Source)
        {
            Display = Value.ToString();
            if (!Value.IsCultureInvariant())
            {
                FTextStringHelper::WriteToBuffer(History, Value, true, false);
                // Custom histories without a text export fall back to their current display.
                // Do not silently erase a localization key or a custom generator.
                if (History.StartsWith(TEXT("\"")) && !Value.IsInitializedFromString() && !Value.IsEmpty())
                    return false;
            }
        }
        if (!Tag(FOrbitScriptBuffer::TextKind) || !TransferString(Display) || !TransferString(History))
            return false;
        if (!Source)
            return true;
        if (History.IsEmpty())
        {
            Value = FText::AsCultureInvariant(MoveTemp(Display));
            return true;
        }
        if (!ValidTextHistory(History))
            return false;
        const TCHAR* End = FTextStringHelper::ReadFromBuffer(*History, Value, nullptr, nullptr, true);
        return End && !*End;
    }

    bool TransferGameplayTag(FGameplayTag& Value)
    {
        FString Name;
        if (!Source && Value.IsValid())
            Name = Value.GetTagName().ToString();
        if (!TransferString(Name) || Name.Len() >= NAME_SIZE)
            return false;
        if (Name.IsEmpty())
        {
            if (Source)
                Value = FGameplayTag();
            return true;
        }
        // A typo must not add a name to the global table or silently follow a redirect.
        const FName Key(*Name, FNAME_Find);
        if (Key.IsNone())
            return false;
        const FGameplayTag Registered = FGameplayTag::RequestGameplayTag(Key, false);
        if (!Registered.IsValid() || Registered.GetTagName() != Key)
            return false;
        if (Source)
            Value = Registered;
        return true;
    }

    bool TransferGameplayTags(FGameplayTagContainer& Value)
    {
        int32 Count = Value.Num();
        if (!Tag(6) || !Bytes(&Count, sizeof(Count)) || Count < 0 || Count > 4096) return false;
        FGameplayTagContainer Incoming;
        for (int32 Index = 0; Index < Count; ++Index)
        {
            FGameplayTag Item = Source ? FGameplayTag() : Value.GetByIndex(Index);
            if (!TransferGameplayTag(Item) || !Item.IsValid()) return false;
            if (Source) Incoming.AddTag(Item);
        }
        if (Source) Value = MoveTemp(Incoming);
        return true;
    }

    bool TransferArray(TArray<int32>& Values)
    {
        int32 Length = Values.Num();
        if (!Tag(3) || !Bytes(&Length, sizeof(Length)) || Length < 0 || Length > Remaining / int32(sizeof(int32)))
            return false;
        if (Source)
            Values.SetNumUninitialized(Length);
        return Bytes(Values.GetData(), Length * sizeof(int32));
    }

    bool TransferEnum(const UEnum* Enum, const FNumericProperty* Number, void* Address)
    {
        if (bNativePacket && Enum && Number)
        {
            // Native enums preserve their declared values, including gaps and aliases.
            int64 Raw = Source ? 0 : Number->GetSignedIntPropertyValue(Address);
            if (!Tag(32) || !Bytes(&Raw, sizeof(Raw)) || !Number->CanHoldValue(Raw) || !Enum->IsValidEnumValueOrBitfield(Raw))
                return false;
            if (Source) Number->SetIntPropertyValue(Address, Raw);
            return true;
        }
        if (!Enum || !Number || !Number->IsA<FByteProperty>() || !Tag(5))
            return false;
        // UHT keeps sparse byte values while Blueprint enums are renumbered. Both are emitted in ascending order.
        const int32 Index = Source ? 0 : Enum->GetIndexByValue(Number->GetUnsignedIntPropertyValue(Address));
        if (Index < 0 || Index >= MAX_uint8)
            return false;
        uint8 Ordinal = static_cast<uint8>(Index);
        if (!Bytes(&Ordinal, 1) || Ordinal >= Enum->NumEnums() - 1)
            return false;
        const int64 Raw = Enum->GetValueByIndex(Ordinal);
        if (Raw < 0 || Raw >= MAX_uint8)
            return false;
        if (Source)
            Number->SetIntPropertyValue(Address, static_cast<uint64>(Raw));
        return true;
    }

    template <typename T>
    bool TransferReference(const FObjectProperty* Field, void* Address, uint8 Kind)
    {
        TObjectPtr<T> Object = Source ? nullptr : Cast<T>(Field->GetObjectPropertyValue(Address));
        uint64 Key = 0;
        if (!Tag(Kind))
            return false;
        if (!Source)
            return FOrbitScriptBuffer::Transfer(Object, Kind, &Key, 1, false) == 1 && Bytes(&Key, sizeof(Key));
        // Both whole containers and individual element writes use the generic object tag.
        // Reject a valid handle to the wrong class before publishing it to UE.
        if (!Bytes(&Key, sizeof(Key)) || FOrbitScriptBuffer::Transfer(Object, Kind, &Key, 1, true) != 0 ||
            (bNativePacket && !Object && Field->HasAnyPropertyFlags(CPF_NonNullable)) ||
            (Object && !Object->IsA(Field->PropertyClass)))
            return false;
        Field->SetObjectPropertyValue(Address, Object.Get());
        return true;
    }

    bool TransferSoftReference(const FSoftObjectProperty& Field, void* Address)
    {
        const FOrbitSoftType Type = FOrbitSoftType::FromProperty(Field);
        FString Path;
        if (!Source)
            Path = Field.GetPropertyValue(Address).ToSoftObjectPath().ToString();
        // Preserve unloaded paths. Accepts checks resolved objects without loading assets.
        if (!Tag(Type.Kind) || !TransferString(Path) || !Type.Accepts(Path) ||
            (Path.IsEmpty() && Field.HasAnyPropertyFlags(CPF_NonNullable)))
            return false;
        if (Source)
            Field.SetPropertyValue(Address, FSoftObjectPtr(FSoftObjectPath(Path)));
        return true;
    }

    bool TransferClassReference(const FClassProperty& Field, void* Address)
    {
        const UClass* Base = Field.MetaClass.Get();
        TOrbitPathValue<FOrbitScriptBuffer::ClassKind> ClassPath;
        if (!Source)
        {
            UObject* Object = Field.GetObjectPropertyValue(Address);
            UClass* Value = Cast<UClass>(Object);
            if ((Object && !Value) || !OrbitNative::IsClassValue(Base, Value) ||
                (!Value && Field.HasAnyPropertyFlags(CPF_NonNullable)))
                return false;
            if (Value) ClassPath.Path = Value->GetPathName();
            return Packet(ClassPath);
        }
        if (!Packet(ClassPath)) return false;
        UClass* Value = ClassPath.Path.IsEmpty() ? nullptr : OrbitNative::ResolveClassValue(ClassPath.Path);
        if ((!Value && (!ClassPath.Path.IsEmpty() || Field.HasAnyPropertyFlags(CPF_NonNullable))) ||
            !OrbitNative::IsClassValue(Base, Value))
            return false;
        Field.SetObjectPropertyValue(Address, Value);
        return true;
    }

    template <typename T>
    bool Packet(T& Value)
    {
        constexpr bool bMap = std::is_same_v<T, TMap<int32, int32>>;
        constexpr int32 Stride = bMap ? 8 : 4;
        int32 Count = Source ? 0 : Value.Num();
        if (!Bytes(&Count, sizeof(Count)) || Count < 0 || Count > Remaining / Stride)
            return false;
        TArray<int32> Keys;
        if (Source)
            Value.Empty(Count);
        else
        {
            if constexpr (bMap)
                Value.GenerateKeyArray(Keys);
            else
                Keys = Value.Array();
            Keys.Sort();
        }
        int32 Previous = 0;
        for (int32 Index = 0; Index < Count; ++Index)
        {
            int32 Key = Source ? 0 : Keys[Index];
            if (!Bytes(&Key, sizeof(Key)) || (Index && Key <= Previous))
                return false;
            Previous = Key;
            if constexpr (bMap)
            {
                int32 Item = Source ? 0 : Value.FindChecked(Key);
                if (!Bytes(&Item, sizeof(Item)))
                    return false;
                if (Source)
                    Value.Add(Key, Item);
            }
            else if (Source)
                Value.Add(Key);
        }
        return true;
    }

    bool TransferMap(const FMapProperty* Property, void* Address, int32 Depth)
    {
        FScriptMapHelper Map(Property, Address);
        int32 Count = Source ? 0 : Map.Num();
        if (!Bytes(&Count, sizeof(Count)) || Count < 0 || Count > Remaining / 4 ||
            int64(Count) * (Property->KeyProp->GetSize() + Property->ValueProp->GetSize()) > MaxStructBytes * 8)
            return false;
        if (!Source)
        {
            for (auto It = Map.CreateIterator(); It; ++It)
                if (!TransferField(Property->KeyProp, Map.GetKeyPtr(It), Depth) ||
                    !TransferField(Property->ValueProp, Map.GetValuePtr(It), Depth))
                    return false;
            return true;
        }
        Map.EmptyValues(Count);
        FOrbitPendingValue Key(Property->KeyProp);
        for (int32 Index = 0; Index < Count; ++Index)
        {
            if (!TransferField(Key.Field, Key.Address, Depth))
                return false;
            void* Value = Map.FindOrAdd(Key.Address);
            if (Map.Num() != Index + 1 || !TransferField(Property->ValueProp, Value, Depth))
                return false;
        }
        return true;
    }

    bool TransferSet(const FSetProperty* Property, void* Address, int32 Depth)
    {
        FScriptSetHelper Set(Property, Address);
        int32 Count = Source ? 0 : Set.Num();
        const int32 Header = Encoded.Num();
        if (!Bytes(&Count, sizeof(Count)) || Count < 0 || Count > Remaining / 2)
            return false;
        if (!Source)
        {
            const auto* Reference = CastField<FObjectProperty>(Property->ElementProp);
            bool bHasNull = false;
            for (auto It = Set.CreateIterator(); It; ++It)
            {
                void* Element = Set.GetElementPtr(It);
                // GC can invalidate several distinct entries. They all map to a single null in HashSet.
                if (Reference)
                {
                    UObject* Object = Reference->GetObjectPropertyValue(Element);
                    if (!IsValid(Object) || (IsActorReference(Reference) && CastChecked<AActor>(Object)->IsActorBeingDestroyed()) ||
                        (FOrbitScriptBuffer::IsManagedComponentClass(Reference->PropertyClass) &&
                         !FOrbitScriptBuffer::IsLiveComponent(CastChecked<UActorComponent>(Object))))
                    {
                        if (bHasNull)
                        {
                            --Count;
                            continue;
                        }
                        bHasNull = true;
                    }
                }
                if (!TransferField(Property->ElementProp, Element, Depth))
                    return false;
            }
            if (Count != Set.Num())
                FMemory::Memcpy(Encoded.GetData() + Header, &Count, sizeof(Count));
            return true;
        }
        Set.EmptyElements(Count);
        FOrbitPendingValue Element(Property->ElementProp);
        for (int32 Index = 0; Index < Count; ++Index)
        {
            if (!TransferField(Element.Field, Element.Address, Depth))
                return false;
            Set.AddElement(Element.Address);
            if (Set.Num() != Index + 1)
                return false;
        }
        return true;
    }

    bool TransferContainerBody(const FProperty* Property, void* Address, int32 Depth)
    {
        if (const auto* Map = CastField<FMapProperty>(Property))
            return TransferMap(Map, Address, Depth);
        if (const auto* Set = CastField<FSetProperty>(Property))
            return TransferSet(Set, Address, Depth);
        const auto* PropertyArray = CastFieldChecked<FArrayProperty>(Property);
        FScriptArrayHelper Array(PropertyArray, Address);
        int32 Count = Source ? 0 : Array.Num();
        // An empty name has two one-byte tags followed by the UTF-16 length.
        const int32 MinBytes = bNativePacket ? 2 : (PropertyArray->Inner->IsA<FNameProperty>() ? 6 : 9);
        if (!Bytes(&Count, sizeof(Count)) || Count < 0 || Count > Remaining / MinBytes ||
            int64(Count) * PropertyArray->Inner->GetSize() > MaxStructBytes * 8)
            return false;
        if (Source)
            Array.Resize(Count);
        for (int32 Index = 0; Index < Count; ++Index)
            if (!TransferField(PropertyArray->Inner, Array.GetRawPtr(Index), Depth))
                return false;
        return true;
    }

    // Script map helpers already return an offset value address. Only struct members need a container offset.
    bool TransferField(const FProperty* Field, void* Address, int32 Depth)
    {
        if (Field->ArrayDim != 1)
            return false;
        if (bNativePacket)
        {
            if (Field->HasAnyPropertyFlags(CPF_Deprecated | CPF_EditorOnly) || Field->HasSetterOrGetter())
                return false;
            if (Field->IsA<FDoubleProperty>())
                return Tag(33) && Bytes(Address, sizeof(double)) && FMath::IsFinite(*static_cast<double*>(Address));
            if (Field->IsA<FInt64Property>())
                return Tag(34) && Bytes(Address, sizeof(int64));
            if (const auto* Byte = CastField<FByteProperty>(Field); Byte && !Byte->Enum)
                return Tag(35) && Bytes(Address, 1);
            if (const auto* Soft = CastField<FSoftObjectProperty>(Field))
                return TransferSoftReference(*Soft, Address);
            if (const auto* Picker = CastField<FClassProperty>(Field))
                return TransferClassReference(*Picker, Address);
            if (Field->IsA<FArrayProperty>() || Field->IsA<FMapProperty>() || Field->IsA<FSetProperty>())
                return TransferContainerBody(Field, Address, Depth);
        }
        if (Field->IsA<FIntProperty>())
            return Tag(6) && Bytes(static_cast<int32*>(Address), sizeof(int32));
        if (Field->IsA<FFloatProperty>())
        {
            auto* Value = static_cast<float*>(Address);
            return Tag(7) && Bytes(Value, sizeof(float)) && FMath::IsFinite(*Value);
        }
        if (const auto* Bool = CastField<FBoolProperty>(Field))
        {
            uint8 Value = Bool->GetPropertyValue(Address) ? 1 : 0;
            if (!Tag(8) || !Bytes(&Value, 1) || Value > 1)
                return false;
            if (Source)
                Bool->SetPropertyValue(Address, Value != 0);
            return true;
        }
        if (Field->IsA<FStrProperty>())
            return TransferString(*static_cast<FString*>(Address));
        if (Field->IsA<FNameProperty>())
            return Packet(*static_cast<FName*>(Address));
        if (Field->IsA<FTextProperty>())
            return Packet(*static_cast<FText*>(Address));
        if (const auto* Enum = CastField<FEnumProperty>(Field))
            return TransferEnum(Enum->GetEnum(), Enum->GetUnderlyingProperty(), Address);
        if (const auto* Byte = CastField<FByteProperty>(Field))
            return TransferEnum(Byte->Enum, Byte, Address);
        if (const auto* Object = CastField<FObjectProperty>(Field))
        {
            if (bNativePacket && Object->PropertyClass && !Object->IsA<FClassProperty>())
            {
                if (Object->PropertyClass->IsChildOf<AActor>())
                {
                    auto* Actor = Source ? nullptr : Cast<AActor>(Object->GetObjectPropertyValue(Address));
                    if (Actor && !OrbitNative::BorrowActor(Actor)) return false;
                    return TransferReference<AActor>(Object, Address, 4);
                }
                if (Object->PropertyClass->IsChildOf<UActorComponent>())
                {
                    if (!Tag(31)) return false;
                    uint64 Key = 0;
                    if (!Source)
                    {
                        auto* Part = Cast<UActorComponent>(Object->GetObjectPropertyValue(Address));
                        return (!Part || OrbitNative::TrackActorComponent(Part, &Key) == 0) && Bytes(&Key, sizeof(Key));
                    }
                    if (!Bytes(&Key, sizeof(Key))) return false;
                    auto* Part = Key ? OrbitNative::ResolveActorComponent(Key) : nullptr;
                    if (Key && (!Part || !Part->IsA(Object->PropertyClass))) return false;
                    if (!Part && Field->HasAnyPropertyFlags(CPF_NonNullable)) return false;
                    Object->SetObjectPropertyValue(Address, Part);
                    return true;
                }
                return TransferReference<UObject>(Object, Address, 9);
            }
            if (IsActorReference(Object))
                return TransferReference<AActor>(Object, Address, 4);
            if (FOrbitScriptBuffer::IsManagedComponentClass(Object->PropertyClass))
                return TransferReference<UActorComponent>(Object, Address, FOrbitScriptBuffer::ComponentKind);
            return (Object->PropertyClass == UObject::StaticClass() || IsManagedReference(Object)) &&
                   TransferReference<UObject>(Object, Address, 9);
        }
        if (!FOrbitScriptBuffer::ContainerType(Field).IsNone())
            return Tag(14) && TransferContainerBody(Field, Address, Depth);
        if (const auto* Map = CastField<FMapProperty>(Field))
            return Map->KeyProp->IsA<FIntProperty>() && Map->ValueProp->IsA<FIntProperty>() && Tag(12) &&
                   Packet(*static_cast<TMap<int32, int32>*>(Address));
        if (const auto* Set = CastField<FSetProperty>(Field))
            return Set->ElementProp->IsA<FIntProperty>() && Tag(13) && Packet(*static_cast<TSet<int32>*>(Address));
        if (const auto* Array = CastField<FArrayProperty>(Field))
        {
            if (const auto* Inner = CastField<FStructProperty>(Array->Inner))
            {
                if (!Inner->Struct || !Tag(11))
                    return false;
                const auto& Members = NestedMembers(Inner->Struct);
                return (Depth < 16 || Members.NativeTag) &&
                       TransferElements(Inner->Struct, static_cast<FScriptArray*>(Address), Members, Depth + 1);
            }
            return Array->Inner->IsA<FIntProperty>() && TransferArray(*static_cast<TArray<int32>*>(Address));
        }
        const auto* Struct = CastField<FStructProperty>(Field);
        if (!Struct || !Struct->Struct)
            return false;
        if (bNativePacket)
        {
            // These LWC types may contain SIMD padding. Transfer their finite components only.
            const auto Real = [this](double& V) { return Tag(33) && Bytes(&V, sizeof(V)) && FMath::IsFinite(V); };
            if (Struct->Struct == TBaseStructure<FVector2D>::Get())
            {
                auto& V = *static_cast<FVector2D*>(Address);
                return Tag(10) && Real(V.X) && Real(V.Y);
            }
            if (Struct->Struct == TBaseStructure<FVector4>::Get())
            {
                auto& V = *static_cast<FVector4*>(Address);
                return Tag(10) && Real(V.X) && Real(V.Y) && Real(V.Z) && Real(V.W);
            }
            if (Struct->Struct == TBaseStructure<FQuat>::Get())
            {
                auto& V = *static_cast<FQuat*>(Address);
                return Tag(10) && Real(V.X) && Real(V.Y) && Real(V.Z) && Real(V.W);
            }
        }
        if (bNativePacket && Struct->Struct == FInstancedStruct::StaticStruct())
            return TransferInstanced(*static_cast<FInstancedStruct*>(Address), Depth);
        if (Struct->Struct != TBaseStructure<FVector>::Get())
        {
            const auto& Members = NestedMembers(Struct->Struct);
            return (Depth < 16 || Members.NativeTag) && Tag(10) &&
                   TransferMembers(Members, static_cast<uint8*>(Address), Depth + 1);
        }
        auto& V = *static_cast<FVector*>(Address);
        return Tag(2) && Bytes(&V.X, sizeof(double)) && Bytes(&V.Y, sizeof(double)) && Bytes(&V.Z, sizeof(double)) &&
               !V.ContainsNaN();
    }

    // These are member tags inside the existing struct packet, never new call-frame slot kinds.
    static constexpr uint8 RotatorTag = 18;
    static constexpr uint8 TransformTag = 19;
    static constexpr uint8 LinearColorTag = 20;
    static constexpr uint8 GameplayTag = 23;
    static constexpr uint8 GameplayTagContainer = 38;
    static constexpr uint8 AssetTypeTag = 39;
    static constexpr uint8 AssetIdTag = 40;

    struct FMembers
    {
        TArray<const FProperty*, TInlineAllocator<8>> Fields;
        uint8 NativeTag = 0;

        int32 MinimumBytes() const
        {
            if (NativeTag == RotatorTag)
                return 1 + 3 * sizeof(double);
            if (NativeTag == TransformTag)
                return 1 + 10 * sizeof(double);
            if (NativeTag == LinearColorTag)
                return 1 + 4 * sizeof(float);
            if (NativeTag == AssetTypeTag) return 3 + sizeof(int32);
            if (NativeTag == AssetIdTag) return 5 + 2 * sizeof(int32);
            if (NativeTag == GameplayTagContainer) return 2 + sizeof(int32);
            if (NativeTag == GameplayTag)
                return 2 + sizeof(int32);
            return 2 * Fields.Num();
        }
    };
    using FLayout = TSharedPtr<const FMembers, ESPMode::NotThreadSafe>;

    // A recursive transfer must keep the parent list stable even if another lookup evicts it.
    TArray<TPair<UScriptStruct*, FLayout>, TInlineAllocator<4>> Layouts;

    const FMembers& NestedMembers(UScriptStruct* Type)
    {
        for (const auto& Layout : Layouts)
            if (Layout.Key == Type)
                return *Layout.Value;
        FLayout Layout = MembersFor(Type);
        if (bNativePacket && !Layout->NativeTag)
        {
            // UHT exports ASCII identifiers in case-insensitive ordinal order. Offsets and
            // padding vary by target. Never change the cached managed-struct layout.
            auto Sorted = MakeShared<FMembers, ESPMode::NotThreadSafe>(*Layout);
            Sorted->Fields.Sort([](const FProperty& A, const FProperty& B)
                                { return A.GetName().ToUpper() < B.GetName().ToUpper(); });
            Layout = Sorted;
        }
        return *Layouts.Emplace_GetRef(Type, Layout).Value;
    }

    static FLayout MembersFor(UScriptStruct* Type)
    {
        if (!IsInGameThread())
            return Describe(Type);
        auto& Layout = CachedField<FLayout, 256>(Type);
        if (!Layout)
            Layout = Describe(Type);
        return Layout;
    }

    static FLayout Describe(UScriptStruct* Type)
    {
        auto Members = MakeShared<FMembers, ESPMode::NotThreadSafe>();
        if (Type == TBaseStructure<FRotator>::Get())
            Members->NativeTag = RotatorTag;
        else if (Type == TBaseStructure<FTransform>::Get())
            Members->NativeTag = TransformTag;
        else if (Type == TBaseStructure<FLinearColor>::Get())
            Members->NativeTag = LinearColorTag;
        else if (Type == FGameplayTag::StaticStruct())
            Members->NativeTag = GameplayTag;
        else if (Type == FGameplayTagContainer::StaticStruct())
            Members->NativeTag = GameplayTagContainer;
        else if (Type == FPrimaryAssetType::StaticStruct())
            Members->NativeTag = AssetTypeTag;
        else if (Type == FPrimaryAssetId::StaticStruct())
            Members->NativeTag = AssetIdTag;
        if (Members->NativeTag)
            return Members;
        // Generated native declarations are already sorted by ordinal C# name. Shipping FNames may lose case.
        if (Type->StructFlags & STRUCT_Native)
        {
            for (TFieldIterator<FProperty> It(Type); It; ++It)
                Members->Fields.Add(*It);
            Members->Fields.Sort([](const FProperty& Left, const FProperty& Right)
                                 { return Left.GetOffset_ForInternal() < Right.GetOffset_ForInternal(); });
            return Members;
        }
        TArray<FOrbitMember, TInlineAllocator<8>> Named;
        for (TFieldIterator<FProperty> It(Type); It; ++It)
            Named.Add({Type->GetAuthoredNameForField(*It), *It});
        Named.Sort([](const FOrbitMember& Left, const FOrbitMember& Right)
                   { return Left.Name.Compare(Right.Name, ESearchCase::CaseSensitive) < 0; });
        for (const auto& Member : Named)
            Members->Fields.Add(Member.Field);
        return Members;
    }

    bool TransferInstanced(FInstancedStruct& Value, int32 Depth)
    {
        // Only construct known value types. Never resolve an arbitrary asset or class from a packet.
        if (Depth >= 16 || !Tag(10) || !Tag(35)) return false;
        const UScriptStruct* Type = Source ? nullptr : Value.GetScriptStruct();
        uint8 Kind = !Type ? 0 : Type == TBaseStructure<FVector>::Get() ? 2 :
            Type == TBaseStructure<FRotator>::Get() ? RotatorTag :
            Type == TBaseStructure<FTransform>::Get() ? TransformTag :
            Type == TBaseStructure<FLinearColor>::Get() ? LinearColorTag :
            Type == FGameplayTag::StaticStruct() ? GameplayTag : 255;
        if (!Bytes(&Kind, 1)) return false;
        if (Kind == 0)
        {
            if (Source) Value.Reset();
            return true;
        }
        UScriptStruct* Payload;
        switch (Kind)
        {
        case 2: Payload = TBaseStructure<FVector>::Get(); break;
        case RotatorTag: Payload = TBaseStructure<FRotator>::Get(); break;
        case TransformTag: Payload = TBaseStructure<FTransform>::Get(); break;
        case LinearColorTag: Payload = TBaseStructure<FLinearColor>::Get(); break;
        case GameplayTag: Payload = FGameplayTag::StaticStruct(); break;
        default: return false;
        }
        if (Source) Value.InitializeAs(Payload);
        if (Kind == 2)
        {
            auto& V = Value.GetMutable<FVector>();
            return Tag(2) && Bytes(&V.X, sizeof(double)) && Bytes(&V.Y, sizeof(double)) &&
                   Bytes(&V.Z, sizeof(double)) && !V.ContainsNaN();
        }
        return Tag(10) && TransferMembers(NestedMembers(Payload), Value.GetMutableMemory(), Depth + 1);
    }

    bool TransferTransform(FTransform& Value)
    {
        // FTransform's native storage depends on SIMD alignment. Match the managed
        // translation, XYZW rotation and scale order without copying native padding.
        if (!Source)
        {
            if (!Value.IsValid())
                return false;
            const FVector T = Value.GetTranslation();
            const FQuat R = Value.GetRotation();
            const FVector S = Value.GetScale3D();
            double Parts[] = {T.X, T.Y, T.Z, R.X, R.Y, R.Z, R.W, S.X, S.Y, S.Z};
            return Bytes(Parts, sizeof(Parts));
        }
        double Parts[10];
        if (!Bytes(Parts, sizeof(Parts)))
            return false;
        for (double Part : Parts)
            if (!FMath::IsFinite(Part))
                return false;
        const FQuat Rotation(Parts[3], Parts[4], Parts[5], Parts[6]);
        if (!Rotation.IsNormalized())
            return false;
        Value = FTransform(Rotation, FVector(Parts[0], Parts[1], Parts[2]), FVector(Parts[7], Parts[8], Parts[9]));
        return true;
    }

    bool TransferMembers(const FMembers& Members, uint8* Address, int32 Depth = 1)
    {
        if (Members.NativeTag && !Tag(Members.NativeTag))
            return false;
        if (Members.NativeTag == RotatorTag)
        {
            auto& R = *reinterpret_cast<FRotator*>(Address);
            return Bytes(&R.Pitch, sizeof(double)) && Bytes(&R.Yaw, sizeof(double)) &&
                   Bytes(&R.Roll, sizeof(double)) && !R.ContainsNaN();
        }
        if (Members.NativeTag == TransformTag)
            return TransferTransform(*reinterpret_cast<FTransform*>(Address));
        if (Members.NativeTag == AssetTypeTag || Members.NativeTag == AssetIdTag)
        {
            auto* Id = Members.NativeTag == AssetIdTag ? reinterpret_cast<FPrimaryAssetId*>(Address) : nullptr;
            auto& Type = Id ? Id->PrimaryAssetType : *reinterpret_cast<FPrimaryAssetType*>(Address);
            FName Name = Type.GetName();
            if (!Packet(Name) || (Id && !Packet(Id->PrimaryAssetName))) return false;
            if (Source) Type = FPrimaryAssetType(Name);
            return true;
        }
        if (Members.NativeTag == GameplayTagContainer)
            return TransferGameplayTags(*reinterpret_cast<FGameplayTagContainer*>(Address));
        if (Members.NativeTag == GameplayTag)
            return TransferGameplayTag(*reinterpret_cast<FGameplayTag*>(Address));
        if (Members.NativeTag == LinearColorTag)
        {
            auto& C = *reinterpret_cast<FLinearColor*>(Address);
            return Bytes(&C.R, sizeof(float)) && Bytes(&C.G, sizeof(float)) && Bytes(&C.B, sizeof(float)) &&
                   Bytes(&C.A, sizeof(float)) && FMath::IsFinite(C.R) && FMath::IsFinite(C.G) &&
                   FMath::IsFinite(C.B) && FMath::IsFinite(C.A);
        }
        for (const FProperty* Member : Members.Fields)
            if ((bNativePacket && Member->HasAnyPropertyFlags(CPF_NativeAccessSpecifierPrivate | CPF_NativeAccessSpecifierProtected)) ||
                !TransferField(Member, Member->ContainerPtrToValuePtr<void>(Address), Depth))
                return false;
        return !Members.Fields.IsEmpty();
    }

    bool TransferElements(UScriptStruct* Type, FScriptArray* Array, const FMembers& Members, int32 Depth = 1)
    {
        const int32 Stride = Type->GetStructureSize();
        const uint32 Alignment = Type->GetMinAlignment();
        int32 Count = Source ? 0 : Array->Num();
        // Each member consumes at least a tag and a byte. Bound allocation before constructing any elements.
        if (!Bytes(&Count, sizeof(Count)) || Count < 0 ||
            int64(Count) * (int32(sizeof(int32)) + Members.MinimumBytes()) > Remaining ||
            int64(Count) * Stride > MaxStructBytes * 8)
            return false;
        FScriptArray Pending;
        FScriptArray* Values = Source ? &Pending : Array;
        if (Source && Count)
        {
            Pending.Add(Count, Stride, Alignment);
            Type->InitializeStruct(Pending.GetData(), Count);
        }
        bool bValid = true;
        auto* Data = static_cast<uint8*>(Values->GetData());
        for (int32 Index = 0; Index < Count; ++Index)
        {
            int32 Length = 0;
            const int32 Header = Encoded.Num();
            if (!Bytes(&Length, sizeof(Length)) || Length < 0 || Length > Remaining)
            {
                bValid = false;
                break;
            }
            const int32 Before = Remaining;
            if (!TransferMembers(Members, Data + Index * Stride, Depth) || (Source && Length != Before - Remaining))
            {
                bValid = false;
                break;
            }
            if (!Source)
            {
                Length = Before - Remaining;
                FMemory::Memcpy(Encoded.GetData() + Header, &Length, sizeof(Length));
            }
        }
        if (!Source)
            return bValid;
        if (Depth == 1)
            bValid &= Remaining == 0;
        // Move only complete arrays. Destroy the old non-trivial elements before transferring ownership.
        if (bValid && Array)
        {
            if (Array->Num())
                Type->DestroyStruct(Array->GetData(), Array->Num());
            Array->MoveAssign(Pending, Stride, Alignment);
        }
        if (Pending.Num())
            Type->DestroyStruct(Pending.GetData(), Pending.Num());
        return bValid;
    }

  public:
    FOrbitStructTransfer(const void* Input, int32 Size, bool bNative = false)
        : Source(static_cast<const uint8*>(Input)), Remaining(Size), bNativePacket(bNative) {}

    static const FProperty* MemberAt(UScriptStruct* Type, int32 Ordinal)
    {
        const auto Members = MembersFor(Type);
        return Members->Fields.IsValidIndex(Ordinal) ? Members->Fields[Ordinal] : nullptr;
    }

    int32 RunElement(const FProperty* Property, void* Value)
    {
        if (!TransferField(Property, Value, 0))
            return -4;
        return Source ? Remaining : Encoded.Num();
    }

    bool RunContainer(const FProperty* Property, void* Address)
    {
        if (FOrbitScriptBuffer::ContainerType(Property).IsNone())
            return false;
        if (!Source)
            return TransferContainerBody(Property, Address, 0);
        FOrbitPendingValue Pending(Property);
        if (!TransferContainerBody(Property, Pending.Address, 0) || Remaining)
            return false;
        if (!Address)
            return true;
        if (const auto* Map = CastField<FMapProperty>(Property))
            FScriptMapHelper(Map, Address).MoveAssign(Pending.Address);
        else if (const auto* Array = CastField<FArrayProperty>(Property))
            FScriptArrayHelper(Array, Address).MoveAssign(Pending.Address);
        else
        {
            FScriptSetHelper Set(CastFieldChecked<FSetProperty>(Property), Address);
            // Unlike FScriptMapHelper, FScriptSetHelper::MoveAssign does not destroy old elements.
            Set.EmptyElements();
            Set.MoveAssign(Pending.Address);
        }
        return true;
    }

    bool Run(UScriptStruct* Type, bool bArray, void* Address)
    {
        // Script arrays use per-element lengths. Native arrays instead go through
        // TransferContainerBody on their FArrayProperty, never this single-row path.
        if (bNativePacket && (bArray || !Tag(10)))
            return false;
        const auto& Members = NestedMembers(Type);
        if (!Members.NativeTag && Members.Fields.IsEmpty())
            return false;
        if (bArray)
            return TransferElements(Type, static_cast<FScriptArray*>(Address), Members);
        if (!Source)
            return TransferMembers(Members, static_cast<uint8*>(Address));
        FStructOnScope Pending(Type);
        if (!TransferMembers(Members, Pending.GetStructMemory()) || Remaining)
            return false;
        if (Address)
            Type->CopyScriptStruct(Address, Pending.GetStructMemory());
        return true;
    }

    template <typename T>
    int32 RunPacket(T& Value, void* Data, int32 Capacity)
    {
        if (Source)
        {
            T Pending;
            if (!Packet(Pending) || Remaining)
                return -4;
            Value = MoveTemp(Pending);
            return 0;
        }
        if (!Packet(Value))
            return -4;
        if (Encoded.Num() <= Capacity)
            FMemory::Memcpy(Data, Encoded.GetData(), Encoded.Num());
        return Encoded.Num();
    }

    TArray<uint8> TakeBytes()
    {
        return MoveTemp(Encoded);
    }
};

template <typename T>
int32 TransferPacket(T& Value, void* Data, int32 Count, bool bWrite)
{
    if (Count < 0 || Count > MaxStructBytes || (Count && !Data) || (bWrite && !Count))
        return -2;
    FOrbitStructTransfer Transfer(bWrite ? Data : nullptr, bWrite ? Count : MaxStructBytes);
    return Transfer.RunPacket(Value, Data, Count);
}

int32 TransferValue(UScriptStruct* Type, void* Address, bool bArray, void* Data, int32 Count, bool bWrite)
{
    if (!Type || !Address || Count < 0 || Count > MaxStructBytes || (Count && !Data) || (bWrite && !Count))
        return -2;
    if (bWrite)
        return FOrbitScriptBuffer::DecodeStruct(Type, bArray, {static_cast<const uint8*>(Data), Count}, Address) ? 0
                                                                                                                 : -4;
    TArray<uint8> Encoded;
    if (!FOrbitScriptBuffer::EncodeStruct(Type, bArray, Address, Encoded))
        return -4;
    if (Encoded.Num() <= Count)
        FMemory::Memcpy(Data, Encoded.GetData(), Encoded.Num());
    return Encoded.Num();
}
}

const FProperty* FOrbitScriptBuffer::FindDeclaredProperty(UClass* Owner, FName Name)
{
    if (!Owner || Name.IsNone())
        return nullptr;
    if (!IsInGameThread())
        return FindFProperty<FProperty>(Owner, Name, EFieldIterationFlags::None);
    auto& Field = CachedField<const FProperty*, 1024>(Owner, Name);
    if (!Field)
        Field = FindFProperty<FProperty>(Owner, Name, EFieldIterationFlags::None);
    return Field;
}

const FProperty* OrbitElements::MemberAt(UScriptStruct* Type, int32 Ordinal)
{
    return FOrbitStructTransfer::MemberAt(Type, Ordinal);
}

bool OrbitElements::Decode(const FProperty* Property, TConstArrayView<uint8>& Input, void* Value)
{
    if (Input.IsEmpty())
        return false;
    FOrbitStructTransfer Reader(Input.GetData(), Input.Num());
    const int32 Remaining = Reader.RunElement(Property, Value);
    if (Remaining < 0)
        return false;
    Input = Input.Right(Remaining);
    return true;
}

int32 OrbitElements::Encode(const FProperty* Property, void* Value, void* Output)
{
    FOrbitStructTransfer Writer(nullptr, MaxBytes);
    const int32 Length = Writer.RunElement(Property, Value);
    if (Length > 0)
        FMemory::Memcpy(Output, Writer.TakeBytes().GetData(), Length);
    return Length;
}

FName FOrbitScriptBuffer::ContainerType(const FProperty* Property)
{
    const FString Name = ContainerName(Property);
    return Name.IsEmpty() || Name.Len() >= NAME_SIZE ? NAME_None : FName(*Name);
}

bool FOrbitScriptBuffer::EncodeContainer(const FProperty* Property, const void* Value, TArray<uint8>& Bytes)
{
    FOrbitStructTransfer Transfer(nullptr, MaxStructBytes);
    if (!Value || !Transfer.RunContainer(Property, const_cast<void*>(Value)))
        return false;
    Bytes = Transfer.TakeBytes();
    return true;
}

bool FOrbitScriptBuffer::DecodeContainer(const FProperty* Property, TConstArrayView<uint8> Bytes, void* Value)
{
    if (Bytes.IsEmpty() || Bytes.Num() > MaxStructBytes)
        return false;
    FOrbitStructTransfer Transfer(Bytes.GetData(), Bytes.Num());
    return Transfer.RunContainer(Property, Value);
}

int32 FOrbitScriptBuffer::TransferContainer(const FProperty* Property, void* Value, int32 Kind, void* Data, int32 Count,
                                            bool bWrite)
{
    if (Kind != 14 || !Value || Count < 0 || Count > MaxStructBytes || (Count && !Data) || (bWrite && !Count))
        return -2;
    if (bWrite)
        return DecodeContainer(Property, {static_cast<const uint8*>(Data), Count}, Value) ? 0 : -4;
    TArray<uint8> Encoded;
    if (!EncodeContainer(Property, Value, Encoded))
        return -4;
    if (Encoded.Num() <= Count)
        FMemory::Memcpy(Data, Encoded.GetData(), Encoded.Num());
    return Encoded.Num();
}

FOrbitSoftType FOrbitSoftType::FromProperty(const FSoftObjectProperty& Field)
{
    if (const auto* Class = CastField<FSoftClassProperty>(&Field))
        return {Class->MetaClass.Get(), ClassKind};
    return {Field.PropertyClass.Get(), ObjectKind};
}

bool FOrbitSoftType::Accepts(const FString& Path) const
{
    if (!IsInGameThread() || !IsValid(Base) || (Kind != ObjectKind && Kind != ClassKind))
        return false;
    if (Path.IsEmpty())
        return true;
    if (!ValidSoftPath(Path, Kind == ClassKind))
        return false;
    // ResolveObject checks already loaded objects and PIE remapping. Never
    // replace the stored asset path with the PIE path or synchronously load it.
    UObject* Object = FSoftObjectPath(Path).ResolveObject();
    if (!Object)
        return true;
    if (!IsValid(Object))
        return false;
    if (Kind == ObjectKind)
        return Object->IsA(Base);
    const UClass* Class = Cast<UClass>(Object);
    return Class && Class->IsChildOf(Base);
}

int32 FOrbitSoftType::Transfer(FString& Path, int32 RequestKind, void* Data, int32 Count, bool bWrite) const
{
    if (Kind != RequestKind || (Kind != ObjectKind && Kind != ClassKind) || !IsInGameThread() || !IsValid(Base))
        return -2;
    auto Exchange = [&]<uint8 Tag>()
    {
        TOrbitPathValue<Tag> Packet;
        if (!bWrite)
        {
            if (!Accepts(Path))
                return -4;
            Packet.Path = Path;
        }
        const int32 Result = TransferPacket(Packet, Data, Count, bWrite);
        if (bWrite && Result == 0)
        {
            if (!Accepts(Packet.Path))
                return -4;
            Path = MoveTemp(Packet.Path);
        }
        return Result;
    };
    return Kind == ClassKind ? Exchange.operator()<ClassKind>() : Exchange.operator()<ObjectKind>();
}

int32 FOrbitScriptBuffer::TransferClass(UClass* Base, UClass*& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    if (Kind != ClassKind || !IsInGameThread() || !IsValid(Base))
        return -2;
    TOrbitPathValue<ClassKind> Packet;
    if (!bWrite)
    {
        if (!OrbitNative::IsClassValue(Base, Value))
            return -4;
        if (Value)
            Packet.Path = Value->GetPathName();
        return TransferPacket(Packet, Data, Count, false);
    }
    const int32 Result = TransferPacket(Packet, Data, Count, true);
    if (Result != 0)
        return Result;
    UClass* Resolved = Packet.Path.IsEmpty() ? nullptr : OrbitNative::ResolveClassValue(Packet.Path);
    if ((!Resolved && !Packet.Path.IsEmpty()) || !OrbitNative::IsClassValue(Base, Resolved))
        return -4;
    Value = Resolved;
    return 0;
}

int32 FOrbitScriptBuffer::Transfer(FName& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    return Kind == NameKind ? TransferPacket(Value, Data, Count, bWrite) : -2;
}

int32 FOrbitScriptBuffer::Transfer(FText& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    return Kind == TextKind ? TransferPacket(Value, Data, Count, bWrite) : -2;
}

int32 FOrbitScriptBuffer::Transfer(TMap<int32, int32>& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    return Kind == 12 ? TransferPacket(Value, Data, Count, bWrite) : -2;
}

int32 FOrbitScriptBuffer::Transfer(TSet<int32>& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    return Kind == 13 ? TransferPacket(Value, Data, Count, bWrite) : -2;
}

bool FOrbitCallFrame::TransferNativeValue(int32 Index, const FProperty& Field, void* Container, bool bWrite)
{
    FOrbitPendingValue Pending(&Field);
    if (bWrite)
    {
        const auto* Packet = Find<FStructValue>(Index);
        if (!Packet || Packet->bArray || Packet->Type || Packet->Bytes.IsEmpty() || Packet->Bytes.Num() > MaxStructBytes)
            return false;
        FOrbitStructTransfer Decoder(Packet->Bytes.GetData(), Packet->Bytes.Num(), true);
        if (Decoder.RunElement(&Field, Pending.Address) != 0)
            return false;
        Field.SetValue_InContainer(Container, Pending.Address);
        return true;
    }
    Field.GetValue_InContainer(Container, Pending.Address);
    FOrbitStructTransfer Encoder(nullptr, MaxStructBytes, true);
    if (Encoder.RunElement(&Field, Pending.Address) <= 0)
        return false;
    return Store(Index, FStructValue{nullptr, false, Encoder.TakeBytes()});
}

bool FOrbitScriptBuffer::EncodeStruct(UScriptStruct* Type, bool bArray, const void* Value, TArray<uint8>& Bytes, bool bNative)
{
    FOrbitStructTransfer Transfer(nullptr, MaxStructBytes, bNative);
    if (!Type || !Value || !Transfer.Run(Type, bArray, const_cast<void*>(Value)))
        return false;
    Bytes = Transfer.TakeBytes();
    return true;
}

bool FOrbitScriptBuffer::DecodeStruct(UScriptStruct* Type, bool bArray, TConstArrayView<uint8> Bytes, void* Value)
{
    if (!Type || Bytes.IsEmpty() || Bytes.Num() > MaxStructBytes)
        return false;
    FOrbitStructTransfer Transfer(Bytes.GetData(), Bytes.Num());
    return Transfer.Run(Type, bArray, Value);
}

int32 FOrbitScriptBuffer::TransferStruct(UScriptStruct* Type, void* Address, int32 Kind, void* Data, int32 Count,
                                         bool bWrite)
{
    return Kind == 10 ? TransferValue(Type, Address, false, Data, Count, bWrite) : -2;
}

int32 FOrbitScriptBuffer::TransferStructArray(UScriptStruct* Type, void* Address, int32 Kind, void* Data, int32 Count,
                                              bool bWrite)
{
    return Kind == 11 ? TransferValue(Type, Address, true, Data, Count, bWrite) : -2;
}
