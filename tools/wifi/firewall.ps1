param(
    [Parameter(Mandatory)][ValidateSet('add','remove')][string]$Action,
    [Parameter(Mandatory)][ValidatePattern('^MFD-Bench-[0-9a-f]{16}$')][string]$Name,
    [string]$Address, [string]$Program, [int]$OwnerPid
)
$ErrorActionPreference = 'Stop'
if ($Action -eq 'remove') {
    foreach ($suffix in 'TCP','UDP') {
        Get-NetFirewallRule -Name "$Name-$suffix" -ErrorAction SilentlyContinue | Remove-NetFirewallRule
    }
    exit 0
}
$ip = Get-NetIPAddress -IPAddress $Address -AddressFamily IPv4
$adapter = Get-NetAdapter -IncludeHidden -InterfaceIndex $ip.InterfaceIndex
if ($adapter.InterfaceDescription -notlike '*Wi-Fi Direct Virtual Adapter*' -and $adapter.InterfaceType -ne 71) {throw 'Expected a wireless interface'}
if ([IO.Path]::GetFileName($Program) -ne 'python.exe' -or !(Test-Path -LiteralPath $Program -PathType Leaf)) {throw 'Expected Python host'}
try {
    foreach ($proto in 'TCP','UDP') {
        $ports = if ($proto -eq 'TCP') {47231,47232} else {47231}
        New-NetFirewallRule -Name "$Name-$proto" -DisplayName "$Name-$proto" -Direction Inbound -Action Allow -Protocol $proto -LocalPort $ports -InterfaceAlias $adapter.Name -LocalAddress $Address -RemoteAddress LocalSubnet -Program $Program -EdgeTraversalPolicy Block | Out-Null
    }
} catch {
    foreach ($suffix in 'TCP','UDP') {Get-NetFirewallRule -Name "$Name-$suffix" -ErrorAction SilentlyContinue | Remove-NetFirewallRule}
    throw
}

try {
    $owner = Get-Process -Id $OwnerPid -ErrorAction Stop
    $null = $owner.WaitForExit(1800000)
} finally {
    foreach ($suffix in 'TCP','UDP') {
        Get-NetFirewallRule -Name "$Name-$suffix" -ErrorAction SilentlyContinue | Remove-NetFirewallRule
    }
}