namespace Orbit.Bindings;

internal interface IScriptPath<T>
{
    static abstract ScriptValueKind Kind { get; }
    static abstract T FromPath(string path);
    string Path { get; }
}

public abstract partial class ActorBehavior
{
    protected TSubclassOf<T> ReadClass<T>(string name) where T : class => new ScriptValue(Native, name).ReadClass<T>();
    protected void WriteClass<T>(string name, TSubclassOf<T> value) where T : class => new ScriptValue(Native, name).WriteClass(value);
    protected TSoftObjectPtr<T> ReadSoftObject<T>(string name) where T : class => new ScriptValue(Native, name).ReadSoftObject<T>();
    protected void WriteSoftObject<T>(string name, TSoftObjectPtr<T> value) where T : class => new ScriptValue(Native, name).WriteSoftObject(value);
    protected TSoftClassPtr<T> ReadSoftClass<T>(string name) where T : class => new ScriptValue(Native, name).ReadSoftClass<T>();
    protected void WriteSoftClass<T>(string name, TSoftClassPtr<T> value) where T : class => new ScriptValue(Native, name).WriteSoftClass(value);
}

public abstract partial class UObject
{
    protected TSubclassOf<T> ReadClass<T>(string name) where T : class => new ScriptValue(Native, name).ReadClass<T>();
    protected void WriteClass<T>(string name, TSubclassOf<T> value) where T : class => new ScriptValue(Native, name).WriteClass(value);
    protected TSoftObjectPtr<T> ReadSoftObject<T>(string name) where T : class => new ScriptValue(Native, name).ReadSoftObject<T>();
    protected void WriteSoftObject<T>(string name, TSoftObjectPtr<T> value) where T : class => new ScriptValue(Native, name).WriteSoftObject(value);
    protected TSoftClassPtr<T> ReadSoftClass<T>(string name) where T : class => new ScriptValue(Native, name).ReadSoftClass<T>();
    protected void WriteSoftClass<T>(string name, TSoftClassPtr<T> value) where T : class => new ScriptValue(Native, name).WriteSoftClass(value);
}

public readonly partial struct ScriptValue
{
    public TSubclassOf<T> ReadClass<T>() where T : class => ReadPath<TSubclassOf<T>>();
    public void WriteClass<T>(TSubclassOf<T> value) where T : class => WritePath(value);
    public TSoftObjectPtr<T> ReadSoftObject<T>() where T : class => ReadPath<TSoftObjectPtr<T>>();
    public void WriteSoftObject<T>(TSoftObjectPtr<T> value) where T : class => WritePath(value);
    public TSoftClassPtr<T> ReadSoftClass<T>() where T : class => ReadPath<TSoftClassPtr<T>>();
    public void WriteSoftClass<T>(TSoftClassPtr<T> value) where T : class => WritePath(value);

    private T ReadPath<T>() where T : struct, IScriptPath<T> => ReadElementPacket<T, PathCodec<T>>(T.Kind);

    private void WritePath<T>(T value) where T : struct, IScriptPath<T> =>
        WritePacket(T.Kind, value, static (writer, item) => PathCodec<T>.Write(writer, item));

    internal readonly struct PathCodec<T> : IScriptElement<T> where T : struct, IScriptPath<T>
    {
        public static bool SupportsWriterReuse => true;

        public static T Read(ref ScriptStructReader reader)
        {
            reader.Take(T.Kind, 0);
            return T.FromPath(reader.ReadString());
        }

        public static void Write(ScriptStructWriter writer, T value)
        {
            writer.Append(T.Kind, 0);
            writer.WriteString(value.Path);
        }
    }
}
