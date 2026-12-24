using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

public sealed class GameEntry : IGameEntry
{
#if GAME_PATCH
    internal const int Revision = 2;
#else
    internal const int Revision = 1;
#endif

    public int Version { get; } = Revision;
    public ulong BindingSchema { get; } = ActorWorld.Schema;

    public void StartWorld(ActorWorld world)
    {
        if (world.HasLaunchFlag("ShiftStartupProbe"))
        {
            var folder = Directory.CreateDirectory(world.GetSavedDirectory());
            File.WriteAllText(Path.Combine(folder.FullName, "ShiftStartup.txt"), Revision.ToString());
            world.RequestGameExit(0);
            return;
        }
        // Rooms normally come from the map. Keep the same fallback for an empty game world.
        if (world.FindActorByTag("PowerShift.Lab") == null)
            world.SpawnActor(world.LoadActorClass("/Game/PowerShift/Blueprints/BP_Calibration.BP_Calibration_C"), default);
    }
}
