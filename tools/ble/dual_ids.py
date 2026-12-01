"""Session identifiers of the concurrent BLE bench; no hardware or Windows dependencies."""
import secrets
import uuid

# Attribute order must match the firmware's enum in firmware/waveshare/main/ble_dual.c.
NAMES = ("service", "rx", "tx", "info", "hello", "nosub", "elm_rx", "elm_tx",
         "ph_service", "ph_rx", "ph_tx", "ph_info", "ph_nosub", "time_service", "time_value")


def dual_uuids():
    """A random service identifier for this run; the low 16 bits of the first group select the attribute."""
    base = secrets.randbits(128) & ~(0xFFFF << 96)
    return {name: uuid.UUID(int=base | index << 96) for index, name in enumerate(NAMES)}
