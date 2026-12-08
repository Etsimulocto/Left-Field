[CmdletBinding()]
param(
    [ValidateSet('Install', 'Watch', 'Disable')]
    [string] $Mode = 'Install'
)

$ErrorActionPreference = 'Stop'
$appHome = Join-Path $env:LOCALAPPDATA 'Left-Field'
$settingsPath = Join-Path $appHome 'device.txt'
$mapperPath = Join-Path $appHome 'Left-Field-Mapper.html'
$startup = [Environment]::GetFolderPath([Environment+SpecialFolder]::Startup)
$shortcutPath = Join-Path $startup 'Left-Field Auto-Open.lnk'
$powerShell = Join-Path $PSHOME 'powershell.exe'

function Find-Edge {
    $edgeRoots = @(${env:ProgramFiles(x86)}, $env:ProgramFiles, $env:LOCALAPPDATA)
    foreach ($root in $edgeRoots) {
        if (!$root) { continue }
        $path = Join-Path $root 'Microsoft\Edge\Application\msedge.exe'
        if (Test-Path -LiteralPath $path -PathType Leaf) { return $path }
    }
    throw 'Microsoft Edge could not be found.'
}

function Find-LeftFieldPort {
    $ports = @(Get-PnpDevice -PresentOnly -Class Ports | Where-Object {
        $_.InstanceId -like 'USB\VID_303A&*' -and $_.FriendlyName -match '\(COM\d+\)$'
    })
    if (!$ports.Count) {
        throw 'No Espressif COM port found. Start Left-Field normally and connect its native USB cable.'
    }

    # Look at the USB product label on the parent of the serial interface.
    $namedPorts = @(
        foreach ($port in $ports) {
            $parent = (Get-PnpDeviceProperty -InstanceId $port.InstanceId -KeyName 'DEVPKEY_Device_Parent' -ErrorAction SilentlyContinue).Data
            if ($parent) {
                $name = (Get-PnpDeviceProperty -InstanceId $parent -KeyName 'DEVPKEY_Device_BusReportedDeviceDesc' -ErrorAction SilentlyContinue).Data
                if ($name -eq 'Left-Field') { $port }
            }
        }
    )
    if ($namedPorts.Count -eq 1) {
        Write-Host ('Found ' + $namedPorts[0].FriendlyName)
        return $namedPorts[0]
    }

    $ports | ForEach-Object { Write-Host $_.FriendlyName }
    $choice = (Read-Host 'Enter the mapper COM port you use in Edge, for example COM17').Trim()
    if ($choice -notmatch '^COM\d+$') { throw 'Enter a COM port such as COM17 and run the installer again.' }
    $selectedPorts = @($ports | Where-Object { $_.FriendlyName.EndsWith(('(' + $choice + ')'), [StringComparison]::OrdinalIgnoreCase) })
    if ($selectedPorts.Count -ne 1) { throw 'That Espressif COM port is unavailable. Connect Left-Field and try again.' }
    return $selectedPorts[0]
}

function Get-WindowBounds($workArea) {
    $width = [Math]::Min(780, $workArea.Width)
    $height = [Math]::Min(620, $workArea.Height)
    [pscustomobject]@{
        Width = $width
        Height = $height
        X = $workArea.Left + [Math]::Floor(($workArea.Width - $width) / 2)
        Y = $workArea.Top + [Math]::Floor(($workArea.Height - $height) / 2)
    }
}

function Open-Mapper($edge) {
    $shell = New-Object -ComObject WScript.Shell
    if ($shell.AppActivate('Left-Field Mapper')) { return }

    Add-Type -AssemblyName System.Windows.Forms
    $screen = [System.Windows.Forms.Screen]::FromPoint([System.Windows.Forms.Cursor]::Position)
    $bounds = Get-WindowBounds $screen.WorkingArea
    $mapperUri = ([Uri]::new($mapperPath)).AbsoluteUri
    # A fresh profile avoids reusing app-mode window placement from the first release.
    $profile = Join-Path $appHome 'EdgeWindowProfile'
    $edgeArguments = @(
        ('--user-data-dir="' + $profile + '"')
        '--new-window'
        ('--window-size=' + $bounds.Width + ',' + $bounds.Height)
        ('--window-position=' + $bounds.X + ',' + $bounds.Y)
        '--disable-gpu'
        '--no-first-run'
        '--no-default-browser-check'
        ('"' + $mapperUri + '"')
    )
    Start-Process -FilePath $edge -ArgumentList $edgeArguments
}

function Stop-LeftFieldWatcher {
    if (!(Test-Path -LiteralPath $settingsPath -PathType Leaf)) { return }

    # The previous release also exits when device.txt disappears.
    $previous = Get-Content -LiteralPath $settingsPath -Raw
    Remove-Item -LiteralPath $settingsPath
    $watcher = [System.Threading.Mutex]::new($false, 'Local\LeftFieldMapperWatcher')
    $stopped = $false
    try {
        try { $stopped = $watcher.WaitOne(8000) }
        catch [System.Threading.AbandonedMutexException] { $stopped = $true }
        if (!$stopped) { throw 'The previous watcher is still exiting. Please rerun setup.' }
    } finally {
        if ($stopped) {
            $watcher.ReleaseMutex()
        } else {
            Set-Content -LiteralPath $settingsPath -Value $previous -NoNewline -Encoding UTF8
        }
        $watcher.Dispose()
    }
}

function Watch-LeftField {
    $watcher = [System.Threading.Mutex]::new($false, 'Local\LeftFieldMapperWatcher')
    $ownsWatcher = $false
    try {
        try { $ownsWatcher = $watcher.WaitOne(0) }
        catch [System.Threading.AbandonedMutexException] { $ownsWatcher = $true }
        if (!$ownsWatcher) { return }

        $edge = Find-Edge
        $lastInstanceId = ''
        while (Test-Path -LiteralPath $settingsPath -PathType Leaf) {
            $instanceId = Get-Content -LiteralPath $settingsPath -TotalCount 1 -ErrorAction SilentlyContinue
            $device = $null
            if ($instanceId) {
                $device = Get-PnpDevice -PresentOnly -InstanceId $instanceId -ErrorAction SilentlyContinue
            }
            if ($device -and $instanceId -ne $lastInstanceId) {
                Open-Mapper $edge
            }
            $lastInstanceId = if ($device) { $instanceId } else { '' }
            Start-Sleep -Milliseconds 1500
        }
    } finally {
        if ($ownsWatcher) { $watcher.ReleaseMutex() }
        $watcher.Dispose()
    }
}

switch ($Mode) {
    'Install' {
        $null = Find-Edge
        $sourceMapper = Join-Path $PSScriptRoot 'Left-Field-Mapper.html'
        if (!(Test-Path -LiteralPath $sourceMapper -PathType Leaf)) {
            throw 'Extract the whole zip before running Install Auto-Open.'
        }
        $device = Find-LeftFieldPort
        $installedScript = Join-Path $appHome 'Left-Field.ps1'
        $null = New-Item -ItemType Directory -Path $appHome -Force
        Stop-LeftFieldWatcher
        Copy-Item -LiteralPath $PSCommandPath -Destination $installedScript -Force
        Copy-Item -LiteralPath $sourceMapper -Destination $mapperPath -Force
        Set-Content -LiteralPath $settingsPath -Value $device.InstanceId -Encoding UTF8
        $watchArgs = '-NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File "' + $installedScript + '" -Mode Watch'
        $shell = New-Object -ComObject WScript.Shell
        $shortcut = $shell.CreateShortcut($shortcutPath)
        $shortcut.TargetPath = $powerShell
        $shortcut.Arguments = $watchArgs
        $shortcut.WorkingDirectory = $appHome
        $shortcut.Description = 'Open the Left-Field mapper when the controller is plugged in'
        $shortcut.Save()
        Start-Process -FilePath $powerShell -ArgumentList $watchArgs -WindowStyle Hidden
        Write-Host 'Auto-open is installed for this Windows account. You can close this setup window.'
    }
    'Watch' { Watch-LeftField }
    'Disable' {
        Remove-Item -LiteralPath $shortcutPath -ErrorAction SilentlyContinue
        Stop-LeftFieldWatcher
        Write-Host 'Left-Field auto-open is disabled.'
    }
}
