param([ValidateSet('start','stop')][string]$Action)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$network = [Windows.Networking.Connectivity.NetworkInformation,Windows.Networking.Connectivity,ContentType=WindowsRuntime]
$type = [Windows.Networking.NetworkOperators.NetworkOperatorTetheringManager,Windows.Networking.NetworkOperators,ContentType=WindowsRuntime]
$manager = $type::CreateFromConnectionProfile($network::GetInternetConnectionProfile())
$resultType = [Windows.Networking.NetworkOperators.NetworkOperatorTetheringOperationResult,Windows.Networking.NetworkOperators,ContentType=WindowsRuntime]
$asTask = [System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.IsGenericMethod -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' } | Select-Object -First 1
if ($Action -eq 'start') {
    if ($manager.TetheringOperationalState -ne 'Off') { throw 'Hotspot already active' }
    $inputConfig = [Console]::ReadLine() | ConvertFrom-Json
    $config = [Activator]::CreateInstance([Windows.Networking.NetworkOperators.NetworkOperatorTetheringSessionAccessPointConfiguration,Windows.Networking.NetworkOperators,ContentType=WindowsRuntime])
    $config.Ssid = $inputConfig.ssid
    $config.Passphrase = $inputConfig.password
    $config.Band = 'TwoPointFourGigahertz'
    $config.AuthenticationKind = 'Wpa2'
    $op = $manager.StartTetheringAsync($config)
} else {
    $op = $manager.StopTetheringAsync()
}
$task = $asTask.MakeGenericMethod($resultType).Invoke($null, @($op))
if (!$task.Wait(30000)) { throw 'Hotspot operation timed out' }
if ($task.Result.Status -ne 'Success') { throw ("Hotspot operation: " + $task.Result.Status) }

