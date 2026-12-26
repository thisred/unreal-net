namespace Orbit.Bindings
{
    public sealed unsafe partial class ActorWorld
    {
        private int WidgetCall(ulong key, int op, char* text, int count, char* buffer, int capacity, ulong* result)
        {
            bool query = op is >= 3 and <= 8 or 10 or 12 or 14 or 16 or 17 or 23;
            var call = (delegate* unmanaged[Cdecl]<ulong, int, char*, int, char*, int, ulong*, int>)
                Function(ManagedWidgetSlot, recoverySafe: query);
            return call(key, op, text, count, buffer, capacity, result);
        }

        /// <summary>Create a native C# widget and construct its root before adding it to the viewport.</summary>
        public T CreateWidget<T>() where T : UUserWidget
        {
            var scope = ActiveObjects;
            if (!scope.Writable) throw new InvalidOperationException("Cannot create a widget during recovery.");
            string type = scope.CheckObjectType(typeof(T));
            ulong key;
            fixed (char* name = type)
                AActor.Check(WidgetCall(_mount, 15, name, type.Length, null, 0, &key));
            return GetObjectProxy<T>(key) ?? throw new InvalidOperationException($"Cannot create {type}.");
        }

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

        internal ulong WidgetOperation(ulong key, int op, string? text = null, int value = 0, int option = 0)
        {
            ulong result;
            fixed (char* chars = text)
                AActor.Check(WidgetCall(key, op, chars, text?.Length ?? value, null, option, &result));
            return result;
        }

        internal T? WidgetView<T>(ulong key, int op, string name) where T : BlueprintProxy, INativeView<T, UObject>
        {
            ArgumentException.ThrowIfNullOrWhiteSpace(name);
            if (name.Length >= 1024 || name.Contains('\0')) throw new ArgumentException("Invalid widget name.", nameof(name));
            string? path = null;
            if (op is 18 or 19)
            {
                if (!ActiveObjects.Writable) throw new InvalidOperationException("Cannot build a widget during recovery.");
                if (Attribute.GetCustomAttribute(typeof(T), typeof(NativeReferenceAttribute)) is not NativeReferenceAttribute binding ||
                    !binding.Descriptor.StartsWith("object:/Script/UMG.", StringComparison.Ordinal))
                    throw new ArgumentException("Use a generated native UMG widget proxy.", nameof(T));
                path = binding.Descriptor["object:".Length..];
            }
            ulong result;
            fixed (char* text = name, source = path)
                AActor.Check(WidgetCall(key, op, text, name.Length, source, path?.Length ?? 0, &result));
            return GetObjectProxy<UObject>(result) is { } target ? T.Wrap(target) : null;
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

        /// <summary>Find a named control using a generated native UMG proxy. A missing name returns null.</summary>
        public T? FindControl<T>(string name) where T : BlueprintProxy, INativeView<T, UObject> =>
            _world.WidgetView<T>(_key, 16, name);

        /// <summary>Resolve a Widget Blueprint animation by its designer name, including inherited animations.</summary>
        public T? FindAnimation<T>(string name) where T : BlueprintProxy, INativeView<T, UObject> =>
            _world.WidgetView<T>(_key, 17, name);

        /// <summary>Start a designer animation immediately. Zero loops repeats indefinitely.</summary>
        public bool PlayAnimation(string name, int loops = 1)
        {
            ArgumentException.ThrowIfNullOrWhiteSpace(name);
            ArgumentOutOfRangeException.ThrowIfNegative(loops);
            return _world.WidgetOperation(_key, 20, name, option: loops) != 0;
        }

        /// <summary>Construct the root of an empty widget tree before it is displayed.</summary>
        public T CreateRoot<T>(string name) where T : BlueprintProxy, INativeView<T, UObject> =>
            _world.WidgetView<T>(_key, 18, name) ?? throw new InvalidOperationException($"Cannot create root {name}.");

        /// <summary>Construct an unattached control. Add it to a panel before returning to UE.</summary>
        public T CreateControl<T>(string name) where T : BlueprintProxy, INativeView<T, UObject> =>
            _world.WidgetView<T>(_key, 19, name) ?? throw new InvalidOperationException($"Cannot create control {name}.");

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
