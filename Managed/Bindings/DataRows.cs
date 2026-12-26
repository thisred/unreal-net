using System.Buffers;
using System.Buffers.Binary;

namespace Orbit.Bindings;

/// <summary>Generated UE row types identify their exact reflected struct, including the package.</summary>
public interface ITableRow<T> : IScriptStructCodec<T> where T : struct
{
    static virtual string RowStructPath => "/Script/OrbitBridge." + typeof(T).Name[1..];
    static virtual string RowStructLayout => "";
}

public sealed unsafe partial class UDataTable
{
    private const int MaxBytes = 1024 * 1024;

    public FName[] GetRowNames()
    {
        var data = ReadTable("", "", out int count);
        try
        {
            var remaining = data.AsSpan(0, count);
            int rows = BinaryPrimitives.ReadInt32LittleEndian(remaining);
            remaining = remaining[4..];
            if ((uint)rows > remaining.Length / 4) throw new InvalidDataException("Invalid UE row count.");
            var names = new FName[rows];
            for (int i = 0; i < rows; i++)
            {
                int chars = BinaryPrimitives.ReadInt32LittleEndian(remaining);
                remaining = remaining[4..];
                if (chars is <= 0 or >= 1024 || chars > remaining.Length / 2)
                    throw new InvalidDataException("Invalid UE row name length.");
                names[i] = new FName(StructText.Utf16.GetString(remaining[..(chars * 2)]));
                remaining = remaining[(chars * 2)..];
            }
            if (!remaining.IsEmpty) throw new InvalidDataException("Unexpected trailing row name data.");
            return names;
        }
        finally { ArrayPool<byte>.Shared.Return(data); }
    }

    /// <summary>Read a detached row snapshot. A missing name returns false. A different row type is an error.</summary>
    public bool TryGetRow<T>(FName name, out T value) where T : struct, ITableRow<T>
    {
        value = default;
        if (name.IsNone) return false;
        string expected = T.RowStructLayout.Length == 0 ? T.RowStructPath : T.RowStructPath + ":layout=" + T.RowStructLayout;
        var data = ReadTable(expected, name.ToString(), out int count);
        try
        {
            if (count == 0) return false;
            var access = new ScriptAccess(_world, _key, 0, [], []);
            value = ScriptStructReader.Decode<T, T>(data.AsSpan(0, count), access);
            return true;
        }
        finally { ArrayPool<byte>.Shared.Return(data); }
    }

    private byte[] ReadTable(string type, string name, out int count)
    {
        var read = (delegate* unmanaged[Cdecl]<ulong, char*, int, char*, int, byte*, int, int>)
            _world.Function(ActorWorld.ReadDataTableSlot);
        byte[] data = ArrayPool<byte>.Shared.Rent(512);
        try
        {
            fixed (char* rowType = type, rowName = name)
            {
                for (int attempt = 0; attempt < 2; attempt++)
                {
                    fixed (byte* buffer = data)
                        count = read(_key, rowType, type.Length, rowName, name.Length, buffer, data.Length);
                    if (count == -4) throw new InvalidCastException($"Unexpected UE row type. Expected {type}.");
                    if (count < 0) AActor.Check(count);
                    if (count > MaxBytes) throw new InvalidDataException("Data table transfer limit exceeded.");
                    if (count <= data.Length) return data;
                    byte[] larger = ArrayPool<byte>.Shared.Rent(count);
                    ArrayPool<byte>.Shared.Return(data);
                    data = larger;
                }
            }
            throw new InvalidOperationException("The data table changed during the read.");
        }
        catch
        {
            ArrayPool<byte>.Shared.Return(data);
            throw;
        }
    }
}
