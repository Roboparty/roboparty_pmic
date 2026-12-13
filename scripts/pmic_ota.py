#!/usr/bin/env python3
"""PMIC firmware utilities: merge, inspect and flash firmware images.

Subcommands:
    merge  - merge Intel HEX images (boot + application)
    info   - print size, CRC32 and SHA-256 of a firmware image
    layout - print and verify the per-board flash partition tables
    stm32  - stream an application to the STM32F103 USART3 bootloader
    esp32  - upload an ESP32 image over CH340
"""

import argparse
import hashlib
import re
import struct
import sys
import time
import zlib
from pathlib import Path

APP_START = 0x08001000
APP_END = 0x0800FC00
STM32_CHUNK = 64


# --------------------------------------------------------------------------
# Intel HEX merge
# --------------------------------------------------------------------------

def parse_hex(path):
    memory = {}
    base = 0
    with open(path, "r", encoding="ascii") as stream:
        for line in stream:
            line = line.strip()
            if not line.startswith(":"):
                continue
            raw = bytes.fromhex(line[1:])
            size = raw[0]
            address = (raw[1] << 8) | raw[2]
            record_type = raw[3]
            data = raw[4:4 + size]
            if record_type == 0:
                for offset, value in enumerate(data):
                    memory[base + address + offset] = value
            elif record_type == 2:
                base = ((data[0] << 8) | data[1]) << 4
            elif record_type == 4:
                base = ((data[0] << 8) | data[1]) << 16
            elif record_type == 1:
                break
    return memory


def hex_record(record_type, address, data):
    body = bytes([len(data), (address >> 8) & 0xFF, address & 0xFF, record_type]) + data
    checksum = (-sum(body)) & 0xFF
    return ":" + body.hex().upper() + f"{checksum:02X}"


def merge_hex(inputs, output):
    merged = {}
    for path in inputs:
        for address, value in parse_hex(path).items():
            if address in merged:
                raise ValueError(f"overlap at 0x{address:08X}")
            merged[address] = value
    if not merged:
        raise ValueError("no data records found")

    addresses = sorted(merged)
    lines = []
    upper = None
    index = 0
    while index < len(addresses):
        start = addresses[index]
        chunk = []
        while (
            index < len(addresses)
            and addresses[index] == start + len(chunk)
            and len(chunk) < 16
        ):
            chunk.append(merged[addresses[index]])
            index += 1
        current_upper = start >> 16
        if current_upper != upper:
            lines.append(hex_record(4, 0, bytes([(current_upper >> 8) & 0xFF, current_upper & 0xFF])))
            upper = current_upper
        lines.append(hex_record(0, start & 0xFFFF, bytes(chunk)))
    lines.append(":00000001FF")

    with open(output, "w", encoding="ascii") as stream:
        stream.write("\n".join(lines) + "\n")
    print(f"merged {len(addresses)} bytes: 0x{addresses[0]:08X}-0x{addresses[-1]:08X}")


def cmd_merge(args):
    merge_hex(args.inputs, args.output)
    return 0


# --------------------------------------------------------------------------
# Image inspection
# --------------------------------------------------------------------------

def cmd_info(args):
    data = Path(args.image).read_bytes()
    print(f"file   : {args.image}")
    print(f"size   : {len(data)} bytes")
    print(f"crc32  : 0x{zlib.crc32(data) & 0xFFFFFFFF:08X}")
    print(f"sha256 : {hashlib.sha256(data).hexdigest()}")
    if args.stm32:
        validate_image(data)
        print("layout : STM32F103 application at 0x08001000 (valid)")
    return 0


# --------------------------------------------------------------------------
# Flash partition tables
# --------------------------------------------------------------------------

BOARDS_DIR = Path(__file__).resolve().parents[1] / "boards"
INTERNAL_FLASH_END = {
    "gd32f503_pmic": 0x08080000,
    "stm32f103_pmic": 0x08010000,
    "stm32f103_charger": 0x08010000,
}
W25Q128_SIZE = 16 * 1024 * 1024


def parse_number(text):
    match = re.fullmatch(r"(0x[0-9a-fA-F]+|\d+)\s*([KMG]?)B?",
                         text.strip().rstrip("UuLl"), re.IGNORECASE)
    if not match:
        raise ValueError(f"cannot parse number {text!r}")
    value = int(match.group(1), 0)
    unit = (match.group(2) or "").upper()
    if unit:
        value <<= {"K": 10, "M": 20, "G": 30}[unit]
    return value


def read_partition_csv(path):
    rows = []
    for line in Path(path).read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        cells = [cell.strip() for cell in line.split(",")]
        if len(cells) < 4:
            raise ValueError(f"{path}: malformed partition row {line!r}")
        rows.append({
            "name": cells[0],
            "area": cells[1],
            "offset": parse_number(cells[2]),
            "size": parse_number(cells[3]),
            "note": ", ".join(cells[4:]) if len(cells) > 4 else "",
        })
    if not rows:
        raise ValueError(f"{path}: no partition rows")
    return rows


def read_idf_partition_csv(path):
    """ESP-IDF layout: name,type,subtype,offset,size[,flags]."""
    rows = []
    for line in Path(path).read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        cells = [cell.strip() for cell in line.split(",")]
        if len(cells) < 5:
            raise ValueError(f"{path}: malformed partition row {line!r}")
        rows.append({
            "name": cells[0],
            "area": f"{cells[1]}/{cells[2]}",
            "offset": parse_number(cells[3]),
            "size": parse_number(cells[4]),
            "note": ",".join(cells[5:]) if len(cells) > 5 else "",
        })
    if not rows:
        raise ValueError(f"{path}: no partition rows")
    return rows


def read_linker_memory(path):
    regions = {}
    pattern = re.compile(
        r"^\s*(\w+)\s*\(\w+\)\s*:\s*ORIGIN\s*=\s*([^,]+),\s*LENGTH\s*=\s*([^\n,]+)",
        re.MULTILINE)
    for match in pattern.finditer(Path(path).read_text()):
        regions[match.group(1)] = (parse_number(match.group(2)),
                                   parse_number(match.group(3)))
    return regions


def read_define_values(path, name):
    values = []
    for line in Path(path).read_text().splitlines():
        match = re.match(rf"\s*#define\s+{name}\s+(.+)$", line)
        if not match:
            continue
        expression = match.group(1).split("//")[0].strip().strip("()")
        expression = expression.replace("U", "").replace("u", "")
        values.append(int(eval(expression, {"__builtins__": {}}, {})))  # noqa: S307
    if not values:
        raise ValueError(f"{path}: {name} is not defined")
    return values


def expect_partition(by_name, name, offset, size, label, errors):
    row = by_name.get(name)
    if row is None:
        errors.append(f"{label}: missing {name!r} row")
        return
    if (row["offset"], row["size"]) != (offset, size):
        errors.append(
            f"{label}: {name} csv 0x{row['offset']:08X}+0x{row['size']:X} "
            f"!= code 0x{offset:08X}+0x{size:X}")


def check_flash_map(rows, area, end, label, errors):
    cursor = None
    for row in sorted((r for r in rows if r["area"] == area),
                      key=lambda r: r["offset"]):
        if cursor is None:
            cursor = row["offset"]
        if row["offset"] != cursor:
            errors.append(f"{label}: {row['name']} starts at 0x{row['offset']:08X},"
                          f" expected 0x{cursor:08X}")
        cursor = row["offset"] + row["size"]
    if cursor is None:
        errors.append(f"{label}: no {area} partitions")
    elif cursor != end:
        errors.append(f"{label}: {area} ends at 0x{cursor:08X}, expected 0x{end:08X}")


def check_gd32_partitions(rows, errors):
    board = BOARDS_DIR / "gd32f503_pmic"
    header = board / "ota_partition.h"
    by_name = {row["name"]: row for row in rows}
    for name, prefix in (("boot", "GD32_BOOT"), ("app", "GD32_APP"),
                         ("staging", "GD32_STAGING"), ("config", "GD32_CONFIG")):
        expect_partition(by_name, name,
                         read_define_values(header, f"{prefix}_START")[0],
                         read_define_values(header, f"{prefix}_SIZE")[0],
                         "gd32f503_pmic", errors)
    for name, path in (("app", board / "linker_scripts" / "link.ld"),
                       ("boot", board / "bootloader" / "link.ld")):
        region = read_linker_memory(path).get("FLASH")
        if region is None:
            errors.append(f"gd32f503_pmic: {name} has no FLASH region")
            continue
        expect_partition(by_name, name, region[0], region[1], "gd32f503_pmic", errors)
    config = by_name.get("config")
    if config and config["offset"] not in read_define_values(
            board / "app" / "inc" / "app_config.h", "CFG_FLASH_ADDR"):
        errors.append("gd32f503_pmic: config offset != CFG_FLASH_ADDR")
    check_flash_map(rows, "internal_flash", INTERNAL_FLASH_END["gd32f503_pmic"],
                    "gd32f503_pmic", errors)


def check_stm32_partitions(board_name, rows, errors):
    board = BOARDS_DIR / board_name
    by_name = {row["name"]: row for row in rows}
    for name, path in (("app", board / "linker_scripts" / "link.ld"),
                       ("boot", board / "bootloader" / "link.ld")):
        region = read_linker_memory(path).get("FLASH")
        if region is None:
            errors.append(f"{board_name}: {name} has no FLASH region")
            continue
        expect_partition(by_name, name, region[0], region[1], board_name, errors)
    config = by_name.get("config")
    if config is None:
        errors.append(f"{board_name}: missing 'config' row")
    else:
        if config["offset"] not in read_define_values(
                board / "app" / "inc" / "app_config.h", "CFG_FLASH_ADDR"):
            errors.append(f"{board_name}: config offset != CFG_FLASH_ADDR")
        if config["size"] != 0x400:
            errors.append(f"{board_name}: config must be one 1 KiB page")
    payload_offset = read_define_values(
        BOARDS_DIR.parent / "common" / "ota" / "inc" / "ota.h",
        "OTA_PAYLOAD_OFFSET")[0]
    expect_partition(by_name, "ota_meta", 0, payload_offset, board_name, errors)
    payload = by_name.get("ota_payload")
    if payload is None:
        errors.append(f"{board_name}: missing 'ota_payload' row")
    else:
        expect_partition(by_name, "ota_payload", payload_offset,
                         W25Q128_SIZE - payload_offset, board_name, errors)
    check_flash_map(rows, "internal_flash", INTERNAL_FLASH_END[board_name],
                    board_name, errors)
    check_flash_map(rows, "w25q128", W25Q128_SIZE, board_name, errors)


def check_nrf_partitions(rows, errors):
    by_name = {row["name"]: row for row in rows}
    expect_partition(by_name, "app", 0, 0x100000, "nrf5340_pmic", errors)
    expect_partition(by_name, "config", 0, 0x800, "nrf5340_pmic", errors)


def esp32_flash_size(board):
    """Read sdkconfig when present, else the committed sdkconfig.defaults."""
    for name in ("sdkconfig", "sdkconfig.defaults"):
        path = board / name
        if not path.is_file():
            continue
        for line in path.read_text().splitlines():
            match = re.match(r'\s*CONFIG_ESPTOOLPY_FLASHSIZE="(\w+)"', line)
            if match:
                return parse_number(match.group(1))
            match = re.match(r"\s*CONFIG_ESPTOOLPY_FLASHSIZE_(\d+MB)=y", line)
            if match:
                return parse_number(match.group(1))
    return 0


def check_esp32_partitions(board, rows, errors):
    flash = esp32_flash_size(board)
    if flash == 0:
        errors.append("esp32s3_pmic: CONFIG_ESPTOOLPY_FLASHSIZE is not set")
    names = {row["name"] for row in rows}
    for required in ("nvs", "otadata", "ota_0", "ota_1"):
        if required not in names:
            errors.append(f"esp32s3_pmic: missing {required!r} partition")
    cursor = 0
    for row in sorted(rows, key=lambda r: r["offset"]):
        if row["offset"] < cursor:
            errors.append(f"esp32s3_pmic: {row['name']} overlaps the previous partition")
        cursor = row["offset"] + row["size"]
    if flash and cursor > flash:
        errors.append(f"esp32s3_pmic: partitions end at 0x{cursor:08X}, "
                      f"above the {flash // 1024} KiB flash size")


def check_board_partitions(board_name):
    board = BOARDS_DIR / board_name
    path = board / "partitions.csv"
    rows = (read_idf_partition_csv(path) if board_name.startswith("esp32")
            else read_partition_csv(path))
    errors = []
    if board_name == "gd32f503_pmic":
        check_gd32_partitions(rows, errors)
    elif board_name.startswith("stm32f103"):
        check_stm32_partitions(board_name, rows, errors)
    elif board_name == "nrf5340_pmic":
        check_nrf_partitions(rows, errors)
    elif board_name.startswith("esp32"):
        check_esp32_partitions(board, rows, errors)
    return rows, errors


def cmd_layout(args):
    if args.boards:
        boards = args.boards
    else:
        boards = sorted(p.name for p in BOARDS_DIR.iterdir()
                        if (p / "partitions.csv").is_file())
    failures = 0
    for board_name in boards:
        try:
            rows, errors = check_board_partitions(board_name)
        except (OSError, ValueError) as exc:
            print(f"{board_name}: {exc}", file=sys.stderr)
            failures += 1
            continue
        print(f"[{board_name}]")
        for row in rows:
            print(f"  {row['name']:<12} {row['area']:<18} "
                  f"0x{row['offset']:08X} +0x{row['size']:08X}  {row['note']}")
        for error in errors:
            print(f"  error: {error}", file=sys.stderr)
        if errors:
            failures += 1
    if failures:
        print(f"partition check failed for {failures} board(s)", file=sys.stderr)
        return 1
    print("partition tables match the linker scripts and headers")
    return 0


# --------------------------------------------------------------------------
# STM32F103 serial bootloader
# --------------------------------------------------------------------------

def validate_image(data):
    if len(data) < 8 or len(data) > APP_END - APP_START:
        raise ValueError("application size exceeds the reserved Flash region")
    sp, pc = struct.unpack_from("<II", data)
    if not (0x20000000 <= sp <= 0x20005000 and sp % 4 == 0):
        raise ValueError("invalid STM32F103C8 initial stack pointer")
    if not (APP_START <= pc < APP_END and pc & 1):
        raise ValueError("image is not linked at 0x08001000")


def read_until(port, token, timeout):
    deadline = time.monotonic() + timeout
    received = bytearray()
    while time.monotonic() < deadline:
        received.extend(port.read(128))
        if token in received:
            return bytes(received)
        if len(received) > 512:
            received = received[-512:]
    raise TimeoutError(f"expected {token!r}, received {bytes(received)!r}")


def command(port, payload, expected, timeout):
    port.write(payload.encode("ascii"))
    port.flush()
    return read_until(port, expected.encode("ascii"), timeout)


def update(port, data, timeout, recover=False, uid=None):
    validate_image(data)
    if not recover:
        port.reset_input_buffer()
        response = command(port, "SN_GET:1;", "CHRG_SN:", timeout)
        match = re.search(rb"CHRG_SN:([0-9A-F]{24});", response)
        if not match:
            response += read_until(port, b";", timeout)
            match = re.search(rb"CHRG_SN:([0-9A-F]{24});", response)
        if not match:
            raise RuntimeError("PMIC UID response is incomplete")
        found = match.group(1).decode("ascii")
        if uid and found != uid.upper():
            raise RuntimeError(f"UID mismatch: expected {uid}, got {found}")
        print(f"PMIC UID: {found}")
        entry_reply = command(port, "OTA_ENTER:1;", "OTA_BOOT;", timeout)
        if b"OTA_BOOT:1;" not in entry_reply:
            read_until(port, b"OTA_BOOT:1;", timeout)
    else:
        port.reset_input_buffer()
        command(port, "OTA_PING:1;", "OTA_BOOT:1;", timeout)
        print("STM32 bootloader recovery mode confirmed")

    crc = zlib.crc32(data) & 0xFFFFFFFF
    command(port, f"OTA_BEGIN:{len(data)},{crc};", "OTA_READY;", timeout)
    for offset in range(0, len(data), STM32_CHUNK):
        block = data[offset:offset + STM32_CHUNK]
        command(port, f"OTA_DATA:{offset},{block.hex()};",
                f"OTA_ACK:{offset + len(block)};", timeout)
        if (offset // STM32_CHUNK) % 64 == 0:
            print(f"{offset + len(block)}/{len(data)} bytes", flush=True)
    command(port, "OTA_END:1;", "OTA_DONE;", max(timeout, 10.0))
    print(f"Written {len(data)} bytes, CRC32 {crc:08X}; bootloader reports OTA_DONE")


def cmd_stm32(args):
    if args.timeout <= 0 or (args.uid and not re.fullmatch(r"[0-9A-Fa-f]{24}", args.uid)):
        raise ValueError("timeout must be positive and UID must be 24 hex characters")
    data = Path(args.bin).read_bytes()
    validate_image(data)

    import serial
    with serial.serial_for_url(args.port, baudrate=115200, timeout=0.05,
                               write_timeout=args.timeout) as port:
        port.dtr = False
        port.rts = False
        update(port, data, args.timeout, args.recover, args.uid)
    return 0


# --------------------------------------------------------------------------
# ESP32 OTA over CH340
# --------------------------------------------------------------------------

def read_frame(port, timeout):
    deadline = time.time() + timeout
    data = bytearray()
    while time.time() < deadline:
        chunk = port.read(1)
        if not chunk:
            continue
        data += chunk
        if chunk == b";":
            text = data.decode(errors="replace").strip()
            data.clear()
            if text:
                return text
    return None


def wait_for(port, prefix, timeout):
    deadline = time.time() + timeout
    while time.time() < deadline:
        frame = read_frame(port, max(0.1, deadline - time.time()))
        if frame is None:
            continue
        print(frame)
        if frame.startswith(prefix):
            return frame
        if frame.startswith("OTA_ERR"):
            raise RuntimeError(frame)
    raise TimeoutError(prefix)


def esp32_send(port, command_text):
    port.write(command_text.encode())
    port.flush()


def cmd_esp32(args):
    data = Path(args.firmware).read_bytes()
    crc = zlib.crc32(data) & 0xFFFFFFFF
    print(f"image={len(data)} bytes crc32=0x{crc:08X}")

    import serial
    with serial.Serial(args.port, args.baud, timeout=0.05, write_timeout=2) as port:
        esp32_send(port, f"OTA_BEGIN:{len(data)},{crc};")
        wait_for(port, "OTA_READY", 30)

        offset = 0
        while offset < len(data):
            chunk = data[offset:offset + args.chunk]
            esp32_send(port, f"OTA_DATA:{offset},{chunk.hex().upper()};")
            wait_for(port, f"OTA_ACK:{offset + len(chunk)}", 5)
            offset += len(chunk)
            print(f"\r{offset}/{len(data)}", end="", flush=True)
        print()

        esp32_send(port, "OTA_END;")
        wait_for(port, "OTA_DONE", 30)

    print("ESP32 OTA done")
    return 0


# --------------------------------------------------------------------------

def build_parser():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)

    merge = sub.add_parser("merge", help="merge Intel HEX images")
    merge.add_argument("-o", "--output", required=True)
    merge.add_argument("inputs", nargs="+")
    merge.set_defaults(func=cmd_merge)

    info = sub.add_parser("info", help="print image size / CRC32 / SHA-256")
    info.add_argument("image")
    info.add_argument("--stm32", action="store_true",
                      help="also validate the STM32F103 application layout")
    info.set_defaults(func=cmd_info)

    stm32 = sub.add_parser("stm32", help="flash the STM32F103 over USART3")
    stm32.add_argument("--port", required=True)
    stm32.add_argument("--bin", required=True)
    stm32.add_argument("--uid", help="expected 24-character chip UID")
    stm32.add_argument("--recover", action="store_true",
                       help="start at the bootloader after an interrupted update")
    stm32.add_argument("--timeout", type=float, default=3.0)
    stm32.set_defaults(func=cmd_stm32)

    layout = sub.add_parser("layout", help="print and verify flash partition tables")
    layout.add_argument("boards", nargs="*",
                        help="board names (default: every board with partitions.csv)")
    layout.set_defaults(func=cmd_layout)

    esp32 = sub.add_parser("esp32", help="flash the ESP32 over CH340")
    esp32.add_argument("port")
    esp32.add_argument("firmware")
    esp32.add_argument("--baud", type=int, default=115200)
    esp32.add_argument("--chunk", type=int, default=96)
    esp32.set_defaults(func=cmd_esp32)

    return parser


def main(argv=None):
    args = build_parser().parse_args(argv)
    try:
        return args.func(args)
    except (OSError, RuntimeError, TimeoutError, ValueError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
