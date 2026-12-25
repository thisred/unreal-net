#include "OrbitActors.h"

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
        auto& Entry = Board->Keys.AddDefaulted_GetRef();
        Entry.EntryName = FName(*FString::Printf(TEXT("Waypoint%d"), Index));
        Entry.KeyType = NewObject<UBlackboardKeyType_Vector>(Board);
        UBTTask_MoveTo* Move = Pathfinding ? NewObject<UBTTask_MoveTo>(Tree) : NewObject<UBTTask_MoveDirectlyToward>(Tree);
        if (!Pathfinding)
        {
            // UE's direct task disables pathfinding but inherits both navigation checks from MoveTo.
            Move->bProjectGoalLocation = FValueOrBBKey_Bool(false);
            Move->bRequireNavigableEndLocation = FValueOrBBKey_Bool(false);
        }
        auto* Selector = Key->ContainerPtrToValuePtr<FBlackboardKeySelector>(Move);
        Selector->SelectedKeyName = Entry.EntryName;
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
