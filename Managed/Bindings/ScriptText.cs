namespace Orbit.Bindings;

/// <summary>Typed text and tag codecs shared by live properties, struct members and function frames.</summary>
public static class ScriptText
{
    internal static ScriptValueKind Kind<T>() where T : struct =>
        typeof(T) == typeof(FName) ? ScriptValueKind.Name : typeof(T) == typeof(FText) ? ScriptValueKind.Text :
        throw new NotSupportedException($"Unsupported UE text type {typeof(T)}.");

    public readonly struct Name : IScriptElement<FName>
    {
        public static bool SupportsWriterReuse => true;

        public static FName Read(ref ScriptStructReader reader)
        {
            reader.Take(ScriptValueKind.Name, 0);
            return new FName(reader.ReadString());
        }

        public static void Write(ScriptStructWriter writer, FName value)
        {
            writer.Append(ScriptValueKind.Name, 0);
            writer.WriteString(value.WireName);
        }
    }

    public readonly struct PrimaryAssetType : IScriptStructCodec<FPrimaryAssetType>
    {
        public static bool SupportsWriterReuse => true;
        public static FPrimaryAssetType Read(ref ScriptStructReader reader)
        {
            reader.Take(ScriptValueKind.PrimaryAssetType, 0);
            return new FPrimaryAssetType(Name.Read(ref reader));
        }
        public static void Write(ScriptStructWriter writer, FPrimaryAssetType value)
        {
            writer.Append(ScriptValueKind.PrimaryAssetType, 0);
            Name.Write(writer, value.Name);
        }
    }

    public readonly struct PrimaryAssetId : IScriptStructCodec<FPrimaryAssetId>
    {
        public static bool SupportsWriterReuse => true;
        public static FPrimaryAssetId Read(ref ScriptStructReader reader)
        {
            reader.Take(ScriptValueKind.PrimaryAssetId, 0);
            return new FPrimaryAssetId(new FPrimaryAssetType(Name.Read(ref reader)), Name.Read(ref reader));
        }
        public static void Write(ScriptStructWriter writer, FPrimaryAssetId value)
        {
            writer.Append(ScriptValueKind.PrimaryAssetId, 0);
            Name.Write(writer, value.PrimaryAssetType.Name);
            Name.Write(writer, value.PrimaryAssetName);
        }
    }

    public readonly struct GameplayTagContainer : IScriptStructCodec<FGameplayTagContainer>
    {
        public static bool SupportsWriterReuse => true;
        public static FGameplayTagContainer Read(ref ScriptStructReader reader)
        {
            reader.Take(ScriptValueKind.GameplayTagContainer, 0);
            int count = reader.ReadInt32();
            if (count is < 0 or > 4096) throw new InvalidDataException("Invalid gameplay tag count.");
            var tags = new FGameplayTag[count];
            for (int i = 0; i < count; ++i) tags[i] = new FGameplayTag(reader.ReadString());
            return new FGameplayTagContainer(tags);
        }
        public static void Write(ScriptStructWriter writer, FGameplayTagContainer value)
        {
            writer.Append(ScriptValueKind.GameplayTagContainer, 0);
            writer.WriteInt32(value.Count);
            foreach (var tag in value.Tags) writer.WriteString(tag.Name.WireName);
        }
    }

    public readonly struct Text : IScriptElement<FText>
    {
        public static bool SupportsWriterReuse => true;

        public static FText Read(ref ScriptStructReader reader)
        {
            reader.Take(ScriptValueKind.Text, 0);
            return new FText(reader.ReadString(), reader.ReadString());
        }

        public static void Write(ScriptStructWriter writer, FText value)
        {
            writer.Append(ScriptValueKind.Text, 0);
            writer.WriteString(value.DisplayString);
            writer.WriteString(value.History);
        }
    }

    public readonly struct GameplayTag : IScriptStructCodec<FGameplayTag>
    {
        public static bool SupportsWriterReuse => true;

        public static FGameplayTag Read(ref ScriptStructReader reader)
        {
            reader.Take(ScriptValueKind.GameplayTag, 0);
            return new FGameplayTag(reader.ReadString());
        }

        public static void Write(ScriptStructWriter writer, FGameplayTag value)
        {
            writer.Append(ScriptValueKind.GameplayTag, 0);
            writer.WriteString(value.Name.WireName);
        }
    }
}

public abstract partial class ActorBehavior
{
    protected T ReadLiteral<T, TCodec>(string name) where T : struct where TCodec : IScriptElement<T>
        => new ScriptValue(Native, name).ReadLiteral<T, TCodec>();
    protected void WriteLiteral<T, TCodec>(string name, T value) where T : struct where TCodec : IScriptElement<T>
        => new ScriptValue(Native, name).WriteLiteral<T, TCodec>(value);
}

public abstract partial class UObject
{
    protected T ReadLiteral<T, TCodec>(string name) where T : struct where TCodec : IScriptElement<T>
        => new ScriptValue(Native, name).ReadLiteral<T, TCodec>();
    protected void WriteLiteral<T, TCodec>(string name, T value) where T : struct where TCodec : IScriptElement<T>
        => new ScriptValue(Native, name).WriteLiteral<T, TCodec>(value);
}

public readonly partial struct ScriptValue
{
    public T ReadLiteral<T, TCodec>() where T : struct where TCodec : IScriptElement<T>
        => ReadElementPacket<T, TCodec>(ScriptText.Kind<T>());

    public void WriteLiteral<T, TCodec>(T value) where T : struct where TCodec : IScriptElement<T>
        => WritePacket(ScriptText.Kind<T>(), value, static (writer, item) => writer.WriteElement<T, TCodec>(item));
}

public ref partial struct ScriptStructReader
{
    public T ReadLiteral<T, TCodec>() where T : struct where TCodec : IScriptElement<T> => TCodec.Read(ref this);
}

public sealed partial class ScriptStructWriter
{
    public void WriteLiteral<T, TCodec>(T value) where T : struct where TCodec : IScriptElement<T> =>
        WriteElement<T, TCodec>(value);
}
