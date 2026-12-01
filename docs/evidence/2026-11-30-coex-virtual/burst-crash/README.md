# Burst-time scheduler assert: NimBLE host stack experiment

The scenario `f4-bursts` (configuration A, all three radios) aborted the firmware with

    assert failed: prvSelectHighestPriorityTaskSMP tasks.c:3642 (xTaskScheduled == ( ( BaseType_t ) 1 ))

at the adapter stand-in's 200-frame notification burst. It aborted in `dev/dry-f4-bursts`, `A/A-f4-bursts`, `A/A-repeat2-f4-bursts` and `A/A-repeat3-f4-bursts`. Isolated bursts of 16, 48, 100 and 200 frames at a different moment (`dev/burst-obd-*`) did not abort.

To test stack exhaustion of the NimBLE host task, this directory reran the scenario on `build-coex-A-stack8k`. That image is configuration A at commit b4b1acd, with `CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE` raised from 5120 to 8192 in the build's `sdkconfig` (study variant only; not committed as a default).

| Run | Abort | Dashboard ticks | `nimble_host` stack high-water at the 60 s samples |
|---|---|---|---|
| stack8k-r1-f4-bursts | no; both bursts completed | 138 | 4,528 B free |
| stack8k-r2-f4-bursts | yes, same assert | 31 | 4,528 B free |

Canary stack-overflow checking was enabled (`CONFIG_FREERTOS_CHECK_STACKOVERFLOW_CANARY=y`) and never reported an overflow. A larger host stack did not prevent the abort, so host-task stack depth is not established as the cause. Across all six runs of the scenario, five aborted.

The backtrace names `xQueueGenericSend` beneath the interrupt entry `_xt_user_exc`. One reading is that esp-emu calls NimBLE's VHCI receive callback from an exception context that FreeRTOS does not treat as an ISR, which a full host queue would turn into a blocking send. Another reading is an interrupted task's frame, which leaves a firmware or NimBLE defect open. Neither was established. The result is UNRELIABLE, with an emulator cause suspected. The physical plan's burst case (T10) covers it on the board.
