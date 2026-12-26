using Orbit.Bindings;

namespace Orbit.Contracts;

public partial interface IGameEntry
{
    IScanScreen CreateScreen(OrbitPanel view, ScanState state)
    {
        throw new NotSupportedException("This game has no Orbit scan panel.");
    }
}

public interface IScanScreen : IDisposable
{
    int Version { get; }
    ulong BindingSchema { get; }
    void Prepare();
    void Open();
    void Refresh();
}

public sealed class ScanState
{
    public int Samples { get; set; }
    public int Percent { get; set; }
    public AActor? Target { get; set; }
    public UStaticMeshComponent? SignalMesh { get; set; }
    public UMaterialInterface? OriginalMaterial { get; set; }
}
