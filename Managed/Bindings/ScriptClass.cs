namespace Orbit.Bindings;

public abstract partial class ActorBehavior
{
    protected TSubclassOf<T> ReadClass<T>(string name) where T : class => new ScriptValue(Native, name).ReadClass<T>();
    protected void WriteClass<T>(string name, TSubclassOf<T> value) where T : class => new ScriptValue(Native, name).WriteClass(value);
}

public abstract partial class UObject
{
    protected TSubclassOf<T> ReadClass<T>(string name) where T : class => new ScriptValue(Native, name).ReadClass<T>();
    protected void WriteClass<T>(string name, TSubclassOf<T> value) where T : class => new ScriptValue(Native, name).WriteClass(value);
}

public readonly partial struct ScriptValue
{
    public TSubclassOf<T> ReadClass<T>() where T : class =>
        ReadElementPacket<TSubclassOf<T>, ClassCodec<T>>(ScriptValueKind.Class);

    public void WriteClass<T>(TSubclassOf<T> value) where T : class =>
        WritePacket(ScriptValueKind.Class, value, static (writer, item) => ClassCodec<T>.Write(writer, item));

    internal readonly struct ClassCodec<T> : IScriptElement<TSubclassOf<T>> where T : class
    {
        public static bool SupportsWriterReuse => true;

        public static TSubclassOf<T> Read(ref ScriptStructReader reader)
        {
            reader.Take(ScriptValueKind.Class, 0);
            return TSubclassOf<T>.FromPath(reader.ReadString());
        }

        public static void Write(ScriptStructWriter writer, TSubclassOf<T> value)
        {
            writer.Append(ScriptValueKind.Class, 0);
            writer.WriteString(value.Path);
        }
    }
}
