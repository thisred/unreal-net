#include "OrbitActors.h"

#include "AIController.h"
#include "GameFramework/Pawn.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISenseConfig_Hearing.h"
#include "Perception/AISenseConfig_Sight.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISense_Sight.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Vector.h"
#include "BehaviorTree/Composites/BTComposite_Sequence.h"
#include "BehaviorTree/Tasks/BTTask_MoveDirectlyToward.h"
#include "BehaviorTree/Tasks/BTTask_Wait.h"
#include "Engine/World.h"
#include "NavigationSystem.h"
#include "UObject/UnrealType.h"

int32 CDECL OrbitNative::CreateMoveSequence(uint32 Mount, int32 Count, float WaitSeconds, int32 Pathfinding,
                                           uint64* OutTree, uint64* OutBoard)
{
    if (!IsInGameThread() || !OutTree || !OutBoard || Count < 1 || Count > 64 ||
        !FMath::IsFinite(WaitSeconds) || WaitSeconds < 0 || (Pathfinding != 0 && Pathfinding != 1)) return -2;
    *OutTree = *OutBoard = 0;
    auto* World = ResolveWorld(Mount);
    if (!IsValid(World)) return -1;
    // Use UE's native tasks. The selector is a protected reflected field on the blackboard task base.
    const auto* Key = FindFProperty<FStructProperty>(UBTTask_MoveTo::StaticClass(), TEXT("BlackboardKey"));
    if (!Key || Key->Struct != FBlackboardKeySelector::StaticStruct()) return -4;
    auto* Tree = NewObject<UBehaviorTree>(World, NAME_None, RF_Transient);
    auto* Board = NewObject<UBlackboardData>(Tree);
    auto* Root = NewObject<UBTComposite_Sequence>(Tree);
    Tree->BlackboardAsset = Board;
    Tree->RootNode = Root;
    for (int32 Index = 0; Index < Count; ++Index)
    {
        auto& Waypoint = Board->Keys.AddDefaulted_GetRef();
        Waypoint.EntryName = FName(*FString::Printf(TEXT("Waypoint%d"), Index));
        Waypoint.KeyType = NewObject<UBlackboardKeyType_Vector>(Board);
        UBTTask_MoveTo* Move = Pathfinding ? NewObject<UBTTask_MoveTo>(Tree) : NewObject<UBTTask_MoveDirectlyToward>(Tree);
        if (!Pathfinding)
        {
            // UE's direct task disables pathfinding but inherits both navigation checks from MoveTo.
            Move->bProjectGoalLocation = FValueOrBBKey_Bool(false);
            Move->bRequireNavigableEndLocation = FValueOrBBKey_Bool(false);
        }
        auto* Selector = Key->ContainerPtrToValuePtr<FBlackboardKeySelector>(Move);
        Selector->SelectedKeyName = Waypoint.EntryName;
        Root->Children.AddDefaulted_GetRef().ChildTask = Move;
        if (WaitSeconds > 0)
        {
            auto* Wait = NewObject<UBTTask_Wait>(Tree);
            Wait->WaitTime = FValueOrBBKey_Float(WaitSeconds);
            Root->Children.AddDefaulted_GetRef().ChildTask = Wait;
        }
    }
    const int32 Status = TrackObject(Tree, OutTree);
    return Status == 0 ? TrackObject(Board, OutBoard) : Status;
}

int32 CDECL OrbitNative::InsertBehaviorTask(uint64 TreeKey, const TCHAR* Type, int32 Length)
{
    int32 Bad;
    if (!IsInGameThread() || !Type || Length <= 0 || Length >= NAME_SIZE ||
        FStringView(Type, Length).FindChar(0, Bad)) return -2;
    auto* Tree = Cast<UBehaviorTree>(ResolveTrackedObject(TreeKey));
    auto* Root = Tree ? Cast<UBTComposite_Sequence>(Tree->RootNode) : nullptr;
    UClass* Class = ResolveManagedFactory(EManagedFactory::Object, FString(Length, Type));
    if (!Root || !Tree->HasAnyFlags(RF_Transient) || !IsValid(Class) ||
        !Class->IsChildOf<UBTTaskNode>() || Class->HasAnyClassFlags(CLASS_Abstract)) return -4;
    for (int32 Index = Root->Children.Num() - 1; Index >= 0; --Index)
    {
        if (!Cast<UBTTask_MoveTo>(Root->Children[Index].ChildTask)) continue;
        auto* Task = NewObject<UBTTaskNode>(Tree, Class);
        Root->Children.InsertDefaulted(Index);
        Root->Children[Index].ChildTask = Task;
    }
    return 0;
}

int32 CDECL OrbitNative::Perception(uint64 Key, int32 Action, uint64 Target, float A, float B)
{
    if (!IsInGameThread() || Action < 0 || Action > 3 || !FMath::IsFinite(A) || !FMath::IsFinite(B)) return -2;
    AActor* Source = ResolveActor(Key);
    if (!IsValid(Source) || !Source->GetWorld()) return -1;
    if (Action == 3)
    {
        if (A <= 0 || !Source->HasAuthority()) return 1;
        UAISense_Hearing::ReportNoiseEvent(Source, Source->GetActorLocation(), A, Source);
        return 0;
    }
    auto* Pawn = Cast<APawn>(Source);
    auto* AI = Pawn ? Cast<AAIController>(Pawn->GetController()) : nullptr;
    if (!AI) return 1;
    auto* Listener = AI->GetAIPerceptionComponent();
    if (Action == 0)
    {
        if (!Source->HasAuthority() || A <= 0 || B <= 0) return 1;
        if (!Listener)
        {
            Listener = NewObject<UAIPerceptionComponent>(AI);
            AI->SetPerceptionComponent(*Listener);
        }
        auto* Sight = NewObject<UAISenseConfig_Sight>(Listener);
        auto* Hearing = NewObject<UAISenseConfig_Hearing>(Listener);
        Sight->SightRadius = A;
        Sight->LoseSightRadius = A + 100.f;
        Sight->PeripheralVisionAngleDegrees = 90.f;
        Hearing->HearingRange = B;
        Hearing->SetMaxAge(2.f);
        auto& Filter = Sight->DetectionByAffiliation;
        Filter.bDetectEnemies = Filter.bDetectNeutrals = Filter.bDetectFriendlies = true;
        Hearing->DetectionByAffiliation = Filter;
        Listener->ConfigureSense(*Sight);
        Listener->ConfigureSense(*Hearing);
        Listener->SetDominantSense(UAISense_Sight::StaticClass());
        if (!Listener->IsRegistered()) Listener->RegisterComponent();
        return Listener->IsRegistered() ? 0 : 1;
    }
    AActor* Other = ResolveActor(Target);
    if (!Listener || !IsValid(Other) || Source->GetWorld() != Other->GetWorld()) return 1;
    TArray<AActor*> Found;
    Listener->GetCurrentlyPerceivedActors(Action == 1 ? UAISense_Sight::StaticClass() : UAISense_Hearing::StaticClass(), Found);
    return Found.Contains(Other) ? 0 : 1;
}

int32 CDECL OrbitNative::ProjectNavigation(uint32 Mount, const FVector* Point, const FVector* Extent, FVector* Out)
{
    if (!IsInGameThread() || !Point || !Extent || !Out || Point->ContainsNaN() || Extent->ContainsNaN() ||
        Extent->GetMin() <= 0) return -2;
    auto* World = ResolveWorld(Mount);
    if (!IsValid(World)) return -1;
    auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    FNavLocation Hit;
    if (!Nav || !Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate) ||
        !Nav->ProjectPointToNavigation(*Point, Hit, *Extent)) return 1;
    *Out = Hit.Location;
    return 0;
}
