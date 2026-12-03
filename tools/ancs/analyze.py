"""Analyze a parsed ANCS capture: timelines, per-app counts, cadence and Stage C/D scorecards.

Privacy defaults: bundle IDs of non-allowlisted apps are never printed (only counts per
category), UIDs are replaced by ordinals (n1, n2, ...), and evidence lines show shape tokens
and lengths instead of notification text. Pass include_text=True (CLI --private-text) only
for a private, never-committed report.

The text classifier (guidance.py) is an unvalidated hypothesis; scores computed with it are
only as good as that hypothesis until a real capture exists.

Usage: python analyze.py LOG [--app BUNDLE_ID ...] [--json OUT.json] [--private-text] [--mem-margin BYTES]
"""
import argparse
import json
import statistics
import sys
from collections import Counter, defaultdict

import guidance
import parse

PASS, PARTIAL, FAIL, NOT_OBSERVED, INFO = "PASS", "PARTIAL", "FAIL", "NOT-OBSERVED", "INFO"
DISCONNECT_MARKS = ("disconnect", "bt-off", "out-of-range")
RECOVER_MARKS = ("reconnect", "bt-on", "in-range")
DISCONNECT_STATES = ("service-changed", "unavailable", "disabled")
RECOVER_STATES = ("subscribed", "enabled")
NAV_KINDS = ("guidance", "reroute", "arrival")


def shape(g, total_len=0):
    """Repository-safe description of classified text: no road names, places or digits."""
    if g.kind == "arrival":
        return "<arrival>"
    if g.kind == "reroute":
        return "<reroute>"
    if g.kind == "other":
        return "<empty>" if g.rule == "empty" else f"<unrecognised text len={total_len}>"
    parts = []
    if g.distance_m is not None:
        parts.append(f"<distance> {g.distance_unit}")
    phrase = "head <heading>" if g.compass_only else g.maneuver_phrase
    if g.exit is not None:
        phrase += " <exit>"
    if g.road:
        phrase += " <road>"
    parts.append(phrase)
    if g.has_eta:
        parts.append("<eta>")
    return " · ".join(parts)


def _stats(values):
    if not values:
        return {"n": 0}
    ordered = sorted(values)
    p90 = ordered[min(len(ordered) - 1, int(round(0.9 * (len(ordered) - 1))))]
    return {"n": len(values), "min_ms": round(ordered[0], 1), "median_ms": round(statistics.median(ordered), 1),
            "mean_ms": round(statistics.fmean(ordered), 1), "p90_ms": round(p90, 1), "max_ms": round(ordered[-1], 1)}


def _times(events):
    """Event times in ms on the board clock. Marks typed without t_us borrow the host/board offset."""
    out, offset, last = [], None, 0.0
    for e in events:
        if e.t_us is not None:
            t = e.t_us / 1000.0
            if e.host_ms is not None:
                offset = t - e.host_ms
        elif e.host_ms is not None and offset is not None:
            t = e.host_ms + offset
        else:
            t = last
        out.append(t)
        last = t
    return out


def _status(items, ok_all, ok_some):
    """PASS if every item qualifies, PARTIAL if some do, FAIL if none."""
    if not items:
        return NOT_OBSERVED
    n = sum(1 for i in items if ok_some(i))
    if all(ok_all(i) for i in items):
        return PASS
    return PARTIAL if n else FAIL


def analyze(log, allowed=None, include_text=False, mem_margin=None):
    events, tms = log.events, _times(log.events)
    ordinals = {}

    def lab(uid):
        if uid is None:
            return "-"
        ordinals.setdefault(uid, len(ordinals) + 1)
        return f"n{ordinals[uid]}" + (f"(uid={uid})" if include_text else "")

    apps = {}
    for e in events:
        if isinstance(e, parse.App):
            apps[e.uid] = e.app
    allow = set(allowed) if allowed else {e.app for e in events if isinstance(e, parse.App) and e.allowed}

    def is_allowed(uid):
        return apps.get(uid) in allow

    timelines, snapshots, pending, marks, states, drops, mems = defaultdict(list), [], {}, [], [], [], []
    attr_nonallowed, attr_notes = 0, Counter()
    cat_counts_other, cat_counts_allowed, ev_counts, app_uids = Counter(), Counter(), Counter(), defaultdict(set)

    def flush(uid):
        p = pending.pop(uid, None)
        if not p or not p["attrs"]:
            return
        attrs = p["attrs"]
        text = {k: attrs[k].text if k in attrs else "" for k in ("title", "subtitle", "message")}
        lens = {k: attrs[k].len for k in attrs}
        textual = [attrs[k] for k in ("title", "subtitle", "message") if k in attrs]
        redacted = bool(textual) and all(a.len == 0 for a in textual)
        g = guidance.classify(text["title"], text["subtitle"], text["message"])
        snapshots.append({"uid": uid, "t_ms": p["t"], "line": p["line"], "text": text, "lens": lens, "redacted": redacted,
                          "g": g, "pre": p["pre"], "allowed": is_allowed(uid),
                          "total_len": sum(a.len for a in textual)})

    for e, t in zip(events, tms):
        if isinstance(e, parse.Ns):
            flush(e.uid)
            lab(e.uid)
            app = apps.get(e.uid)
            app_uids[app if app in allow else None].add(e.uid)
            ev_counts[(e.ev, "allowed" if is_allowed(e.uid) else "other")] += 1
            (cat_counts_allowed if is_allowed(e.uid) else cat_counts_other)[parse.CATEGORIES[e.cat]] += 1
            timelines[e.uid].append({"t_ms": round(t, 1), "ev": e.ev, "flags": f"0x{e.flags:02x}", "flag_names": e.flag_names(),
                                     "cat": parse.CATEGORIES[e.cat], "count": e.count, "line": e.line_no})
            if e.ev != "removed":
                pending[e.uid] = {"attrs": {}, "t": t, "line": e.line_no, "pre": e.pre_existing}
        elif isinstance(e, parse.Attr):
            if not is_allowed(e.uid):
                attr_nonallowed += 1
            p = pending.get(e.uid)
            if p is not None and e.id in p["attrs"]:
                flush(e.uid)
                p = None
            if p is None:
                p = pending[e.uid] = {"attrs": {}, "t": t, "line": e.line_no, "pre": False}
            p["attrs"][e.id] = e
            p["t"], p["line"] = t, e.line_no
            if e.truncated:
                attr_notes["truncated"] += 1
            if e.utf8_errors:
                attr_notes["utf8-errors"] += 1
        elif isinstance(e, parse.Mark):
            marks.append({"label": e.label, "t_ms": round(t, 1), "line": e.line_no})
        elif isinstance(e, parse.State):
            states.append({"what": e.what, "detail": e.detail, "t_ms": round(t, 1), "line": e.line_no})
        elif isinstance(e, parse.Drop):
            drops.append({"what": e.what, "uid": e.uid, "count": e.count, "t_ms": round(t, 1), "line": e.line_no})
        elif isinstance(e, parse.Mem):
            mems.append(e)
    for uid in list(pending):
        flush(uid)
    snapshots.sort(key=lambda s: s["t_ms"])
    ours = [s for s in snapshots if s["allowed"]]

    def evidence(s):
        line = f"line {s['line']} t={s['t_ms']:.0f}ms {lab(s['uid'])}: " + (
            "<redacted len=0>" if s["redacted"] else shape(s["g"], s["total_len"]))
        if include_text:
            line += " text=" + " | ".join(s["text"][k] for k in ("title", "subtitle", "message"))
        return line

    # ---- per-uid timelines with text changes
    uid_report = []
    for uid, tl in timelines.items():
        mine = [s for s in snapshots if s["uid"] == uid]
        changes, prev = 0, None
        for s in mine:
            if prev is not None and s["text"] != prev:
                changes += 1
            prev = s["text"]
        uid_report.append({"uid": lab(uid), "allowed": is_allowed(uid), "events": tl, "text_fetches": len(mine),
                           "text_changes": changes,
                           "shapes": [shape(s["g"], s["total_len"]) if not s["redacted"] else "<redacted len=0>"
                                      for s in mine] if is_allowed(uid) else []})

    # ---- per-app counts (bundle IDs only for allowlisted apps)
    per_app = {
        "allowlisted": {b: {"uids": len(app_uids[b]) if b in app_uids else 0} for b in sorted(allow)},
        "other_apps": {"distinct_notifications": len(app_uids[None]),
                       "events_by_category": dict(cat_counts_other),
                       "events_by_type": {k[0]: v for k, v in ev_counts.items() if k[1] == "other"}},
        "allowlisted_events_by_category": dict(cat_counts_allowed),
        "allowlisted_events_by_type": {k[0]: v for k, v in ev_counts.items() if k[1] == "allowed"},
    }
    for b in allow:
        mine_ns = [e for e in events if isinstance(e, parse.Ns) and apps.get(e.uid) == b]
        per_app["allowlisted"][b]["uids"] = len({e.uid for e in mine_ns})
        by_type, by_cat = {}, {}
        for e in mine_ns:
            by_type[e.ev] = by_type.get(e.ev, 0) + 1
            name = parse.CATEGORIES[e.cat]
            by_cat[name] = by_cat.get(name, 0) + 1
        per_app["allowlisted"][b]["events_by_type"] = by_type
        per_app["allowlisted"][b]["events_by_category"] = by_cat

    # ---- cadence
    ours_ns = [(tms[i], e) for i, e in enumerate(events) if isinstance(e, parse.Ns) and is_allowed(e.uid)]
    mod_t = [t for t, e in ours_ns if e.ev == "modified"]
    cadence = {"modified_intervals": _stats([b - a for a, b in zip(mod_t, mod_t[1:])]),
               "ns_event_intervals": _stats([b[0] - a[0] for a, b in zip(ours_ns, ours_ns[1:])]),
               "mark_to_next_update_ms": [
                   {"label": m["label"], "t_ms": m["t_ms"],
                    "delta_ms": next((round(t - m["t_ms"], 1) for t, e in ours_ns if t >= m["t_ms"] and e.ev != "removed"), None)}
                   for m in marks]}

    # ---- Stage C
    nav = [s for s in ours if s["g"].kind in NAV_KINDS and not s["redacted"]]
    guid = [s for s in nav if s["g"].kind == "guidance"]
    mapped_pool = [s for s in guid if not s["g"].compass_only]
    mapped = [s for s in mapped_pool if s["g"].maneuver != 0]
    fields = {}

    def put(name, status, detail, items=()):
        fields[name] = {"status": status, "detail": detail, "evidence": [evidence(s) for s in list(items)[:6]]}

    if not guid:
        for n in ("next_maneuver", "distance_to_maneuver", "distance_on_maneuver_change", "road_name", "roundabout_exit"):
            put(n, NOT_OBSERVED, "no guidance text from the allowlisted app")
    else:
        st = _status(mapped_pool, lambda s: s["g"].maneuver != 0, lambda s: s["g"].maneuver != 0)
        put("next_maneuver", st, f"{len(mapped)} of {len(mapped_pool)} guidance notifications map to a v1 maneuver"
            f" ({len(guid) - len(mapped_pool)} compass-only excluded)", [s for s in mapped_pool if s["g"].maneuver == 0] or mapped)
        st = _status(mapped, lambda s: s["g"].distance_m is not None, lambda s: s["g"].distance_m is not None)
        put("distance_to_maneuver", st, f"{sum(1 for s in mapped if s['g'].distance_m is not None)} of {len(mapped)} mapped "
            "notifications carry a distance with unit", [s for s in mapped if s["g"].distance_m is None] or mapped)
        keys, changes, prev = [], [], None
        for s in mapped:
            g = s["g"]
            key = (g.maneuver, g.road, g.exit)
            if key != prev:
                changes.append(s)
            prev = key
        st = _status(changes, lambda s: s["g"].distance_m is not None, lambda s: s["g"].distance_m is not None)
        updates = sum(1 for a, b in zip(mapped, mapped[1:]) if a["g"].distance_m != b["g"].distance_m)
        put("distance_on_maneuver_change", st, f"{len(changes)} maneuver changes; {updates} distance changes observed in total",
            changes)
        roads = [s for s in mapped if s["g"].road]
        where = {s["g"].fields.get("road") for s in roads}
        st = FAIL if not roads else (PASS if len(roads) == len(mapped) and len(where) == 1 else PARTIAL)
        put("road_name", st, f"road present in {len(roads)} of {len(mapped)}; carrying attribute(s): {sorted(where) or 'none'}", roads)
        rb = [s for s in mapped if s["g"].maneuver == guidance.ROUNDABOUT]
        st = _status(rb, lambda s: s["g"].exit is not None, lambda s: s["g"].exit is not None)
        put("roundabout_exit", st, f"{sum(1 for s in rb if s['g'].exit is not None)} of {len(rb)} roundabout notifications carry an exit", rb)
    rer = [s for s in nav if s["g"].kind == "reroute"]
    rmarks = [m for m in marks if m["label"] == "reroute"]
    if rer:
        put("rerouting", PASS, f"{len(rer)} reroute notification(s)", rer)
    elif rmarks:
        put("rerouting", FAIL, "reroute marked by operator but no reroute text followed")
    else:
        put("rerouting", NOT_OBSERVED, "no reroute text and no reroute mark")
    arr = [s for s in nav if s["g"].kind == "arrival"]
    removed = [(tms[i], e) for i, e in enumerate(events) if isinstance(e, parse.Ns) and e.ev == "removed" and is_allowed(e.uid)]
    amarks = [m for m in marks if m["label"] == "arrived"]
    last_nav_t = max((s["t_ms"] for s in nav), default=None)
    if arr:
        put("arrival", PASS, "arrival text observed" + ("; Removed also observed" if removed else ""), arr)
    elif amarks and any(t >= amarks[0]["t_ms"] and t - amarks[0]["t_ms"] <= 60000 for t, _ in removed):
        put("arrival", PASS, "no arrival text, but Removed followed the arrived mark within 60 s")
    elif amarks:
        put("arrival", FAIL, "arrival marked by operator but neither arrival text nor Removed followed")
    elif removed and last_nav_t is not None and any(t >= last_nav_t for t, _ in removed):
        put("arrival", PARTIAL, "Removed observed after the last guidance, but no arrival text or arrived mark to attribute it to")
    elif nav:
        put("arrival", NOT_OBSERVED, "no arrival text, no Removed, no arrived mark")
    else:
        put("arrival", NOT_OBSERVED, "no navigation text")
    eta = [s for s in nav if s["g"].has_eta]
    put("remaining_distance_eta", PASS if eta else (FAIL if nav else NOT_OBSERVED),
        "ETA/remaining text present" if eta else ("optional for v1; none observed" if nav else "no navigation text"), eta)

    ambiguous = bool(ours_ns) and not nav
    if not ours_ns:
        c_verdict, c_reason = FAIL, "no notification from an allowlisted app reached ANCS"
    elif not nav:
        c_verdict, c_reason = FAIL, "allowlisted-app notifications exist but none carry navigation guidance text"
    else:
        core = [fields[k]["status"] for k in ("next_maneuver", "distance_to_maneuver", "distance_on_maneuver_change")]
        ends = fields["arrival"]["status"] == PASS
        if all(s == PASS for s in core) and ends:
            c_verdict, c_reason = PASS, "maneuver and distance on every observed maneuver; arrival or Removed signalled (default-like configuration must be confirmed by the operator)"
        else:
            c_verdict, c_reason = PARTIAL, "navigation text present but a required field is partial, missing or unobserved"

    # ---- Stage D checks derivable from logs
    d = {}

    def dput(name, status, detail, items=()):
        d[name] = {"status": status, "detail": detail, "evidence": [evidence(s) for s in list(items)[:6]]}

    red = [s for s in ours if s["redacted"]]
    bad = [s for s in red if s["g"].kind != "other" or s["g"].maneuver != 0]
    dput("redacted_text_is_unavailable", NOT_OBSERVED if not red else (FAIL if bad else PASS),
         f"{len(red)} allowlisted notification(s) with all text lengths 0; analyzer treats each as unavailable (the firmware display behaviour needs its own check)", red)
    timeline = sorted([(s["t_ms"], "snap", s) for s in nav] +
                      [(m["t_ms"], "down", m) for m in marks if m["label"] in DISCONNECT_MARKS] +
                      [(m["t_ms"], "up", m) for m in marks if m["label"] in RECOVER_MARKS] +
                      [(s["t_ms"], "down", s) for s in states if s["what"] in DISCONNECT_STATES] +
                      [(s["t_ms"], "up", s) for s in states if s["what"] in RECOVER_STATES], key=lambda x: x[0])
    down, downs, violations = False, 0, []
    for _, kind, obj in timeline:
        if kind == "down":
            down, downs = True, downs + 1
        elif kind == "up":
            down = False
        elif down:
            violations.append(obj)
    dput("no_guidance_after_disconnect", NOT_OBSERVED if not downs else (FAIL if violations else PASS),
         f"{downs} link-loss event(s) (marks or service-changed/unavailable/disabled); {len(violations)} guidance notification(s) before re-subscription",
         violations)
    pre_ns = [e for e in events if isinstance(e, parse.Ns) and e.pre_existing]
    pre_ours = [s for s in nav if s["pre"]]
    dput("preexisting_handling", NOT_OBSERVED if not pre_ns else (PARTIAL if pre_ours else PASS),
         f"{len(pre_ns)} PreExisting event(s); {len(pre_ours)} allowlisted guidance fetch(es) on a PreExisting event (a policy decision is needed: must not display as current)",
         pre_ours)
    by = Counter(x["what"] for x in drops)
    lost = [x for x in drops if x["uid"] is not None and is_allowed(x["uid"])]
    dput("drops", PASS if not drops else (FAIL if lost else PARTIAL),
         "no drops" if not drops else f"drops by kind {dict(by)}; {len(lost)} hit an allowlisted notification")
    if mems:
        low = {"min_free_int": min(m.free_int for m in mems), "min_min_int": min(m.min_int for m in mems),
               "min_largest_int": min(m.largest_int for m in mems), "min_free_psram": min(m.free_psram for m in mems)}
        status = INFO if mem_margin is None else (PASS if low["min_min_int"] >= mem_margin else FAIL)
        dput("memory_low_water", status, f"{len(mems)} samples; {low}" + ("; no owner-agreed margin supplied (--mem-margin)" if mem_margin is None else ""))
        d["memory_low_water"]["values"] = low
    else:
        dput("memory_low_water", NOT_OBSERVED, "no mem lines")
    stray = attr_nonallowed
    dput("no_text_fetched_for_other_apps", FAIL if stray else PASS,
         f"{stray} attribute line(s) fetched for notifications outside the allowlist" if stray else "no text attributes for non-allowlisted notifications")
    locked = [m for m in marks if m["label"] == "locked"]
    if locked:
        n_locked = 0
        for m in locked:
            end = next((u["t_ms"] for u in marks if u["label"] == "unlocked" and u["t_ms"] > m["t_ms"]), float("inf"))
            n_locked += sum(1 for t, e in ours_ns if m["t_ms"] <= t < end and e.ev != "removed")
        dput("delivery_while_locked", PASS if n_locked else FAIL, f"{n_locked} allowlisted update(s) between locked and unlocked marks")
    else:
        dput("delivery_while_locked", NOT_OBSERVED, "no locked mark")
    link = Counter(s["what"] for s in states)
    judged = [v["status"] for v in d.values() if v["status"] in (PASS, PARTIAL, FAIL)]
    d_verdict = FAIL if FAIL in judged else PARTIAL if PARTIAL in judged else PASS if judged else NOT_OBSERVED
    if c_verdict == FAIL:
        d_verdict = "NOT-APPLICABLE (Stage C FAIL; Stage D runs only after C is PASS or PARTIAL)"

    return {
        "parse": {"lines": log.total, "events": len(events), "ignored_lines": log.ignored,
                  "unknown_kinds": dict(log.unknown_kinds), "malformed": log.malformed_counts,
                  "malformed_total": len(log.malformed), "truncated_or_utf8": dict(attr_notes)},
        "link_states": dict(link),
        "per_app": per_app,
        "uids": uid_report,
        "cadence": cadence,
        "marks": marks,
        "stage_c": {"verdict": c_verdict, "reason": c_reason, "ambiguous_only_non_guidance": ambiguous, "fields": fields},
        "stage_d": {"verdict_of_log_derivable_checks": d_verdict, "checks": d,
                    "note": "Only checks derivable from logs; physical scenarios not marked in the capture remain NOT-OBSERVED."},
        "classifier": "hypothesis-only; unvalidated against any real payload",
    }


def render(result):
    out = []
    p = result["parse"]
    out.append("ANCS capture analysis (classifier is an unvalidated hypothesis)")
    out.append(f"lines={p['lines']} events={p['events']} ignored={p['ignored_lines']} malformed={p['malformed_total']} {p['malformed'] or ''}"
               f" unknown_kinds={p['unknown_kinds'] or '{}'}")
    out.append(f"link states: {result['link_states'] or 'none'}")
    pa = result["per_app"]
    out.append("\nPer-app counts")
    for b, v in pa["allowlisted"].items():
        out.append(f"  allowlisted {b}: {v['uids']} notification(s); events {v.get('events_by_type', {})}; categories {v.get('events_by_category', {})}")
    o = pa["other_apps"]
    out.append(f"  other apps (identifiers withheld): {o['distinct_notifications']} notification(s); events {o['events_by_type']}; categories {o['events_by_category']}")
    out.append("\nAllowlisted timelines")
    for u in result["uids"]:
        if not u["allowed"]:
            continue
        seq = " ".join(f"{e['ev'][0].upper()}@{e['t_ms']:.0f}" for e in u["events"])
        out.append(f"  {u['uid']}: {seq}; text fetches={u['text_fetches']} text changes={u['text_changes']}")
        for s in u["shapes"]:
            out.append(f"      {s}")
    c = result["cadence"]
    out.append(f"\nCadence (allowlisted): modified intervals {c['modified_intervals']}")
    for m in c["mark_to_next_update_ms"]:
        out.append(f"  mark {m['label']} at {m['t_ms']:.0f}ms -> next update in {m['delta_ms']} ms")
    sc = result["stage_c"]
    out.append(f"\nSTAGE C: {sc['verdict']} - {sc['reason']}")
    for name, f in sc["fields"].items():
        out.append(f"  [{f['status']}] {name}: {f['detail']}")
        out.extend(f"      {e}" for e in f["evidence"])
    sd = result["stage_d"]
    out.append(f"\nSTAGE D (log-derivable subset): {sd['verdict_of_log_derivable_checks']}")
    for name, f in sd["checks"].items():
        out.append(f"  [{f['status']}] {name}: {f['detail']}")
        out.extend(f"      {e}" for e in f["evidence"])
    return "\n".join(out) + "\n"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log")
    ap.add_argument("--app", action="append", help="allowlisted bundle ID (default: apps with allowed=1 in the log)")
    ap.add_argument("--json", help="write the JSON summary here")
    ap.add_argument("--private-text", action="store_true", help="include raw UIDs and decoded text (PRIVATE output only)")
    ap.add_argument("--mem-margin", type=int, help="owner-agreed minimum for min_int, in bytes")
    args = ap.parse_args(argv)
    sys.stdout.reconfigure(encoding="utf-8")
    result = analyze(parse.parse_file(args.log), args.app, args.private_text, args.mem_margin)
    sys.stdout.write(render(result))
    if args.json:
        with open(args.json, "w", encoding="utf-8") as h:
            json.dump(result, h, indent=2)


if __name__ == "__main__":
    main()
