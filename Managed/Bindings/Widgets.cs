namespace Orbit.Bindings
{
    /// <summary>CommonUI screen with the standard UE activation stack lifecycle.</summary>
    [NativeObjectBase("CommonActivatableWidget.h", "IsActivated", "ActivateWidget", "DeactivateWidget",
        Module = "CommonUI", Plugin = "CommonUI")]
    public abstract class UCommonActivatableWidget : UUserWidget
    {
        protected UCommonActivatableWidget() { }
        public void ActivateWidget() => _world.WidgetOperation(_key, 21);
        public void DeactivateWidget() => _world.WidgetOperation(_key, 22);
        public bool IsActivated() => _world.WidgetOperation(_key, 23) != 0;
    }

    /// <summary>UE MVVM view model. VisibleInstanceOnly scalar changes raise FieldNotify on the game thread.</summary>
    [NativeObjectBase("MVVMViewModelBase.h", "BroadcastFieldValueChanged", "SetPropertyValue", "GetFieldNotificationDescriptor",
        Module = "ModelViewViewModel", Plugin = "ModelViewViewModel")]
    public abstract unsafe class UMVVMViewModelBase : UObject
    {
        protected UMVVMViewModelBase() { }

        /// <summary>Push the initial value and subscribe. Float maps to progress, int to text and bool to enabled.</summary>
        public void Bind(string field, UMG.UWidget target) => ChangeBinding(field, target, true);
        public void Unbind(string field, UMG.UWidget target) => ChangeBinding(field, target, false);

        private void ChangeBinding(string field, UMG.UWidget target, bool bind)
        {
            ArgumentException.ThrowIfNullOrWhiteSpace(field);
            ArgumentNullException.ThrowIfNull(target);
            if (_world.IsReloading || !_world.ActiveObjects.Writable)
                throw new InvalidOperationException("Cannot bind view models during recovery.");
            var call = (delegate* unmanaged[Cdecl]<ulong, ulong, char*, int, int, int>)_world.Function(ActorWorld.BindViewFieldSlot);
            fixed (char* name = field)
            {
                if (call(_key, target.GetNativeKey(_world), name, field.Length, bind ? 1 : 0) != 0)
                    throw new InvalidOperationException($"Cannot bind field {field} to {target.GetType().Name}.");
            }
        }
    }

    /// <summary>A native UMG widget parent. Create a Widget Blueprint derived from the generated UE class.</summary>
    [NativeObjectBase("Blueprint/UserWidget.h")]
    public abstract partial class UUserWidget : UObject
    {
        protected UUserWidget() { }
    }
}

// Live controls in a Widget Blueprint have UObject identities. The generated root panel
// keeps its own handles and API in Orbit.Bindings.
namespace Orbit.Bindings.UMG
{
    public partial class UWidget : UObject
    {
        internal UWidget(ActorWorld world, ulong key) : base(world, key) { }
    }

    public sealed partial class UTextBlock : UWidget
    {
        internal UTextBlock(ActorWorld world, ulong key) : base(world, key) { }
    }

    public sealed partial class UButton : UWidget
    {
        internal UButton(ActorWorld world, ulong key) : base(world, key) { }
    }

    public sealed partial class UImage : UWidget
    {
        internal UImage(ActorWorld world, ulong key) : base(world, key) { }
    }

    public sealed partial class UProgressBar : UWidget
    {
        internal UProgressBar(ActorWorld world, ulong key) : base(world, key) { }
    }
}
