#if !ORBIT_STANDALONE
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyDataAssetsAndTables()
    {
        Type[] types = [typeof(UExampleConfig), typeof(UExampleMainAsset), typeof(FExampleTableEntry)];
        string header = Program.Generate(types, report: false);
        foreach (string token in new[] { "#include \"Engine/DataTable.h\"", "#include \"Engine/DataAsset.h\"",
            "UExampleConfig : public UDataAsset, public IOrbitObjectBinding",
            "UExampleMainAsset : public UPrimaryDataAsset, public IOrbitObjectBinding",
            "FExampleTableEntry : public FTableRowBase" })
            if (!header.Contains(token)) throw new InvalidDataException($"Missing typed asset binding {token}.");
        using var all = JsonDocument.Parse(Manifest(types));
        using var withoutRow = JsonDocument.Parse(Manifest(types[..2]));
        if (all.RootElement.GetProperty("staticHash").GetString() ==
            withoutRow.RootElement.GetProperty("staticHash").GetString())
            throw new InvalidDataException("An independent data table row needs a native descriptor.");
        if (UObject.AssetKind<UExampleMainAsset>() != NativeObjectKind.PrimaryDataAsset ||
            UObject.AssetKind<UExampleConfig>() != NativeObjectKind.DataAsset)
            throw new InvalidDataException("Invalid data asset loading category.");
        Console.WriteLine("PASS  managed data asset roots and independently exported typed data table rows.");
    }
}

[UClass] public sealed class UExampleConfig : UDataAsset { }
[UClass] public sealed class UExampleMainAsset : UPrimaryDataAsset { }
[UStruct(DataTableRow = true)]
public partial struct FExampleTableEntry
{
    [UProperty] public int Points { get; set; }
}
#endif
