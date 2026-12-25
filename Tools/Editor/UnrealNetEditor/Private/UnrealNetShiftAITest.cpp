#if WITH_DEV_AUTOMATION_TESTS

#include "AIController.h"
#include "ActorFactories/ActorFactory.h"
#include "Builders/CubeBuilder.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "EngineUtils.h"
#include "Editor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "GameFramework/Character.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StructOnScope.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftAI
{
// The puzzle builds its floor in BeginPlay. For this second PIE run build a temporary
// walkable strip in the editor world so UE can bake a real Recast mesh before duplication.
class FBuildNavigation final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    double Start = 0;
  public:
    explicit FBuildNavigation(FAutomationTestBase& InTest) : Test(InTest) {}
    bool Update() override
    {
        UWorld* World = GEditor->GetEditorWorldContext().World();
        auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
        if (!Nav)
        {
            Test.AddError(TEXT("Missing navigation system."));
            return true;
        }
        if (!Start)
        {
            auto* Floor = World->SpawnActor<AStaticMeshActor>(FVector(560,245,-53), FRotator::ZeroRotator);
            auto* Bounds = World->SpawnActor<ANavMeshBoundsVolume>(FVector(560,245,60), FRotator::ZeroRotator);
            if (!Floor || !Bounds || !Floor->GetStaticMeshComponent()->SetStaticMesh(
                LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"))))
            {
                Test.AddError(TEXT("Could not create the navigation test floor."));
                return true;
            }
            Floor->SetActorScale3D(FVector(12,6,1));
            auto* Box = NewObject<UCubeBuilder>();
            Box->X = 1200;
            Box->Y = 600;
            Box->Z = 500;
            UActorFactory::CreateBrushForVolumeActor(Bounds, Box);
            Bounds->SetActorLocation(FVector(560,245,60));
            Nav->OnNavigationBoundsUpdated(Bounds);
            Start = FPlatformTime::Seconds();
            return false;
        }
        if (FPlatformTime::Seconds() - Start < 3) return false;
        Nav->Build();
        FNavLocation At;
        if (!Nav->ProjectPointToNavigation(FVector(300,245,65), At, FVector(60,60,140)))
        {
            Test.AddError(TEXT("The temporary Recast mesh has no walkable start."));
            return true;
        }
        FStartPIECommand(false).Update();
        return true;
    }
};

class FCheck final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    bool bOutbound = false;
    FString Mode;
    bool bMoving = false;
    double Deadline = FPlatformTime::Seconds() + 90;
    bool bStopping = false;

    bool Fail(const FString& Reason)
    {
        Test.AddError(Reason);
        if (GEditor->IsPlaySessionInProgress()) FEndPlayMapCommand().Update();
        return true;
    }
  public:
    FCheck(FAutomationTestBase& InTest, const FString& InMode) : Test(InTest), Mode(InMode) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline) return Fail(TEXT("Timed out waiting for the AI probe."));
        if (bStopping)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld) return false;
            Test.AddInfo(FString::Printf(TEXT("Verified ShiftAI %s."), *Mode));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay()) return false;
        UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftSentinel"));
        if (!Type) return Fail(TEXT("Missing prepared sentinel class."));
        ACharacter* Pawn = nullptr;
        for (TActorIterator<ACharacter> It(World, Type); It; ++It)
        {
            if (Pawn) return Fail(TEXT("More than one sentinel spawned."));
            Pawn = *It;
        }
        if (!Pawn)
            return World->GetTimeSeconds() > 12 ? Fail(TEXT("The challenge did not spawn a sentinel.")) : false;
        auto* AI = Cast<AAIController>(Pawn->GetController());
        auto* Board = AI ? AI->GetBlackboardComponent() : nullptr;
        auto* Tree = AI ? Cast<UBehaviorTreeComponent>(AI->GetBrainComponent()) : nullptr;
        const auto* RouteProperty = FindFProperty<FIntProperty>(Type, TEXT("PatrolMode"));
        const int32 Route = RouteProperty ? RouteProperty->GetPropertyValue_InContainer(Pawn) : 0;
        if (!Tree || !Board || !Tree->IsRunning() || !Route)
        {
            if (World->GetTimeSeconds() < 5) return false;
            return Fail(FString::Printf(TEXT("Controller %s, blackboard %s, tree %s, route %d"),
                *GetNameSafe(AI), *GetNameSafe(Board), *GetNameSafe(Tree), Route));
        }
        if (Route != (Mode == TEXT("NavMesh") ? 2 : 1)) return Fail(TEXT("Unexpected navigation mode."));
        const FVector Turn = Board->GetValueAsVector(TEXT("Waypoint0"));
        const FVector Home = Board->GetValueAsVector(TEXT("Waypoint1"));
        if (FVector::Dist2D(Turn, FVector(820,245,0)) > 65 || FVector::Dist2D(Home, FVector(300,245,0)) > 65)
            return Fail(TEXT("The blackboard does not contain the C# patrol targets."));
        const FVector At = Pawn->GetActorLocation();
        bMoving |= AI->GetMoveStatus() == EPathFollowingStatus::Moving;
        bOutbound |= FVector::Dist2D(At, Turn) < 75;
        if (!bOutbound || !bMoving || FVector::Dist2D(At, Home) >= 75)
            return World->GetTimeSeconds() > 22 ? Fail(FString::Printf(TEXT("Patrol stalled at %s, route %d, moving %d, turn %d."),
                *At.ToString(), Route, bMoving, bOutbound)) : false;
        const auto* Checks = FindFProperty<FIntProperty>(Type, TEXT("WaypointChecks"));
        const auto* Detected = FindFProperty<FIntProperty>(Type, TEXT("DetectionMask"));
        const int32 Visits = Checks ? Checks->GetPropertyValue_InContainer(Pawn) : -1;
        const int32 Mask = Detected ? Detected->GetPropertyValue_InContainer(Pawn) : -1;
        if (Visits < 2 || Mask < 2)
            return Fail(FString::Printf(TEXT("Expected two managed tasks and hearing, got %d visits, mask %d."), Visits, Mask));
        Test.AddInfo(FString::Printf(TEXT("Managed tasks %d, sight/hearing mask %d."), Visits, Mask));
        Test.AddInfo(FString::Printf(TEXT("Completed round trip using %s."), Route == 2 ? TEXT("MoveTo") : TEXT("MoveDirectlyToward")));
        FEndPlayMapCommand().Update();
        bStopping = true;
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftAITest, "UnrealNet.Editor.ShiftAI",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftAITest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftAI="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftAI.ps1 in a prepared PowerShift copy."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    if ((Mode != TEXT("Native") && Mode != TEXT("NavMesh")) || GEditor->IsPlaySessionInProgress() || !Project.Contains(TEXT("/out/")) ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftSentinel.cs"))) return false;
    const FString File = FPackageName::LongPackageNameToFilename(TEXT("/Game/PowerShift/Calibration"),
        FPackageName::GetMapPackageExtension());
    if (!UEditorLoadingAndSavingUtils::LoadMap(File)) return false;
    if (Mode == TEXT("NavMesh"))
    {
        ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftAI::FBuildNavigation(*this));
    }
    else
    {
        FStartPIECommand(false).Update();
    }
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftAI::FCheck(*this, Mode));
    return true;
}
#endif
