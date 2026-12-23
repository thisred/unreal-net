#include "OrbitPanel.h"
#include "Components/TextBlock.h"
#include "Engine/World.h"
#include "OrbitBridge.h"
#include "TimerManager.h"

void UOrbitPanel::NativeOnInitialized()
{
    Super::NativeOnInitialized();
    BuildView();
    ForceVolatile(true);
    ProbeDir = FPlatformMisc::GetEnvironmentVariable(TEXT("ORBIT_PROBE"));
}

void UOrbitPanel::NativeConstruct()
{
    Super::NativeConstruct();
    FString Error;
    MountId = FOrbitBridge::Mount(WidgetTree, Error);
    if (!MountId)
    {
        LastResult = -1;
        Status->SetText(FText::FromString(Error));
    }
}

void UOrbitPanel::NativeDestruct()
{
    ReleasePreview();
    FOrbitBridge::Unmount(MountId);
    MountId = 0;
    Super::NativeDestruct();
}

void UOrbitPanel::NativeTick(const FGeometry& Geometry, float DeltaSeconds)
{
    Super::NativeTick(Geometry, DeltaSeconds);
    Elapsed += DeltaSeconds;
    if (MountId && LastResult == 0)
    {
        FString Message;
        int32 Value = FOrbitBridge::Result(MountId, Message);
        if (Value != LastResult && Value < 0)
        {
            Status->SetText(FText::FromString(Message));
        }
        LastResult = Value;
        if (!LastResult)
            RefreshPreview();
    }
    if (!ProbeDir.IsEmpty() && --WaitFrames <= 0)
    {
        WaitFrames = MAX_int32;
        GetWorld()->GetTimerManager().SetTimerForNextTick(this, &UOrbitPanel::RunProbe);
    }
}
