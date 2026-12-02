param(
    [Parameter(Mandatory)][ValidateSet('add','remove')][string]$Action,
    [Parameter(Mandatory)][ValidatePattern('^MFD-Bench-[0-9a-f]{16}$')][string]$Name,
    [string]$Address, [string]$Program, [int]$OwnerPid,
    [ValidateRange(1,65535)][int[]]$TcpPorts = @(47231,47232),
    [ValidateRange(0,65535)][int[]]$UdpPorts = @(47231),
    [ValidateRange(1,240)][int]$MaxMinutes = 30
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
if ([IO.Path]::GetFileName($Program) -notmatch '^python(3(\.\d+)?)?\.exe$' -or !(Test-Path -LiteralPath $Program -PathType Leaf)) {throw 'Expected Python host'}
$UdpPorts = @($UdpPorts | Where-Object { $_ -gt 0 })  # -UdpPorts 0 means no UDP rule
try {
    foreach ($proto in 'TCP','UDP') {
        $ports = if ($proto -eq 'TCP') {$TcpPorts} else {$UdpPorts}
        if ($ports.Count -eq 0) { continue }
        New-NetFirewallRule -Name "$Name-$proto" -DisplayName "$Name-$proto" -Direction Inbound -Action Allow -Protocol $proto -LocalPort $ports -InterfaceAlias $adapter.Name -LocalAddress $Address -RemoteAddress LocalSubnet -Program $Program -EdgeTraversalPolicy Block | Out-Null
    }
} catch {
    foreach ($suffix in 'TCP','UDP') {Get-NetFirewallRule -Name "$Name-$suffix" -ErrorAction SilentlyContinue | Remove-NetFirewallRule}
    throw
}

try {
    $owner = Get-Process -Id $OwnerPid -ErrorAction Stop
    $null = $owner.WaitForExit($MaxMinutes * 60000)
} finally {
    foreach ($suffix in 'TCP','UDP') {
        Get-NetFirewallRule -Name "$Name-$suffix" -ErrorAction SilentlyContinue | Remove-NetFirewallRule
    }
}
