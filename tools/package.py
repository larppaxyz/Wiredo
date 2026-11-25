"""Package the PlatformIO outputs as a merged ESP32 image at offset zero."""
import hashlib
import pathlib
import subprocess
import sys
import shutil

root = pathlib.Path(__file__).resolve().parents[1]
image = root / "firmware/Wiredo-2.16.bin"
build = pathlib.Path(".pio/build/wiredo")
image.parent.mkdir(exist_ok=True)
subprocess.run([
    sys.executable, "-m", "esptool", "--chip", "esp32", "merge-bin",
    "-o", str(image), "--flash-mode", "dio", "--flash-freq", "40m",
    "--flash-size", "4MB",
    "0x1000", str(build / "bootloader.bin"),
    "0x8000", str(build / "partitions.bin"),
    "0xe000", ".pio-core/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin",
    "0x10000", str(build / "firmware.bin"),
], cwd=root, check=True)
app = image.with_name(image.stem + "-app.bin")
shutil.copyfile(root / build / "firmware.bin", app)
checksums = "".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  firmware/{p.name}\n" for p in (image,app))
(image.parent / "SHA256SUMS").write_text(checksums)
