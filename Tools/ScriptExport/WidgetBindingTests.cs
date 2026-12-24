#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using Orbit.Bindings;
using Orbit.Contracts;
using UMG = Orbit.Bindings.UMG;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyWidgetBindings()
    {
        Type[] native = [typeof(UBoundScreen), typeof(UBoundMenu)];
        VerifyReferenceGroups([.. native, typeof(AWidgetObserver)], native);
        string header = Program.Generate(native, report: false);
        foreach (var token in new[]
        {
            "#include \"Blueprint/UserWidget.h\"", "#include \"Components/TextBlock.h\"",
            "#include \"Components/Image.h\"", "#include \"Components/Button.h\"",
            "#include \"Components/Widget.h\"", "#include \"Components/ProgressBar.h\"",
            "UCLASS(Blueprintable, BlueprintType)\nclass ORBITBRIDGE_API UBoundScreen : public UUserWidget, public IOrbitObjectBinding",
            "UBoundMenu : public UBoundScreen\n",
            "UPROPERTY(meta=(BindWidget))\n    TObjectPtr<UTextBlock> Title;",
            "ReadScriptValue(int32 InSlot, uint64& Out)",
            "UPROPERTY(meta=(BindWidgetOptional))\n    TObjectPtr<UImage> Icon;",
            "TObjectPtr<UWidget> Panel;", "TObjectPtr<UProgressBar> Meter;", "TObjectPtr<UButton> PlayButton;"
        })
            if (!header.Contains(token)) throw new InvalidDataException($"Missing widget binding '{token}'.");
        var derived = new ScriptSurface(typeof(UBoundMenu));
        string shape = $"orbit-object-v1/{typeof(UBoundScreen).FullName}|native-object:{typeof(UUserWidget).FullName}" +
            "|optional-widget:UImage:Icon|widget:UTextBlock:Title";
        if (new ScriptSurface(typeof(UBoundScreen)).Schema !=
                BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))) ||
            derived.BoundWidgets.Count != 5 || derived.LiveSlots.Count != 1 || derived.LiveSlots["Score"] != 0 ||
            header.Split("TObjectPtr<UTextBlock> Title;").Length != 2 ||
            header != Program.Generate(native.Reverse(), report: false))
            throw new InvalidDataException("Widget names, types, optionality or inherited slots changed.");
        Reject("Use [BindWidget] alone", typeof(UWrongWidgetOwner));
        Reject("Use [BindWidget] alone", typeof(UWidgetDoubleBinding));
        Reject("Unsupported [BindWidget] control", typeof(UWrongWidgetType));
        Reject("get-only partial", typeof(UWritableWidget));
        Reject("get-only partial", typeof(UUnboundWidget));
        Reject("must be nullable", typeof(UMissingNullableWidget));
        Reject("must be nullable", typeof(UMissingOptionalWidget));
        Reject("Invalid or duplicate UE member name", typeof(UWidgetConflict));
        Reject("hides inherited member", typeof(UWidgetHidden));
        Reject("Invalid Blueprint parameter name", typeof(UWidgetParameter));
        var scope = new ManagedObjectScope(_ => typeof(UBoundScreen), (_, _, _) => throw new NotSupportedException())
            { Writable = true };
        try
        {
            scope.CheckCreation(typeof(UBoundScreen));
            throw new InvalidDataException("Widget creation bypassed the UMG factory.");
        }
        catch (InvalidOperationException e) when (e.Message.Contains("CreateWidget")) { }
        Console.WriteLine("PASS  required and optional Widget Blueprint controls, native inheritance, schema, slot and creation guards.");
    }
}

[UClass] public class UBoundScreen : UUserWidget
{
    [GeneratedBinding, BindWidget] public UMG.UTextBlock Title => null!;
    [GeneratedBinding, BindWidget(Optional = true)] public UMG.UImage? Icon => null;
}
[UClass] public sealed class UBoundMenu : UBoundScreen
{
    [GeneratedBinding, BindWidget] public UMG.UWidget Panel => null!;
    [GeneratedBinding, BindWidget] public UMG.UButton PlayButton => null!;
    [GeneratedBinding, BindWidget] public UMG.UProgressBar Meter => null!;
    [GeneratedBinding, UProperty(0, BlueprintReadWrite = true)] public int Score { get; set; }
}
[UClass] public sealed class AWidgetObserver : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UBoundMenu? Screen { get; set; }
}
[UClass] public sealed class UWrongWidgetOwner : UObject { [GeneratedBinding, BindWidget] public UMG.UWidget Panel => null!; }
[UClass] public sealed class UWidgetDoubleBinding : UUserWidget
{
    [GeneratedBinding, BindWidget, UProperty] public UMG.UImage Icon => null!;
}
[UClass] public sealed class UWrongWidgetType : UUserWidget { [GeneratedBinding, BindWidget] public UObject Icon => null!; }
[UClass] public sealed class UWritableWidget : UUserWidget
{
    [GeneratedBinding, BindWidget] public UMG.UImage Icon { get; set; } = null!;
}
[UClass] public sealed class UUnboundWidget : UUserWidget { [BindWidget] public UMG.UImage Icon => null!; }
[UClass] public sealed class UMissingNullableWidget : UUserWidget
{
    [GeneratedBinding, BindWidget(Optional = true)] public UMG.UImage Icon => null!;
}
[UClass] public sealed class UMissingOptionalWidget : UUserWidget
{
    [GeneratedBinding, BindWidget] public UMG.UImage? Icon => null;
}
[UClass] public sealed class UWidgetConflict : UUserWidget { [GeneratedBinding, BindWidget] public UMG.UWidget WidgetTree => null!; }
[UClass] public sealed class UWidgetHidden : UBoundScreen { public new int Title => 0; }
[UClass] public sealed class UWidgetParameter : UBoundScreen { [UFunction] public int Choose(int title) => title; }
#endif
