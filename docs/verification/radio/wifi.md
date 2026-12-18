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

See [the physical dashboard baseline](../display/physical-mfd.md). No physical BLE measurement series was found in the checked main or issue #3. A numerical BLE comparison requires the independent run or its repository reference.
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

## Dashboard and memory

| Metric | PR #21 | Connected Wi-Fi | Difference |
|---|---|---|---|
| Minimum sampled free internal (B) | 73,939 | 99,059 | +25,120 (+34.0%) |
| Maximum sampled free internal (B) | 88,635 | 113,427 | +24,792 (+28.0%) |
| Internal lifetime low-water mark (B) | 48,384 | 56,564 | +8,180 (+16.9%) |
| Smallest observed largest internal block (B) | 31,744 | 31,744 | +0 (+0.0%) |
| Minimum sampled free PSRAM (B) | 7,377,532 | 6,701,948 | -675,584 (-9.2%) |
| Smallest observed largest PSRAM block (B) | 7,208,960 | 6,684,672 | -524,288 (-7.3%) |
| Cool median (ms) | 50 | 54.0 | +4 (+8.0%) |
| Warm median (ms) | 50 | 54.0 | +4 (+8.0%) |
| Instrument median (ms) | 76 | 88.0 | +12 (+15.8%) |
| Application size (B), diagnostic vs interactive | 1,111,968 | 1,661,408 | +549,440 (+49.4%) |

Two DMA buffers are each 54,056 bytes smaller than the PR #21 buffers. Higher free internal heap therefore cannot be attributed to the radio. The diagnostic uses 52.8% of the 3 MiB application partition.

Full-panel refresh durations below are median / p95 / maximum in milliseconds. Each phase uses the same 58-row diagnostic buffers.

| Run / state | Cool | Warm | Instrument |
|---|---|---|---|
| preflight / disabled | 51 / 60 / 60 | 55 / 56 / 56 | 90 / 90 / 90 |
| preflight / initialized | 54 / 60 / 60 | 46 / 60 / 60 | 82 / 92 / 94 |
| preflight / scanning | 54 / 56 / 56 | 54 / 60 / 60 | 88 / 94 / 94 |
| faults / idle | 48 / 60 / 60 | 55 / 60 / 60 | 90 / 92 / 92 |
| connected / endurance | 54 / 60 / 64 | 54 / 60 / 64 | 88 / 94 / 96 |
| connected / stress | 58 / 72 / 80 | 58 / 62 / 70 | 96 / 116 / 118 |

## Transport

For each protocol, delivery counts are successful exchanges / attempted exchanges. RTT includes the application exchange and socket setup. Payload throughput is the sum of verified bytes in one direction divided by measured batch time. Both directions carried that volume. The diagnostic does not measure isolated one-way or raw PHY throughput.

| Run / phase | Protocol | Payload (B) | Delivery | Median / p95 / max RTT (ms) | KiB/s each way |
|---|---|---|---|---|---|
| ap / softap | HTTP | 256 | 24/24 | 55.2 / 66.3 / 67.9 | 3.7 |
| ap / softap | TCP | 1024 | 24/24 | 56.7 / 71.2 / 80.7 | 14.5 |
| ap / softap | TCP | 8192 | 24/24 | 18.1 / 26.1 / 29.3 | 261.5 |
| ap / softap | UDP | 96 | 24/24 | 2.5 / 11.8 / 13.1 | 6.5 |
| ap / softap | UDP | 1200 | 24/24 | 2.5 / 9.0 / 9.8 | 83.7 |
| connected / endurance | HTTP | 256 | 164/164 | 61.5 / 345.2 / 423.9 | 2.0 |
| connected / endurance | TCP | 64 | 164/164 | 57.3 / 336.9 / 395.2 | 0.5 |
| connected / endurance | TCP | 4096 | 163/163 | 13.5 / 93.6 / 331.7 | 124.8 |
| connected / endurance | UDP | 96 | 164/164 | 3.5 / 9.2 / 44.7 | 18.0 |
| connected / stress | HTTP | 16384 | 204/204 | 36.9 / 67.1 / 111.3 | 299.5 |
| connected / stress | TCP | 1024 | 204/204 | 53.6 / 299.5 / 376.6 | 8.9 |
| connected / stress | TCP | 8192 | 204/204 | 21.3 / 33.3 / 61.4 | 230.8 |
| connected / stress | TCP | 32768 | 204/204 | 71.6 / 173.9 / 440.7 | 299.0 |
| connected / stress | UDP | 256 | 204/204 | 3.3 / 8.6 / 61.1 | 17.3 |
| connected / stress | UDP | 1200 | 204/204 | 3.9 / 9.7 / 51.7 | 76.4 |

## Endurance continuity

656 consecutive full-panel refreshes over 655.004 s. PR #21 recorded 620 over 619.008 s. The LVGL label verifier checks stale, unsupported, disconnected and expired data on each applicable face and mode. The connected capture includes both unit systems.

Equivalent dashboard positions are 396 ticks apart. Network buffers can change independently of the mock scene.

| Resource | Paired samples | Minimum / median / maximum second-minus-first difference (B) |
|---|---|---|
| free | 260 | -44 / +46 / +260 |
| largest | 260 | +0 / +0 / +6,144 |
| psram | 260 | -640 / +436 / +10,548 |
| pslargest | 260 | +0 / +0 / +0 |

The 655 periodic exchanges and 1,224 stress exchanges all returned the expected bytes. No duplicate/out-of-order sequence, unexpected reset, watchdog, or reported allocation failure occurred in the completed run. The endurance PSRAM low-water mark was 6,698,804 B. At equivalent fixture points, the largest internal block never decreased and the largest external block was constant. This gives no indication of progressive fragmentation during this run. The reduced contiguous internal headroom after radio shutdown still matters for future integration.

## Secured ESP access point

| Test | Result | Evidence |
| --- | --- | --- |
| Secured AP, Windows association and DHCP | PASS | The board started a WPA2-Personal/CCMP AP on 2.4 GHz. On the final run, Windows connect request to board-observed link plus address took 438 ms, excluding discovery. |
| Local bidirectional transport | PASS | Both association cycles exercised TCP, HTTP and UDP. All 120 exchanges passed byte checks, including the synthetic maneuver-and-distance frame. See the AP rows in the transport table. |
| Disconnect, reconnect and stop | PASS | The board cleared link and address after client departure. Windows rejoined and obtained an address in 172 ms. Both peers completed their shutdown and the temporary client profile was removed. |
| Windows discovery preflights | FAIL | Windows initially reported the new SSID unavailable. Directed discovery enabled a first successful connection and 60 exchanges. An immediate second scan during the Windows disconnect transition failed. The final run used directed discovery on first join, then waited three seconds and rejoined the same known AP. |

## Navigation implications and limits

Small synthetic maneuver messages completed reliably on this Windows bench. The 96-byte station UDP workload had a 9.2 ms p95 round trip, while the 256-byte HTTP workload reached 345.2 ms p95. Connection setup is included. For a possible graphical payload, 32 KiB TCP transactions achieved 299.0 KiB/s of verified bytes in each direction under paced stress. These data support further testing of small guidance updates and occasional graphics. Map decoding, rendering, storage, phone APIs, iPhone background operation and sustained imagery were **UNTESTED**. Touch latency was **UNTESTED**. WPA3, concurrent radios, BLE-assisted provisioning and on-bike RF performance were **UNTESTED**. A numerical BLE comparison is **BLOCKED** pending a physical BLE dataset. No phone, production transport or persistent network behavior was implemented.

## Evidence and restoration

The [numerical captures](../../evidence/wifi) contain allowlisted categorical and numeric fields. The connected run and the final AP run are identified by the public run labels `connected` and `ap`. Earlier attempts retain separate run labels. To reproduce the CSVs, run `tools/wifi/export.py OUTPUT_DIRECTORY public_label=PRIVATE/capture.jsonl` with one argument per run. Use `summarize.py` on the private capture to also validate actual LVGL labels, full-screen pixel counts and device-clock continuity. The dashboard sampled internal and external byte-addressable heap; totals and largest blocks are different quantities.

**Restoration and cleanup — PASS.** Application-only flash verification matched the ordinary 1,111,968 B dashboard binary (SHA-256 `128440f6b193b5cc490a3335eacb31fbbe313b33c944b494a133f8dc199e7676`). The restored USB capture showed steps 0 through 17, wrap to 0 and continuation to 5. The boot log reported first dashboard at 1.257 s. Windows reported hotspot Off, zero temporary bench WLAN profiles and firewall rules, and zero listeners on the two diagnostic ports. Credentials were session-generated and did not enter firmware NVS or Git. The factory backup and security fuses were untouched.

**Automated validation — PASS.** Ten local protocol, timeout and retry tests passed. GitHub Actions built the interactive, endurance and Wi-Fi diagnostic configurations with the pinned dependencies and passed the host suite. Physical qualification used the 1,661,408 B diagnostic binary with SHA-256 `1424cda478a89f0310019545637ca71092914f0f8479b6e2eae33ad3bf00dfbc`.
