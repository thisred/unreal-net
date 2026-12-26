#requires -Version 7.2
[CmdletBinding()]
param(
    [Alias('OutputPath')]
    [string] $Output = "$PSScriptRoot/out/UnrealNet-SDK.zip"
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$plugin = 'Plugins/OrbitBridge'
$runtime = "$plugin/Source/OrbitBridge"
$sample = 'Samples/FirstGame'
# Only named source files ship, even when run in a local tree containing staged games and signing files.
$files = [ordered]@{
    '' = @('unreal-net.ps1','Export-Uht.ps1','Test-Editor.ps1')
    'Tools/Benchmarks' = @('ActorBenchmark.cs','ContainerBenchmark.cs','ElementBenchmark.cs','NestedBenchmark.cs','OperationTiming.cs')
    'Tools/Tests' = @('Test-WorldQueries.ps1','Test-ModuleBindings.ps1','Test-ManagedObjects.ps1','Test-ManagedComponents.ps1',
        'Test-DynamicComponents.ps1','Test-DynamicObjects.ps1','Test-DynamicHierarchy.ps1','Test-DynamicReferences.ps1',
        'Test-DynamicPlayers.ps1','Test-Network.ps1','Run-DynamicTests.ps1','Test-PowerShift.ps1','Test-PowerShiftCook.ps1',
        'Run-PowerShiftProbe.ps1','Test-ShiftPlayer.ps1','Test-ShiftPicker.ps1',
        'Test-ShiftPreview.ps1','Test-ShiftReferences.ps1','Test-PowerLab.ps1','Test-ShiftMethods.ps1',
        'Test-ShiftMath.ps1','Test-ShiftNames.ps1','Test-ShiftClasses.ps1','Test-ShiftSoft.ps1',
        'Test-ShiftWeak.ps1','Test-ShiftInterfaces.ps1','Test-ShiftBases.ps1',
        'Test-ShiftActorBases.ps1','Test-ShiftSubsystems.ps1','Test-ShiftFramework.ps1',
        'Test-ShiftAI.ps1','Test-ShiftAbility.ps1','Test-ShiftAssets.ps1','Test-ShiftAsync.ps1','Test-ShiftAnimation.ps1','Test-ShiftWidgets.ps1','Test-ShiftProxies.ps1','Test-ShiftCompile.ps1','Test-ShiftData.ps1',
        'Test-ShiftModules.ps1','Test-ShiftWorlds.ps1','Test-ShiftNet.ps1',
        'Test-ShiftReplication.ps1','Test-ShiftServer.ps1','Test-ShiftStartup.ps1','StartupUpdateTests.cs',
        'Test-ShiftStress.ps1',
        'WorldQueries.cs','QueryLab.cpp','PlayerProbes.cs')
    'Tools/Tests/Gameplay' = @('Test-Graph.ps1')
    'Tools/Updates' = @('Publish-GameUpdate.ps1','CheckGameUpdate.cs')
    'Tools/CLI' = @('DefaultEngine.ps1','BuildCache.ps1','Project.ps1','Generate.ps1','Build.ps1','Stage.ps1','Session.ps1','Verify.ps1','Editor.ps1','EditorMethods.targets','Actor.ps1','Features.ps1','Chunks.ps1')
    'Tools/Editor/UnrealNetEditor' = @(
        'UnrealNetEditor.Build.cs','Private/UnrealNetActions.h','Private/UnrealNetBlueprintScan.cpp','Private/UnrealNetBlueprintScan.h','Private/UnrealNetEditor.cpp','Private/UnrealNetEditorTest.cpp',
        'Private/UnrealNetBrowser.h','Private/UnrealNetBrowser.cpp','Private/UnrealNetBrowserIndex.cpp',
        'Private/UnrealNetBrowserTest.cpp','Private/UnrealNetAutoCompile.h','Private/UnrealNetAutoCompile.cpp',
        'Private/UnrealNetComponentTest.cpp','Private/UnrealNetObjectTest.cpp','Private/UnrealNetHierarchyTest.cpp',
        'Private/UnrealNetComponentCompiler.cpp','Private/UnrealNetComponentCompiler.h',
        'Private/UnrealNetReferenceTest.cpp','Private/UnrealNetPlayerTest.cpp',
        'Private/UnrealNetDefaultComponents.cpp','Private/UnrealNetDefaultComponents.h',
        'Private/UnrealNetClassSpec.h','Private/UnrealNetDynamicActor.h','Private/UnrealNetDynamicActor.cpp',
        'Private/UnrealNetDynamicClass.h','Private/UnrealNetDynamicClass.cpp','Private/UnrealNetDynamicTest.cpp',
        'Private/UnrealNetPowerShiftTest.cpp',
        'Private/UnrealNetShiftPlayerTest.cpp','Private/UnrealNetPlayerDefaults.h','Private/UnrealNetPlayerDefaults.cpp',
        'Private/UnrealNetShiftPickerTest.cpp',
        'Private/UnrealNetShiftPreviewTest.cpp',
        'Private/UnrealNetShiftReferencesTest.cpp',
        'Private/UnrealNetPowerLabTest.cpp',
        'Private/UnrealNetMathTypeTest.cpp','Private/UnrealNetShiftMathTest.cpp',
        'Private/UnrealNetNameTypeTest.cpp','Private/UnrealNetShiftNamesTest.cpp',
        'Private/UnrealNetShiftClassesTest.cpp','Private/UnrealNetShiftSoftTest.cpp',
        'Private/UnrealNetShiftWeakTest.cpp','Private/UnrealNetShiftInterfacesTest.cpp',
        'Private/UnrealNetShiftBasesTest.cpp','Private/UnrealNetShiftActorBasesTest.cpp',
        'Private/UnrealNetShiftSubsystemsTest.cpp','Private/UnrealNetShiftFrameworkTest.cpp',
        'Private/UnrealNetShiftAITest.cpp',
        'Private/UnrealNetShiftAbilityTest.cpp',
        'Private/UnrealNetShiftAssetsTest.cpp',
        'Private/UnrealNetShiftAsyncTest.cpp',
        'Private/UnrealNetShiftAnimationTest.cpp','Private/UnrealNetShiftWidgetsTest.cpp','Private/UnrealNetShiftProxiesTest.cpp',
        'Private/UnrealNetShiftDataTest.cpp',
        'Private/UnrealNetShiftModulesTest.cpp',
        'Private/UnrealNetShiftWorldsTest.cpp',
        'Private/UnrealNetShiftNetTest.cpp',
        'Private/UnrealNetShiftReplicationTest.cpp',
        'Private/UnrealNetShiftStressTest.cpp',
        'Private/UnrealNetShiftMethodsTest.cpp',
        'Private/UnrealNetReflection.h','Private/UnrealNetReflection.cpp','Private/UnrealNetPersistenceTest.cpp',
        'Private/UnrealNetFunctionGraphs.h','Private/UnrealNetFunctionGraphs.cpp',
        'Private/UnrealNetPinTest.cpp',
        'Private/UnrealNetFrameGraphs.h','Private/UnrealNetFrameGraphs.cpp',
        'Private/UnrealNetDelegateGraphs.h','Private/UnrealNetDelegateGraphs.cpp',
        'Private/UnrealNetEnums.h','Private/UnrealNetEnums.cpp',
        'Private/UnrealNetStructs.h','Private/UnrealNetStructs.cpp',
        'Private/UnrealNetContainers.h','Private/UnrealNetContainers.cpp','Private/UnrealNetLootPageTest.h',
        'Private/UnrealNetPropertyTest.h','Private/UnrealNetPropertyTest.cpp','Private/UnrealNetStructArrayTest.h',
        'Private/UnrealNetInventoryTest.h',
        'Private/UnrealNetSignalTest.h','Private/UnrealNetSignalTest.cpp',
        'Private/UnrealNetFunctionTest.h','Private/UnrealNetFunctionTest.cpp',
        'Private/UnrealNetFrameTest.h','Private/UnrealNetFrameTest.cpp'
    )
    'Tools/UhtExport' = @('UhtExport.csproj','OrbitExport.cs','OrbitInventory.cs')
    'Tools/BehaviorGenerator' = @('Orbit.BehaviorGenerator.csproj','BindingAnalyzer.cs','BindingCodeFixes.cs','BehaviorGenerator.cs','BehaviorGenerator.Calls.cs','BehaviorGenerator.Structs.cs','BehaviorGenerator.Containers.cs','BehaviorGenerator.Components.cs','BehaviorGenerator.Widgets.cs','BehaviorGenerator.Proxies.cs')
    'Tools/Generator' = @(
        'Orbit.Generator.csproj','Program.cs','Api.json','BlueprintEmitter.cs','BlueprintPublisher.cs','ActorEmitter.cs','ArrayEmitter.cs','ComponentCatalog.cs',
        'ComponentQueryEmitter.cs','CoverageReport.cs','CoverageReport.html','DirectEmitter.cs','EnumCatalog.cs',
        'ManagedEmitter.cs','MotionEmitter.cs','NativeEmitter.cs','WorldPlanner.cs','ComponentProperty.cs',
        'InstanceEmitter.cs','InstanceQueries.cs','FrameCodec.cs'
    )
    'Tools/ScriptExport' = @('Orbit.ScriptExport.csproj','Program.cs','FunctionEmitter.cs','EditorSchema.cs','EditorIndex.cs','PreviewExport.cs','CharacterDefaults.cs','ActorDefaults.cs','PropertyOptions.cs')
    'Managed' = @('Directory.Build.props')
    'Managed/Bindings' = @(
        'WorldTravel.cs','GameplayFeatures.cs','NativeValues.cs','InstancedStruct.cs','DynamicDelegate.cs',
        'Orbit.Bindings.csproj','AActor.cs','ActorBehavior.cs','ActorClass.cs','ActorWorld.cs','AssetLoading.cs',
        'ComponentLifetime.cs','ComponentQuery.cs','FRotator.cs','FTransform.cs','FVector.cs','MaterialValues.cs',
        'HudCanvas.cs','ScenePreview.cs','CharacterDefaults.cs','ActorDefaults.cs','RuntimeInput.cs','GameAutomation.cs',
        'ScriptContainers.cs','ScriptElements.cs','ScriptMath.cs','NativeText.cs','ScriptText.cs','ScriptClass.cs',
        'SoftReferences.cs','ScriptWeak.cs','ScriptInterface.cs','NativeObjectBases.cs','NativeActorBases.cs',
        'Subsystems.cs','GameFramework.cs','Widgets.cs','WidgetRuntime.cs','Animation.cs','Navigation.cs','Abilities.cs','BlueprintProxy.cs','DataRows.cs',
        'BlueprintContract.cs',
        'ScriptAccess.cs','ScriptBuffer.cs','ScriptCollections.cs','ScriptFrame.cs','ScriptStruct.cs','ScriptValue.cs','StatefulActor.cs','UActorComponent.cs',
        'UObject.cs','ManagedObjects.cs','UPrimitiveComponent.cs','USceneComponent.cs','WidgetHandle.cs','WorldArrays.cs','WorldTime.cs',
        'WorldInput.cs','WorldQueries.cs','WorldOverlaps.cs','EnhancedInput.cs','PlayerActors.cs','PlayerControl.cs'
    )
    'Managed/Contracts' = @(
        'ScriptSurface.Containers.cs','ScriptSurface.Components.cs','ScriptSurface.Defaults.cs','ScriptSurface.Metadata.cs','ScriptSurface.Network.cs','ScriptSurface.Interfaces.cs',
        'ScriptSurface.Widgets.cs',
        'Orbit.Contracts.csproj','ActorScript.cs','IGameEntry.cs','ScriptAttributes.cs','ScriptSurface.cs','ScriptSurface.Functions.cs','ScriptSurface.Structs.cs'
    )
    'Managed/Host' = @(
        'GameplayCatalog.cs','StartupUpdate.cs','GameplayDownload.cs','BlueprintCompatibility.cs',
        'Orbit.Host.csproj','ActorScripts.cs','DevelopmentReload.cs','MethodUpdates.cs','Entry.cs','GameModule.cs','ScriptBinder.cs','WorldSession.cs'
    )
    $plugin = @('OrbitBridge.uplugin')
    $runtime = @('OrbitBridge.Build.cs')
    "$runtime/Private" = @(
        'OrbitTravel.cpp','OrbitTravel.h','OrbitReflectedCall.h',
        'OrbitActors.cpp','OrbitActors.h','OrbitWidgets.cpp','OrbitAnimation.cpp','OrbitNavigation.cpp','OrbitAbilities.cpp','OrbitPrimaryAssets.cpp','OrbitAsync.cpp','OrbitBlueprintProxy.cpp','OrbitCookedFactories.inl','OrbitBridge.cpp','OrbitClick.h','OrbitHost.cpp','OrbitHost.h',
        'OrbitDataTable.cpp',
        'OrbitHUD.cpp','OrbitScenePreview.cpp',
        'OrbitElementCodec.h','OrbitElements.cpp','OrbitInput.cpp','OrbitInput.h','OrbitMapping.cpp','OrbitMapping.h',
        'OrbitQueries.cpp','OrbitQueries.h','OrbitOverlaps.cpp','OrbitPlayers.cpp','OrbitPlayers.h','OrbitAudio.cpp','OrbitAudio.h',
        'OrbitAutomation.cpp','OrbitAutomation.h',
        'OrbitManagedActor.cpp','OrbitScriptComponent.cpp','OrbitWorldArrays.h','OrbitBlueprintCalls.cpp','OrbitStructBuffer.cpp',
        'OrbitBlueprintComponent.cpp','OrbitBlueprintObject.cpp','OrbitBlueprintBinding.h'
    )
    "$runtime/Public" = @(
        'OrbitBridge.h','OrbitBlueprintInspection.h','OrbitCallFrame.h','OrbitComponentReference.h','OrbitManagedActor.h','OrbitBlueprintCalls.h','OrbitBlueprintComponent.h',
        'OrbitHUD.h','OrbitScenePreview.h',
        'OrbitAsync.h','OrbitManagedObject.h','OrbitBlueprintObject.h','OrbitScriptBuffer.h','OrbitScriptComponent.h','OrbitWorldSubsystem.h'
    )
    $sample = @(
        '.gitignore','README.md','FirstGame.uproject','Config/DefaultEngine.ini','Config/DefaultGame.ini','Content/.gitkeep',
        'Source/FirstGame.Target.cs','Source/FirstGameEditor.Target.cs','Source/FirstGame/FirstGame.Build.cs',
        'Source/FirstGame/FirstGame.cpp','Managed/FirstGame.csproj','Managed/GameEntry.cs','Managed/AFirstGameBeacon.cs'
    )
}
$destination = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
if ([IO.Path]::GetExtension($destination) -ne '.zip') { throw 'Output must be a .zip file.' }
$folder = [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination))
$temporary = Join-Path $folder.FullName ([IO.Path]::GetRandomFileName())
$stamp = [DateTimeOffset]::new(2000,1,1,0,0,0,[TimeSpan]::Zero)
$buildInputs = [Collections.Generic.List[string]]::new()
$count = 0
try {
    $zip = [IO.Compression.ZipFile]::Open($temporary, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($prefix in $files.Keys) {
            foreach ($file in $files[$prefix]) {
                $relative = if ($prefix) { "$prefix/$file" } else { $file }
                $source = $PSScriptRoot
                foreach ($part in $relative.Split('/')) {
                    $source = Join-Path $source $part
                    if ([IO.File]::GetAttributes($source) -band [IO.FileAttributes]::ReparsePoint) {
                        throw "Refusing to package a link: $source"
                    }
                }
                if ($relative -cmatch '^(Managed|Tools)/.+\.(cs|csproj|props|targets)$') {
                    $buildInputs.Add("$relative " + (Get-FileHash -LiteralPath $source).Hash)
                }
                $entry = $zip.CreateEntry($relative)
                $entry.LastWriteTime = $stamp
                if ($relative -eq "$plugin/OrbitBridge.uplugin") {
                    $descriptor = Get-Content -LiteralPath $source -Raw | ConvertFrom-Json
                    $descriptor.Modules = @($descriptor.Modules | Where-Object { $_.Name -ceq 'OrbitBridge' -and $_.Type -ceq 'Runtime' })
                    if ($descriptor.Modules.Count -ne 1) { throw 'Expected exactly one OrbitBridge runtime module.' }
                    $descriptor.SupportedTargetPlatforms = @('Win64')
                    $descriptor.Modules[0].PlatformAllowList = @('Win64')
                    $writer = [IO.StreamWriter]::new($entry.Open())
                    try { $writer.Write(($descriptor | ConvertTo-Json -Depth 8)) } finally { $writer.Dispose() }
                } else {
                    $stream = $entry.Open()
                    try {
                        $reader = [IO.File]::OpenRead($source)
                        try { $reader.CopyTo($stream) } finally { $reader.Dispose() }
                    } finally { $stream.Dispose() }
                }
                $count++
            }
        }
        # Reproducible timestamps cannot tell MSBuild that an extracted SDK changed.
        $inputBytes = [Text.Encoding]::UTF8.GetBytes(($buildInputs -join "`n"))
        $id = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($inputBytes)).Substring(0,16)
        $entry = $zip.CreateEntry('Tools/BuildId.txt')
        $entry.LastWriteTime = $stamp
        $writer = [IO.StreamWriter]::new($entry.Open())
        try { $writer.Write($id) } finally { $writer.Dispose() }
        $count++
    } finally { $zip.Dispose() }
    [IO.File]::Move($temporary, $destination, $true)
} finally {
    if (Test-Path -LiteralPath $temporary -PathType Leaf) { Remove-Item -LiteralPath $temporary }
}
Write-Host "Packed Win64 source SDK ($count files): $destination"
