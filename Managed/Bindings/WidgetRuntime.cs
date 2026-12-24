namespace Orbit.Bindings
{
    public sealed unsafe partial class ActorWorld
    {
        private delegate* unmanaged[Cdecl]<ulong, int, char*, int, char*, int, ulong*, int> WidgetCall =>
            (delegate* unmanaged[Cdecl]<ulong, int, char*, int, char*, int, ulong*, int>)Function(ManagedWidgetSlot);

        /// <summary>Instantiate a Widget Blueprint with the given managed parent. Pass its full generated class path.</summary>
        public T CreateWidget<T>(string path) where T : UUserWidget
        {
            var scope = ActiveObjects;
            if (!scope.Writable) throw new InvalidOperationException("Cannot create a widget during recovery.");
            string type = scope.CheckObjectType(typeof(T));
            if (!TSoftClassPtr<T>.FromPath(path).Path.StartsWith("/Game/", StringComparison.Ordinal))
                throw new ArgumentException("Expected a Widget Blueprint class path under /Game/.", nameof(path));
            ulong key;
            fixed (char* source = path, name = type)
                AActor.Check(WidgetCall(_mount, 0, name, type.Length, source, path.Length, &key));
            return GetObjectProxy<T>(key) ?? throw new InvalidOperationException($"Cannot create {path}.");
        }

        internal ulong WidgetOperation(ulong key, int op, string? text = null, int value = 0)
        {
            ulong result;
            fixed (char* chars = text)
                AActor.Check(WidgetCall(key, op, chars, text?.Length ?? value, null, 0, &result));
            return result;
        }

        internal string WidgetText(ulong key)
        {
            char* small = stackalloc char[128];
            ulong unused;
            int length = WidgetCall(key, 10, null, 0, small, 128, &unused);
            if (length < 0) AActor.Check(length);
            if (length <= 128) return new string(small, 0, length);
            if (length > ActorBehavior.MaxPropertyElements)
                throw new InvalidOperationException("Widget text exceeds the transfer limit.");
            return string.Create(length, (world: this, key), static (buffer, state) =>
            {
                ulong result;
                fixed (char* destination = buffer)
                    if (state.world.WidgetCall(state.key, 10, null, 0, destination, buffer.Length, &result) != buffer.Length)
                        throw new InvalidOperationException("Widget text changed during read.");
            });
        }
    }

    public abstract partial class UUserWidget
    {
        private readonly Dictionary<string, UMG.UWidget> _controls = new(StringComparer.Ordinal);

        public void AddToViewport() => _world.WidgetOperation(_key, 1);
        public void RemoveFromParent() => _world.WidgetOperation(_key, 2);
        public bool IsInViewport() => _world.WidgetOperation(_key, 14) != 0;

        protected T GetBoundWidget<T>(string name) where T : UMG.UWidget =>
            GetOptionalWidget<T>(name) ?? throw new InvalidOperationException($"Required widget '{name}' is missing.");

        protected T? GetOptionalWidget<T>(string name) where T : UMG.UWidget
        {
            var world = _world;
            int op = typeof(T) == typeof(UMG.UWidget) ? 3 : typeof(T) == typeof(UMG.UTextBlock) ? 4 :
                typeof(T) == typeof(UMG.UButton) ? 5 : typeof(T) == typeof(UMG.UImage) ? 6 :
                typeof(T) == typeof(UMG.UProgressBar) ? 7 : throw new NotSupportedException(typeof(T).Name);
            ulong key = world.WidgetOperation(_key, op, name);
            if (key == 0)
            {
                _controls.Remove(name);
                return null;
            }
            if (_controls.TryGetValue(name, out var cached) && cached.GetNativeKey(world) == key) return (T)cached;
            _controls[name] = op switch
            {
                4 => new UMG.UTextBlock(world, key),
                5 => new UMG.UButton(world, key),
                6 => new UMG.UImage(world, key),
                7 => new UMG.UProgressBar(world, key),
                _ => new UMG.UWidget(world, key)
            };
            return (T)_controls[name];
        }
    }
}

namespace Orbit.Bindings.UMG
{
    public partial class UWidget
    {
        public bool GetIsEnabled() => _world.WidgetOperation(_key, 8) != 0;
        public void SetIsEnabled(bool enabled) => _world.WidgetOperation(_key, 9, value: enabled ? 1 : 0);
    }

    public sealed partial class UTextBlock
    {
        public string GetText() => _world.WidgetText(_key);
        public void SetText(string text)
        {
            StructText.Validate(text);
            _world.WidgetOperation(_key, 11, text);
        }
    }

    public sealed partial class UProgressBar
    {
        public float GetPercent() => BitConverter.UInt32BitsToSingle((uint)_world.WidgetOperation(_key, 12));
        public void SetPercent(float percent)
        {
            if (!float.IsFinite(percent) || percent is < 0 or > 1) throw new ArgumentOutOfRangeException(nameof(percent));
            _world.WidgetOperation(_key, 13, value: BitConverter.SingleToInt32Bits(percent));
        }
    }
}
