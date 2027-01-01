"""Write a corrected copy of ESP-IDF's legacy I2C driver (used by i2c_idle_fix.cmake; docs/verification/board/i2c-watchdog.md).

The interrupt handler wakes the waiting task and only then stores I2C_STATUS_IDLE. A task on the other core can start the next
transfer in between; the late store then hides that transfer from the handler, which returns without clearing the interrupt,
again and again, until the interrupt watchdog resets the board. The copy stores the status first.
"""
import sys
from pathlib import Path

OLD = """        xQueueOverwriteFromISR(p_i2c->cmd_evt_queue, &evt, HPTaskAwoken);
        // Return to the IDLE status after cmd_eve_done signal were send out.
        p_i2c->status = I2C_STATUS_IDLE;
"""
NEW = """        p_i2c->status = I2C_STATUS_IDLE; // moved before the wake-up (interceptor650-mfd)
        xQueueOverwriteFromISR(p_i2c->cmd_evt_queue, &evt, HPTaskAwoken);
"""


def corrected(text: str) -> str:
    if text.count(OLD) != 1:
        raise ValueError("i2c.c is not the expected ESP-IDF version: review the fix before building")
    return text.replace(OLD, NEW)


if __name__ == "__main__":
    source = Path(sys.argv[1]).read_text(encoding="utf-8")
    Path(sys.argv[2]).write_text(corrected(source), encoding="utf-8", newline="\n")
