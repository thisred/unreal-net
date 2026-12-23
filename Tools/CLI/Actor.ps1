function New-UnrealNetActor([string] $ActorName) {
    if ($ActorName -cnotmatch '\AA[A-Z][A-Za-z0-9_]*\z' -or $ActorName.Contains('__') -or $ActorName -eq 'AUX') {
        throw 'Use an A-prefixed class name such as AMyPickup (ASCII letters, digits and single underscores).'
    }
    $folder = Join-Path $root 'Managed'
    if ([IO.File]::GetAttributes($folder) -band [IO.FileAttributes]::ReparsePoint) {
        throw 'Refusing to write through a linked Managed directory.'
    }
    $target = Join-Path $folder "$ActorName.cs"
    if (Test-Path -LiteralPath $target) { throw "Refusing to overwrite $target." }

    # UHT strips the A/U prefix. A native UObject and a managed Actor share this name space.
    $reflected = $ActorName.Substring(1)
    $native = @('Actor','Object','Class','World','Level','Pawn','Character','Controller','PlayerController','AIController',
        'PlayerState','GameMode','GameModeBase','GameState','GameStateBase','GameInstance','HUD','CameraActor','TargetPoint',
        'ActorComponent','SceneComponent','OrbitManagedActor','OrbitScriptComponent','OrbitWorldSubsystem')
    $surface = "$root/Intermediate/Bindings/surface.json"
    if (Test-Path -LiteralPath $surface -PathType Leaf) {
        $native += (Get-Content -LiteralPath $surface -Raw | ConvertFrom-Json).components |
            ForEach-Object { $_.name.Substring(1) }
    }
    if ($reflected -in $native) { throw "UE type '$reflected' already exists." }

    $declaration = "\b(?:class|struct|interface|record|enum)\s+@?$ActorName\b"
    foreach ($file in Get-ChildItem -LiteralPath $folder -Filter '*.cs' -Recurse -File) {
        if ([IO.Path]::GetRelativePath($folder, $file.FullName) -match '^(bin|obj)[\\/]') { continue }
        if ($file.BaseName -eq $ActorName -or [IO.File]::ReadAllText($file.FullName) -match $declaration) {
            throw "Class name '$ActorName' is already in use in $($file.FullName)."
        }
    }
    $nativeType = "\bclass\s+(?:\w+_API\s+)?[AU]$reflected\b\s*(?:final\s*)?[:{]"
    foreach ($path in "$root/Source","$root/Plugins/OrbitBridge/Source") {
        if (!(Test-Path -LiteralPath $path -PathType Container)) { continue }
        foreach ($file in Get-ChildItem -LiteralPath $path -Filter '*.h' -File -Recurse) {
            if ([IO.File]::ReadAllText($file.FullName) -match $nativeType) {
                throw "UE type '$reflected' is already declared in $($file.FullName)."
            }
        }
    }

    $source = @"
using Orbit.Bindings;
using Orbit.Contracts;

namespace $name;

[UClass]
public sealed partial class $ActorName : AActor
{
    [UProperty(0, BlueprintReadWrite = true)]
    public partial int ActivationCount { get; set; }

    public override void BeginPlay()
    {
        ActivationCount++;
    }

    public override void OnReload()
    {
        _ = CountReloadAsync();
    }

    private async Task CountReloadAsync()
    {
        // Reflected properties are read-only until the new scripts finish restoring.
        try
        {
            await World.NextFrameAsync();
            ActivationCount++;
        }
        catch (OperationCanceledException)
        {
            return;
        }
    }
}
"@
    $file = [IO.File]::Open($target, 'CreateNew', 'Write', 'None')
    try {
        $file.Write([Text.Encoding]::UTF8.GetBytes($source + [Environment]::NewLine))
    } finally { $file.Dispose() }
    Write-Host "Created $target"
    Write-Host "Close Unreal Editor and run ./unreal-net.ps1 prepare '$root' to register the new UE class."
}
