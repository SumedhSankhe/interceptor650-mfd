"""Produce a repository-safe summary of an ANCS capture. Raw logs are never committed.

The output keeps: event types, timing, flags, categories, attribute lengths, ordinal UIDs
(n1, n2, ...), allowlisted bundle IDs, and shape tokens such as
"<distance> m · turn left <road>" in place of notification text. It drops: raw hex, decoded
text, road names, places and numbers from text, raw UIDs, and every non-allowlisted bundle
ID (those apps appear only as counts per category).

Before returning, the output is checked against the input: a hex run, a bundle-ID-like token
that is not allowlisted, a raw UID, a decoded attribute text or a road word still present
raises SanitizeError instead of producing output.

Usage: python sanitize.py LOG --json OUT.json --md OUT.md [--app BUNDLE_ID ...]
Review the result by eye before committing; automated checks are a backstop.
"""
import argparse
import json
import re
import sys

import analyze
import guidance
import parse

HEADER = ("SANITIZED SUMMARY. Derived from a private capture; contains no raw notification text, hex, "
          "raw UIDs or bundle IDs of non-allowlisted apps. Classifier is an unvalidated hypothesis.")
_HEX_RUN = re.compile(r"\b[0-9a-f]{16,}\b")
_BUNDLE = re.compile(r"\b[a-z][a-z0-9-]*(?:\.[a-z0-9-]+){2,}\b", re.I)
_WORD = re.compile(r"[^\W\d_]{4,}")


class SanitizeError(Exception):
    pass


def verify_clean(text, log, allow):
    """Raise SanitizeError if text leaks anything from the raw capture."""
    if _HEX_RUN.search(text):
        raise SanitizeError("hex run in output")
    for token in _BUNDLE.findall(text):
        if token not in allow:
            raise SanitizeError("bundle-ID-like token that is not allowlisted")
    for e in log.events:
        if isinstance(e, (parse.Ns, parse.App, parse.Attr)) and re.search(rf"uid\W{{0,3}}{e.uid}(?!\d)|(?<!\d){e.uid}(?!\d)" if e.uid >= 100000 else rf"uid\W{{0,3}}{e.uid}(?!\d)", text):
            raise SanitizeError("raw UID in output")
        if isinstance(e, parse.Attr) and e.id in ("title", "subtitle", "message") and len(e.text.strip()) >= 3:
            if e.text.strip() in text:
                raise SanitizeError("decoded notification text in output")
    apps = {e.uid: e.app for e in log.events if isinstance(e, parse.App)}
    vocabulary = {w.lower() for w in _WORD.findall(" ".join(guidance.MANEUVER_PHRASE.values()))}
    vocabulary |= {"road", "street", "lane", "avenue", "drive", "boulevard", "court", "place", "highway"}
    for e in log.events:
        if isinstance(e, parse.Attr) and e.id in ("title", "subtitle", "message") and apps.get(e.uid) in allow:
            g = guidance.classify(**{e.id: e.text})
            for word in _WORD.findall(g.road or ""):
                if word.lower() not in vocabulary and re.search(rf"\b{re.escape(word)}\b", text, re.I):
                    raise SanitizeError("road word in output")


def sanitize(log, allowed=None, mem_margin=None):
    """Return (json_text, markdown_text) after verification."""
    result = analyze.analyze(log, allowed, include_text=False, mem_margin=mem_margin)
    result = {"notice": HEADER, **result}
    allow = set(allowed) if allowed else {e.app for e in log.events if isinstance(e, parse.App) and e.allowed}
    json_text = json.dumps(result, indent=2, ensure_ascii=False)
    md_text = "# ANCS capture summary (sanitized)\n\n" + HEADER + "\n\n```\n" + analyze.render(result) + "```\n"
    verify_clean(json_text, log, allow)
    verify_clean(md_text, log, allow)
    return json_text, md_text


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log")
    ap.add_argument("--json", required=True)
    ap.add_argument("--md", required=True)
    ap.add_argument("--app", action="append")
    ap.add_argument("--mem-margin", type=int)
    args = ap.parse_args(argv)
    try:
        json_text, md_text = sanitize(parse.parse_file(args.log), args.app, args.mem_margin)
    except SanitizeError as error:
        print(f"refusing to write: {error}", file=sys.stderr)
        return 1
    for path, text in ((args.json, json_text), (args.md, md_text)):
        with open(path, "x", encoding="utf-8") as h:
            h.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
