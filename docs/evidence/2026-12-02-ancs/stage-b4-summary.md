# ANCS capture summary (sanitized)

SANITIZED SUMMARY. Derived from a private capture; contains no raw notification text, hex, raw UIDs or bundle IDs of non-allowlisted apps. Classifier is an unvalidated hypothesis.

```
ANCS capture analysis (classifier is an unvalidated hypothesis)
lines=18461 events=101 ignored=18349 malformed=0  unknown_kinds={'rx': 11}
link states: {'discovered': 1, 'subscribed': 1}

Per-app counts
  allowlisted com.apple.reminders: 1 notification(s); events {'added': 1, 'removed': 1}; categories {'Schedule': 2}
  allowlisted com.google.Maps: 3 notification(s); events {'added': 3, 'removed': 2}; categories {'Location': 5}
  other apps (identifiers withheld): 3 notification(s); events {'added': 3, 'removed': 1}; categories {'Social': 1, 'Other': 3}

Allowlisted timelines
  n2: A@273340 R@334453; text fetches=1 text changes=0
      <unrecognised text len=27>
  n3: A@826838 R@865089; text fetches=1 text changes=0
      <unrecognised text len=139>
  n4: A@981464 R@1086948; text fetches=1 text changes=0
      <unrecognised text len=78>
  n7: A@1635462; text fetches=1 text changes=0
      <unrecognised text len=115>

Cadence (allowlisted): modified intervals {'n': 0}

STAGE C: FAIL - allowlisted-app notifications exist but none carry navigation guidance text
  [NOT-OBSERVED] next_maneuver: no guidance text from the allowlisted app
  [NOT-OBSERVED] distance_to_maneuver: no guidance text from the allowlisted app
  [NOT-OBSERVED] distance_on_maneuver_change: no guidance text from the allowlisted app
  [NOT-OBSERVED] road_name: no guidance text from the allowlisted app
  [NOT-OBSERVED] roundabout_exit: no guidance text from the allowlisted app
  [NOT-OBSERVED] rerouting: no reroute text and no reroute mark
  [NOT-OBSERVED] arrival: no navigation text
  [NOT-OBSERVED] remaining_distance_eta: no navigation text

STAGE D (log-derivable subset): NOT-APPLICABLE (Stage C FAIL; Stage D runs only after C is PASS or PARTIAL)
  [NOT-OBSERVED] redacted_text_is_unavailable: 0 allowlisted notification(s) with all text lengths 0; analyzer treats each as unavailable (the firmware display behaviour needs its own check)
  [NOT-OBSERVED] no_guidance_after_disconnect: 0 link-loss event(s) (marks or service-changed/unavailable/disabled); 0 guidance notification(s) before re-subscription
  [NOT-OBSERVED] preexisting_handling: 0 PreExisting event(s); 0 allowlisted guidance fetch(es) on a PreExisting event (a policy decision is needed: must not display as current)
  [PASS] drops: no drops
  [INFO] memory_low_water: 61 samples; {'min_free_int': 123927, 'min_min_int': 81632, 'min_largest_int': 40960, 'min_free_psram': 6364264}; no owner-agreed margin supplied (--mem-margin)
  [PASS] no_text_fetched_for_other_apps: no text attributes for non-allowlisted notifications
  [NOT-OBSERVED] delivery_while_locked: no locked mark
```
