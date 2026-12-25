namespace Orbit.Bindings;

/// <summary>A value snapshot of a supported UE instanced struct. The default value is empty.</summary>
public readonly struct FInstancedStruct : IScriptElement<FInstancedStruct>
{
    public object? Value { get; }
    public bool IsEmpty => Value == null;
    public FInstancedStruct(FVector value) => Value = value;
    public FInstancedStruct(FRotator value) => Value = value;
    public FInstancedStruct(FTransform value) => Value = value;
    public FInstancedStruct(FLinearColor value) => Value = value;
    public FInstancedStruct(FGameplayTag value) => Value = value;
    public bool TryGet<T>(out T result) where T : struct
    {
        if (Value is T typed) { result = typed; return true; }
        result = default;
        return false;
    }

    static bool IScriptElement<FInstancedStruct>.SupportsWriterReuse => true;

    static FInstancedStruct IScriptElement<FInstancedStruct>.Read(ref ScriptStructReader reader)
    {
        reader.BeginNativeRecord();
        return NativeValues.Byte.Read(ref reader) switch
        {
            0 => default,
            2 => new(reader.ReadLiveVector()),
            18 => new(reader.ReadStruct<FRotator, ScriptMath.Rotator>()),
            19 => new(reader.ReadStruct<FTransform, ScriptMath.Transform>()),
            20 => new(reader.ReadStruct<FLinearColor, ScriptMath.LinearColor>()),
            23 => new(reader.ReadStruct<FGameplayTag, ScriptText.GameplayTag>()),
            _ => throw new InvalidDataException("Unsupported FInstancedStruct payload.")
        };
    }

    static void IScriptElement<FInstancedStruct>.Write(ScriptStructWriter writer, FInstancedStruct item)
    {
        writer.BeginNativeRecord();
        switch (item.Value)
        {
            case null: NativeValues.Byte.Write(writer, 0); break;
            case FVector v: NativeValues.Byte.Write(writer, 2); writer.WriteLiveVector(v); break;
            case FRotator v: NativeValues.Byte.Write(writer, 18); writer.WriteStruct<FRotator, ScriptMath.Rotator>(v); break;
            case FTransform v: NativeValues.Byte.Write(writer, 19); writer.WriteStruct<FTransform, ScriptMath.Transform>(v); break;
            case FLinearColor v: NativeValues.Byte.Write(writer, 20); writer.WriteStruct<FLinearColor, ScriptMath.LinearColor>(v); break;
            case FGameplayTag v: NativeValues.Byte.Write(writer, 23); writer.WriteStruct<FGameplayTag, ScriptText.GameplayTag>(v); break;
            default: throw new InvalidDataException("Unsupported FInstancedStruct payload.");
        }
    }
}
