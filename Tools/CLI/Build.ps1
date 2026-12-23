function Install-UnrealNetRuntime {
    $install = Split-Path -Parent (Get-Command dotnet.exe).Source
    $version = Get-ChildItem -LiteralPath "$install/shared/Microsoft.NETCore.App" -Directory |
        Where-Object { $_.Name -match '^11\.0\.\d+$' -and (Test-Path -LiteralPath "$install/host/fxr/$($_.Name)/hostfxr.dll") } |
        Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1 -ExpandProperty Name
    if (!$version) { throw 'Install the .NET 11 x64 SDK and runtime.' }
    $stream = [IO.File]::OpenRead("$install/shared/Microsoft.NETCore.App/$version/coreclr.dll")
    try {
        $reader = [System.Reflection.PortableExecutable.PEReader]::new($stream)
        try {
            if ($reader.PEHeaders.CoffHeader.Machine -ne 'Amd64') { throw 'Use the Win64 SDK.' }
        } finally { $reader.Dispose() }
    } finally { $stream.Dispose() }
    foreach ($folder in "shared/Microsoft.NETCore.App/$version", "host/fxr/$version") {
        $target = [IO.Directory]::CreateDirectory("$bin/DotNet/$folder")
        Get-ChildItem -LiteralPath "$install/$folder" -Force | Copy-Item -Destination $target.FullName -Recurse -Force
    }
    Copy-Item -LiteralPath "$install/LICENSE.txt","$install/ThirdPartyNotices.txt" -Destination "$bin/DotNet" -Force
}

function Build-UnrealNetGame {
    $uat = "$Engine/Engine/Build/BatchFiles/RunUAT.bat"
    $options = @('BuildCookRun', "-project=$($uproject.FullName)", '-nop4','-unattended','-utf8output',
        '-platform=Win64','-clientconfig=Shipping','-build','-cook','-SkipCookingEditorContent',
        '-stage','-pak','-iostore','-package','-archive',"-archivedirectory=$root/out/Package",'-nodebuginfo')
    & $uat @options
    if ($LASTEXITCODE -or !(Test-Path -LiteralPath $player)) { throw 'UE Win64 Shipping build failed.' }
    Install-UnrealNetHost
    Write-Host "Ready: $player"
}

function Install-UnrealNetHost {
    & dotnet publish "$sdkRoot/Managed/Host/Orbit.Host.csproj" -c Release @properties --artifacts-path $artifacts -o $managed
    if ($LASTEXITCODE) { throw 'Publishing standalone host failed.' }
    Copy-Item -LiteralPath "$work/Game1/bin/$name/release/Orbit.Game.dll" -Destination $managed -Force
    Install-UnrealNetRuntime
    foreach ($assembly in 'Orbit.Bindings','Orbit.Contracts') {
        if ((Get-FileHash -LiteralPath "$work/References/$assembly.dll").Hash -ne
            (Get-FileHash -LiteralPath "$managed/$assembly.dll").Hash) { throw "Inconsistent $assembly." }
    }
    [ordered]@{
        Player = (Get-FileHash -LiteralPath $player).Hash
        Header = (Get-FileHash -LiteralPath "$root/$header").Hash
        Api = (Get-FileHash -LiteralPath $api).Hash
        Bindings = (Get-FileHash -LiteralPath "$managed/Orbit.Bindings.dll").Hash
        Contracts = (Get-FileHash -LiteralPath "$managed/Orbit.Contracts.dll").Hash
        Game = (Get-FileHash -LiteralPath "$managed/Orbit.Game.dll").Hash
    } | ConvertTo-Json | Set-Content -LiteralPath $stateFile -Encoding utf8NoBOM
}
