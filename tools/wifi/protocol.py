import time


def batch(board, kind, size, count, expect=True):
    lines=board.cmd(f"tx {kind} {size} {count}")
    summary=next((dict(kv.split("=") for kv in line.split()) for line in lines if line.startswith("batch=")),None)
    if summary is None:
        raise RuntimeError("missing transport summary")
    if expect and (int(summary["ok"])!=count or int(summary["corrupt"])):
        raise RuntimeError(f"{kind} transfer failed")
    if not expect and int(summary["ok"]):
        raise RuntimeError("failure injection did not prevent exchange")


def join(board):
    for attempt in range(3):
        try:
            board.cmd("join")
            return
        except RuntimeError:
            if attempt == 2:
                raise
            time.sleep(1)
            board.cmd("scan")
