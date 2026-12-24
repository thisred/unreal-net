using System.Reflection;
using Orbit.Bindings;
using UMG = Orbit.Bindings.UMG;

namespace Orbit.Contracts;

internal sealed record ScriptWidget(PropertyInfo Property, string Header, bool Optional);

internal sealed partial class ScriptSurface
{
    // UWidgetBlueprintGeneratedClass sets these fields by name, outside the live property slot table.
    internal List<ScriptWidget> BoundWidgets { get; } = [];
    internal bool IsWidget { get; }

    private static readonly Dictionary<Type, string> WidgetHeaders = new()
    {
        [typeof(UMG.UWidget)] = "Components/Widget.h",
        [typeof(UMG.UTextBlock)] = "Components/TextBlock.h",
        [typeof(UMG.UButton)] = "Components/Button.h",
        [typeof(UMG.UImage)] = "Components/Image.h",
        [typeof(UMG.UProgressBar)] = "Components/ProgressBar.h"
    };

    private static void ReserveWidgetMembers(HashSet<string> names)
    {
        names.UnionWith(WidgetHeaders.Keys.Select(t => t.Name));
        names.UnionWith(["UUserWidget", "GetBoundWidget", "GetOptionalWidget", "AddToViewport", "RemoveFromParent",
            "GetWidgetFromName", "WidgetTree", "Slot", "ToolTipText", "ToolTipWidget", "RenderTransform",
            "RenderTransformPivot", "Cursor", "Visibility", "RenderOpacity", "ColorAndOpacity", "ForegroundColor",
            "Padding", "Initialize", "Construct", "PreConstruct", "Destruct", "Tick", "OnInitialized",
            "NativeConstruct", "NativePreConstruct", "NativeDestruct", "NativeTick", "NativeOnInitialized",
            "GetOwningPlayer", "SetOwningPlayer", "IsInViewport", "AddToPlayerScreen", "GetVisibility",
            "SetVisibility", "GetIsEnabled", "SetIsEnabled", "GetParent", "IsVisible", "IsHovered",
            "RebuildWidget", "SynchronizeProperties", "ReleaseSlateResources"]);
    }

    private void AddBoundWidget(Type owner, PropertyInfo property, BindWidgetAttribute binding)
    {
        string member = $"{owner.Name}.{property.Name}";
        if (!owner.IsSubclassOf(typeof(UUserWidget)) || property.IsDefined(typeof(UPropertyAttribute)) ||
            property.IsDefined(typeof(DefaultComponentAttribute)) || property.IsDefined(typeof(ActorClassPropertyAttribute)))
            throw new InvalidDataException($"Use [BindWidget] alone on a [UClass] UUserWidget property: {member}.");
        if (!WidgetHeaders.TryGetValue(property.PropertyType, out string? header))
            throw new InvalidDataException($"Unsupported [BindWidget] control on {member}. Use Orbit.Bindings.UMG.");
        if (property.Name.Length >= 1024 || property.GetMethod is not { IsPublic: true, IsStatic: false } ||
            property.SetMethod != null || property.GetIndexParameters().Length != 0 ||
            !property.IsDefined(typeof(GeneratedBindingAttribute)))
            throw new InvalidDataException($"Expected a public get-only partial [BindWidget] property on {member}.");
        var state = new NullabilityInfoContext().Create(property).ReadState;
        if (state != (binding.Optional ? NullabilityState.Nullable : NullabilityState.NotNull))
            throw new InvalidDataException($"Only [BindWidget(Optional = true)] controls must be nullable: {member}.");
        BoundWidgets.Add(new(property, header, binding.Optional));
    }
}
