#requires -Version 7.2
[CmdletBinding()]
param([Parameter(Mandatory)][string] $Project, [string] $Exporter)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

# Run after preparing the consumer project. Only read its UHT surface and published references.
$sdk = (Resolve-Path -LiteralPath "$PSScriptRoot/../..").Path
$projectRoot = (Resolve-Path -LiteralPath $Project).Path
$references = "$projectRoot/Intermediate/UnrealNet/References"
$surface = "$projectRoot/Intermediate/Bindings/surface.json"
if (!$Exporter) {
    $cache = & "$sdk/Tools/CLI/BuildCache.ps1" "$projectRoot/Intermediate/UnrealNet/Build"
    $Exporter = "$cache/bin/Orbit.ScriptExport/release/Orbit.ScriptExport.dll"
}
foreach ($inputFile in $surface, $Exporter, "$references/Orbit.Bindings.dll", "$references/Orbit.Contracts.dll",
    "$references/Orbit.BehaviorGenerator.dll") {
    if (!(Test-Path -LiteralPath $inputFile -PathType Leaf)) { throw "Prepare the project first. Missing $inputFile" }
}

$root = "$sdk/out/BlueprintEmitter-$([guid]::NewGuid().ToString('N').Substring(0,8))"
[void][IO.Directory]::CreateDirectory("$root/Managed")
[void][IO.Directory]::CreateDirectory("$root/Intermediate/Bindings")
Copy-Item -LiteralPath $surface -Destination "$root/Intermediate/Bindings/surface.json"

# Deliberately put dependent structures before their definitions. A blank field descriptor
# matches an unsupported reflected field and must invalidate the entire record and its users.
@'
[
  {"kind":"object","path":"/Game/Art+UI/BP_Menu.BP_Menu_C","members":[]},
  {"kind":"actor","path":"/Script/OrbitBridge.CropInteractable","managed":true,"members":[
    {"name":"Progress","type":"double","writable":true}
  ]},
  {"kind":"actor","path":"/Script/OrbitBridge.CropVillager","managed":true,"members":[]},
  {"kind":"object","path":"/Script/OrbitBridge.CropSession","managed":true,"members":[
    {"name":"Current","type":"actor:/Script/OrbitBridge.CropVillager","writable":false}
  ]},
  {"kind":"component","path":"/Script/OrbitBridge.CropDepositComponent","managed":true,"members":[
    {"name":"HarvestDeposit","type":"void","parameters":[]},
    {"name":"Remaining","type":"double","writable":true}
  ]},
  {"kind":"actor","path":"/Game/Harvest/BP_Worker.BP_Worker_C","members":[
    {"name":"Orders","type":"array<struct:/Game/Harvest/Order.Order>","writable":true},
    {"name":"Tint","type":"FColor","writable":true},
    {"name":"Worker Class","type":"class:/Game/Harvest/BP_Worker.BP_Worker_C","writable":true},
    {"name":"Preview Class","type":"softclass:/Game/Harvest/BP_Worker.BP_Worker_C","writable":true},
    {"name":"Pawn Class","type":"class:/Script/Engine.Pawn","writable":true},
    {"name":"Pawn Classes","type":"array<softclass:/Script/Engine.Pawn>","writable":true},
    {"name":"Item Class","type":"class:/Script/OrbitBridge.CropInteractable","writable":true},
    {"name":"Village Class","type":"softclass:/Script/OrbitBridge.CropVillager","writable":true},
    {"name":"Managed Profiles","type":"array<softobject:/Script/OrbitBridge.CropSession>","writable":true},
    {"name":"Managed Targets","type":"map<int32,actor:/Script/OrbitBridge.CropInteractable>","writable":true},
    {"name":"Managed Rules","type":"array<component:/Script/OrbitBridge.CropDepositComponent>","writable":true},
    {"name":"Rules","type":"component:/Script/OrbitBridge.CropDepositComponent","writable":true},
    {"name":"Managed Session","type":"object:/Script/OrbitBridge.CropSession","writable":true},
    {"name":"Assign","type":"actor:/Script/OrbitBridge.CropVillager","parameters":[
      {"name":"Item","type":"actor:/Script/OrbitBridge.CropInteractable"},
      {"name":"Rules","type":"component:/Script/OrbitBridge.CropDepositComponent","direction":"ref"},
      {"name":"Session","type":"object:/Script/OrbitBridge.CropSession","direction":"out"}
    ]},
    {"name":"Holding","type":"map<enum:/Game/Harvest/Resource.Resource,struct:/Game/Harvest/Stock.Stock>","writable":true},
    {"name":"Icon","type":"softobject:/Script/Engine.Texture2D","writable":true},
    {"name":"Palette","type":"array<FColor>","writable":true},
    {"name":"Classes","type":"array<class:/Game/Harvest/BP_Worker.BP_Worker_C>","writable":true},
    {"name":"Previews","type":"array<softclass:/Game/Harvest/BP_Worker.BP_Worker_C>","writable":true},
    {"name":"Icons","type":"map<enum:/Game/Harvest/Resource.Resource,softobject:/Script/Engine.Texture2D>","writable":true},
    {"name":"Describe Worker","type":"FColor","parameters":[
      {"name":"Worker","type":"class:/Game/Harvest/BP_Worker.BP_Worker_C"},
      {"name":"Preview","type":"softclass:/Game/Harvest/BP_Worker.BP_Worker_C","direction":"ref"},
      {"name":"Icon","type":"softobject:/Script/Engine.Texture2D","direction":"out"}
    ]},
    {"name":"Deliver","type":"enum:/Game/Harvest/Resource.Resource","parameters":[
      {"name":"Worker","type":"actor:/Game/Harvest/BP_Worker.BP_Worker_C"},
      {"name":"Depot","type":"object:/Game/Harvest/BP_Depot.BP_Depot_C"},
      {"name":"Cargo","type":"struct:/Game/Harvest/Order.Order"}
    ]},
    {"name":"BrokenProperty","type":"struct:/Game/Harvest/InvalidRecord.InvalidRecord","writable":true},
    {"name":"MissingAsset","type":"struct:/Game/Harvest/InvalidAsset.InvalidAsset","writable":true},
    {"name":"MissingClasses","type":"array<softclass:/Game/Harvest/BP_Missing.BP_Missing_C>","writable":true},
    {"name":"BrokenMethod","type":"void","parameters":[
      {"name":"Input","type":"array<struct:/Game/Harvest/InvalidWrapper.InvalidWrapper>"}
    ]}
  ]},
  {"kind":"object","path":"/Game/Harvest/BP_Depot.BP_Depot_C","members":[]},
  {"kind":"struct","path":"/Game/Harvest/Order.Order","layout":"11111111111111111111111111111111","fields":[
    {"name":"Cargo","type":"struct:/Game/Harvest/Stock.Stock"},
    {"name":"Ready","type":"bool"}
  ]},
  {"kind":"struct","path":"/Game/Harvest/Stock.Stock","layout":"22222222222222222222222222222222","fields":[
    {"name":"Amounts","type":"map<enum:/Game/Harvest/Resource.Resource,int32>"},
    {"name":"Default Resource","type":"enum:/Game/Harvest/Resource.Resource"},
    {"name":"Max Count","type":"int32"},
    {"name":"Tab Col","type":"FColor"},
    {"name":"Type","type":"class:/Game/Harvest/BP_Worker.BP_Worker_C"},
    {"name":"Target Class","type":"softclass:/Game/Harvest/BP_Worker.BP_Worker_C"},
    {"name":"Worker Pawn","type":"class:/Script/Engine.Pawn"},
    {"name":"Worker Options","type":"array<softclass:/Script/Engine.Pawn>"},
    {"name":"Root Class","type":"class:/Script/OrbitBridge.CropInteractable"},
    {"name":"Worker Class","type":"softclass:/Script/OrbitBridge.CropVillager"},
    {"name":"Rule","type":"component:/Script/OrbitBridge.CropDepositComponent"},
    {"name":"Session","type":"object:/Script/OrbitBridge.CropSession"},
    {"name":"Target","type":"actor:/Script/OrbitBridge.CropInteractable"},
    {"name":"UI Icon","type":"softobject:/Script/Engine.Texture2D"}
  ]},
  {"kind":"enum","path":"/Game/Harvest/Resource.Resource","layout":"33333333333333333333333333333333","values":[
    {"name":"Wood","value":0},{"name":"Iron Ore","value":3}
  ]},
  {"kind":"struct","path":"/Game/Harvest/InvalidRecord.InvalidRecord","fields":[
    {"name":"ValidPrefix","type":"int32"},{"name":"Unsupported","type":""}
  ]},
  {"kind":"struct","path":"/Game/Harvest/InvalidAsset.InvalidAsset","fields":[
    {"name":"Color","type":"FColor"},{"name":"Asset","type":"softobject:/Script/Unknown.MissingAsset"}
  ]},
  {"kind":"struct","path":"/Game/Harvest/InvalidWrapper.InvalidWrapper","fields":[
    {"name":"Inner","type":"struct:/Game/Harvest/InvalidRecord.InvalidRecord"}
  ]}
]
'@ | Set-Content -LiteralPath "$root/scan.json"
dotnet run --project "$sdk/Tools/Generator" -c Release --artifacts-path "$root/Tools" -- $root --blueprints "$root/scan.json"
if ($LASTEXITCODE) { throw "Blueprint generator failed in $root." }
$generated = Get-Content -LiteralPath "$root/Managed/UnrealNetBlueprints.g.cs" -Raw
if ($generated -match 'InvalidRecord|InvalidWrapper|ValidPrefix|BrokenProperty|BrokenMethod|InvalidAsset|MissingAsset|MissingClasses') {
    throw "An unsupported record or dependent member leaked into $root/Managed/UnrealNetBlueprints.g.cs."
}

# Compile calls and property reads/writes as well as the generated declarations. Missing
# members, incorrect pin types or a missing analyzer implementation must fail the build.
@'
using Orbit.Bindings;
using Orbit.Blueprints.Harvest;
using Orbit.Blueprints.Managed;
using APawnProxy = Orbit.Bindings.Native.Engine.APawnProxy;
using UTexture2DProxy = Orbit.Bindings.Native.Engine.UTexture2DProxy;

internal static class CheckBlueprint
{
    internal static Type MenuClass => typeof(Orbit.Blueprints.Art_UI.BP_MenuProxy);
    internal static Order? Lookup(UDataTable table) =>
        table.TryGetRow<Order>(new FName("Example"), out var row) ? row : null;

    internal static Stock ManagedReferences(BP_WorkerProxy worker, UActorComponent component, AActor item)
    {
        var target = item.As<ACropInteractableProxy>();
        target.Progress = 0.875;
        UCropDepositComponentProxy? rule = component.As<UCropDepositComponentProxy>();
        rule.HarvestDeposit();
        rule.Remaining = 10.5;
        worker.Item_Class = TSubclassOf<ACropInteractableProxy>.FromPath("/Script/OrbitBridge.CropInteractable");
        worker.Village_Class = TSoftClassPtr<ACropVillagerProxy>.FromPath("/Script/OrbitBridge.CropVillager");
        worker.Managed_Profiles = [TSoftObjectPtr<UCropSessionProxy>.FromPath("")];
        worker.Managed_Targets = new() { [1] = target };
        worker.Managed_Rules = [rule, null];
        ACropVillagerProxy? villager = worker.Assign(target, ref rule, out UCropSessionProxy? session);
        worker.Managed_Session = session;
        worker.Rules = rule;
        return new Stock { Root_Class = worker.Item_Class, Worker_Class = worker.Village_Class, Target = target,
            Rule = worker.Rules, Session = worker.Managed_Session };
    }

    internal static Resource Deliver(BP_WorkerProxy worker, BP_DepotProxy? depot, BP_WorkerProxy? other)
    {
        const string workerPath = "/Game/Harvest/BP_Worker.BP_Worker_C";
        worker.Tint = new FColor(1, 3, 7, 15);
        worker.Worker_Class = TSubclassOf<BP_WorkerProxy>.FromPath(workerPath);
        worker.Preview_Class = TSoftClassPtr<BP_WorkerProxy>.FromPath(workerPath);
        worker.Pawn_Class = TSubclassOf<APawnProxy>.FromPath("/Script/Engine.Character");
        worker.Pawn_Classes = [TSoftClassPtr<APawnProxy>.FromPath("/Script/Engine.Character")];
        worker.Icon = TSoftObjectPtr<UTexture2DProxy>.FromPath("/Game/Harvest/T_Iron.T_Iron");
        var stock = new Stock
        {
            Amounts = new Dictionary<Resource, int> { [Resource.Iron_Ore] = 7 },
            Default_Resource = Resource.Wood,
            Max_Count = 12,
            Tab_Col = worker.Tint,
            Type = worker.Worker_Class,
            Target_Class = worker.Preview_Class,
            Worker_Pawn = worker.Pawn_Class,
            Worker_Options = worker.Pawn_Classes,
            UI_Icon = worker.Icon
        };
        worker.Orders = [new Order { Cargo = stock, Ready = true }];
        Order[] orders = worker.Orders;
        Stock cargo = orders[0].Cargo;
        worker.Holding = new Dictionary<Resource, Stock> { [Resource.Iron_Ore] = cargo };
        worker.Palette = [cargo.Tab_Col];
        worker.Classes = [cargo.Type];
        worker.Previews = [cargo.Target_Class];
        worker.Icons = new Dictionary<Resource, TSoftObjectPtr<UTexture2DProxy>> { [Resource.Iron_Ore] = cargo.UI_Icon };
        FColor[] colors = worker.Palette;
        TSubclassOf<BP_WorkerProxy>[] classes = worker.Classes;
        TSoftClassPtr<BP_WorkerProxy>[] previews = worker.Previews;
        Dictionary<Resource, TSoftObjectPtr<UTexture2DProxy>> icons = worker.Icons;
        colors[0] = worker.Describe_Worker(classes[0], ref previews[0], out TSoftObjectPtr<UTexture2DProxy> icon);
        icons[Resource.Wood] = icon;
        return worker.Deliver(other, depot, orders[0]);
    }
}
'@ | Set-Content -LiteralPath "$root/Managed/CheckBlueprint.cs"
@'
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup>
    <TargetFramework>net11.0</TargetFramework>
    <AssemblyName>Orbit.Game</AssemblyName>
    <ImplicitUsings>enable</ImplicitUsings>
    <Nullable>enable</Nullable>
    <TreatWarningsAsErrors>true</TreatWarningsAsErrors>
  </PropertyGroup>
  <ItemGroup>
    <Reference Include="Orbit.Bindings" HintPath="$(BindingDir)/Orbit.Bindings.dll" Private="false" />
    <Reference Include="Orbit.Contracts" HintPath="$(BindingDir)/Orbit.Contracts.dll" Private="false" />
    <Analyzer Include="$(BindingDir)/Orbit.BehaviorGenerator.dll" />
  </ItemGroup>
</Project>
'@ | Set-Content -LiteralPath "$root/Managed/CheckBlueprint.csproj"
dotnet build "$root/Managed/CheckBlueprint.csproj" -c Release "-p:BindingDir=$references" --artifacts-path "$root/Build" `
    -p:EmitCompilerGeneratedFiles=true "-p:CompilerGeneratedFilesOutputPath=$root/Generated"
if ($LASTEXITCODE) { throw "Blueprint proxy compilation failed in $root." }

# A build alone cannot catch a valid C# signature whose proxy dropped the UE class constraint.
# Require the same packet descriptor on the read and write paths, including empty containers.
$worker = Get-Content -LiteralPath "$root/scan.json" -Raw | ConvertFrom-Json | Where-Object path -eq '/Game/Harvest/BP_Worker.BP_Worker_C'
$proxy = Get-ChildItem -LiteralPath "$root/Generated" -Recurse -File -Filter '*BP_WorkerProxy.Proxy.g.cs'
if (@($proxy).Count -ne 1) { throw "Missing unique worker proxy source in $root/Generated." }
$source = Get-Content -LiteralPath $proxy.FullName -Raw
if (!$generated.Contains('ITableRow<@Order>.RowStructLayout => "11111111111111111111111111111111"')) {
    throw 'Missing data table row layout.'
}
foreach ($field in $worker.members | Where-Object name -in 'Tint','Worker Class','Preview Class','Pawn Class','Pawn Classes','Icon','Palette','Classes','Previews','Icons','Orders','Holding','Item Class','Village Class','Managed Profiles','Managed Targets','Managed Rules') {
    $constraint = $field.type.Replace('Order.Order', 'Order.Order:layout=11111111111111111111111111111111').
        Replace('Stock.Stock', 'Stock.Stock:layout=22222222222222222222222222222222').
        Replace('Resource.Resource', 'Resource.Resource:layout=33333333333333333333333333333333')
    foreach ($operation in 1,2) {
        $call = 'OpenMember({0}, "{1}", [32], "{2}")' -f $operation,$field.name,$constraint
        if (!$source.Contains($call)) { throw "Wrong Blueprint packet constraint. Expected $call in $($proxy.FullName)." }
    }
}
foreach ($part in 'OpenMember(1, "Rules", [31], "/Script/OrbitBridge.CropDepositComponent")',
                  'OpenMember(2, "Managed Session", [30], "/Script/OrbitBridge.CropSession")',
                  'OpenMember(3, "Assign", [29, 95, 158, 29], "/Script/OrbitBridge.CropInteractable|/Script/OrbitBridge.CropDepositComponent|/Script/OrbitBridge.CropSession|/Script/OrbitBridge.CropVillager")') {
    if (!$source.Contains($part)) { throw "Missing managed class constraint $part in $($proxy.FullName)." }
}
if (!$source.Contains('struct:/Game/Harvest/Order.Order:layout=11111111111111111111111111111111|enum:/Game/Harvest/Resource.Resource:layout=33333333333333333333333333333333"')) {
    throw 'Missing layout constraints for a function parameter or return value.'
}
$method = $worker.members | Where-Object name -eq 'Describe Worker'
$signature = (@($method.parameters.type) + $method.type) -join '|'
if (!$source.Contains('OpenMember(3, "Describe Worker", [32, 96, 160, 32], "' + $signature + '")')) {
    throw "Wrong Blueprint value/ref/out signature in $($proxy.FullName)."
}

# Even a module without any UClass declarations must mark a changed layout as
# incompatible with the previous editor index and the standalone patch target.
function Get-LayoutStamp([string] $Version) {
    $output = "$root/$Version"
    dotnet $Exporter --assembly "$root/Build/bin/CheckBlueprint/release/Orbit.Game.dll" $output | Out-Host
    if ($LASTEXITCODE) { throw "Could not export the $Version layout." }
    $header = "$output/Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h"
    $types = Get-Content -LiteralPath "$output/Intermediate/UnrealNet/EditorTypes.json" -Raw | ConvertFrom-Json
    return @{ Header = (Get-FileHash -LiteralPath $header).Hash; Editor = $types.staticHash }
}
$first = Get-LayoutStamp Before
$scan = Get-Content -LiteralPath "$root/scan.json" -Raw
# A failed scan must name the offending member and preserve the last generated file.
foreach ($invalid in 'class:/Script/OrbitBridge.Missing', 'object:/Script/OrbitBridge.CropInteractable') {
    $scan.Replace('class:/Script/OrbitBridge.CropInteractable', $invalid) | Set-Content -LiteralPath "$root/invalid.json"
    $message = (& dotnet "$root/Tools/bin/Orbit.Generator/release/Orbit.Generator.dll" $root --blueprints "$root/invalid.json" 2>&1 | Out-String)
    if (!$LASTEXITCODE -or !$message.Contains($invalid) -or !$message.Contains('BP_Worker_C.Item Class') -or
        $generated -cne [IO.File]::ReadAllText("$root/Managed/UnrealNetBlueprints.g.cs")) {
        throw "Invalid managed pin was not rejected atomically: $message"
    }
}
$scan.Replace('33333333333333333333333333333333', '44444444444444444444444444444444') |
    Set-Content -LiteralPath "$root/scan.json"
dotnet "$root/Tools/bin/Orbit.Generator/release/Orbit.Generator.dll" $root --blueprints "$root/scan.json"
if ($LASTEXITCODE) { throw "Could not regenerate the changed enum." }
dotnet build "$root/Managed/CheckBlueprint.csproj" -c Release "-p:BindingDir=$references" --artifacts-path "$root/Build"
if ($LASTEXITCODE) { throw "Could not compile the changed enum." }
$second = Get-LayoutStamp After
if ($first.Header -ceq $second.Header -or $first.Editor -ceq $second.Editor) {
    throw "A different enum layout passed the standalone or editor compatibility check."
}
Write-Host 'PASS Blueprint layouts, typed managed views, native and Blueprint references, arrays, maps, ref/out and missing class diagnostics.'
