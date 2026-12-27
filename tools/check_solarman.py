"""Reads through the logger's network server with ha-solarman's own code. Run by tools/update_definitions.sh.

  python3 check_solarman.py HA_SOLARMAN_CHECKOUT
"""
import asyncio, inspect, sys, tempfile, types
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tests"))
import gateway_host

ROOT = Path(sys.argv[1])


class Anything(types.ModuleType):
    """Stands in for Home Assistant, which is imported but not needed here."""
    def __getattr__(self, name):
        if name.startswith("__"):
            raise AttributeError(name)
        return type(name, (Exception,), {})


for name in ("aiofiles", "aiohttp", "voluptuous", "homeassistant", "homeassistant.util", "homeassistant.helpers",
             "homeassistant.helpers.device_registry", "homeassistant.const"):
    sys.modules[name] = Anything(name)
package = types.ModuleType("solarman")
package.__path__ = [str(ROOT / "custom_components" / "solarman")]
sys.modules["solarman"] = package
from solarman.pysolarman import Solarman
from solarman.pysolarman.umodbus.exceptions import IllegalFunctionError


async def check(host, transport, port, serial):
    client = Solarman("127.0.0.1", port, transport, serial, 1, 5)
    for count in (1, 60, 125):
        assert await client.execute(3, 0x1000, count=count) == list(range(0x1000, 0x1000 + count))
    for code, data in ((6, 1), (16, [0] * 6)):
        try:
            await client.execute(code, 0x1187, data=data)
        except IllegalFunctionError:
            continue
        raise SystemExit(f"function {code} was not refused")
    for i in range(100):
        assert await client.execute(3, 0x1000 + i, count=5) == list(range(0x1000 + i, 0x1005 + i))
    if transport == "tcp":
        assert client.serial == (serial or 0x80000001), client.serial
    await client.close()
    print("ok   transport", transport, "port", port, "serial", serial)


async def main():
    print("using", inspect.getfile(Solarman))
    with tempfile.TemporaryDirectory() as folder:
        host = gateway_host.Host(gateway_host.build(folder))
        await check(host, "tcp", host.solarman, 0)
        await check(host, "tcp", host.solarman, 2712345678)
        await check(host, "modbus_tcp", host.modbus, 0)
        await check(host, "modbus_tcp", host.solarman, 0)
        codes, units = host.stop()
        assert codes <= {3, 4} and not units, (codes, units)
        print("ok   the inverter saw only functions", sorted(codes))


asyncio.run(main())
