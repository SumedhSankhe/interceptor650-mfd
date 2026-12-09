/*
 * Ride log viewer. Parses LOGnnnnn.TXT and LOGnnnnn.IMU card logs in the browser and plots them with uPlot.
 * No network requests, no storage. Format sources: firmware/include/mfd/imu_log.hpp (IMU) and
 * tools/imu/decode_imu_log.py (reference decoder). Times are seconds since boot on one clock for both files.
 */
(function () {
    'use strict';

    const IMU_SYNC = 0xA5;
    const IMU_BLOCK_HEADER = 17;
    const IMU_SAMPLE_BYTES = 12;
    const IMU_CRC_BYTES = 2;
    const IMU_TERMINATOR = 'data=blocks\n';
    const IMU_FORMAT = '1';
    const IMU_REQUIRED_KEYS = ['acc_lsb_per_g', 'gyr_lsb_per_dps', 'temperature_lsb_per_c', 'odr_hz', 'block_samples', 'sample_bytes'];

    const STITCH_GAP_MIN = 0.001;      // 60 ms break between stitched rides, in minutes
    const DECIMATE_FACTOR = 4;         // IMU series above 4 points per pixel are reduced to min/max per pixel
    const PLOT_HEIGHT = 220;
    const SYNC_KEY = 'ride-log';
    const DASHES = [[], [6, 3], [2, 2], [8, 2, 2, 2]];
    const SUMMARY_COLUMNS = ['Ride', 'Duration (min)', 'Max rpm', 'OBD metrics', 'IMU samples', 'IMU rate (Hz)',
        'CRC failures', 'Samples lost', 'Boot ID match', 'Unparsed TXT lines', 'Notes'];
    const HEALTH_KEYS = ['chip_temp_c', 'int_free', 'int_min', 'psram_free', 'sd_wslow_ms', 'sd_werr',
        'obd_disc', 'phone_disc', 'obd_rssi', 'phone_rssi'];
    // The leading number of a value token, with an optional exponent (the firmware prints %.10g, so 1e-05 is possible).
    const NUMBER_TOKEN = /^-?\d+(?:\.\d+)?(?:e[-+]?\d+)?/i;
    const AXES_NOTE = 'Sensor axes, not calibrated to the bike.';

    // Unit transforms. Each takes a logged value and the imperial flag, and returns the display value.
    const kmhToUnit = (v, imp) => (imp ? v * 0.621371 : v);
    const cToUnit = (v, imp) => (imp ? v * 9 / 5 + 32 : v);
    const sameUnit = (v) => v;
    const bytesToKb = (v) => v / 1024;
    const bytesToMb = (v) => v / 1048576;

    const state = {
        files: [],        // {file, key, ext, stem, promise}
        skipped: [],      // messages for files that were not .TXT or .IMU
        messages: [],     // messages from the last parse
        rides: [],
        mode: 'stitch',   // 'stitch' or 'overlay'
        units: 'imperial', // 'imperial' or 'metric'
        visible: {},      // panel id -> bool
        version: 0,
        view: null        // {plotted, panels, imp} from the last render
    };
    let charts = [];

    // ---------- Helpers ----------

    // Table-driven CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, no final xor.
    const CRC_TABLE = new Uint16Array(256);
    for (let i = 0; i < 256; i++) {
        let c = i << 8;
        for (let b = 0; b < 8; b++) {
            c = (c & 0x8000) ? ((c << 1) ^ 0x1021) & 0xFFFF : (c << 1) & 0xFFFF;
        }
        CRC_TABLE[i] = c;
    }

    function crc16(bytes, start, end) {
        let crc = 0xFFFF;
        for (let i = start; i < end; i++) {
            crc = ((crc << 8) & 0xFFFF) ^ CRC_TABLE[((crc >> 8) ^ bytes[i]) & 0xFF];
        }
        return crc;
    }

    function numberOrNull(text) {
        if (text === undefined || text === '' || text === '-') return null;
        const n = Number(text);
        return isFinite(n) ? n : null;
    }

    function parseKeyValues(text) {
        const out = {};
        text.split(' ').forEach((token) => {
            const eq = token.indexOf('=');
            if (eq > 0) out[token.slice(0, eq)] = token.slice(eq + 1);
        });
        return out;
    }

    function median(values) {
        if (!values.length) return null;
        const sorted = values.slice().sort((a, b) => a - b);
        return sorted[Math.floor(sorted.length / 2)];
    }

    function cssVar(name, fallback) {
        const value = getComputedStyle(document.documentElement).getPropertyValue(name).trim();
        return value || fallback;
    }

    function pad2(n) {
        return n < 10 ? '0' + n : String(n);
    }

    function formatDate(ms) {
        const d = new Date(ms);
        return d.getFullYear() + '-' + pad2(d.getMonth() + 1) + '-' + pad2(d.getDate());
    }

    // Small DOM builder. Text goes in through textContent, never through innerHTML.
    function h(tag, props, children) {
        const node = document.createElement(tag);
        Object.keys(props || {}).forEach((key) => {
            const value = props[key];
            if (key === 'text') node.textContent = value;
            else if (key === 'checked') node.checked = value;
            else if (key === 'value') node.value = value;
            else node.setAttribute(key, value);
        });
        (children || []).forEach((child) => {
            if (child) node.appendChild(typeof child === 'string' ? document.createTextNode(child) : child);
        });
        return node;
    }

    function pick(imp, metric, imperial) {
        return imp ? imperial : metric;
    }

    function push(series, t, v) {
        series.t.push(t);
        series.v.push(v);
    }

    // ---------- TXT (board log) ----------

    const TXT_LINE = /^\+(\d+\.\d+) (.*)$/;
    const TXT_TAGGED = /^[A-Z] \(\d+\) (\w+): (.*)$/;

    // "OBD param" line: the value is the token whose key equals name=, e.g. engine_rpm=3816.75rpm.
    // Only q=valid readings count. Non-numeric values are skipped.
    function addParam(out, t, msg) {
        const kv = parseKeyValues(msg);
        if (kv.q !== 'valid' || !kv.name) return;
        const m = NUMBER_TOKEN.exec(kv[kv.name] || '');
        if (!m) return;
        const v = Number(m[0]);
        if (!isFinite(v)) return;
        const series = out.param[kv.name] || (out.param[kv.name] = { t: [], v: [] });
        push(series, t, v);
    }

    // "OBD ev" line: only the adapter battery voltage is kept. RPM, speed, oil and intake come from "OBD param".
    function addObdEv(out, t, msg) {
        const kv = parseKeyValues(msg);
        if (kv.m !== 'voltage' || kv.src !== 'adapter' || kv.q !== 'valid') return;
        const v = numberOrNull(kv.v);
        if (v !== null) push(out.volt, t, v);
    }

    function addHealth(out, t, msg) {
        const kv = parseKeyValues(msg);
        if (out.bootId === null && kv.boot_id) out.bootId = kv.boot_id;
        HEALTH_KEYS.forEach((key) => {
            if (!(key in kv)) return;
            const series = out.health[key] || (out.health[key] = { t: [], v: [] });
            push(series, t, numberOrNull(kv[key]));   // a dash is a null gap, never zero
        });
    }

    function parseTxt(text) {
        const out = {
            bootId: null, hhmm: null, param: {}, volt: { t: [], v: [] }, health: {},
            tMin: null, tMax: null, maxRpm: null, unparsed: 0
        };
        text.split(/\r?\n/).forEach((line) => {
            if (!line.trim()) return;
            const m = TXT_LINE.exec(line);
            if (!m) {
                out.unparsed++;
                return;
            }
            const t = Number(m[1]);
            if (out.tMin === null || t < out.tMin) out.tMin = t;
            if (out.tMax === null || t > out.tMax) out.tMax = t;
            const rest = m[2];
            const tagged = TXT_TAGGED.exec(rest);
            if (tagged && tagged[1] === 'obd' && tagged[2].indexOf('OBD param ') === 0) {
                addParam(out, t, tagged[2]);
            } else if (tagged && tagged[1] === 'obd' && tagged[2].indexOf('OBD ev ') === 0) {
                addObdEv(out, t, tagged[2]);
            } else if (tagged && tagged[1] === 'health' && tagged[2].indexOf('health ') === 0) {
                addHealth(out, t, tagged[2]);
            } else if (rest.indexOf('POD state ') === 0 && out.hhmm === null) {
                const pod = /what=time detail=(\d{2}:\d{2})/.exec(rest);
                if (pod) out.hhmm = pod[1];
            }
        });
        const rpm = out.param.engine_rpm;
        out.maxRpm = rpm ? statsOf([rpm.v]).max : null;
        return out;
    }

    // ---------- IMU (raw record) ----------

    function parseImuHeader(bytes) {
        const limit = Math.min(bytes.length, 65536);
        let head = '';
        for (let i = 0; i < limit; i++) head += String.fromCharCode(bytes[i]);
        const at = head.indexOf(IMU_TERMINATOR);
        if (at < 0) throw new Error("no 'data=blocks' line: not an IMU record, or the header is damaged");
        const end = at + IMU_TERMINATOR.length;
        const header = {};
        head.slice(0, end).split('\n').forEach((line) => {
            const eq = line.indexOf('=');
            if (eq > 0) header[line.slice(0, eq)] = line.slice(eq + 1);
        });
        if (header.mfd_imu_log !== IMU_FORMAT) {
            throw new Error("unsupported format version '" + header.mfd_imu_log + "'");
        }
        IMU_REQUIRED_KEYS.forEach((key) => {
            if (!(key in header)) throw new Error('header lacks ' + key);
        });
        if (Number(header.sample_bytes) !== IMU_SAMPLE_BYTES) throw new Error('unexpected sample size');
        return { header, end };
    }

    // Returns {block, length} for a whole block with a valid sync and CRC, or null.
    function readBlock(view, bytes, offset) {
        const len = bytes.length;
        if (offset + IMU_BLOCK_HEADER + IMU_CRC_BYTES > len) return null;
        if (bytes[offset] !== IMU_SYNC || bytes[offset + 1] === 0) return null;
        const count = bytes[offset + 1];
        const body = IMU_BLOCK_HEADER + count * IMU_SAMPLE_BYTES;
        if (offset + body + IMU_CRC_BYTES > len) return null;
        if (view.getUint16(offset + body, true) !== crc16(bytes, offset, offset + body)) return null;
        return {
            block: {
                offset,
                count,
                seq: view.getUint16(offset + 2, true),
                hostMs: view.getUint32(offset + 4, true),
                lost: bytes[offset + 16],
                temperature: view.getInt16(offset + 14, true)   // raw; divided by temperature_lsb_per_c below
            },
            length: body + IMU_CRC_BYTES
        };
    }

    function parseImu(buffer) {
        const bytes = new Uint8Array(buffer);
        const view = new DataView(buffer);
        const parsed = parseImuHeader(bytes);
        const header = parsed.header;
        const accScale = Number(header.acc_lsb_per_g);
        const gyrScale = Number(header.gyr_lsb_per_dps);
        if (!(accScale > 0) || !(gyrScale > 0)) throw new Error('bad scale in header');

        const blocks = [];
        let pos = parsed.end;
        let damaged = 0;      // stretches of bytes that are not a valid block (each is at least one damaged block)
        let badBytes = 0;
        let inBad = false;
        while (pos < bytes.length) {
            const found = readBlock(view, bytes, pos);
            if (found) {
                blocks.push(found.block);
                pos += found.length;
                inBad = false;
            } else {
                badBytes++;
                if (!inBad) {
                    damaged++;
                    inBad = true;
                }
                pos++;
            }
        }

        let total = 0;
        let lost = 0;
        blocks.forEach((b) => {
            total += b.count;
            lost += b.lost;
        });

        // Host time between consecutive blocks (32-bit milliseconds, wrap handled).
        const intervals = [];
        for (let i = 0; i + 1 < blocks.length; i++) {
            intervals.push((blocks[i + 1].hostMs - blocks[i].hostMs) >>> 0);
        }
        const fallbackStep = blocks.length ? blocks[0].count * 1000 / Number(header.odr_hz) : 0;
        const lastStep = median(intervals) !== null ? median(intervals) : fallbackStep;

        const t = new Float64Array(total);
        const series = {
            ax: new Float32Array(total), ay: new Float32Array(total), az: new Float32Array(total),
            gx: new Float32Array(total), gy: new Float32Array(total), gz: new Float32Array(total),
            amag: new Float32Array(total)
        };
        let k = 0;
        blocks.forEach((b, bi) => {
            const start = b.hostMs;
            const end = start + (bi + 1 < blocks.length ? intervals[bi] : lastStep);
            for (let j = 0; j < b.count; j++) {
                const at = b.offset + IMU_BLOCK_HEADER + j * IMU_SAMPLE_BYTES;
                const ax = view.getInt16(at, true) / accScale;
                const ay = view.getInt16(at + 2, true) / accScale;
                const az = view.getInt16(at + 4, true) / accScale;
                t[k] = (start + (end - start) * j / b.count) / 1000;
                series.ax[k] = ax;
                series.ay[k] = ay;
                series.az[k] = az;
                series.gx[k] = view.getInt16(at + 6, true) / gyrScale;
                series.gy[k] = view.getInt16(at + 8, true) / gyrScale;
                series.gz[k] = view.getInt16(at + 10, true) / gyrScale;
                series.amag[k] = Math.sqrt(ax * ax + ay * ay + az * az);
                k++;
            }
        });

        // Same formula as decode_imu_log.py: samples before the last block over the host span.
        let rate = null;
        if (blocks.length > 1) {
            const last = blocks[blocks.length - 1];
            const span = (last.hostMs - blocks[0].hostMs) >>> 0;
            if (span > 0) rate = 1000 * (total - last.count) / span;
        }

        // One sensor temperature per block, at the block's host time (decode_imu_log.py block_temp_c).
        const tempScale = Number(header.temperature_lsb_per_c);
        const temp = { t: [], v: [] };
        blocks.forEach((b) => {
            push(temp, b.hostMs / 1000, tempScale > 0 ? b.temperature / tempScale : null);
        });

        return {
            bootId: header.boot_id || null,
            blocks: blocks.length,
            samples: total,
            damaged,
            badBytes,
            lost,
            rate,
            series: Object.assign({ t }, series),
            temp,
            tMin: total ? t[0] : null,
            tMax: total ? t[total - 1] : null
        };
    }

    // ---------- Files and rides ----------

    function parseEntry(entry) {
        if (!entry.promise) {
            entry.promise = entry.file.arrayBuffer().then((buffer) => {
                const data = entry.ext === 'TXT'
                    ? parseTxt(new TextDecoder('utf-8').decode(buffer))
                    : parseImu(buffer);
                return { entry, data };
            }).catch((e) => ({ entry, error: e && e.message ? e.message : String(e) }));
        }
        return entry.promise;
    }

    function makeRide(g) {
        const txt = g.txt;
        const imu = g.imu;
        const warnings = g.warnings.slice();
        const txtBoot = txt ? txt.bootId : null;
        const imuBoot = imu ? imu.bootId : null;
        let bootMatch = 'n-a';
        if (txtBoot && imuBoot) {
            bootMatch = txtBoot === imuBoot ? 'yes' : 'no';
            if (bootMatch === 'no') warnings.push('boot_id differs: TXT ' + txtBoot + ', IMU ' + imuBoot + '.');
        }

        const starts = [];
        const ends = [];
        if (txt && txt.tMin !== null) {
            starts.push(txt.tMin);
            ends.push(txt.tMax);
        }
        if (imu && imu.tMin !== null) {
            starts.push(imu.tMin);
            ends.push(imu.tMax);
        }
        const tMin = starts.length ? Math.min(...starts) : null;
        const tMax = ends.length ? Math.max(...ends) : null;

        const file = g.txtFile || g.imuFile;
        const parts = [g.stem];
        if (txt && txt.hhmm) parts.push(txt.hhmm);
        parts.push(formatDate(file.lastModified));
        const defaultLabel = parts.join(' ');

        return {
            stem: g.stem,
            num: parseInt(g.stem.replace(/\D/g, ''), 10) || 0,
            txt,
            imu,
            warnings,
            bootMatch,
            tMin,
            tMax,
            defaultLabel,
            label: defaultLabel,
            offsetMin: 0
        };
    }

    function buildRides(results) {
        const groups = new Map();
        results.forEach((r) => {
            if (r.error) return;
            const key = r.entry.stem.toUpperCase();
            if (!groups.has(key)) {
                groups.set(key, { stem: r.entry.stem, txt: null, imu: null, txtFile: null, imuFile: null, warnings: [] });
            }
            const g = groups.get(key);
            const name = r.entry.file.name;
            if (r.entry.ext === 'TXT') {
                if (g.txt) g.warnings.push('Extra file ignored: ' + name + '.');
                else {
                    g.txt = r.data;
                    g.txtFile = r.entry.file;
                }
            } else if (g.imu) {
                g.warnings.push('Extra file ignored: ' + name + '.');
            } else {
                g.imu = r.data;
                g.imuFile = r.entry.file;
            }
        });
        const rides = [];
        groups.forEach((g) => {
            if (g.txt || g.imu) rides.push(makeRide(g));
        });
        rides.sort((a, b) => (a.num - b.num) || (a.stem < b.stem ? -1 : a.stem > b.stem ? 1 : 0));
        return rides;
    }

    // Stitch layout: each ride starts after the previous one ends, with a short break between them.
    function layoutRides(rides) {
        let cursor = 0;
        rides.forEach((ride, i) => {
            ride.offsetMin = i === 0 ? 0 : cursor + STITCH_GAP_MIN;
            cursor = ride.offsetMin + (ride.tMax - ride.tMin) / 60;
        });
    }

    // ---------- Statistics ----------

    function seriesOf(obj) {
        return obj ? obj.v : null;
    }

    // Min, max, mean and count over the finite values of several arrays. Nulls are skipped.
    // pick(ride) returns an array-like or null.
    function statsOf(arrays, pickFn) {
        const s = { min: null, max: null, sum: 0, n: 0, mean: null };
        const list = pickFn ? arrays.map(pickFn) : arrays;
        list.forEach((arr) => {
            if (!arr) return;
            for (let i = 0; i < arr.length; i++) {
                const v = arr[i];
                if (v === null || v === undefined || !isFinite(v)) continue;
                if (s.min === null || v < s.min) s.min = v;
                if (s.max === null || v > s.max) s.max = v;
                s.sum += v;
                s.n++;
            }
        });
        s.mean = s.n ? s.sum / s.n : null;
        return s;
    }

    // Peak acceleration magnitude and peak gyro magnitude for one IMU record. Computed once per record.
    function imuPeaks(imu) {
        if (!imu.peaks) {
            const s = imu.series;
            let amag = 0;
            let gmag = 0;
            for (let i = 0; i < imu.samples; i++) {
                if (s.amag[i] > amag) amag = s.amag[i];
                const g = Math.sqrt(s.gx[i] * s.gx[i] + s.gy[i] * s.gy[i] + s.gz[i] * s.gz[i]);
                if (g > gmag) gmag = g;
            }
            imu.peaks = { amag, gmag };
        }
        return imu.peaks;
    }

    // ---------- Plot data ----------

    // Min/max per pixel bucket for a long IMU series. Sparse OBD and health series are never reduced.
    function decimate(t, v, width) {
        const n = t.length;
        const buckets = Math.max(1, Math.floor(width));
        if (n <= DECIMATE_FACTOR * buckets) return { t, v };
        const t0 = t[0];
        const span = t[n - 1] - t0;
        if (!(span > 0)) return { t, v };
        // x points are the first and last sample time of each bucket. They depend only on t, so every axis of
        // one ride (same t) gets the same x points, and the series do not break each other on the shared x array.
        const firstI = new Int32Array(buckets).fill(-1);
        const lastI = new Int32Array(buckets).fill(-1);
        const minI = new Int32Array(buckets).fill(-1);
        const maxI = new Int32Array(buckets).fill(-1);
        for (let i = 0; i < n; i++) {
            const b = Math.min(buckets - 1, Math.floor((t[i] - t0) / span * buckets));
            if (firstI[b] < 0) firstI[b] = i;
            lastI[b] = i;
            if (minI[b] < 0 || v[i] < v[minI[b]]) minI[b] = i;
            if (maxI[b] < 0 || v[i] > v[maxI[b]]) maxI[b] = i;
        }
        const outT = [];
        const outV = [];
        for (let b = 0; b < buckets; b++) {
            if (firstI[b] < 0) continue;
            const minFirst = minI[b] <= maxI[b];
            outT.push(t[firstI[b]]);
            outV.push(v[minFirst ? minI[b] : maxI[b]]);
            if (lastI[b] !== firstI[b]) {
                outT.push(t[lastI[b]]);
                outV.push(v[minFirst ? maxI[b] : minI[b]]);
            }
        }
        return { t: outT, v: outV };
    }

    // Seconds and display values for one channel of one ride, or null when the ride has none.
    // Decimation runs on logged values first; the unit transform is monotonic, so extremes survive it.
    function channelData(ride, ch, width, imp) {
        let t = null;
        let v = null;
        let sparse = true;
        if (ch.src === 'param') {
            const s = ride.txt && ride.txt.param[ch.key];
            if (s) {
                t = s.t;
                v = s.v;
            }
        } else if (ch.src === 'health') {
            const s = ride.txt && ride.txt.health[ch.key];
            if (s) {
                t = s.t;
                v = s.v;
            }
        } else if (ch.src === 'volt') {
            if (ride.txt && ride.txt.volt.t.length) {
                t = ride.txt.volt.t;
                v = ride.txt.volt.v;
            }
        } else if (ch.src === 'imu') {
            if (ride.imu && ride.imu.samples) {
                t = ride.imu.series.t;
                v = ride.imu.series[ch.key];
                sparse = false;
            }
        } else if (ch.src === 'imuTemp') {
            if (ride.imu && ride.imu.temp.t.length) {
                t = ride.imu.temp.t;
                v = ride.imu.temp.v;
                sparse = false;
            }
        }
        if (!t || !t.length) return null;
        const data = sparse ? { t, v } : decimate(t, v, width);
        const xf = ch.xf || sameUnit;
        return {
            t: data.t,
            v: Array.prototype.map.call(data.v, (x) => (x === null ? null : xf(x, imp))),
            sparse
        };
    }

    function hasChannel(ch, has) {
        if (ch.src === 'param') return !!has.param[ch.key];
        if (ch.src === 'health') return !!has.health[ch.key];
        if (ch.src === 'volt') return has.volt;
        if (ch.src === 'imu') return has.imu;
        if (ch.src === 'imuTemp') return has.imuTemp;
        return false;
    }

    // One uPlot series definition per ride (overlay) or per channel (stitch). x is in minutes.
    // spanGaps: IMU has no gaps of its own, so overlay may span the other rides' empty slots. OBD and health
    // keep their gaps (q != valid, or a dash). In stitch mode, every series breaks at ride boundaries.
    function panelDefs(panel, rides, mode, width, imp, colors) {
        const defs = [];
        panel.channels.forEach((ch, ci) => {
            if (mode === 'overlay') {
                rides.forEach((ride, ri) => {
                    const d = channelData(ride, ch, width, imp);
                    if (!d) return;
                    const xs = [];
                    const ys = [];
                    for (let i = 0; i < d.t.length; i++) {
                        xs.push((d.t[i] - ride.tMin) / 60);
                        ys.push(d.v[i]);
                    }
                    const name = panel.channels.length > 1 ? ride.label + ' ' + ch.label : ride.label;
                    defs.push({
                        label: name, stroke: colors[ri % colors.length], dash: DASHES[ci % DASHES.length],
                        spanGaps: !d.sparse, xs, ys
                    });
                });
            } else {
                const xs = [];
                const ys = [];
                let any = false;
                rides.forEach((ride) => {
                    const d = channelData(ride, ch, width, imp);
                    if (!d) return;
                    any = true;
                    for (let i = 0; i < d.t.length; i++) {
                        xs.push(ride.offsetMin + (d.t[i] - ride.tMin) / 60);
                        ys.push(d.v[i]);
                    }
                    xs.push(ride.offsetMin + (ride.tMax - ride.tMin) / 60 + STITCH_GAP_MIN / 2);
                    ys.push(null);
                });
                if (any) {
                    defs.push({ label: ch.label, stroke: colors[ci % colors.length], dash: [], spanGaps: false, xs, ys });
                }
            }
        });
        return defs;
    }

    // uPlot needs one shared x array. Every series gets nulls where it has no value at that x.
    // extent: [min, max] minutes added as empty x points, so every panel spans the same range and lines up.
    function alignSeries(defs, extent) {
        const all = extent ? extent.slice() : [];
        defs.forEach((d) => {
            for (let i = 0; i < d.xs.length; i++) all.push(d.xs[i]);
        });
        all.sort((a, b) => a - b);
        const xs = [];
        all.forEach((x) => {
            if (!xs.length || xs[xs.length - 1] !== x) xs.push(x);
        });
        const index = new Map();
        xs.forEach((x, i) => index.set(x, i));
        const columns = defs.map((d) => {
            // Slots that belong to other series are undefined, not null: uPlot breaks a line only at a strict
            // null (its gap finder tests null === y) and draws straight across undefined. Real gaps (q != valid,
            // a dash in the log, stitch ride boundaries) stay null in d.ys and still break the line.
            const ys = new Array(xs.length).fill(undefined);
            for (let i = 0; i < d.xs.length; i++) ys[index.get(d.xs[i])] = d.ys[i];
            return ys;
        });
        return [xs].concat(columns);
    }

    // ---------- Panel and section specs ----------

    const SECTIONS = [
        { key: 'engine', title: 'Engine Parameters', tiles: engineTiles },
        { key: 'imu', title: 'IMU Parameters', tiles: imuTiles },
        { key: 'health', title: 'Board Health', tiles: healthTiles }
    ];

    // units: [metric, imperial]. A panel is built only when one of its channels has data.
    const PANEL_SPECS = [
        { id: 'engine-rpm', section: 'engine', title: 'Engine speed', units: ['rpm', 'rpm'],
            channels: [{ label: 'engine speed', src: 'param', key: 'engine_rpm' }] },
        { id: 'engine-speed', section: 'engine', title: 'Vehicle speed', units: ['km/h', 'mph'],
            channels: [{ label: 'vehicle speed', src: 'param', key: 'vehicle_speed', xf: kmhToUnit }] },
        { id: 'engine-throttle', section: 'engine', title: 'Throttle position', units: ['%', '%'],
            channels: [{ label: 'throttle', src: 'param', key: 'throttle_position' }] },
        { id: 'engine-load', section: 'engine', title: 'Calculated engine load', units: ['%', '%'],
            channels: [{ label: 'load', src: 'param', key: 'calculated_engine_load' }] },
        { id: 'engine-map', section: 'engine', title: 'Intake manifold pressure', units: ['kPa', 'kPa'],
            channels: [{ label: 'MAP', src: 'param', key: 'intake_manifold_absolute_pressure' }] },
        { id: 'engine-timing', section: 'engine', title: 'Timing advance', units: ['° BTDC', '° BTDC'],
            channels: [{ label: 'timing advance', src: 'param', key: 'timing_advance' }] },
        { id: 'engine-fuel-trim', section: 'engine', title: 'Fuel trim', units: ['%', '%'],
            subtitle: 'Positive adds fuel, negative removes it. Short-term about 1 Hz, long-term about 0.1 Hz.',
            channels: [{ label: 'STFT bank 1', src: 'param', key: 'short_term_fuel_trim_bank1' },
                { label: 'STFT bank 2', src: 'param', key: 'short_term_fuel_trim_bank2' },
                { label: 'LTFT bank 1', src: 'param', key: 'long_term_fuel_trim_bank1' },
                { label: 'LTFT bank 2', src: 'param', key: 'long_term_fuel_trim_bank2' }] },
        { id: 'engine-oil', section: 'engine', title: 'Engine oil temperature', units: ['°C', '°F'],
            channels: [{ label: 'oil', src: 'param', key: 'engine_oil_temperature', xf: cToUnit }] },
        { id: 'engine-iat', section: 'engine', title: 'Intake air temperature', units: ['°C', '°F'],
            channels: [{ label: 'intake air', src: 'param', key: 'intake_air_temperature', xf: cToUnit }] },
        { id: 'engine-coolant', section: 'engine', title: 'Engine coolant temperature', units: ['°C', '°F'],
            channels: [{ label: 'coolant', src: 'param', key: 'engine_coolant_temperature', xf: cToUnit }] },
        { id: 'engine-battery', section: 'engine', title: 'Battery (adapter)', units: ['V', 'V'],
            channels: [{ label: 'battery', src: 'volt' }] },

        { id: 'imu-accel', section: 'imu', title: 'Accelerometer', units: ['g', 'g'], subtitle: AXES_NOTE,
            channels: [{ label: 'ax', src: 'imu', key: 'ax' }, { label: 'ay', src: 'imu', key: 'ay' },
                { label: 'az', src: 'imu', key: 'az' }] },
        { id: 'imu-amag', section: 'imu', title: 'Acceleration magnitude |a|', units: ['g', 'g'],
            subtitle: 'Length of the accelerometer vector.',
            channels: [{ label: '|a|', src: 'imu', key: 'amag' }] },
        { id: 'imu-gyro', section: 'imu', title: 'Gyroscope', units: ['°/s', '°/s'], subtitle: AXES_NOTE,
            channels: [{ label: 'gx', src: 'imu', key: 'gx' }, { label: 'gy', src: 'imu', key: 'gy' },
                { label: 'gz', src: 'imu', key: 'gz' }] },
        { id: 'imu-temp', section: 'imu', title: 'Sensor temperature', units: ['°C', '°F'],
            subtitle: 'One reading per block, from the block header.',
            channels: [{ label: 'block', src: 'imuTemp', xf: cToUnit }] },

        { id: 'health-chip', section: 'health', title: 'Chip temperature', units: ['°C', '°F'],
            subtitle: 'Board health line, chip_temp_c. A dash in the log is a gap, not zero.',
            channels: [{ label: 'chip', src: 'health', key: 'chip_temp_c', xf: cToUnit }] },
        { id: 'health-ram', section: 'health', title: 'Internal RAM free / low-water', units: ['KB', 'KB'],
            channels: [{ label: 'free', src: 'health', key: 'int_free', xf: bytesToKb },
                { label: 'low-water', src: 'health', key: 'int_min', xf: bytesToKb }] },
        { id: 'health-psram', section: 'health', title: 'PSRAM free', units: ['MB', 'MB'],
            channels: [{ label: 'PSRAM free', src: 'health', key: 'psram_free', xf: bytesToMb }] },
        { id: 'health-sd', section: 'health', title: 'Slowest SD write (10 s window)', units: ['ms', 'ms'],
            channels: [{ label: 'SD write', src: 'health', key: 'sd_wslow_ms' }] },
        { id: 'health-radio', section: 'health', title: 'Radio signal', units: ['dBm', 'dBm'],
            channels: [{ label: 'OBD', src: 'health', key: 'obd_rssi' }, { label: 'phone', src: 'health', key: 'phone_rssi' }] }
    ];

    function hasSources(rides) {
        const has = { param: {}, health: {}, volt: false, imu: false, imuTemp: false };
        rides.forEach((r) => {
            if (r.txt) {
                Object.keys(r.txt.param).forEach((k) => { has.param[k] = true; });
                Object.keys(r.txt.health).forEach((k) => { has.health[k] = true; });
                if (r.txt.volt.t.length) has.volt = true;
            }
            if (r.imu && r.imu.samples) {
                has.imu = true;
                if (r.imu.temp.t.length) has.imuTemp = true;
            }
        });
        return has;
    }

    function buildPanels(rides, imp) {
        const has = hasSources(rides);
        const panels = [];
        PANEL_SPECS.forEach((spec) => {
            const channels = spec.channels.filter((ch) => hasChannel(ch, has));
            if (!channels.length) return;
            panels.push({
                id: spec.id, section: spec.section, title: spec.title,
                unit: pick(imp, spec.units[0], spec.units[1]),
                subtitle: spec.subtitle || '', channels
            });
        });
        return panels;
    }

    // ---------- Stat tiles ----------

    function tile(label, text, unit) {
        return { label, text, unit: unit || '' };
    }

    function fmt(v, digits) {
        return v === null || v === undefined ? '-' : v.toFixed(digits);
    }

    function engineTiles(rides, imp) {
        const tiles = [];
        const stat = (key) => statsOf(rides, (r) => r.txt && seriesOf(r.txt.param[key]));
        const rpm = stat('engine_rpm');
        if (rpm.n) tiles.push(tile('Max engine speed', fmt(rpm.max, 0), 'rpm'));
        const speed = stat('vehicle_speed');
        if (speed.n) tiles.push(tile('Max vehicle speed', fmt(kmhToUnit(speed.max, imp), 0), pick(imp, 'km/h', 'mph')));
        const oil = stat('engine_oil_temperature');
        if (oil.n) tiles.push(tile('Max oil temperature', fmt(cToUnit(oil.max, imp), 0), pick(imp, '°C', '°F')));
        const thr = stat('throttle_position');
        if (thr.n) tiles.push(tile('Mean throttle', fmt(thr.mean, 1), '%'));
        const bat = statsOf(rides, (r) => r.txt && seriesOf(r.txt.volt));
        if (bat.n) tiles.push(tile('Battery min / max', fmt(bat.min, 1) + ' / ' + fmt(bat.max, 1), 'V'));
        return tiles;
    }

    function imuTiles(rides) {
        const imus = rides.filter((r) => r.imu && r.imu.samples).map((r) => r.imu);
        if (!imus.length) return [];
        let samples = 0;
        let lost = 0;
        let damaged = 0;
        let peakA = 0;
        let peakG = 0;
        const rates = [];
        imus.forEach((m) => {
            samples += m.samples;
            lost += m.lost;
            damaged += m.damaged;
            if (m.rate !== null) rates.push(m.rate);
            const p = imuPeaks(m);
            if (p.amag > peakA) peakA = p.amag;
            if (p.gmag > peakG) peakG = p.gmag;
        });
        let rateText = '-';
        if (rates.length) {
            rateText = fmt(Math.min(...rates), 2);
            if (rates.length > 1) rateText += ' to ' + fmt(Math.max(...rates), 2);
        }
        return [
            tile('Samples', samples.toLocaleString('en-US'), ''),
            tile('Measured rate', rateText, 'Hz'),
            tile('Peak |a|', fmt(peakA, 2), 'g'),
            tile('Peak |gyro|', fmt(peakG, 1), '°/s'),
            tile('CRC failures', String(damaged), ''),
            tile('Samples lost', String(lost), '')
        ];
    }

    function healthTiles(rides, imp) {
        const tiles = [];
        const stat = (key) => statsOf(rides, (r) => r.txt && seriesOf(r.txt.health[key]));
        const chip = stat('chip_temp_c');
        if (chip.n) tiles.push(tile('Max chip temperature', fmt(cToUnit(chip.max, imp), 1), pick(imp, '°C', '°F')));
        const low = stat('int_min');
        if (low.n) tiles.push(tile('Low-water internal RAM', fmt(bytesToKb(low.min), 1), 'KB'));
        const werr = stat('sd_werr');
        if (werr.n) tiles.push(tile('SD write errors', fmt(werr.max, 0), ''));
        const obd = stat('obd_disc');
        if (obd.n) tiles.push(tile('OBD disconnects', fmt(obd.max, 0), ''));
        const phone = stat('phone_disc');
        if (phone.n) tiles.push(tile('Phone disconnects', fmt(phone.max, 0), ''));
        return tiles;
    }

    // ---------- uPlot ----------

    function drawBoundaries(boundaries, color) {
        return (u) => {
            const pr = window.devicePixelRatio || 1;
            const ctx = u.ctx;
            const box = u.bbox;
            ctx.save();
            ctx.strokeStyle = color;
            ctx.fillStyle = color;
            ctx.setLineDash([4 * pr, 3 * pr]);
            ctx.lineWidth = pr;
            ctx.font = (11 * pr) + 'px system-ui, sans-serif';
            boundaries.forEach((b) => {
                if (b.x < u.scales.x.min || b.x > u.scales.x.max) return;
                const xp = u.valToPos(b.x, 'x', true);
                ctx.beginPath();
                ctx.moveTo(xp, box.top);
                ctx.lineTo(xp, box.top + box.height);
                ctx.stroke();
                ctx.fillText(b.label, xp + 4 * pr, box.top + 12 * pr);
            });
            ctx.restore();
        };
    }

    function createChart(el, panel, defs, data, boundaries, mode) {
        const ink = cssVar('--viz-ink-2', '#666666');
        const grid = cssVar('--viz-grid', '#e7e7e7');
        const axis = cssVar('--viz-axis', '#c2c2c2');
        const font = '12px system-ui, -apple-system, "Segoe UI", sans-serif';
        const opts = {
            width: el.clientWidth || 400,
            height: PLOT_HEIGHT,
            legend: { show: defs.length > 1 },
            series: [{}].concat(defs.map((d) => ({
                label: d.label, stroke: d.stroke, width: 2, dash: d.dash, spanGaps: d.spanGaps,
                points: { show: false }
            }))),
            scales: { x: { time: false } },
            axes: [
                { label: mode === 'stitch' ? 'minutes, rides joined' : 'minutes since ride start',
                    stroke: ink, font, labelFont: font, grid: { stroke: grid, width: 1 }, ticks: { stroke: axis, width: 1 } },
                { label: panel.unit, stroke: ink, font, labelFont: font, grid: { stroke: grid, width: 1 }, ticks: { stroke: axis, width: 1 } }
            ],
            cursor: { sync: { key: SYNC_KEY } },
            hooks: { draw: boundaries.length ? [drawBoundaries(boundaries, ink)] : [] }
        };
        charts.push({ u: new uPlot(opts, data, el) });
    }

    function destroyCharts() {
        charts.forEach((c) => c.u.destroy());
        charts = [];
    }

    function seriesColors() {
        const out = [];
        for (let i = 1; i <= 8; i++) out.push(cssVar('--viz-' + i, '#257de0'));
        return out;
    }

    // ---------- Rendering ----------

    function setStatus(text) {
        document.getElementById('status').textContent = text;
    }

    function renderMessages() {
        const list = document.getElementById('messages');
        list.textContent = '';
        state.skipped.concat(state.messages).forEach((m) => list.appendChild(h('li', { text: m })));
    }

    function rideRow(ride) {
        const input = h('input', { type: 'text', class: 'ride-label', value: ride.label, 'aria-label': 'Label for ' + ride.stem });
        input.addEventListener('change', () => {
            ride.label = input.value.trim() || ride.defaultLabel;
            render();
        });
        const txt = ride.txt;
        const imu = ride.imu;
        const duration = ride.tMin === null ? '-' : ((ride.tMax - ride.tMin) / 60).toFixed(1);
        const maxRpm = txt && txt.maxRpm !== null ? String(Math.round(txt.maxRpm)) : '-';
        const metrics = txt ? (Object.keys(txt.param).sort().join(', ') || '-') : '-';
        const cells = [
            h('td', {}, [input]),
            h('td', { class: 'num', text: duration }),
            h('td', { class: 'num', text: maxRpm }),
            h('td', { text: metrics }),
            h('td', { class: 'num', text: imu ? String(imu.samples) : '-' }),
            h('td', { class: 'num', text: imu && imu.rate !== null ? imu.rate.toFixed(2) : '-' }),
            h('td', { class: 'num', text: imu ? String(imu.damaged) : '-' }),
            h('td', { class: 'num', text: imu ? String(imu.lost) : '-' }),
            h('td', { text: ride.bootMatch }),
            h('td', { class: 'num', text: txt ? String(txt.unparsed) : '-' }),
            h('td', { text: ride.warnings.join(' ') || '-' })
        ];
        return h('tr', { class: ride.warnings.length ? 'has-warning' : '' }, cells);
    }

    function renderSummary(rides) {
        const box = document.getElementById('summary');
        box.textContent = '';
        if (!rides.length) return;
        const head = h('tr', {}, SUMMARY_COLUMNS.map((c) => h('th', { scope: 'col', text: c })));
        box.appendChild(h('table', { class: 'viewer-table' }, [
            h('thead', {}, [head]),
            h('tbody', {}, rides.map(rideRow))
        ]));
    }

    function renderPanelControls(panels) {
        const box = document.getElementById('panel-controls');
        box.textContent = '';
        SECTIONS.forEach((sec) => {
            const list = panels.filter((p) => p.section === sec.key);
            if (!list.length) return;
            const group = h('div', { class: 'panel-group' }, [h('strong', { text: sec.title })]);
            list.forEach((panel) => {
                if (state.visible[panel.id] === undefined) state.visible[panel.id] = true;
                const input = h('input', { type: 'checkbox', checked: state.visible[panel.id] });
                input.addEventListener('change', () => {
                    state.visible[panel.id] = input.checked;
                    renderDashboard();
                });
                group.appendChild(h('label', { class: 'panel-check' }, [input, ' ' + panel.title]));
            });
            box.appendChild(group);
        });
    }

    function tileRow(tiles) {
        const row = h('div', { class: 'stat-row' });
        tiles.forEach((t) => {
            const value = h('p', { class: 'stat-value' }, [t.text, t.unit ? h('span', { class: 'stat-unit', text: t.unit }) : null]);
            row.appendChild(h('div', { class: 'stat-tile' }, [h('p', { class: 'stat-label', text: t.label }), value]));
        });
        return row;
    }

    function renderDashboard() {
        destroyCharts();
        const box = document.getElementById('plots');
        box.textContent = '';
        const view = state.view;
        if (!view || !view.plotted.length) {
            box.appendChild(h('p', { class: 'muted', text: 'Load a LOGnnnnn.TXT or LOGnnnnn.IMU file to plot it.' }));
            return;
        }
        const plotted = view.plotted;
        const imp = view.imp;
        const boundaries = state.mode === 'stitch'
            ? plotted.slice(1).map((r) => ({ x: r.offsetMin - STITCH_GAP_MIN / 2, label: r.label }))
            : [];
        const durMin = (r) => (r.tMax - r.tMin) / 60;
        const extent = state.mode === 'stitch'
            ? [0, Math.max(...plotted.map((r) => r.offsetMin + durMin(r)))]
            : [0, Math.max(...plotted.map(durMin))];
        const colors = seriesColors();

        SECTIONS.forEach((sec) => {
            const panels = view.panels.filter((p) => p.section === sec.key);
            if (!panels.length) return;
            const grid = h('div', { class: 'dash-grid' });
            const section = h('section', { class: 'dash-section', 'aria-labelledby': 'sec-' + sec.key }, [
                h('h2', { id: 'sec-' + sec.key, text: sec.title }),
                tileRow(sec.tiles(plotted, imp)),
                grid
            ]);
            box.appendChild(section);
            panels.forEach((panel) => {
                if (!state.visible[panel.id]) return;
                const canvas = h('div', { class: 'plot-canvas' });
                grid.appendChild(h('article', { class: 'plot-card' }, [
                    h('h3', { text: panel.title + ' (' + panel.unit + ')' }),
                    h('p', { class: 'plot-sub', text: panel.subtitle }),
                    canvas
                ]));
                const defs = panelDefs(panel, plotted, state.mode, canvas.clientWidth || 400, imp, colors);
                if (!defs.length) {
                    canvas.appendChild(h('p', { class: 'small muted', text: 'No data for this panel in the selected rides.' }));
                    return;
                }
                createChart(canvas, panel, defs, alignSeries(defs, extent), boundaries, state.mode);
            });
        });
    }

    function render() {
        const plotted = state.rides.filter((r) => r.tMin !== null);
        layoutRides(plotted);
        const imp = state.units === 'imperial';
        const panels = buildPanels(plotted, imp);
        state.view = { plotted, panels, imp };
        renderSummary(state.rides);
        renderPanelControls(panels);
        renderDashboard();
        renderMessages();
    }

    // ---------- Files in ----------

    function rebuild() {
        const version = ++state.version;
        state.messages = [];
        setStatus('Reading ' + state.files.length + ' file(s).');
        Promise.all(state.files.map(parseEntry)).then((results) => {
            if (version !== state.version) return;
            results.forEach((r) => {
                if (r.error) state.messages.push(r.entry.file.name + ': ' + r.error);
            });
            state.rides = buildRides(results);
            setStatus(state.rides.length + ' ride(s) from ' + state.files.length + ' file(s).');
            render();
        });
    }

    function addFiles(list) {
        Array.from(list).forEach((file) => {
            const dot = file.name.lastIndexOf('.');
            const ext = dot < 0 ? '' : file.name.slice(dot + 1).toUpperCase();
            if (ext !== 'TXT' && ext !== 'IMU') {
                state.skipped.push('Skipped ' + file.name + ': not a .TXT or .IMU file.');
                return;
            }
            const key = [file.name, file.size, file.lastModified].join('|');
            if (state.files.some((e) => e.key === key)) return;
            state.files.push({ file, key, ext, stem: file.name.slice(0, dot) });
        });
        rebuild();
    }

    function clearFiles() {
        state.files = [];
        state.skipped = [];
        state.messages = [];
        state.rides = [];
        state.version++;
        setStatus('No files loaded.');
        render();
    }

    function init() {
        if (!document.getElementById('plots')) return;
        if (typeof uPlot === 'undefined') {
            setStatus('The plot library did not load. The tables still work.');
        }

        const dropzone = document.getElementById('dropzone');
        const input = document.getElementById('file-input');
        input.addEventListener('change', () => {
            addFiles(input.files);
            input.value = '';
        });
        dropzone.addEventListener('dragover', (e) => {
            e.preventDefault();
            dropzone.classList.add('is-over');
        });
        dropzone.addEventListener('dragleave', () => dropzone.classList.remove('is-over'));
        dropzone.addEventListener('drop', (e) => {
            e.preventDefault();
            dropzone.classList.remove('is-over');
            addFiles(e.dataTransfer.files);
        });
        // A file dropped outside the zone must not replace the page.
        ['dragover', 'drop'].forEach((type) => window.addEventListener(type, (e) => e.preventDefault()));

        document.querySelectorAll('input[name="join-mode"]').forEach((radio) => {
            radio.addEventListener('change', () => {
                if (!radio.checked) return;
                state.mode = radio.value;
                render();
            });
        });
        document.querySelectorAll('input[name="units"]').forEach((radio) => {
            radio.addEventListener('change', () => {
                if (!radio.checked) return;
                state.units = radio.value;
                render();
            });
        });
        document.getElementById('clear-files').addEventListener('click', clearFiles);

        let resizeTimer = null;
        window.addEventListener('resize', () => {
            clearTimeout(resizeTimer);
            resizeTimer = setTimeout(() => {
                if (state.rides.length) render();
            }, 250);
        });

        // Theme or colourblind change: redraw so chart colours follow the page.
        new MutationObserver(() => {
            if (state.rides.length) render();
        }).observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme', 'data-colorblind'] });

        render();
    }

    document.addEventListener('DOMContentLoaded', init);
})();
