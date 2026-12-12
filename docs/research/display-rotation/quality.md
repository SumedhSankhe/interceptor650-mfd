# Display rotation: image quality against a supersampled reference

Host measurement, 2026-12-12. Inputs: nine rendered gen3 and maintenance screens (the logical frames of `tools/render/render.sh`, synthetic values). Each is rotated 60 degrees by the three loops of `firmware/include/mfd/display_rotation.hpp` (`tools/render/rotate_frames.cpp`: nearest, the plain bilinear loop `ref`, and the board's loop `fast`) and compared, on the panel's physical frame inside the round panel (3 px in from the rim), with a reference that averages 16 sub-pixel samples per output pixel (4 x 4 supersampling; the source pixels are treated as squares). Command: `python3 tools/render/rotation_quality.py FRAMES ROTATED 60` (`tools/render/rotation_quality.py`).

`ref` and `fast` are bit-identical (and the host test requires it), so the new loop is exactly as good as the old one; nearest is the filter the board uses only while the startup animation and its ribbon move.

```
frame                              filter    PSNR dB    SSIM
alert-speed                        nearest     31.02  0.9853
alert-speed                        ref         42.76  0.9974
alert-speed                        fast        42.76  0.9974
call-speed-lamp-on                 nearest     33.99  0.9954
call-speed-lamp-on                 ref         47.24  0.9997
call-speed-lamp-on                 fast        47.24  0.9997
day-alert-2                        nearest     32.00  0.9866
day-alert-2                        ref         44.31  0.9961
day-alert-2                        fast        44.31  0.9961
hybrid-light-on                    nearest     31.95  0.9856
hybrid-light-on                    ref         43.74  0.9970
hybrid-light-on                    fast        43.74  0.9970
maintenance-qr                     nearest     24.26  0.9696
maintenance-qr                     ref         39.79  0.9977
maintenance-qr                     fast        39.79  0.9977
navigation-light-on                nearest     33.53  0.9897
navigation-light-on                ref         45.14  0.9973
navigation-light-on                fast        45.14  0.9973
pattern                            nearest     27.98  0.9814
pattern                            ref         42.49  0.9991
pattern                            fast        42.49  0.9991
speed-light-on                     nearest     30.04  0.9821
speed-light-on                     ref         42.35  0.9973
speed-light-on                     fast        42.35  0.9973
telemetry-health-light-on          nearest     31.62  0.9897
telemetry-health-light-on          ref         44.23  0.9993
telemetry-health-light-on          fast        44.23  0.9993
```
