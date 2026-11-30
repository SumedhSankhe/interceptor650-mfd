# Independent Wi-Fi qualification

This diagnostic runs the existing deterministic dashboard on a USB-powered Waveshare ESP32-S3-Touch-AMOLED-1.43. The portable runtime and the ordinary interactive firmware use their existing configuration. The bench starts with its radio off. No production network or visual design was selected.

## Reproduce the bench

Use the vendor commit, container digest and LVGL lock in the embedded GitHub Actions workflow. From the repository's firmware/waveshare directory inside that container, build a distinct configuration:

~~~sh
idf.py -B build-wifi -DMFD_ENDURANCE=ON -DMFD_WIFI_BENCH=ON -DSDKCONFIG=/tmp/mfd-wifi-config '-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.wifi.defaults' build
~~~

Use the existing board recovery instructions to verify the ordinary interactive application before starting. With the matching partition table already installed, flash only the diagnostic application at 0x10000. Keep the factory backup private. Use Python with pyserial and esptool on Windows and keep serial logs outside the checkout. The following commands take a serial port and a new private output filename:

~~~text
python tools/wifi/station.py PORT PRIVATE/station.jsonl --firewall
python tools/wifi/access_point.py PORT PRIVATE/ap.jsonl --firewall
python tools/wifi/summarize.py PRIVATE/station.jsonl
python -m unittest discover -s tools/wifi
~~~

Station mode uses a session-only Windows 2.4 GHz WPA2 hotspot with a randomly generated name and password. USB provisioning is volatile. A filtered scan must find that exact network using WPA2-Personal before association. The board connects to the matching BSSID and contacts only the local DHCP gateway. AP mode uses a separate temporary WPA2-PSK/CCMP network, one client, and a manual Windows profile removed after testing. The board contacts the DHCP client. The diagnostic uses no external application services. Windows mobile hotspot requires an eligible upstream Windows connection profile to start on this bench.

The optional firewall helper requests UAC for two temporary inbound rules limited to the test interface, its IPv4 address, the Python interpreter, local subnet and test ports. They expire when the controller exits or after 30 minutes. The underlying Windows firewall stays enabled. Stop the host and remove any residual test profile or rules after an interrupted run. Reflash and verify the ordinary application before returning the board to use.

TCP uses a length-prefixed binary frame. HTTP uses a local POST request with a bounded body. UDP uses a single datagram for each direction. Each frame begins with a monotonically increasing big-endian sequence number, followed by a deterministic byte pattern. The 96-byte navigation fixture encodes a rotating synthetic maneuver and a big-endian distance in metres. Windows checks the request and transforms every byte before sending its response. The board compares every response byte. Reported round trips include socket setup and the application exchange. Throughput is verified application payload bytes per elapsed batch second in each direction, including the diagnostic's pacing and setup overhead.

## Board memory configuration

Two diagnostic builds reset at the second internal DMA draw-buffer allocation before initializing Wi-Fi. Moving eligible BSS into PSRAM and disabling Wi-Fi/PHY IRAM optimizations alone still produced the same assertion. Only the diagnostic reduces both draw buffers from 116 to 58 rows (108,112 B to 54,056 B per buffer). Full-panel resolution, dashboard cadence, fixture, faces, modes, and LVGL renderer stay the same. Compare radio-on and radio-off phases of this image to isolate radio effects. Differences from PR #21 include the buffer and linker changes.

See [the physical dashboard baseline](verification-physical-mfd.md). No physical BLE measurement series was found in the checked main or issue #3. A numerical BLE comparison requires the independent run or its repository reference.
## Station qualification

| Test | Result | Evidence |
| --- | --- | --- |
| Authenticated discovery and DHCP | PASS | The ESP discovered the explicitly provisioned WPA2-Personal hotspot. Directed scans took about 2.50 s. Wrong credentials produced a failed association. |
| Ten controlled disconnect/reconnect cycles | PASS | Association ranged from 26.3 to 78.2 ms (median 35.9 ms). DHCP ranged from 1.009 to 1.514 s (median 1.013 s). RSSI was −30 to −27 dBm on this bench. |
| Hotspot shutdown and return | PASS | The board cleared link and IP status. After a new directed scan, association took 36.7 ms and DHCP 1.028 s. The next 128-byte request and verified response completed. This is host-commanded recovery. |
| DHCP unavailable | PASS | With the DHCP client stopped, the board associated but produced no address within the 12 s join deadline. After Wi-Fi deinitialization and reinitialization, association took 76.9 ms and DHCP 1.008 s. |
| TCP interruption, absent endpoint and UDP loss | PASS | A deliberately closed TCP connection, stopped endpoint and two dropped UDP replies produced zero successful exchanges in the respective batches. The dashboard continued. A restored endpoint subsequently returned the expected bytes. |
| First inbound TCP attempt with the standard host firewall | FAIL | The board obtained an address but the request timed out at 1.002 s. The scoped Windows rules enabled the subsequent verified transfers. |
| First connection after the repeated-scan phase | FAIL | The AP was discovered but the first association returned reason 2. Subsequent qualification used a maximum of three joins, each retry preceded by a new directed scan. |
| Initial endurance attempt | FAIL | A USB command timed out after 582.995 s of dashboard samples in the traffic phase. The dashboard continued after the controller stopped. This attempt does not count toward the ten-minute requirement. |

On a freshly booted diagnostic, Wi-Fi initialization took 3.035 ms. Internal free memory changed from 159,863 to 112,847 B (−47,016 B). Free PSRAM changed from 6,779,312 to 6,715,936 B (−63,376 B). The largest internal block went from 73,728 to 40,960 B after initialization and 37,888 B after starting station mode. The first dashboard refresh completed at application uptime 0.743 s, 1.386 s on the boot log, and took 54 ms.

In the failure-recovery run, the final stop released 57,348 B internally and 65,732 B externally relative to the preceding connected sample. Across the longer initial endurance attempt, total free internal memory nearly returned to its pre-init level on shutdown (158,659 versus 159,863 B), but the largest internal block remained 37,888 B versus 73,728 B initially. The allocator layout and dashboard scene both affect those readings. Total free heap alone overstates contiguous headroom.
