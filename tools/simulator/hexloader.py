"""Intel HEX 加载器。

支持记录类型：00 数据、01 EOF、02 段地址（×16）、03 CPU 起始地址
（仅记录，不改变复位行为）、04 线性地址（×65536）、05 起始地址。
校验每条记录的累加和；地址落在 64 KiB 代码空间之外的记录报错。
"""

from __future__ import annotations


class HexError(ValueError):
    pass


def parse_hex(text: str) -> tuple[bytearray, int | None]:
    """解析 Intel HEX 文本，返回 (64 KiB 代码映像, 起始地址或 None)。"""
    code = bytearray([0xFF] * 0x10000)  # 未编程 Flash 读作 0xFF
    base = 0
    start_addr: int | None = None
    seen_eof = False
    for lineno, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        if not line:
            continue
        if not line.startswith(":"):
            raise HexError(f"line {lineno}: record does not start with ':'")
        try:
            rec = bytes.fromhex(line[1:])
        except ValueError as exc:
            raise HexError(f"line {lineno}: invalid hex digits") from exc
        if len(rec) < 5:
            raise HexError(f"line {lineno}: record too short")
        count, addr, rectype = rec[0], (rec[1] << 8) | rec[2], rec[3]
        data = rec[4:4 + count]
        if len(data) != count:
            raise HexError(f"line {lineno}: byte count mismatch")
        if (sum(rec) & 0xFF) != 0:
            raise HexError(f"line {lineno}: checksum error")
        if seen_eof:
            raise HexError(f"line {lineno}: record after EOF")
        if rectype == 0x00:  # data
            full = base + addr
            if full + count > 0x10000:
                raise HexError(f"line {lineno}: data beyond 64 KiB code space")
            code[full:full + count] = data
        elif rectype == 0x01:  # EOF
            seen_eof = True
        elif rectype == 0x02:  # extended segment address
            if count != 2:
                raise HexError(f"line {lineno}: type 02 needs 2 data bytes")
            base = ((data[0] << 8) | data[1]) << 4
        elif rectype == 0x03:  # CPU start address
            if count != 4:
                raise HexError(f"line {lineno}: type 03 needs 4 data bytes")
            start_addr = (data[0] << 8 | data[1]) | ((data[2] << 8 | data[3]) << 16)
        elif rectype == 0x04:  # extended linear address
            if count != 2:
                raise HexError(f"line {lineno}: type 04 needs 2 data bytes")
            base = ((data[0] << 8) | data[1]) << 16
        elif rectype == 0x05:  # start linear address
            if count != 4:
                raise HexError(f"line {lineno}: type 05 needs 4 data bytes")
            start_addr = int.from_bytes(data, "big")
        else:
            raise HexError(f"line {lineno}: unsupported record type {rectype:#04x}")
    return code, start_addr


def load_hex(path: str) -> tuple[bytearray, int | None]:
    with open(path, "r", encoding="ascii") as fh:
        return parse_hex(fh.read())
