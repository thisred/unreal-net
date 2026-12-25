using System.Buffers.Binary;
using System.Runtime.InteropServices;

namespace Orbit.Bindings;

/// <summary>A UE dynamic delegate targets a reflected instance method, identified by its UE name.</summary>
public readonly struct DynamicDelegate
{
    internal readonly object? Receiver;
    internal readonly string? Method;
    public DynamicDelegate(AActor receiver, string method) : this((object)receiver, method) { }
    public DynamicDelegate(UActorComponent receiver, string method) : this((object)receiver, method) { }
    public DynamicDelegate(UObject receiver, string method) : this((object)receiver, method) { }

    private DynamicDelegate(object receiver, string method)
    {
        ArgumentNullException.ThrowIfNull(receiver);
        ArgumentException.ThrowIfNullOrWhiteSpace(method);
        if (method.Length >= 1024 || method.Contains('\0')) throw new ArgumentException("Invalid UE method name.", nameof(method));
        Receiver = receiver;
        Method = method;
    }
}

public readonly unsafe partial struct ScriptValue
{
    public void WriteDynamicDelegate(DynamicDelegate value)
    {
        (byte tag, ulong key) = value.Receiver switch
        {
            AActor actor => ((byte)1, _access.GetActorKey(actor)),
            UActorComponent part => ((byte)2, part.GetNativeKey(_access.World)),
            UObject instance => ((byte)3, _access.GetObjectKey(instance)),
            _ => throw new ArgumentException("A dynamic delegate requires a receiver.", nameof(value))
        };
        ReadOnlySpan<byte> name = MemoryMarshal.AsBytes(value.Method.AsSpan());
        int length = 9 + name.Length;
        byte* data = stackalloc byte[length];
        data[0] = tag;
        BinaryPrimitives.WriteUInt64LittleEndian(new Span<byte>(data + 1, 8), key);
        name.CopyTo(new Span<byte>(data + 9, name.Length));
        WriteBuffer(ScriptValueKind.DynamicDelegate, data, length);
    }
}

public abstract unsafe partial class BlueprintProxy
{
    /// <summary>Bind a BlueprintAssignable event to a UFunction. Dispose on the game thread.</summary>
    public IDisposable SubscribeEvent(string name, DynamicDelegate handler)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(name);
        ChangeSubscription(4, name, handler);
        return new Subscription(this, name, handler);
    }

    internal static IDisposable SubscribeComponentEvent(UActorComponent source, string path, string name, DynamicDelegate handler) =>
        new ComponentView(source, path).SubscribeEvent(name, handler);

    private void ChangeSubscription(int operation, string name, DynamicDelegate handler)
    {
        using var call = new MemberCall(this, operation, name, [(byte)ScriptValueKind.DynamicDelegate], "");
        call[0].WriteDynamicDelegate(handler);
        call.Invoke();
    }

    private sealed class Subscription(BlueprintProxy source, string name, DynamicDelegate handler) : IDisposable
    {
        private BlueprintProxy? _source = source;
        private DynamicDelegate _handler = handler;

        public void Dispose()
        {
            if (_source == null) return;
            try
            {
                bool live = _handler.Receiver switch
                {
                    AActor actor => actor.IsValid(),
                    UActorComponent part => part.IsValid(),
                    UObject instance => instance.IsValid(),
                    _ => false
                };
                if (live) _source.ChangeSubscription(5, name, _handler);
            }
            catch (ObjectDisposedException) { } // UE owns weak bindings and removes expired receivers.
            _source = null;
            _handler = default;
        }
    }
}
