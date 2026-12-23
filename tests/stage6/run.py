"""Run the Auto, watchdog and HC-12 tests in a VS Developer shell (cl) or with a C++17 compiler."""
import shutil
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROJECT = HERE.parents[1] / "src" / "HC-12 base" / "HC-12"


def run(directory, target, *flags):
    source = HERE / (target + ".cpp")
    include = PROJECT / target / "main"
    binary = directory / (target + ".exe")
    if shutil.which("cl"):
        args = ["cl", "/nologo", "/EHsc", "/std:c++17", "/I.", f"/I{include}",
                *[f"/D{flag}" for flag in flags], str(source), f"/Fe:{binary}"]
    else:
        args = ["c++", "-std=c++17", "-I.", f"-I{include}", *[f"-D{flag}" for flag in flags],
                str(source), "-o", str(binary)]
    subprocess.run(args, cwd=directory, check=True)
    subprocess.run([str(binary)], cwd=directory, check=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        # Keep host-only headers and binaries out of the Arduino sketch.
        shutil.copyfile(HERE / "mock.h", folder / "Arduino.h")
        for stub in ["SoftwareSerial.h", "EEPROM.h", "avr/wdt.h", "avr/pgmspace.h", "util/atomic.h"]:
            header = folder / stub
            header.parent.mkdir(exist_ok=True)
            header.write_text("#define ATOMIC_BLOCK(x) if(true)\n" if "atomic" in stub else "")
        for panel in [1, 2]:
            run(folder, "master", f"PANEL_ID={panel}")
        for stand in [7, 2]:
            run(folder, "slave", f"STAND_ID={stand}")

        run(folder, "slave", "STAND_ID=7", "RELAY_SERVICE_STAND=7")
