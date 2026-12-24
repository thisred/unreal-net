namespace Orbit.Bindings
{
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
