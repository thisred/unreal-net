using Orbit.Bindings;

namespace Orbit.Contracts;

public interface IScanScreen : IDisposable
{
    int Version { get; }
    ulong BindingSchema { get; }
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
