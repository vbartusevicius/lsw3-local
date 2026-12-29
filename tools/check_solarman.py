"""Reads and writes through the logger's network server with ha-solarman's own code. Run by tools/update_definitions.sh.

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


async def check(host, transport, port, serial, may_write=False):
    client = Solarman("127.0.0.1", port, transport, serial, 1, 5)
    for count in (1, 60, 125):
        assert await client.execute(3, 0x1000, count=count) == list(range(0x1000, 0x1000 + count))
    for code, data in ((6, 1), (16, [0] * 6)):
        try:
            await client.execute(code, 0x3000, data=data)
        except IllegalFunctionError:
            assert not may_write, f"function {code} was refused"
        else:
            assert may_write, f"function {code} was not refused"
    if may_write:
        await client.execute(16, 0x3000, data=list(range(19)))      # its longest one: the rules of a schedule
        assert await client.execute(3, 0x3000, count=19) == list(range(19))
    for i in range(100):
        assert await client.execute(3, 0x1000 + i, count=5) == list(range(0x1000 + i, 0x1005 + i))
    if transport == "tcp":
        assert client.serial == (serial or 0x80000001), client.serial
    await client.close()
    print("ok   transport", transport, "port", port, "serial", serial, "writes" if may_write else "reads only")


async def main():
    print("using", inspect.getfile(Solarman))
    with tempfile.TemporaryDirectory() as folder:
        program = gateway_host.build(folder)
        host = gateway_host.Host(program)
        await check(host, "tcp", host.solarman, 0)
        await check(host, "tcp", host.solarman, 2712345678)
        await check(host, "modbus_tcp", host.modbus, 0)
        await check(host, "modbus_tcp", host.solarman, 0)
        codes, units = host.stop()
        assert codes <= {3, 4} and not units, (codes, units)
        host = gateway_host.Host(program)
        host.tell("access write")
        await check(host, "tcp", host.solarman, 0, True)
        await check(host, "modbus_tcp", host.modbus, 0, True)
        assert {6, 16} <= host.stop()[0]
        print("ok   while only reading was allowed, the inverter saw only functions", sorted(codes))


asyncio.run(main())
