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

TCP uses a length-prefixed binary frame. HTTP uses a local POST request with a bounded body. UDP uses a single datagram for each direction. Each frame begins with a monotonically increasing big-endian sequence number, followed by a deterministic byte pattern. Windows checks the request and transforms every byte before sending its response. The board compares every response byte. Reported round trips include socket setup and the application exchange. Throughput is verified application payload bytes per elapsed batch second in each direction, including the diagnostic's pacing and setup overhead.

## Board memory configuration

Two diagnostic builds reset at the second internal DMA draw-buffer allocation before initializing Wi-Fi. Moving eligible BSS into PSRAM and disabling Wi-Fi/PHY IRAM optimizations alone still produced the same assertion. Only the diagnostic reduces both draw buffers from 116 to 58 rows. Full-panel resolution, dashboard cadence, fixture, faces, modes, and LVGL renderer stay the same. Compare radio-on and radio-off phases of this image to isolate radio effects. Differences from PR #21 include the buffer and linker changes.

See [the physical dashboard baseline](verification-physical-mfd.md). No physical BLE measurement series was found in the checked main or issue #3. A numerical BLE comparison requires the independent run or its repository reference.
