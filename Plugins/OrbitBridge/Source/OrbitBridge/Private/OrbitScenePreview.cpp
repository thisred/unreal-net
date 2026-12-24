#include "OrbitScenePreview.h"

#if WITH_EDITOR
#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "Serialization/MemoryReader.h"

namespace
{
const FName PreviewTag(TEXT("UnrealNet.EditorPreview"));
enum class EPreviewKind : uint8 { Pivot, Mesh, Instances, Box, Text, Light };

// The file is a bounded stream of plain values. Never deserialize arbitrary UObject classes.
class FPreviewReader final : public FMemoryReader
{
  public:
    explicit FPreviewReader(const TArray<uint8>& Data) : FMemoryReader(Data) {}

    FString String()
    {
        int32 Count = 0;
        *this << Count;
        if (Count >= 0 || Count < -1024 || -Count * 2 > TotalSize() - Tell())
        {
            SetError();
            return {};
        }
        TCHAR Text[1024];
        Serialize(Text, -Count * sizeof(TCHAR));
        if (IsError() || Text[-Count - 1] || FCString::Strlen(Text) != -Count - 1)
        {
            SetError();
            return {};
        }
        return FString(Text);
    }

    int32 Count(int32 Limit)
    {
        int32 N = 0;
        *this << N;
        if (N < 0 || N > Limit) SetError();
        return IsError() ? 0 : N;
    }

    template <typename T> T* Asset()
    {
        const FString Path = String();
        if (IsError() || !(Path.StartsWith(TEXT("/Engine/")) || Path.StartsWith(TEXT("/Game/"))) ||
            !FPackageName::IsValidObjectPath(Path))
            return nullptr;
        return LoadObject<T>(nullptr, *Path);
    }
};

bool ValidColor(const FLinearColor& Color)
{
    return FMath::IsFinite(Color.R) && FMath::IsFinite(Color.G) &&
           FMath::IsFinite(Color.B) && FMath::IsFinite(Color.A);
}

bool ReadPreview(FPreviewReader& Ar, AActor* Owner, float Scale, TArray<USceneComponent*>& Parts)
{
    int32 Version = 0;
    Ar << Version;
    if (Version != 0x554E5001) return false;
    const FName Group(*Ar.String());
    TArray<UMaterialInstanceDynamic*> Materials;
    const int32 MaterialCount = Ar.Count(4096);
    for (int32 I = 0; I < MaterialCount; ++I)
    {
        auto* Base = Ar.Asset<UMaterialInterface>();
        if (!Base) return false;
        auto* Material = UMaterialInstanceDynamic::Create(Base, Owner);
        if (!Material) return false;
        Materials.Add(Material);
        for (int32 N = Ar.Count(256); N > 0; --N)
        {
            const FName Name(*Ar.String());
            FLinearColor Value;
            Ar << Value;
            if (Ar.IsError() || !ValidColor(Value)) return false;
            Material->SetVectorParameterValue(Name, Value);
        }
        for (int32 N = Ar.Count(256); N > 0; --N)
        {
            const FName Name(*Ar.String());
            float Value = 0;
            Ar << Value;
            if (Ar.IsError() || !FMath::IsFinite(Value)) return false;
            Material->SetScalarParameterValue(Name, Value);
        }
    }

    const int32 Nodes = Ar.Count(65536);
    for (int32 I = 0; I < Nodes; ++I)
    {
        uint8 KindByte = 0;
        int32 Parent = -1;
        Ar << KindByte << Parent;
        const FName Tag(*Ar.String());
        FTransform Local;
        Ar << Local;
        if (Ar.IsError() || Parent < -1 || Parent >= I || !Local.IsValid()) return false;
        auto Make = [&]<typename T>() {
            auto* Part = NewObject<T>(Owner, NAME_None, RF_Transient);
            // Tear down temporary children before Kismet replaces the SCS root.
            // Otherwise UE can promote the preview pivot to root during an edit.
            Part->CreationMethod = EComponentCreationMethod::UserConstructionScript;
            Part->ComponentTags.Add(PreviewTag);
            if (!Group.IsNone()) Part->ComponentTags.AddUnique(Group);
            if (!Tag.IsNone()) Part->ComponentTags.AddUnique(Tag);
            Part->SetMobility(EComponentMobility::Movable);
            Part->SetupAttachment(Parent == -1 ? Owner->GetRootComponent() : Parts[Parent]);
            Part->SetRelativeTransform(Local);
            Part->SetCanEverAffectNavigation(false);
            Parts.Add(Part);
            return Part;
        };
        const auto Kind = static_cast<EPreviewKind>(KindByte);
        switch (Kind)
        {
        case EPreviewKind::Pivot:
            Make.operator()<USceneComponent>();
            break;
        case EPreviewKind::Mesh:
        case EPreviewKind::Instances:
        {
            UStaticMesh* Asset = Ar.Asset<UStaticMesh>();
            int32 Index = -1;
            Ar << Index;
            const FName Profile(*Ar.String());
            uint8 Hidden = 0, Shadow = 0;
            Ar << Hidden << Shadow;
            if (!Asset || Ar.IsError() || Index < -1 || Index >= MaterialCount) return false;
            auto* Batch = Kind == EPreviewKind::Instances ? Make.operator()<UInstancedStaticMeshComponent>() : nullptr;
            UStaticMeshComponent* Mesh = Batch ? Batch : Make.operator()<UStaticMeshComponent>();
            Mesh->SetStaticMesh(Asset);
            if (Index >= 0) Mesh->SetMaterial(0, Materials[Index]);
            Mesh->SetCollisionProfileName(Profile);
            Mesh->SetGenerateOverlapEvents(false);
            Mesh->SetCastShadow(Shadow != 0);
            Mesh->SetVisibility(!Hidden);
            if (Batch)
            {
                const int32 Count = Ar.Count(65536);
                if (Ar.IsError() || Count * 80 > Ar.TotalSize() - Ar.Tell()) return false;
                TArray<FTransform> Instances;
                Instances.SetNum(Count);
                for (auto& Transform : Instances)
                {
                    Ar << Transform;
                    if (Ar.IsError() || !Transform.IsValid()) return false;
                }
                Batch->AddInstances(Instances, false, false, false);
            }
            break;
        }
        case EPreviewKind::Box:
        {
            FVector Extent;
            Ar << Extent;
            if (Ar.IsError() || Extent.ContainsNaN() || Extent.GetMin() < 0) return false;
            auto* Box = Make.operator()<UBoxComponent>();
            Box->SetBoxExtent(Extent);
            Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            break;
        }
        case EPreviewKind::Text:
        {
            const FString Text = Ar.String();
            float Height = 0;
            FLinearColor Color;
            Ar << Height << Color;
            if (Ar.IsError() || !ValidColor(Color) || !FMath::IsFinite(Height) || Height <= 0) return false;
            auto* Label = Make.operator()<UTextRenderComponent>();
            Label->SetText(FText::FromString(Text));
            Label->SetHorizontalAlignment(EHTA_Center);
            Label->SetVerticalAlignment(EVRTA_TextCenter);
            Label->SetWorldSize(Height);
            Label->SetTextRenderColor(Color.ToFColor(true));
            Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Label->SetCastShadow(false);
            break;
        }
        case EPreviewKind::Light:
        {
            FLinearColor Color;
            float Power = 0, Radius = 0, Falloff = 0;
            uint8 Shadow = 0;
            Ar << Color << Power << Radius << Falloff << Shadow;
            if (Ar.IsError() || !ValidColor(Color) || !FMath::IsFinite(Power * Scale) ||
                !FMath::IsFinite(Radius) || !FMath::IsFinite(Falloff) || Radius <= 0 || Falloff < 0) return false;
            auto* Light = Make.operator()<UPointLightComponent>();
            Light->SetUseInverseSquaredFalloff(Falloff == 0);
            if (Falloff > 0) Light->SetLightFalloffExponent(Falloff);
            Light->SetLightColor(Color);
            Light->SetAttenuationRadius(Radius);
            Light->SetIntensity(Power * Scale);
            Light->SetCastShadows(Shadow != 0);
            break;
        }
        default:
            return false;
        }
    }
    return !Ar.IsError() && Ar.AtEnd();
}
} // namespace
#endif

void UOrbitScenePreview::ClearScenePreview(AActor* Owner)
{
#if WITH_EDITOR
    if (!IsInGameThread() || !IsValid(Owner)) return;
    TInlineComponentArray<USceneComponent*> Parts(Owner);
    for (auto* Part : Parts)
        if (IsValid(Part) && Part->HasAnyFlags(RF_Transient) && Part->ComponentHasTag(PreviewTag))
            Part->DestroyComponent();
#endif
}

bool UOrbitScenePreview::BuildScenePreview(AActor* Owner, const FString& Name, float LightScale)
{
#if WITH_EDITOR
    if (!IsInGameThread() || !IsValid(Owner) || !Owner->GetRootComponent() || !Owner->GetWorld() ||
        Owner->GetWorld()->IsGameWorld() || IsRunningCommandlet() || !FMath::IsFinite(LightScale) ||
        Name.IsEmpty() || Name.Len() > 128)
        return false;
    for (TCHAR C : Name)
        if (!FChar::IsAlnum(C) && C != TEXT('_') && C != TEXT('-')) return false;
    const FString Path = FPaths::ProjectIntermediateDir() / TEXT("UnrealNet") / (Name + TEXT(".preview"));
    TArray<uint8> Bytes;
    const int64 Size = IFileManager::Get().FileSize(*Path);
    if (Size <= 0 || Size > 32 * 1024 * 1024 || !FFileHelper::LoadFileToArray(Bytes, *Path)) return false;
    FPreviewReader Ar(Bytes);
    TArray<USceneComponent*> Old;
    Owner->GetComponents(Old);
    TArray<USceneComponent*> Created;
    if (!ReadPreview(Ar, Owner, LightScale, Created))
    {
        for (int32 I = Created.Num() - 1; I >= 0; --I) Created[I]->DestroyComponent();
        return false;
    }
    for (auto* Part : Old)
        if (IsValid(Part) && Part->HasAnyFlags(RF_Transient) && Part->ComponentHasTag(PreviewTag))
            Part->DestroyComponent();
    for (auto* Part : Created) Part->RegisterComponent();
    return true;
#else
    return false;
#endif
}
