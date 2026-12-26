#requires -Version 7.2
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false

function Assert-EnumBindings($Model, $Managed, $Native, $PostUpdate) {
    $expected = @{
        ETickingGroup = "TG_PrePhysics=0,TG_DuringPhysics=2,TG_PostPhysics=4,TG_PostUpdateWork=$PostUpdate"
        'ECollisionEnabled::Type' = 'NoCollision=0,QueryOnly=1,PhysicsOnly=2,QueryAndPhysics=3,ProbeOnly=4,QueryAndProbe=5'
        ECollisionChannel = 'ECC_WorldStatic=0,ECC_WorldDynamic=1,ECC_Pawn=2,ECC_Visibility=3,ECC_Camera=4,ECC_PhysicsBody=5,ECC_Vehicle=6,ECC_Destructible=7'
        ECollisionResponse = 'ECR_Ignore=0,ECR_Overlap=1,ECR_Block=2'
        ENetRole = 'ROLE_None=0,ROLE_SimulatedProxy=1,ROLE_AutonomousProxy=2,ROLE_Authority=3'
        EPhysicsReplicationMode = 'Default=0,PredictiveInterpolation=1,Resimulation=2,None=255'
        'ECameraProjectionMode::Type' = 'Perspective=0,Orthographic=1'
        EAspectRatioAxisConstraint = 'AspectRatio_MaintainYFOV=0,AspectRatio_MaintainXFOV=1,AspectRatio_MajorAxisFOV=2'
    }
    foreach ($type in $expected.Keys) {
        $definition = @($Model.enums | Where-Object type -CEQ $type)
        if ($definition.Count -ne 1) { throw "Missing or duplicate UHT enum $type." }
        $values = $definition[0].values | Sort-Object value | ForEach-Object { "$($_.name)=$($_.value)" }
        $name = $type -creplace '::Type$', ''
        $body = [regex]::Match($Managed, "(?ms)^public enum $name\s*\{(.*?)^\}").Groups[1].Value
        if (($values -join ',') -cne $expected[$type] -or ($body -replace '\s', '').TrimEnd(',') -cne $expected[$type]) {
            throw "Unexpected enum values in UHT or C# for $type."
        }
    }
    if (!$Managed.Contains("if ((int)newTickGroup is not (0 or 2 or 4 or $PostUpdate)) throw new ArgumentOutOfRangeException") -or
        !$Native.Contains("if (Arg0 != 0 && Arg0 != 2 && Arg0 != 4 && Arg0 != $PostUpdate) return -2;") -or
        !$Managed.Contains('if ((int)channel is not (0 or 1 or 2 or 3 or 4 or 5 or 6 or 7)) throw new ArgumentOutOfRangeException') -or
        !$Native.Contains('if (Arg0 != 0 && Arg0 != 1 && Arg0 != 2 && Arg0 != 3 && Arg0 != 4 && Arg0 != 5 && Arg0 != 6 && Arg0 != 7) return -2;') -or
        !$Native.Contains('*Out = static_cast<int32>(Target->GetCollisionObjectType());') -or
        !$Managed.Contains('return (ECollisionChannel)__result;')) {
        throw 'Both sides must reject hidden or undefined inputs and preserve native enum return values.'
    }
}

function Assert-ComponentBindings($Model, $Managed, $Native, $Probe, $Report) {
    $parents = @{
        UActorComponent = 'UObject'; USceneComponent = 'UActorComponent'; UPrimitiveComponent = 'USceneComponent'
        UMeshComponent = 'UPrimitiveComponent'; UStaticMeshComponent = 'UMeshComponent'; UChildActorComponent = 'USceneComponent'
        UCameraComponent = 'USceneComponent'; UShapeComponent = 'UPrimitiveComponent'; UBoxComponent = 'UShapeComponent'
        UPhysicsHandleComponent = 'UActorComponent'
        UOrbitScriptComponent = 'UActorComponent'; UOrbitScanTargetScriptComponent = 'UOrbitScriptComponent'
    }
    $depths = @{ UObject = -1 }
    $headers = [regex]::Match($Managed, '(?ms)CreationHeaders = new\(\)\s*\{(.*?)^    \};').Groups[1].Value
    $creation = [regex]::Match($Native, '(?ms)^static int32 CDECL AddNamedComponent\(.*?^\}').Value
    if (!$headers -or !$creation.Contains('switch (Kind)') -or !$creation.Contains('default: return -3;')) {
        throw 'Missing default component headers or runtime creation policy.'
    }
    $previous = 'UObject'
    $kind = 0
    foreach ($type in $Model.components) {
        $name = $type.name
        $parent = $type.parent
        $kind++
        if (!$depths.ContainsKey($parent) -or $depths.ContainsKey($name) -or
            ($parents.ContainsKey($name) -and $parent -cne $parents[$name])) {
            throw "Wrong or duplicate component parent for $name."
        }
        $depths[$name] = $depths[$parent] + 1
        if ($depths[$name] -lt $depths[$previous] -or
            ($depths[$name] -eq $depths[$previous] -and [string]::CompareOrdinal($name, $previous) -le 0)) {
            throw "Noncanonical component order at $name."
        }
        $previous = $name
        $creatable = $name -cin 'USceneComponent','UStaticMeshComponent','UBoxComponent','UCameraComponent',
            'UChildActorComponent','UPhysicsHandleComponent','UCapsuleComponent','USphereComponent','UPointLightComponent','USpringArmComponent',
            'UInstancedStaticMeshComponent','UHierarchicalInstancedStaticMeshComponent','UTextRenderComponent'
        if ($headers.Contains("[typeof($name)]") -ne $creatable -or $creation.Contains("case ${kind}:") -ne $creatable) {
            throw "Unexpected managed or native creation permission for component $name."
        }
        if (!$Managed.Contains("$kind => new $name(world, key),") -or
            !$Managed.Contains("if (typeof(T) == typeof($name)) return $kind;") -or
            !$Native.Contains("case $($kind): return $($name)::StaticClass();") -or $Probe.Contains($name)) {
            throw "Inconsistent component kind $kind for $name or component leaked into UIKit."
        }
        if ($name -cnotin 'UActorComponent', 'USceneComponent', 'UPrimitiveComponent' -and
            !$Managed.Contains("partial class $name : $parent")) {
            throw "Generated proxy $name must inherit from $parent."
        }
    }
    if (($parents.Keys | Where-Object { !$depths.ContainsKey($_) }) -or
        !$Native.Contains("Index <= $kind;") -or !$Native.Contains('Result.Add(ResolveComponentClass(Kind), Kind);') -or
        !$Native.Contains('Type = Component->GetClass(); Type; Type = Type->GetSuperClass()') -or !$Native.Contains('Kinds.Find(Type)') -or
        !$Native.Contains('default: return nullptr;') -or $Probe -cmatch 'ComponentKind|GetComponentName|ResolveComponentClass|AddComponent|DestroyComponent') {
        throw 'Incomplete component hierarchy, invalid fallback or UE component resolver in UIKit.'
    }
    foreach ($type in 'UBoxComponent', 'UCameraComponent', 'UStaticMeshComponent', 'UPhysicsHandleComponent') {
        if (!$Native.Contains("$type* Target = Cast<$type>(ResolveActorComponent(Key));")) {
            throw "Native calls on $type must check the concrete UE component type."
        }
    }
    if (!$Native.Contains('AddRuntimeComponent(Key, ResolveComponentClass(Kind), Name, Length, Out)') -or
        !$Native.Contains('AddNamedComponent(Key, Kind, nullptr, 0, Out)') -or
        !$Native.Contains('Target->SetBoxExtent(ToVector(*Extent), UpdateOverlaps != 0);') -or
        !$Native.Contains('Extent->X < 0 || Extent->Y < 0 || Extent->Z < 0') -or
        !$Managed.Contains('extent.Validate();') -or !$Managed.Contains('extent.X < 0 || extent.Y < 0 || extent.Z < 0')) {
        throw 'Missing typed component creation, native box sizing or extent validation.'
    }
    if (!$Native.Contains('TrackActorComponent(Target->GetGrabbedComponent(), Out)') -or
        !$Managed.Contains('component.GetNativeKey(_world)') -or
        !$Managed.Contains('=> GrabComponentAtLocation(component, string.Empty, grabLocation);') -or
        !$Managed.Contains('=> GrabComponentAtLocationWithRotation(component, string.Empty, location, rotation);')) {
        throw 'Missing physics handle component tracking, world validation or no-bone overloads.'
    }

    $queries = @{
        GetComponentByClass = @('UActorComponent? GetComponentByClass(TSubclassOf<UActorComponent> componentClass)', 'T? GetComponent<T>()')
        K2_GetComponentsByClass = @('UActorComponent[] GetComponentsByClass(TSubclassOf<UActorComponent> componentClass)', 'T[] GetComponents<T>()')
        FindComponentByTag = @('UActorComponent? FindComponentByTag(TSubclassOf<UActorComponent> componentClass, string tag)', 'T? FindComponentByTag<T>(string tag)')
        GetComponentsByTag = @('UActorComponent[] GetComponentsByTag(TSubclassOf<UActorComponent> componentClass, string tag)', 'T[] GetComponentsByTag<T>(string tag)')
    }
    foreach ($query in $queries.Keys) {
        $rows = @($Report.methods | Where-Object { $_.owner -ceq 'AActor' -and $_.name -ceq $query })
        if ($rows.Count -ne 1 -or $rows[0].status -ceq 'skipped' -or $rows[0].declaration -cne $queries[$query][0] -or
            $rows[0].genericDeclaration -cne ($queries[$query][1] + ' where T : UActorComponent') -or
            !$Native.Contains("Target->$query(")) {
            throw "Missing component query or generic overload for $query."
        }
    }
}

function Assert-WorldCoverage($Root, $Model, $Spec, $Files, $PostUpdate = 5) {
    $managed = Get-Content -Raw -LiteralPath "$Root/$($Files[0])"
    $native = Get-Content -Raw -LiteralPath "$Root/$($Files[1])"
    $probe = Get-Content -Raw -LiteralPath "$Root/$($Files[2])"
    $report = Get-Content -Raw -LiteralPath "$Root/$($Files[3])" | ConvertFrom-Json
    $page = Get-Content -Raw -LiteralPath "$Root/$($Files[4])"
    if (!$page.Contains((Get-Content -Raw -LiteralPath "$Root/$($Files[3])").Trim())) {
        throw 'Offline report does not contain the matching coverage data.'
    }
    if ($report.schema -cnotmatch '^[A-F0-9]{16}$' -or !$managed.Contains("0x$($report.schema)") -or
        !$native.Contains("0x$($report.schema)") -or !$probe.Contains("0x$($report.schema)")) {
        throw 'The coverage report and the three binding outputs disagree on the interface hash.'
    }
    Assert-EnumBindings $Model $managed $native $PostUpdate
    Assert-ComponentBindings $Model $managed $native $probe $report

    # Coverage includes reflected methods on explicitly pinned and proxy-only components.
    $world = @($Model.methods | Where-Object { $_.owner -cnotin 'UWidget','UButton','UTextBlock','UProgressBar' })
    $signatures = @($world | ForEach-Object { "$($_.owner) $($_.result) $($_.name)($($_.args -join ', '))" })
    if ($Model.properties) {
        $signatures += @($Model.properties | ForEach-Object { "$($_.owner) UPROPERTY $($_.type) $($_.name)" })
    }
    $reported = @($report.methods | ForEach-Object { "$($_.owner) $($_.signature)" })
    if (!$signatures.Count -or $signatures.Count -ne $reported.Count -or
        (Compare-Object $signatures $reported -CaseSensitive)) {
        throw 'Coverage must account for every reflected world method, including overloads and exclusions.'
    }

    $slots = @([regex]::Matches($native, 'reinterpret_cast<FOrbitFunction>\(&(\w+)\)') | ForEach-Object { $_.Groups[1].Value })
    $ui = @([regex]::Matches($probe, 'reinterpret_cast<uintptr_t>\(&(\w+)\)') | ForEach-Object { $_.Groups[1].Value })
    $counts = [regex]::Matches($managed, 'internal const int FunctionCount = (\d+);')
    $adapters = [regex]::Matches($managed, 'internal const int \w+Slot = \d+;').Count
    if ($counts.Count -ne 2 -or !$ui.Count -or $ui.Count -ne [int]$counts[0].Groups[1].Value -or
        $slots.Count -ne $ui.Count + [int]$counts[1].Groups[1].Value -or
        ($ui -join ',') -cne ($slots[0..($ui.Count - 1)] -join ',') -or
        ($ui -cnotmatch '^(UWidget|UButton|UTextBlock|UProgressBar)_')) {
        throw 'UIKit must contain only the UI prefix of the UE function table.'
    }
    $trailingAdapters = @('UpdateComponentTag', 'ReadHudSize', 'SubmitHud', 'SetPhysicsAxisLocks', 'SetNavigationRelevance',
        'PlaySound2D', 'AddRuntimeInputMapping', 'SetControllerInput',
        'HasLaunchFlag', 'GetSavedDirectory', 'RequestGameScreenshot', 'SendPlayerKey', 'RequestGameExit',
        'ReadActorClassProperty', 'ReadMapPackageName', 'MountIoStoreChunk', 'OpenGameLevel',
        'GetObjectClassPath', 'GetObjectPath', 'NewManagedObject', 'ReadManagedObjectType', 'AddManagedComponent', 'ManagedWidget', 'BlueprintMember', 'ReadDataTable', 'AddNamedComponent', 'NetworkSubobject', 'ConnectToServer', 'BindAnimation', 'CreateMoveSequence', 'ProjectNavigation', 'AbilityCommand', 'PrimaryAssetPath', 'BeginPrimaryAsset', 'LatentAction', 'AbilityAttribute', 'InsertBehaviorTask', 'Perception', 'BindViewField', 'SweepManagedObjects', 'GetActorLocations', 'FindNamedComponent')
    $next = $adapters - $trailingAdapters.Count
    if ($next -ne 58) { throw 'The original world adapter prefix must retain its 58 slots.' }
    foreach ($row in $report.methods | Sort-Object slot) {
        $key = "$($row.owner)_$($row.name)"
        if ($row.status -ceq 'skipped') {
            if ([string]::IsNullOrWhiteSpace($row.reason) -or $null -ne $row.slot -or $key -cin $slots) {
                throw "Skipped binding $key is missing a reason or leaked into the native table."
            }
            continue
        }
        $property = $row.signature.StartsWith('UPROPERTY ')
        $status = if ($property -or $row.name -cin $Spec.($row.owner)) { 'required' } else { 'automatic' }
        $proxy = $row.owner
        if ($row.status -cne $status -or $row.proxy -cne $proxy -or $row.slot -ne $next -or
            $slots[$ui.Count + $next] -cne $key) {
            throw "Wrong binding status, proxy or native slot for $key."
        }
        $start = $managed.IndexOf("partial class $proxy`n", [StringComparison]::Ordinal)
        if ($start -lt 0) { throw "Missing managed proxy $proxy." }
        $declarations = @($row.declaration -creplace ' \{ get;( set;)? \}$', '')
        if ($row.signature.Contains('out FHitResult&') -and
            (!$row.genericDeclaration -or !$row.genericDeclaration.Contains('out FHitResult hit') -or
            !$native.Contains("Target->$($row.name)(") -or !$native.Contains('if (SweepHit) return CopyHit(Hit, SweepHit);'))) {
            throw "Missing opt-in swept movement for $key."
        }
        if ($row.genericDeclaration) { $declarations += $row.genericDeclaration }
        foreach ($declaration in $declarations) {
            $member = $managed.IndexOf("public $declaration`n", $start, [StringComparison]::Ordinal)
            if ($member -lt 0 -or $member -gt $managed.IndexOf("`n}", $start, [StringComparison]::Ordinal)) {
                throw "Missing managed signature $declaration on $proxy."
            }
            $end = $managed.IndexOf("`n    }", $member, [StringComparison]::Ordinal)
            $body = $managed.Substring($member, $end - $member)
            if ($body -cnotmatch "\($next[,)]") {
                throw "Managed member $declaration does not dispatch to slot $next."
            }
            if ($property) {
                $write = $row.declaration.Contains('set;')
                if ("$($row.owner).$($row.name)" -cnotin $Spec.'$properties' -or !$body.Contains("`n        get`n") -or
                    $body.Contains("`n        set`n") -ne $write -or
                    [regex]::Matches($body, "\.Function\($next\)").Count -ne (1 + [int]$write)) {
                    throw "Property accessors or shared slot disagree with coverage for $key."
                }
            }
        }
        $next++
    }
    foreach ($name in $trailingAdapters) {
        if (!$managed.Contains("internal const int ${name}Slot = $next;") -or
            $slots[$ui.Count + $next] -cne $name -or $name -cin $ui) {
            throw "Missing or misplaced trailing world adapter $name."
        }
        $next++
    }
    if ($next -ne $slots.Count - $ui.Count) { throw 'Unreported native slots.' }
    if (!$native.Contains('UpdateComponentTag(uint64 Key, const TCHAR* Text, int32 Length, uint8 Add, uint8* Changed)') -or
        !$native.Contains('Add ? FNAME_Add : FNAME_Find') -or !$native.Contains('Tags.AddUnique(Tag)') -or
        !$native.Contains('if (!Tag.IsNone()) Tags.Remove(Tag)')) {
        throw 'Expected one component tag adapter for unique insertion and lookup-only removal.'
    }
    $automatic = @($report.methods | Where-Object status -CEQ 'automatic' | ForEach-Object { "$($_.owner) $($_.declaration)" })
    foreach ($expected in 'AActor FTransform GetTransform()', 'USceneComponent FTransform GetRelativeTransform()',
        'UActorComponent void SetComponentTickEnabled(bool enabled)', 'UPrimitiveComponent float GetMass()',
        'UBoxComponent FVector GetScaledBoxExtent()', 'UBoxComponent FVector GetUnscaledBoxExtent()',
        'UBoxComponent void SetBoxExtent(FVector extent, bool updateOverlaps = true)',
        'UCameraComponent void SetFieldOfView(float inFieldOfView)',
        'UCameraComponent void SetProjectionMode(ECameraProjectionMode inProjectionMode)',
        'UCameraComponent void SetAspectRatioAxisConstraint(EAspectRatioAxisConstraint inAspectRatioAxisConstraint)',
        'UStaticMeshComponent bool SetStaticMesh(UStaticMesh? newMesh)',
        'UStaticMeshComponent void GetLocalBounds(out FVector min, out FVector max)',
        'UPhysicsHandleComponent UPrimitiveComponent? GetGrabbedComponent()',
        'UPhysicsHandleComponent void GrabComponentAtLocation(UPrimitiveComponent component, string inBoneName, FVector grabLocation)',
        'UPhysicsHandleComponent void GrabComponentAtLocationWithRotation(UPrimitiveComponent component, string inBoneName, FVector location, FRotator rotation)',
        'UPhysicsHandleComponent void ReleaseComponent()',
        'UPhysicsHandleComponent void SetTargetLocation(FVector value)',
        'UPhysicsHandleComponent void SetTargetRotation(FRotator newRotation)',
        'UPhysicsHandleComponent void SetTargetLocationAndRotation(FVector newLocation, FRotator newRotation)',
        'UPhysicsHandleComponent void GetTargetLocationAndRotation(out FVector targetLocation, out FRotator targetRotation)',
        'UPhysicsHandleComponent void SetLinearDamping(float newLinearDamping)',
        'UPhysicsHandleComponent void SetLinearStiffness(float newLinearStiffness)',
        'UPhysicsHandleComponent void SetAngularDamping(float newAngularDamping)',
        'UPhysicsHandleComponent void SetAngularStiffness(float newAngularStiffness)',
        'UPhysicsHandleComponent void SetInterpolationSpeed(float newInterpolationSpeed)',
        'AActor ENetRole GetLocalRole()', 'AActor void SetPhysicsReplicationMode(EPhysicsReplicationMode replicationMode)',
        'UPrimitiveComponent ECollisionEnabled GetCollisionEnabled()', 'UPrimitiveComponent void SetCollisionEnabled(ECollisionEnabled newType)',
        'USceneComponent FTransform GetSocketTransform(string inSocketName, ERelativeTransformSpace transformSpace)',
        'AActor ULevel? GetLevel()', 'AActor AActor[] GetAttachedActors(bool recursivelyIncludeAttachedActors = false)',
        'AActor UChildActorComponent? GetParentComponent()',
        'USceneComponent USceneComponent[] GetChildrenComponents(bool includeAllDescendants)', 'USceneComponent string[] GetAllSocketNames()',
        'UPrimitiveComponent UPrimitiveComponent[] GetOverlappingComponents()',
        'UPrimitiveComponent void SetCustomPrimitiveDataFloatArray(int dataIndex, float[] values)',
        'UPrimitiveComponent UMaterialInterface? GetMaterial(int elementIndex)',
        'UPrimitiveComponent void SetMaterial(int elementIndex, UMaterialInterface? material)',
        'UPrimitiveComponent UMaterialInstanceDynamic? CreateDynamicMaterialInstance(int elementIndex, UMaterialInterface? sourceMaterial, string optionalName)',
        'UMaterialInstanceDynamic bool InitializeScalarParameterAndGetIndex(string parameterName, float value, out int outParameterIndex)',
        'UMaterialInstanceDynamic void SetScalarParameterValue(string parameterName, float value)',
        'UMaterialInstanceDynamic float GetScalarParameterValue(string parameterName)',
        'UMaterialInstanceDynamic void SetTextureParameterValue(string parameterName, UTexture? value)',
        'UMaterialInstanceDynamic UTexture? GetTextureParameterValue(string parameterName)',
        'UMaterialInstanceDynamic void SetVectorParameterValue(string parameterName, FLinearColor value)',
        'UMaterialInstanceDynamic FLinearColor GetVectorParameterValue(string parameterName)') {
        if ($expected -cnotin $automatic) { throw "Missing automatic binding $expected." }
    }
    foreach ($expected in 'ObjectKind', 'GetObjectName', 'LoadAsset', 'ComponentKind', 'GetComponentName',
        'AddComponent', 'DestroyComponent', 'GetStaticMesh', 'BeginLoadAsset', 'PollLoadAsset', 'ReleaseLoadAsset', 'ReadWorldClock',
        'ReadInputKey', 'ReadPlayerView', 'GetPlayerPawn', 'AddMovementInput', 'AddLookInput', 'FindActorByTag', 'QueryCollision', 'SetOverlapSink',
        'BindInputAction', 'UnbindInputAction', 'AddInputMapping', 'RemoveInputMapping',
        'PlayerActorKind', 'ReadLocalController', 'ReadPossession', 'ChangePossession',
        'ReadControlRotation', 'WriteControlRotation', 'AddActorLookInput', 'ReadPawnControl', 'AddPawnMovementInput',
        'CharacterBody', 'CharacterCanJump', 'CharacterJump', 'CharacterLaunch', 'ReadCharacterMovementState',
        'CharacterMaxWalkSpeed', 'CharacterJumpZVelocity') {
        $adapter = [regex]::Match($managed, "internal const int $($expected)Slot = (\d+);")
        if (!$adapter.Success -or $slots[$ui.Count + [int]$adapter.Groups[1].Value] -cne $expected) {
            throw "Missing or mismatched adapter $expected."
        }
    }
    if (!$managed.Contains('public UStaticMesh? GetStaticMesh()') -or !$managed.Contains('_world.Function(ActorWorld.GetStaticMeshSlot)') -or
        !$managed.Contains('_world.GetObjectProxy<UStaticMesh>(key)') -or !$managed.Contains('_world.GetObjectProxy<UTexture>(__key)') -or
        !$managed.Contains('newMesh?.GetNativeKey(_world) ?? 0UL') -or !$managed.Contains('value?.GetNativeKey(_world) ?? 0UL') -or
        $probe -cmatch 'GetStaticMesh|LoadAsset|ReadWorldClock|UStaticMeshComponent_|TextureParameterValue|QueryCollision|SetOverlapSink|ReadInputKey|GetPlayerPawn|UPhysicsHandleComponent_|BindInputAction|UnbindInputAction|AddInputMapping|RemoveInputMapping|PlayerActorKind|ReadPossession|CharacterJump|AddPawnMovementInput') {
        throw 'Missing typed asset proxies, wrong world dispatch or asset operations leaked into UIKit.'
    }
    foreach ($expected in 'TrackObject(Target->CreateDynamicMaterialInstance(', 'Cast<UMaterialInstanceDynamic>(ResolveTrackedObject(Key))',
        'if (!OwnsActor(Key)) return -3;', 'TrackObject(Target->GetStaticMesh().Get(), Out)', 'Target->SetStaticMesh(Object0)',
        'Cast<UStaticMesh>(ResolveTrackedObject(Arg0))', 'Cast<UTexture>(ResolveTrackedObject(Arg1))',
        'Target->SetTextureParameterValue(', 'TrackObject(Target->K2_GetTextureParameterValue(',
        'Target->SetScalarParameterValue(', 'Target->K2_GetScalarParameterValue(', 'Target->SetVectorParameterValue(',
        'Target->K2_GetVectorParameterValue(', 'CopyWorldArray(Values, Buffer, Capacity, Count)', 'ReadPrimitiveFloats(Index, Data, Count, Values)') {
        if (!$native.Contains($expected)) { throw "Missing native object or array call $expected." }
    }
    return $report
}

function Assert-ComponentProperties($Root, $Tool, $Api, $Surface, $Files) {
    foreach ($case in 'baseline','reordered','writable','clamp','unknown','duplicate','conflict','inverted','fractional') {
        $model = Get-Content -Raw -LiteralPath $Surface | ConvertFrom-Json
        $spec = Get-Content -Raw -LiteralPath $Api | ConvertFrom-Json
        $fields = @(
            @{ owner = 'UCameraComponent'; name = 'SampleTime'; type = 'double'; writable = $true; min = 0; max = 2.75 }
            @{ owner = 'UBoxComponent'; name = 'ProbeScale'; type = 'float'; writable = $true; min = 0.25; max = 3.5 }
            @{ owner = 'UBoxComponent'; name = 'ProbeCount'; type = 'int32'; writable = $true; min = 1; max = 8 }
            @{ owner = 'UBoxComponent'; name = 'bProbeEnabled'; type = 'bool'; writable = $true }
            @{ owner = 'UCameraComponent'; name = 'SampleIndex'; type = 'int32'; writable = $false }
        )
        $diagnostic = $null
        switch ($case) {
            'writable' { $fields[4].writable = $true }
            'clamp' { $fields[1].min = 0.5 }
            'conflict' { $fields[1].name = 'GetMass'; $diagnostic = 'Conflicting component property UBoxComponent.GetMass' }
            'inverted' { $fields[1].min = 4; $diagnostic = 'Invalid or unexpected component property UBoxComponent.ProbeScale' }
            'fractional' { $fields[2].max = 1.5; $diagnostic = 'Invalid or unexpected component property UBoxComponent.ProbeCount' }
        }
        $keys = @($fields | ForEach-Object { "$($_.owner).$($_.name)" })
        if ($case -eq 'unknown') {
            $keys += 'UBoxComponent.Missing'
            $diagnostic = 'Missing component property UBoxComponent.Missing'
        } elseif ($case -eq 'duplicate') {
            $keys += $keys[0]
            $diagnostic = 'Repeated component property'
        } elseif ($case -eq 'reordered') {
            [array]::Reverse($fields)
            [array]::Reverse($keys)
        }
        $model | Add-Member -NotePropertyName properties -NotePropertyValue $fields -Force
        $spec | Add-Member -NotePropertyName '$properties' -NotePropertyValue $keys -Force
        $spec | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$Root/$Api"
        $model | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$Root/$Surface"
        $details = & dotnet $Tool $Root 2>&1 | Out-String
        if ($diagnostic) {
            if (!$LASTEXITCODE -or !$details.Contains($diagnostic)) { throw "Unexpected property result for $case. $details" }
            continue
        }
        if ($LASTEXITCODE) { throw "Component property generation failed for $case. $details" }
        $report = Assert-WorldCoverage $Root $model $spec $Files
        if ($case -in 'writable','clamp') {
            if ($report.schema -ceq $schema) { throw "Changing $case did not change the property schema." }
            continue
        }
        $output = foreach ($file in $Files) { (Get-FileHash -LiteralPath "$Root/$file").Hash }
        if ($case -eq 'reordered') {
            if (($output -join ',') -cne ($hashes -join ',')) { throw 'Property order changed generated output.' }
            continue
        }
        $schema = $report.schema
        $hashes = $output
        $rows = @($report.methods | Where-Object signature -CLike 'UPROPERTY *' | Sort-Object slot)
        $expected = 'int ProbeCount { get; set; }','float ProbeScale { get; set; }','bool bProbeEnabled { get; set; }',
            'int SampleIndex { get; }','double SampleTime { get; set; }'
        $managed = Get-Content -Raw -LiteralPath "$Root/$($Files[0])"
        $native = Get-Content -Raw -LiteralPath "$Root/$($Files[1])"
        if (($rows.declaration -join ',') -cne ($expected -join ',') -or
            !$managed.Contains('value ? (byte)1 : (byte)0') -or !$native.Contains('Target->bProbeEnabled ? 1 : 0') -or
            !$native.Contains('Target->bProbeEnabled = *Value != 0;') -or $native.Contains('&Target->bProbeEnabled') -or
            !$native.Contains("*Value = Target->SampleIndex;`n    else return -3;") -or $native.Contains('Target->SampleIndex =')) {
            throw 'Unexpected property slots, bitfield access or read-only setter.'
        }
        foreach ($guard in 'value < 1 || value > 8','!float.IsFinite(value) || value < 0.25f || value > 3.5f',
            '!double.IsFinite(value) || value < 0.0 || value > 2.75') {
            $nativeGuard = ($guard -creplace '(float|double)\.IsFinite','FMath::IsFinite').Replace('value','*Value')
            if (!$managed.Contains($guard) -or !$native.Contains($nativeGuard)) { throw "Missing property bounds check $guard." }
        }
    }
    Copy-Item -LiteralPath $Api -Destination "$Root/$Api" -Force
    Copy-Item -LiteralPath $Surface -Destination "$Root/$Surface" -Force
    Write-Host 'PASS  scalar component properties, bounds, access, coverage, ordering, schema changes and invalid requests.'
}

function Assert-AutomaticComponents($Root, $Tool, $Api, $Surface) {
    $game = "$Root/Automatic"
    $custom = "$Root/Explicit"
    foreach ($path in $game, $custom) {
        [IO.Directory]::CreateDirectory("$path/Intermediate/Bindings") | Out-Null
    }
    [IO.Directory]::CreateDirectory("$custom/Managed") | Out-Null
    $model = Get-Content -Raw -LiteralPath $Surface | ConvertFrom-Json
    $model.widgets = @()
    $model.events = @()
    $model.methods = @($model.methods | Where-Object { $_.owner -cnotin 'UWidget','UButton','UTextBlock','UProgressBar' })
    $model.components += @{ name = 'USyntheticProbeComponent'; parent = 'UPrimitiveComponent'; header = 'Components/Probe.h' }
    $model.methods += @{ owner = 'USyntheticProbeComponent'; name = 'GetProbeValue'; result = 'float'
        args = @(); parameterNames = @(); exposed = $true; blueprintCallable = $true }
    # Include real signature shapes AND an unrelated array method that cannot use the insertion contract.
    $model.components += @(
        @{ name = 'UInstancedStaticMeshComponent'; parent = 'UStaticMeshComponent'; header = 'Components/InstancedStaticMeshComponent.h' }
        @{ name = 'UTextRenderComponent'; parent = 'UPrimitiveComponent'; header = 'Components/TextRenderComponent.h' }
    )
    $model.methods += @(
        @{ owner = 'UInstancedStaticMeshComponent'; name = 'AddInstances'; result = 'TArray<int32>'
           args = @('TArray<FTransform> const&','bool','bool','bool'); parameterNames = @('Values','Return','World','Nav'); exposed = $true; blueprintCallable = $true }
        @{ owner = 'UInstancedStaticMeshComponent'; name = 'OtherArray'; result = 'TArray<int32>'
           args = @('TArray<FTransform> const&','bool','bool','bool'); parameterNames = @('Values','Return','World','Nav'); exposed = $true; blueprintCallable = $true }
        @{ owner = 'UInstancedStaticMeshComponent'; name = 'GetInstanceTransform'; result = 'bool'
           args = @('int32','out FTransform&','bool'); parameterNames = @('Index','Pose','bWorldSpace'); exposed = $true; blueprintCallable = $true }
        @{ owner = 'UTextRenderComponent'; name = 'K2_SetText'; result = 'void'
           args = @('FText const&'); parameterNames = @('Value'); exposed = $true; blueprintCallable = $true }
        @{ owner = 'UTextRenderComponent'; name = 'SetTextRenderColor'; result = 'void'
           args = @('FColor'); parameterNames = @('Value'); exposed = $true; blueprintCallable = $true }
    )
    $fields = @(
        @{ owner = 'USyntheticProbeComponent'; name = 'ProbeWeight'; type = 'float'; writable = $true }
        @{ owner = 'USyntheticProbeComponent'; name = 'GetMass'; type = 'float'; writable = $false }
    )
    $model | Add-Member -NotePropertyName properties -NotePropertyValue $fields -Force
    $model | Add-Member -NotePropertyName automaticComponents -NotePropertyValue $true -Force
    $model | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$game/$Surface"
    $details = & dotnet $Tool $game --standalone $PSScriptRoot 2>&1 | Out-String
    if ($LASTEXITCODE -or (Test-Path -LiteralPath "$game/Managed/Api.json")) { throw "Expected automatic discovery without a game API file. $details" }
    $report = Get-Content -Raw -LiteralPath "$game/out/Bindings/coverage.json" | ConvertFrom-Json
    $rows = @($report.methods | Where-Object owner -CEQ 'USyntheticProbeComponent')
    $conflict = $rows | Where-Object name -CEQ 'GetMass'
    $managed = Get-Content -Raw -LiteralPath "$game/Intermediate/Bindings/OrbitBindings.g.cs"
    if ($rows.Count -ne 3 -or ($rows | Where-Object name -CEQ 'GetProbeValue').status -cne 'automatic' -or
        ($rows | Where-Object name -CEQ 'ProbeWeight').status -cne 'automatic' -or
        $conflict.status -cne 'skipped' -or !$conflict.reason -or $null -ne $conflict.slot -or
        !$managed.Contains('float GetProbeValue()') -or !$managed.Contains('float ProbeWeight') -or
        ($report.methods | Where-Object { $_.owner -ceq 'AActor' -and $_.name -ceq 'K2_GetActorLocation' }).status -cne 'required') {
        throw 'Expected default SDK methods, automatic component bindings and a reported inherited name conflict.'
    }

    $native = Get-Content -Raw -LiteralPath "$game/Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl"
    foreach ($fragment in 'int[] AddInstances(ReadOnlySpan<FTransform>', 'bool GetInstanceTransform(int index, out FTransform pose, bool worldSpace = false)',
             'void SetText(string value)', 'void SetTextRenderColor(FColor value)', '[typeof(UInstancedStaticMeshComponent)]', '[typeof(UTextRenderComponent)]') {
        if (!$managed.Contains($fragment)) { throw "Missing generated scene member $fragment" }
    }
    if ([regex]::Matches($native, 'Target->AddInstances\(').Count -ne 1 -or $native.Contains('Target->OtherArray(') -or
        !$native.Contains('FTransform::Identity') -or !$native.Contains('FColor(Arg0R, Arg0G, Arg0B, Arg0A)') -or
        !$native.Contains('FText::GetEmpty()')) { throw 'Invalid instance, transform, text or color conversion.' }

    # Never emit a dependency on game headers or accept an arbitrary script package path.
    $external = @{ name = 'UGameProbeComponent'; parent = 'USyntheticProbeComponent'; module = 'GameProbe'; runtimeSpawnable = $true }
    $model.components += $external
    $model.properties += @{ owner = $external.name; name = 'bEnabled'; type = 'bool'; writable = $true }
    $model.methods += @(
        @{ owner = 'UGameMathLibrary'; name = 'Offset'; libraryModule = 'GameProbe'; result = 'int32'
           args = @('int32','int32'); parameterNames = @('Base','Delta'); exposed = $true; blueprintCallable = $true }
        @{ owner = 'UGameMathLibrary'; name = 'InternalOp'; libraryModule = 'GameProbe'; result = 'void'
           args = @(); parameterNames = @(); exposed = $true; internalOnly = $true; blueprintCallable = $true }
        @{ owner = $external.name; name = 'Amplify'; result = 'FVector'; args = @('FVector const&', 'const float')
           parameterNames = @('Point', 'Factor'); exposed = $true; blueprintCallable = $true }
        @{ owner = $external.name; name = 'ServerAmplify'; result = 'void'; args = @(); parameterNames = @()
           exposed = $true; blueprintCallable = $true; networked = $true }
        @{ owner = $external.name; name = 'MutateArray'; result = 'void'; args = @('out TArray<int32>&')
           parameterNames = @('Values'); exposed = $true; blueprintCallable = $true }
    )
    $model | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$game/$Surface"
    $details = & dotnet $Tool $game --standalone $PSScriptRoot 2>&1 | Out-String
    if ($LASTEXITCODE) { throw "Module discovery failed. $details" }
    $native = Get-Content -Raw -LiteralPath "$game/Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl"
    if (!$native.Contains('TEXT("/Script/GameProbe")') -or !$native.Contains('FindFProperty<FBoolProperty>') -or
        $native.Contains('UGameProbeComponent::StaticClass') -or $native.Contains('Cast<UGameProbeComponent>')) {
        throw 'External components must use UE reflection without linking to the project.'
    }
    $managed = Get-Content -Raw -LiteralPath "$game/Intermediate/Bindings/OrbitBindings.g.cs"
    if (!$managed.Contains('FVector Amplify(FVector point, float factor)') -or $managed.Contains('ServerAmplify(') -or
        $managed.Contains('MutateArray(') -or !$native.Contains('ReflectedCall::Input<FStructProperty>') -or
        !$native.Contains('Target->ProcessEvent(Function, Data)') -or $native.Contains('Target->Amplify(')) {
        throw 'External functions must use checked reflected frames and skip RPCs and unsupported signatures.'
    }
    if (!$managed.Contains('public static int Offset(ActorWorld world, int @base, int delta)') -or
        $managed.Contains('InternalOp(') -or !$native.Contains('Owner->GetDefaultObject()') -or
        !$native.Contains('ReflectedCall::Resolve(Target, TEXT("Offset"), 2, true, true)')) {
        throw 'Project function libraries must check the world and use a static reflected call.'
    }
    $moduleReport = Get-Content -Raw -LiteralPath "$game/out/Bindings/coverage.json" | ConvertFrom-Json
    $oldSchema = $moduleReport.schema
    $pluginRows = @($moduleReport.methods | Where-Object module -CEQ 'GameProbe')
    if ($pluginRows.Count -ne 6 -or @($pluginRows | Where-Object isLibrary).Count -ne 2 -or
        @($pluginRows | Where-Object status -CEQ 'skipped').Count -ne 3 -or
        ($moduleReport.methods | Where-Object { $_.owner -ceq 'AActor' -and $_.name -ceq 'K2_GetActorLocation' }).module -cne 'Engine') {
        throw 'Coverage must preserve the declaring module for selected and skipped methods, libraries and properties.'
    }
    $model.methods | Where-Object owner -CEQ 'UGameMathLibrary' | ForEach-Object { $_.libraryModule = 'DifferentModule' }
    $model | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$game/$Surface"
    $details = & dotnet $Tool $game --standalone $PSScriptRoot 2>&1 | Out-String
    if ($LASTEXITCODE -or (Get-Content -Raw -LiteralPath "$game/out/Bindings/coverage.json" | ConvertFrom-Json).schema -ceq $oldSchema) {
        throw "A library module change must invalidate the binding schema. $details"
    }
    $model.methods = @($model.methods | Where-Object owner -CNE 'UGameMathLibrary')
    $external.module = '../Invalid'
    $model | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$game/$Surface"
    $details = & dotnet $Tool $game --standalone $PSScriptRoot 2>&1 | Out-String
    if (!$LASTEXITCODE -or !$details.Contains('Invalid reflected component')) { throw "Accepted invalid module name. $details" }
    $model.components = @($model.components | Where-Object name -CNE $external.name)
    $model.methods = @($model.methods | Where-Object owner -CNE $external.name)
    $model.properties = $fields

    # The same conflict is fatal when the game explicitly requires the property.
    $model.PSObject.Properties.Remove('automaticComponents')
    $model | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$custom/$Surface"
    $spec = Get-Content -Raw -LiteralPath $Api | ConvertFrom-Json -AsHashtable
    $spec['USyntheticProbeComponent'] = @()
    $spec['$properties'] = @($fields | ForEach-Object { "$($_.owner).$($_.name)" })
    $spec | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$custom/Managed/Api.json"
    $details = & dotnet $Tool $custom --standalone $PSScriptRoot 2>&1 | Out-String
    if (!$LASTEXITCODE -or !$details.Contains('Conflicting component property USyntheticProbeComponent.GetMass')) {
        throw "Expected a required property conflict for a custom game API. $details"
    }
    $model.properties = @($fields[0])
    $model | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$custom/$Surface"
    $spec['$properties'] = @('USyntheticProbeComponent.ProbeWeight')
    $spec | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$custom/Managed/Api.json"
    $details = & dotnet $Tool $custom --standalone $PSScriptRoot 2>&1 | Out-String
    if ($LASTEXITCODE) { throw "Custom game API generation failed. $details" }
    $report = Get-Content -Raw -LiteralPath "$custom/out/Bindings/coverage.json" | ConvertFrom-Json
    $rows = @($report.methods | Where-Object owner -CEQ 'USyntheticProbeComponent')
    if (($rows | Where-Object name -CEQ 'ProbeWeight').status -cne 'required' -or
        ($rows | Where-Object name -CEQ 'GetProbeValue').status -cne 'skipped') {
        throw 'The game API must still be able to select just the requested property.'
    }

    $model.properties = @()
    $model | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$game/$Surface"
    $details = & dotnet $Tool $game --standalone $PSScriptRoot 2>&1 | Out-String
    if (!$LASTEXITCODE -or !$details.Contains('Export-Uht.ps1')) { throw "Expected stale discovery metadata to require a new export. $details" }
    Write-Host 'PASS  standalone automatic methods and properties, strict custom API and stale discovery metadata.'
}

function Assert-SelectedComponents($Root, $Tool, $Api, $Surface, $Files) {
    $model = Get-Content -Raw -LiteralPath $Surface | ConvertFrom-Json
    $spec = Get-Content -Raw -LiteralPath $Api | ConvertFrom-Json
    $spec.'$auto' += 'USyntheticMeshComponent'
    $spec | Add-Member -NotePropertyName USyntheticBaseComponent -NotePropertyValue @('ReadDimensions')
    $spec | Add-Member -NotePropertyName USyntheticLeafComponent -NotePropertyValue @()
    # Two classes share a header. The leaf's header comes first alphabetically, last by depth.
    $model.components += @(
        @{ name = 'USyntheticBaseComponent'; parent = 'UStaticMeshComponent'; header = 'Components/SyntheticMesh.h' }
        @{ name = 'USyntheticMeshComponent'; parent = 'USyntheticBaseComponent'; header = 'Components/SyntheticMesh.h' }
        @{ name = 'USyntheticLeafComponent'; parent = 'USyntheticMeshComponent'; header = 'Components/SyntheticLeaf.h' }
    )
    $model.methods += @(
        @{ owner = 'USyntheticBaseComponent'; name = 'ReadDimensions'; result = 'void'; blueprintCallable = $true
            exposed = $true; args = @('out float&','out double&'); parameterNames = @('Radius','Length') }
        @{ owner = 'USyntheticMeshComponent'; name = 'SelectPeer'; result = 'USyntheticMeshComponent*'; blueprintCallable = $true
            exposed = $true; args = @('USyntheticMeshComponent*'); parameterNames = @('Peer') }
        @{ owner = 'USyntheticLeafComponent'; name = 'Unselected'; result = 'float'; blueprintCallable = $true
            exposed = $true; args = @(); parameterNames = @() }
    )
    $spec | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$Root/$Api"
    $model | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$Root/$Surface"
    & dotnet $Tool $Root
    if ($LASTEXITCODE) { throw 'Failed to generate the project-selected component bindings.' }
    $report = Assert-WorldCoverage $Root $model $spec $Files
    $managed = Get-Content -Raw -LiteralPath "$Root/$($Files[0])"
    $native = Get-Content -Raw -LiteralPath "$Root/$($Files[1])"
    $includes = [regex]::Matches($native, '(?m)^#include "Components/Synthetic\w+\.h"')
    if ($includes.Count -ne 2 -or $includes[0].Value -cne '#include "Components/SyntheticLeaf.h"' -or
        $includes[1].Value -cne '#include "Components/SyntheticMesh.h"' -or
        $includes[1].Index -ge $native.IndexOf('namespace OrbitNative', [StringComparison]::Ordinal)) {
        throw 'Component headers must be unique, sorted and outside the OrbitNative namespace.'
    }
    $rows = @($report.methods | Where-Object owner -CLike 'USynthetic*')
    if ($rows.Count -ne 3 -or ($rows | Where-Object name -CEQ 'ReadDimensions').status -cne 'required' -or
        ($rows | Where-Object name -CEQ 'SelectPeer').status -cne 'automatic' -or
        ($rows | Where-Object name -CEQ 'Unselected').status -cne 'skipped' -or
        !$managed.Contains('void ReadDimensions(out float radius, out double length)') -or
        $native -cnotmatch 'USyntheticBaseComponent_ReadDimensions\(uint64 \w+, float\* \w+, double\* \w+\)' -or
        !$native.Contains('Cast<USyntheticBaseComponent>(ResolveActorComponent(') -or
        !$managed.Contains('USyntheticMeshComponent? SelectPeer(USyntheticMeshComponent peer)') -or
        !$managed.Contains('peer.GetNativeKey(') -or !$managed.Contains('GetComponentProxy<USyntheticMeshComponent>(') -or
        [regex]::Matches($native, 'Cast<USyntheticMeshComponent>\(ResolveActorComponent\(').Count -lt 2 -or
        $native -cnotmatch 'TrackActorComponent\(\w+->SelectPeer\(') {
        throw 'Expected pinned scalar outputs, a typed component argument and return value, and a proxy-only leaf.'
    }
    $hashes = foreach ($file in $Files) { (Get-FileHash -LiteralPath "$Root/$file").Hash }
    [array]::Reverse($model.components)
    [array]::Reverse($model.methods)
    [array]::Reverse($spec.'$auto')
    $spec | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$Root/$Api"
    $model | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$Root/$Surface"
    & dotnet $Tool $Root
    if ($LASTEXITCODE) { throw 'Failed to regenerate reordered component bindings.' }
    for ($i = 0; $i -lt $Files.Count; $i++) {
        if ((Get-FileHash -LiteralPath "$Root/$($Files[$i])").Hash -cne $hashes[$i]) {
            throw "Component or discovery order changed $($Files[$i])."
        }
    }
    foreach ($case in 'unknownProxy', 'invalidHeader', 'unsafeMovement') {
        $spec = Get-Content -Raw -LiteralPath $Api | ConvertFrom-Json -AsHashtable
        $model = Get-Content -Raw -LiteralPath $Surface | ConvertFrom-Json
        switch ($case) {
            'unknownProxy' {
                $spec['UMissingComponent'] = @()
                $diagnostic = 'Missing component proxy UMissingComponent'
            }
            'invalidHeader' {
                $model.components += @{ name = 'UBadHeader'; parent = 'UActorComponent'; header = '../Bad.h' }
                $diagnostic = 'Invalid component header for UBadHeader'
            }
            'unsafeMovement' {
                $spec['UMovementComponent'] = @('SetUpdatedComponent')
                $model.components += @{ name = 'UMovementComponent'; parent = 'UActorComponent'; header = 'GameFramework/MovementComponent.h' }
                $model.methods += @{ owner = 'UMovementComponent'; name = 'SetUpdatedComponent'; result = 'void'
                    args = @('USceneComponent*'); parameterNames = @('NewUpdatedComponent'); exposed = $true; blueprintCallable = $true }
                $diagnostic = 'Required UMovementComponent.SetUpdatedComponent'
            }
        }
        $spec | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$Root/$Api"
        $model | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$Root/$Surface"
        $details = & dotnet $Tool $Root 2>&1 | Out-String
        if (!$LASTEXITCODE -or !$details.Contains($diagnostic)) { throw "Unexpected result for $case. $details" }
    }
    Copy-Item -LiteralPath $Api -Destination "$Root/$Api" -Force
    Copy-Item -LiteralPath $Surface -Destination "$Root/$Surface" -Force
    Write-Host 'PASS  selected component proxies, headers, creation permissions, scalar outputs and typed component references.'
}

Push-Location -LiteralPath $PSScriptRoot
try {
    $base = Join-Path $PSScriptRoot 'Intermediate/GeneratorCheck'
    $tool = "$PSScriptRoot/Tools/Generator/bin/Release/net11.0/Orbit.Generator.dll"
    $exporter = "$PSScriptRoot/Tools/ScriptExport/bin/Release/net11.0/Orbit.ScriptExport.dll"
    $header = 'Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h'
    $api = 'Tools/Generator/Api.json'
    $surface = 'Intermediate/Bindings/surface.json'
    $files = @('Managed/Bindings/OrbitBindings.g.cs', 'Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl',
        'iOS/Probe/OrbitTable.inc', 'out/Bindings/coverage.json', 'out/Bindings/index.html')
    if (!(Test-Path $tool) -or !(Test-Path $surface) -or !(Test-Path $exporter)) { throw 'Run Generate.ps1 first.' }
    & dotnet $exporter --test
    if ($LASTEXITCODE) { throw 'Script export tests failed.' }
    $bp = "$base/BlueprintScan"
    [void][IO.Directory]::CreateDirectory("$bp/Managed")
    [void][IO.Directory]::CreateDirectory("$bp/Intermediate/Bindings")
    Copy-Item -LiteralPath $surface -Destination "$bp/$surface" -Force
    $scan = "$bp/scan.json"
    $generatedFile = "$bp/Managed/UnrealNetBlueprints.g.cs"
    $proxyInput = @'
[{"path":"/Game/Doors/BP_Gate.BP_Gate_C","members":[
  {"name":"Target","type":"bool","writable":false},
  {"name":"Read","type":"int32","parameters":[{"name":"ref","type":"float","direction":"out"}]},
  {"name":"Unsupported","type":"object:/Script/Missing.Unknown","writable":true}]}]
'@
    [IO.File]::WriteAllText($scan,$proxyInput)
    & dotnet $tool $bp --blueprints $scan
    if ($LASTEXITCODE) { throw 'Blueprint scan generation failed.' }
    $text = [IO.File]::ReadAllText($generatedFile)
    if (!$text.Contains('bool @Target_ { get; }') -or !$text.Contains('int @Read(out float @ref)') -or
        $text.Contains('Unsupported')) { throw 'Invalid Blueprint proxy name, pin or constraint.' }
    $stamp = [IO.File]::GetLastWriteTimeUtc($generatedFile)
    & dotnet $tool $bp --blueprints $scan
    if ($LASTEXITCODE -or $stamp -ne [IO.File]::GetLastWriteTimeUtc($generatedFile)) { throw 'Unnecessary proxy rewrite.' }
    # An unrelated file exists only inside this new test directory. Never overwrite a caller's generated source.
    $guarded = "$bp/Guard-$([guid]::NewGuid().ToString('N'))"
    [void][IO.Directory]::CreateDirectory("$guarded/Managed")
    [void][IO.Directory]::CreateDirectory("$guarded/Intermediate/Bindings")
    Copy-Item -LiteralPath $surface -Destination "$guarded/$surface"
    $local = "$guarded/Managed/UnrealNetBlueprints.g.cs"
    try {
        [IO.File]::WriteAllText($local,$text + '// local edit')
        $response = & dotnet $tool $guarded --blueprints $scan 2>&1 | Out-String
        if (!$LASTEXITCODE -or $response -notmatch 'Refusing to overwrite' -or
            [IO.File]::ReadAllText($local) -cne ($text + '// local edit')) { throw 'Lost a user edit to the proxy file.' }
    } finally {
        [IO.File]::Delete($local)
        [IO.File]::Delete("$guarded/$surface")
        foreach ($part in '/Managed','/Intermediate/Bindings','/Intermediate','') { [IO.Directory]::Delete("$guarded$part") }
    }
    Write-Host 'PASS  generated Blueprint proxy pins, identifiers, type restrictions and edit protection.'
    $invalid = New-Item -ItemType Directory -Force "$base/InvalidBindings"
    @'
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup>
    <TargetFramework>net11.0</TargetFramework>
    <Nullable>enable</Nullable>
  </PropertyGroup>
  <ItemGroup>
    <ProjectReference Include="../../../Managed/Contracts/Orbit.Contracts.csproj" />
    <ProjectReference Include="../../../Tools/BehaviorGenerator/Orbit.BehaviorGenerator.csproj"
                      OutputItemType="Analyzer" ReferenceOutputAssembly="false" />
  </ItemGroup>
</Project>
'@ | Set-Content "$invalid/Invalid.csproj"
    $inherited = New-Item -ItemType Directory -Force "$base/InheritedBindings"
    Copy-Item -LiteralPath "$invalid/Invalid.csproj" -Destination "$inherited/Inherited.csproj" -Force
    @'
using System.Collections.Generic;
using Orbit.Bindings;
using Orbit.Contracts;
namespace Inherited;

[UClass]
public abstract partial class AUnitBase : AActor<int>
{
    protected AUnitBase() { }
    [DefaultComponent] public USceneComponent Pivot { get; private set; } = null!;
    [DefaultComponent] public UUnitStats Stats { get; private set; } = null!;
    [UProperty(VisibleInstanceOnly = true)] public partial UStatsBase? TrackedStats { get; set; }
    [UProperty(3, BlueprintReadWrite = true)] public partial int Points { get; set; }
    [UProperty(VisibleInstanceOnly = true)] public partial AActor?[] Contacts { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial AUnitBase? Leader { get; set; }
    [UFunction] public virtual int Compute(int bonus) => Points + bonus;
    [UFunction] public abstract string DescribeUnit(string label);
    [UFunction(BlueprintNativeEvent = true)] public partial string AdjustLabel(string label);
    protected virtual string AdjustLabel_Implementation(string label) => DescribeUnit(label);
    [UFunction(BlueprintImplementableEvent = true)] public partial void ShowLabel(string label);
    [UDelegate] public partial void UnitChanged(int points);
}

[UClass]
public partial class AUnit : AUnitBase
{
    [DefaultComponent(Parent = nameof(Pivot))] public UUnitMount Mount { get; private set; } = null!;
    [UProperty(BlueprintReadWrite = true)] public partial string Prefix { get; set; }
    public override string DescribeUnit(string label) => Prefix + label;
    public override int Compute(int bonus) => base.Compute(bonus) + State;
}

[UClass]
public sealed partial class AEliteUnit : AUnit
{
    [DefaultComponent(Parent = nameof(Mount))] public UUnitBeacon Beacon { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(Beacon))] public UCameraComponent Camera { get; private set; } = null!;
    protected override string AdjustLabel_Implementation(string label) => base.AdjustLabel_Implementation(label) + "!";
    [UFunction] public string Announce(string label)
    {
        UnitChanged(Compute(ContactsLive.Count));
        var result = AdjustLabel(label);
        ShowLabel(result);
        return result;
    }
}

[UClass] public abstract class ABuildingBase : AActor { }
[UClass] public sealed class ABuilding : ABuildingBase { }
[UClass] public abstract class APawnBase : APawn { }
[UClass] public sealed class AUnitPawn : APawnBase { }
[UClass] public abstract class AHeroBase : ACharacter { }
[UClass(DefaultPawn = true)] public sealed class AHero : AHeroBase { }
[UClass] public abstract class AControllerBase : APlayerController { }
[UClass(DefaultPlayerController = true)] public sealed class AUnitController : AControllerBase { }

[UClass]
public abstract partial class UStatsBase : UActorComponent
{
    [UProperty(1, BlueprintReadWrite = true)] public partial int Level { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial AUnitBase? Target { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UMountBase? SelectedMount { get; set; }
    [UFunction] public abstract string DescribeTarget(string label);
    [UFunction(BlueprintNativeEvent = true)] public partial string FormatLevel(string label);
    protected virtual string FormatLevel_Implementation(string label) => label + Level;
    [UDelegate] public partial void TargetChanged(AUnitBase? next);
}

[UClass]
public sealed partial class UUnitStats : UStatsBase
{
    public override string DescribeTarget(string label) => FormatLevel(label);
    protected override string FormatLevel_Implementation(string label) => base.FormatLevel_Implementation(label) + "!";
    public override void BeginPlay() => TargetChanged(Target = Owner.GetScript<AUnitBase>());
}

[UClass] public abstract partial class UMountBase : USceneComponent
{
    [UProperty(VisibleInstanceOnly = true)] public partial AUnitBase?[] Occupants { get; set; }
    [UFunction(BlueprintImplementableEvent = true)] public partial void ShowOccupants(string text);
    [UFunction(BlueprintImplementableEvent = true)] public partial void ShowStats(UStatsBase? source);
}
[UClass] public partial class UUnitMount : UMountBase
{
    [UFunction] public virtual void RefreshDisplay(string prefix) => ShowOccupants(prefix + OccupantsLive.Count);
}
[UClass] public sealed class UUnitBeacon : UUnitMount
{
    public override void RefreshDisplay(string prefix) => base.RefreshDisplay(prefix + " beacon ");
}

[OrbitScript] public sealed partial class LegacyUnitScript : ActorScript<int>
{
    [OrbitProperty(0, BlueprintReadWrite = true)] public partial int Visits { get; set; }
    [OrbitProperty] public USceneComponent? SceneTarget { get; private set; }
    [OrbitProperty(BlueprintReadWrite = true)] public partial UUnitStats? CachedStats { get; set; }
    [OrbitFunction] public string Report(string label) => label + Visits;
}

[UStruct]
public struct FUnitLinks
{
    [UProperty] public AHeroBase? Hero { get; set; }
    [UProperty] public AUnitPawn?[] Pawns { get; set; }
    [UProperty] public UMountBase? Mount { get; set; }
    [UProperty] public UStatsBase?[] Stats { get; set; }
}

[UClass]
public sealed partial class UUnitRoster : UObject
{
    [UProperty(BlueprintReadWrite = true)] public partial AActor? Proxy { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial AEliteUnit? Captain { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial AUnitBase?[] Units { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial Dictionary<string, AControllerBase?> Pilots { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial HashSet<ABuilding?> Sites { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FUnitLinks Links { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UUnitRoster?[] Allies { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UUnitBeacon? ActiveBeacon { get; set; }
    [UProperty(VisibleInstanceOnly = true)] public partial UMountBase?[] Mounts { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial Dictionary<int, UUnitStats?> Profiles { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial HashSet<UUnitBeacon?> Beacons { get; set; }
    [UDelegate] public partial void MountChanged(UMountBase? next, UStatsBase? source);
    [UFunction(BlueprintNativeEvent = true)]
    public partial UMountBase? ExchangeMount(UUnitMount? next, ref UUnitBeacon? selected, out UStatsBase? source);
    private UMountBase? ExchangeMount_Implementation(UUnitMount? next, ref UUnitBeacon? selected, out UStatsBase? source)
    {
        source = Captain?.Stats;
        var previous = selected;
        selected = next as UUnitBeacon;
        return previous;
    }
    [UFunction] public UMountBase? SelectMount(UUnitStats? profile, ref UUnitBeacon? selected, out UStatsBase? source)
    {
        MountsLive.Add(selected);
        ProfilesLive.Set(1, profile);
        BeaconsLive.Add(selected);
        LinksLive.Stats.Add(profile);
        MountChanged(selected, profile);
        return ExchangeMount(ActiveBeacon, ref selected, out source);
    }
    [UFunction] public UMountBase?[] ReadMounts(Dictionary<int, UUnitStats?> entries, out HashSet<UUnitBeacon?> markers)
    {
        markers = Beacons;
        return Mounts;
    }
    [UDelegate] public partial void LeaderChanged(AUnitBase? leader, AActor? proxy);
    [UFunction(BlueprintImplementableEvent = true)] public partial void Highlight(AHero? hero);
    [UFunction(BlueprintNativeEvent = true)]
    public partial AUnitBase? Exchange(AUnit? next, ref AEliteUnit? reserve, out AUnitBase? previous);
    private AUnitBase? Exchange_Implementation(AUnit? next, ref AEliteUnit? reserve, out AUnitBase? previous)
    {
        previous = Captain?.Leader;
        reserve = Captain;
        return next;
    }
    [UFunction] public AUnitBase? Select(AUnitController? pilot, ref AEliteUnit? candidate, out AUnitBase? old)
    {
        UnitsLive.Add(candidate);
        PilotsLive.Set("pilot", pilot);
        SitesLive.Add(null);
        LinksLive.Pawns.Add(null);
        LeaderChanged(candidate, Proxy);
        return Exchange(candidate, ref candidate, out old);
    }
    [UFunction] public AUnitBase?[] Collect(Dictionary<int, AUnitBase?> targets, out HashSet<ABuilding?> locations)
    {
        locations = Sites;
        return Units;
    }
}
'@ | Set-Content "$inherited/Inherited.cs"
    $build = & dotnet build "$inherited/Inherited.csproj" -c Release -warnaserror 2>&1 | Out-String
    if ($LASTEXITCODE) { throw "Inherited Actor and component bindings did not compile. $build" }
    Write-Host 'PASS  Roslyn compiled Actor and component hierarchies and references, events, live containers and ActorScript.'
    @'
using System.Collections.Generic;
using Orbit.Bindings;
using Orbit.Contracts;
namespace Invalid;

public sealed partial class ARejected : AActor
{
    [UProperty(BlueprintReadWrite = true)] public partial long[] WideArray { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial AActor RequiredActor { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial string? NullableText { get; set; }
    [UProperty(0, BlueprintReadWrite = true), OrbitProperty(0)] public partial int Duplicate { get; set; }
    [UDelegate] public partial int ReturnValue(int count);
    [UDelegate] public partial void WrongParameter(double count);
    [UDelegate] public partial void DelegateByRef(ref int count);
    [UFunction] public string UnsupportedInput(in int count) { return ""; }
    [UFunction] public string UnsupportedResult(string? label) { return ""; }
}

public sealed class UUnmarked : UObject { }
public enum EUnmarked : byte { None }
public struct FUnmarked { }

[UClass]
public sealed partial class URejected : UObject
{
    [UProperty(BlueprintReadWrite = true)] public partial EUnmarked MissingEnum { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FUnmarked MissingStruct { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial URejected[] RequiredElements { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial URejected?[]? NullableArray { get; set; }
    [UFunction] public URejected RequiredResult() => this;
    [UFunction] public void MissingClass(UUnmarked? value) { }
    [UDelegate] public partial void ObjectArraySignal(URejected?[] values);
}

[UClass]
public partial class UParent : UObject
{
    [UFunction] public virtual int Compute(int count) => count;
}

[UClass]
public partial class UBadChild : UParent
{
    [UFunction] public override int Compute(int count) => count * 2;
    [UProperty(BlueprintReadWrite = true)] public virtual partial UParent? VirtualLink { get; set; }
    [UFunction(BlueprintNativeEvent = true)] public virtual partial void VirtualEvent();
}

public abstract class AUnmarked : APawn { }
[UClass] public sealed class AOrphan : AUnmarked { }
[UClass(DefaultPawn = true)] public abstract class AAbstractDefault : ACharacter { }
[UStruct] public struct FBadReferences
{
    [UProperty] public AParent RequiredField { get; set; }
}
[UClass]
public abstract partial class AParent : AActor<int>
{
    [UProperty(BlueprintReadWrite = true)] public partial AParent RequiredLink { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial AUnmarked? MissingActorClass { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial AOrphan? MissingActorBase { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial AParent[] RequiredActors { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial Dictionary<int, AParent> RequiredValues { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial HashSet<AUnmarked?> UnmarkedSet { get; set; }
    [UFunction] public AParent RequiredActorResult() => this;
    [UFunction] public void RequiredActorInput(ref AParent target) { }
    [UFunction(BlueprintImplementableEvent = true)] public partial void UnsupportedRoot(APawn? pawn);
    [UDelegate] public partial void ActorArraySignal(AParent?[] actors);
    [UProperty(2)] public int Initial { get; private set; }
    [UFunction] public virtual int Score(int count) => count;
    [UFunction] public virtual string NameOf(string label) => label;
    [UFunction(BlueprintNativeEvent = true)] public partial string Adjust(string label);
    protected virtual string Adjust_Implementation(string label) => label;
    [UProperty(1)] public virtual int VirtualSnapshot { get; private set; }
}
[UClass] public partial class AMiddle : AParent
{
    public override int Score(int count) => count;
}
[UClass] public sealed partial class ABadLeaf : AMiddle
{
    public new int Initial { get; set; }
    public new string NameOf(string label) => label;
    private new string Adjust_Implementation(string label) => label;
    [UFunction] public override int Score(int count) => count;
}

public class UUnmarkedScene : USceneComponent { }
[UClass] public class UOrphanScene : UUnmarkedScene { }
[UClass] public class UCameraSubclass : UCameraComponent { }
[UClass] public class UWrongScriptBase : ActorScript<int> { }
[UClass] public class ABadComponentName : UActorComponent { }
[UClass(DefaultPawn = true)] public class UComponentPawn : UActorComponent { }
[UClass, OrbitScript] public class UDoubleMarker : USceneComponent { }
[UClass] public abstract partial class UPartBase : USceneComponent
{
    [UProperty(1, BlueprintReadWrite = true)] public partial int PartWeight { get; set; }
    [UFunction] public virtual string InspectPart(string id) => id;
}
[UClass] public class UPart : UPartBase { }
[UClass] public sealed partial class UBadPart : UPart
{
    [BindComponent] public partial UBoxComponent InvalidBindingOwner { get; }
    public new int PartWeight => 0;
    [UFunction] public override string InspectPart(string id) => id;
    [DefaultComponent] public UPart NestedPart { get; private set; } = null!;
}
[UClass] public class ULogic : UActorComponent { }
[UStruct] public struct FBadPart
{
    [UProperty] public UPartBase RequiredPartField { get; set; }
}
[UClass] public sealed partial class ABadParts : AActor
{
    [BindComponent, DefaultComponent] public partial USceneComponent BoundAndCreated { get; }
    [BindComponent] public partial UPart BoundScriptPart { get; }
    [BindComponent(Name = "Bad|Name")] public partial UBoxComponent InvalidBindingName { get; }
    [BindComponent] public partial USceneComponent? NullableRequiredBinding { get; }
    [BindComponent] public partial USceneComponent WritableBinding { get; set; }
    [DefaultComponent] public ULogic Brain { get; private set; } = null!;
    [DefaultComponent] public UPartBase AbstractPart { get; private set; } = null!;
    [DefaultComponent] public UPart? NullablePart { get; private set; }
    [DefaultComponent] public UPart PublicPart { get; set; } = null!;
    [DefaultComponent] public UUnmarkedScene UnmarkedPart { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(Brain))] public UPart NonSceneParent { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(NonSceneParent))] public ULogic NonSceneChild { get; private set; } = null!;
    [UProperty] public UPart? SnapshotPart { get; private set; }
    [DefaultComponent, UProperty] public UPart MixedPart { get; private set; } = null!;
    [UProperty(BlueprintReadWrite = true)] public partial UPart RequiredPart { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial ULogic[] RequiredParts { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial Dictionary<int, UPart> RequiredPartValues { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UUnmarkedScene? MissingPartClass { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UOrphanScene? MissingPartBase { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial USceneComponent? NativeScene { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial HashSet<UCameraComponent?> NativeCameras { get; set; }
    [UFunction] public UPart RequiredPartResult() => null!;
    [UFunction] public void RequiredPartInput(ref ULogic logic) { }
    [UFunction(BlueprintImplementableEvent = true)] public partial void NativeComponentInput(UActorComponent? part);
    [UDelegate] public partial void PartArrayChanged(ULogic?[] parts);
}
'@ | Set-Content "$invalid/Invalid.cs"
    $diagnostics = & dotnet build "$invalid/Invalid.csproj" -c Release 2>&1 | Out-String
    if (!$LASTEXITCODE) { throw 'Roslyn accepted unsupported live properties or delegates.' }
    $rejected = @('WideArray','RequiredActor','NullableText','Duplicate','ReturnValue','WrongParameter',
        'DelegateByRef','UnsupportedInput','UnsupportedResult','MissingEnum','MissingStruct','RequiredElements',
        'NullableArray','RequiredResult','MissingClass','ObjectArraySignal','Compute','VirtualLink','VirtualEvent',
        'AOrphan','AAbstractDefault','Initial','NameOf','Adjust_Implementation','Score','VirtualSnapshot',
        'RequiredField','RequiredLink','MissingActorClass','MissingActorBase','RequiredActors','RequiredValues',
        'UnmarkedSet','RequiredActorResult','RequiredActorInput','UnsupportedRoot','ActorArraySignal',
        'UOrphanScene','UCameraSubclass','UWrongScriptBase','ABadComponentName','UComponentPawn','UDoubleMarker',
        'PartWeight','InspectPart','NestedPart','AbstractPart','NullablePart','PublicPart','UnmarkedPart',
        'InvalidBindingOwner','BoundAndCreated','BoundScriptPart','InvalidBindingName','NullableRequiredBinding','WritableBinding',
        'NonSceneParent','NonSceneChild','SnapshotPart','MixedPart','RequiredPartField','RequiredPart','RequiredParts',
        'RequiredPartValues','MissingPartClass','MissingPartBase','NativeScene','NativeCameras','RequiredPartResult',
        'RequiredPartInput','NativeComponentInput','PartArrayChanged')
    foreach ($member in $rejected) {
        if ($diagnostics -notmatch "ORBIT001: ${member}:") { throw "Missing diagnostic for $member. $diagnostics" }
    }
    Write-Host "PASS  Roslyn rejected $($rejected.Count) unsupported declarations before UHT."
    & dotnet $exporter $base
    if ($LASTEXITCODE) { throw 'Could not regenerate script components.' }
    $expected = [IO.File]::ReadAllText("$PSScriptRoot/$header").ReplaceLineEndings("`n")
    $actual = [IO.File]::ReadAllText("$base/$header").ReplaceLineEndings("`n")
    if (!$expected.Equals($actual, [StringComparison]::Ordinal)) { throw "Output changed for $header" }
    foreach ($file in @($api, $surface) + $files) {
        New-Item -ItemType Directory -Path (Split-Path -Parent "$base/$file") -Force | Out-Null
    }
    Copy-Item -LiteralPath $api -Destination "$base/$api" -Force
    Copy-Item -LiteralPath $surface -Destination "$base/$surface" -Force
    & dotnet $tool $base
    if ($LASTEXITCODE) { throw 'Could not regenerate bindings.' }
    foreach ($file in $files) {
        if ((Get-FileHash $file).Hash -ne (Get-FileHash "$base/$file").Hash) { throw "Output changed for $file" }
    }
    $model = Get-Content -Raw $surface | ConvertFrom-Json
    $spec = Get-Content -Raw $api | ConvertFrom-Json
    $baseline = Assert-WorldCoverage $base $model $spec $files
    [array]::Reverse($model.methods)
    [array]::Reverse($model.enums)
    [array]::Reverse($model.components)
    foreach ($definition in $model.enums) { [array]::Reverse($definition.values) }
    $model | ConvertTo-Json -Depth 8 | Set-Content "$base/$surface"
    & dotnet $tool $base
    if ($LASTEXITCODE) { throw 'Could not regenerate bindings after reversing UHT methods, components, enums and members.' }
    foreach ($file in $files) {
        if ((Get-FileHash $file).Hash -ne (Get-FileHash "$base/$file").Hash) { throw "UHT declaration order changed $file" }
    }

    $model = Get-Content -Raw -LiteralPath $surface | ConvertFrom-Json
    $model.components += [pscustomobject]@{ name = 'USyntheticMeshComponent'; parent = 'UStaticMeshComponent' }
    $model | ConvertTo-Json -Depth 8 | Set-Content "$base/$surface"
    & dotnet $tool $base
    if ($LASTEXITCODE) { throw 'Could not generate a newly discovered component proxy.' }
    $changed = Assert-WorldCoverage $base $model $spec $files
    if ($changed.schema -ceq $baseline.schema) { throw 'Component catalog changed without changing the interface hash.' }
    foreach ($case in 'missing', 'duplicate', 'missingParent', 'wrongBase', 'cycle', 'badIdentifier', 'missingOwner') {
        $model = Get-Content -Raw -LiteralPath $surface | ConvertFrom-Json
        $mesh = $model.components | Where-Object name -CEQ 'UMeshComponent'
        switch ($case) {
            'missing'       { $model.PSObject.Properties.Remove('components') }
            'duplicate'     { $model.components += $mesh }
            'missingParent' { $mesh.parent = 'UMissingParent' }
            'wrongBase'     { ($model.components | Where-Object name -CEQ 'UPrimitiveComponent').parent = 'UActorComponent' }
            'cycle'         { $mesh.parent = 'UStaticMeshComponent' }
            'badIdentifier' { $mesh.name = 'Invalid-Component' }
            'missingOwner'  { $model.components = @($model.components | Where-Object name -CNE 'UCameraComponent') }
        }
        $model | ConvertTo-Json -Depth 8 | Set-Content "$base/$surface"
        $details = & dotnet $tool $base 2>&1 | Out-String
        if (!$LASTEXITCODE -or $details -notmatch 'component') { throw "Unexpected result for component case $case. $details" }
    }
    Write-Host 'PASS  component hierarchy, kind mappings, shared generic query slots, interface hash and invalid parents.'
    Assert-SelectedComponents $base $tool $api $surface $files
    Assert-ComponentProperties $base $tool $api $surface $files
    Assert-AutomaticComponents $base $tool $api $surface

    $model = Get-Content -Raw -LiteralPath $surface | ConvertFrom-Json
    $tick = $model.enums | Where-Object type -CEQ 'ETickingGroup'
    $postUpdate = $tick.values | Where-Object name -CEQ 'TG_PostUpdateWork'
    $postUpdate.value = 42
    $model | ConvertTo-Json -Depth 8 | Set-Content "$base/$surface"
    & dotnet $tool $base
    if ($LASTEXITCODE) { throw 'Could not regenerate bindings with a changed enum value.' }
    $changed = Assert-WorldCoverage $base $model $spec $files -PostUpdate 42
    if ($changed.schema -ceq $baseline.schema) { throw 'An enum value changed without changing the interface hash.' }
    foreach ($case in 'missing', 'duplicateType', 'duplicateValue', 'duplicateName', 'unknownValue', 'sentinel', 'badIdentifier') {
        $model = Get-Content -Raw -LiteralPath $surface | ConvertFrom-Json
        $tick = $model.enums | Where-Object type -CEQ 'ETickingGroup'
        $diagnostic = 'Invalid or duplicate UE enum'
        switch ($case) {
            'missing'        { $model.PSObject.Properties.Remove('enums'); $diagnostic = 'Missing UE enum metadata' }
            'duplicateType'  { $model.enums += $tick }
            'duplicateValue' { $tick.values[1].value = $tick.values[0].value }
            'duplicateName'  { $tick.values[1].name = $tick.values[0].name }
            'unknownValue'   { $tick.values[0].value = -1 }
            'sentinel'       { $tick.values[0].name = 'TG_MAX' }
            'badIdentifier'  { $tick.values[0].name = 'Not-A-Member' }
        }
        $model | ConvertTo-Json -Depth 8 | Set-Content "$base/$surface"
        $details = & dotnet $tool $base 2>&1 | Out-String
        if (!$LASTEXITCODE -or !$details.Contains($diagnostic)) { throw "Unexpected result for enum case $case. $details" }
    }
    Write-Host 'PASS  enum value tables, sparse input checks, interface hash and invalid metadata.'
    $model = Get-Content -Raw -LiteralPath $surface | ConvertFrom-Json
    $template = $model.methods | Where-Object { $_.owner -ceq 'AActor' -and $_.name -ceq 'GetActorRelativeScale3D' }
    $added = $template.PSObject.Copy()
    $added.name = 'GetSyntheticScale'
    $unsupported = $template.PSObject.Copy()
    $unsupported.name = 'GetSyntheticUnsupported'
    $unsupported.result = 'FUnsupportedProbe'
    $first = $template.PSObject.Copy()
    $first.name = 'GetSyntheticOverload'
    $second = $first.PSObject.Copy()
    $second.args = @('bool')
    $second.parameterNames = @('bEnabled')
    $conflicts = @('UPrimitiveComponent.GetName', 'UPhysicsHandleComponent.GetNativeKey', 'UBoxComponent.GetMass', 'UCameraComponent.AttachTo',
        'UBoxComponent.SubscribeOverlap', 'UCameraComponent.DestroyComponent', 'UBoxComponent.Id', 'AActor.FindComponent',
        'AActor.FindComponentByName', 'AActor.GetBoundComponent', 'UStaticMeshComponent.GetStaticMesh')
    $siblings = @('UBoxComponent.GetSyntheticSize', 'UCameraComponent.GetSyntheticSize')
    foreach ($key in $conflicts + $siblings) {
        $item = $template.PSObject.Copy()
        $item.owner, $item.name = $key.Split('.')
        $model.methods += $item
    }
    $model.methods += @($added, $unsupported, $first, $second)
    $model | ConvertTo-Json -Depth 8 | Set-Content "$base/$surface"
    & dotnet $tool $base
    if ($LASTEXITCODE) { throw 'Automatic discovery failed on new or unsupported signatures.' }
    $changed = Assert-WorldCoverage $base $model $spec $files
    $generated = @($changed.methods | Where-Object name -CEQ $added.name)
    $skipped = @($changed.methods | Where-Object name -CEQ $unsupported.name)
    $overloaded = @($changed.methods | Where-Object name -CEQ $first.name)
    $reserved = @($changed.methods | Where-Object { "$($_.owner).$($_.name)" -cin $conflicts })
    $independent = @($changed.methods | Where-Object { "$($_.owner).$($_.name)" -cin $siblings -and $_.status -ceq 'automatic' })
    if ($reserved.Count -ne $conflicts.Count -or ($reserved | Where-Object { $_.status -cne 'skipped' -or $_.reason -notmatch '同名' }) -or
        $independent.Count -ne $siblings.Count) {
        throw 'Inherited methods must not collide, and sibling components may use the same method name.'
    }
    if ($changed.schema -ceq $baseline.schema -or $generated.Count -ne 1 -or $generated[0].status -cne 'automatic' -or
        $generated[0].declaration -cne 'FVector GetSyntheticScale()' -or
        !(Select-String -SimpleMatch -Path "$base/$($files[1])" -Pattern 'Target->GetSyntheticScale()' -Quiet) -or
        $skipped.Count -ne 1 -or $skipped[0].status -cne 'skipped' -or $skipped[0].reason -notmatch 'FUnsupportedProbe' -or
        $overloaded.Count -ne 2 -or ($overloaded.status -cne 'skipped') -or ($overloaded.reason -notmatch '重载')) {
        throw 'Expected one automatic binding and explained exclusions for unsupported or ambiguous signatures.'
    }
    Copy-Item -LiteralPath $surface -Destination "$base/$surface" -Force
    foreach ($owner in 'UWidget', 'AActor') {
        $spec = Get-Content -Raw $api | ConvertFrom-Json
        $spec.'$auto' += $owner
        $spec | ConvertTo-Json -Depth 8 | Set-Content "$base/$api"
        $details = & dotnet $tool $base 2>&1 | Out-String
        if (!$LASTEXITCODE -or $details -notmatch "automatic owner $owner") { throw "Invalid automatic owner accepted. $details" }
    }
    Write-Host 'PASS  world API coverage, native and C# slots, reverse UHT order, synthetic discovery and exclusion reasons.'
    $spec = Get-Content -Raw $api | ConvertFrom-Json
    $spec.UWidget = @($spec.UWidget | Where-Object { $_ -ne 'IsHovered' }) + 'IsHovered'
    $spec | ConvertTo-Json -Depth 8 | Set-Content "$base/$api"
    & dotnet $tool $base
    if ($LASTEXITCODE -or !(Select-String -Path "$base/$($files[0])" -SimpleMatch 'bool IsHovered' -Quiet) -or
        !(Select-String -Path "$base/$($files[1])" -SimpleMatch 'Target->IsHovered' -Quiet)) {
        throw 'Adding UWidget.IsHovered did not produce both wrappers.'
    }
    foreach ($bad in 'NotAFunction', 'GetVisibility') {
        $spec.UWidget[-1] = $bad
        $spec | ConvertTo-Json -Depth 8 | Set-Content "$base/$api"
        $details = & dotnet $tool $base 2>&1 | Out-String
        if ($LASTEXITCODE -eq 0 -or $details -notmatch $bad) { throw "Unexpected result for $bad. $details" }
    }
    $cases = @(
        @{ Owner = 'AActor'; Add = 'GetActorRelativeScale3D'; Unsupported = 'GetComponentsByInterface'; Move = 'K2_SetActorLocation' },
        @{ Owner = 'USceneComponent'; Add = 'GetComponentVelocity'; Unsupported = 'GetPhysicsVolume'; Move = 'K2_SetRelativeLocation' }
    )
    $ueOnly = 'AActor_|UActorComponent_|UPrimitiveComponent_|USceneComponent_|UCameraComponent_|UBoxComponent_|UStaticMeshComponent_|UMaterialInstanceDynamic_|SpawnTargetPoint|ActorIsValid|DestroyActor|LoadActorClass|SpawnActor|FindSceneComponent|ComponentIsValid|GetActorClassPath|SetScriptSink|ReadScriptValue|WriteScriptValue|InvokeScriptEvent|CallParentDamage|TransferScriptValue|NewScriptFrame|DeleteScriptFrame|TransferScriptArgument|InvokeScriptFrame|ComponentKind|GetComponentName|ResolveComponentClass|ObjectKind|GetObjectName|LoadAsset|GetStaticMesh|AddComponent|DestroyComponent'
    foreach ($case in $cases) {
        $owner = $case.Owner
        $getter = $case.Add
        $spec = Get-Content -Raw $api | ConvertFrom-Json
        $spec.$owner = @($spec.$owner | Where-Object { $_ -ne $getter }) + $getter
        $spec | ConvertTo-Json -Depth 8 | Set-Content "$base/$api"
        & dotnet $tool $base
        if ($LASTEXITCODE -or !(Select-String -Path "$base/$($files[0])" -SimpleMatch "FVector $getter()" -Quiet) -or
            !(Select-String -Path "$base/$($files[1])" -SimpleMatch "Target->$getter()" -Quiet) -or
            (Select-String -Path "$base/$($files[2])" -Pattern $ueOnly -Quiet)) {
            throw "$owner generation failed or leaked a UE-only function into UIKit."
        }
        foreach ($bad in $case.Unsupported, $spec.$owner[0]) {
            $spec.$owner[-1] = $bad
            $spec | ConvertTo-Json -Depth 8 | Set-Content "$base/$api"
            $details = & dotnet $tool $base 2>&1 | Out-String
            if ($LASTEXITCODE -eq 0 -or $details -notmatch $bad) { throw "Unexpected result for $bad. $details" }
        }
        Copy-Item -LiteralPath $api -Destination "$base/$api" -Force
        $model = Get-Content -Raw $surface | ConvertFrom-Json
        $move = $model.methods | Where-Object { $_.owner -eq $owner -and $_.name -eq $case.Move }
        $move.args[2] = 'FHitResult'
        $model | ConvertTo-Json -Depth 8 | Set-Content "$base/$surface"
        $details = & dotnet $tool $base 2>&1 | Out-String
        if ($LASTEXITCODE -eq 0 -or $details -notmatch $case.Move) { throw "Ignored an out parameter mismatch. $details" }
        Copy-Item -LiteralPath $surface -Destination "$base/$surface" -Force
    }
    & dotnet $tool $base
    if ($LASTEXITCODE) { throw 'Could not regenerate bindings after restoring the UHT signature.' }
    foreach ($file in $files) {
        if ((Get-FileHash $file).Hash -ne (Get-FileHash "$base/$file").Hash) { throw "Failed to restore $file" }
    }
    Write-Host 'PASS  deterministic output, widget, actor and component extensions, UIKit isolation, invalid signatures and duplicates rejected.'
} finally { Pop-Location }
