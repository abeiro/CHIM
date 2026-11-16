"""Builds the records behind the Follow and Wait companion orders, in one of two plugins.

Consolidated mode (--base) writes CHIM.esp: the repository's CHIM.esp, with every one of its own
records kept byte for byte, plus the four order records at free light-plugin IDs. Legacy mode
(--legacy) writes CHIM_CompanionOrders.esp exactly as earlier builds did, so saves made with it
keep their records. chim.dll uses the legacy set while CHIM_CompanionOrders.esp is loaded, and
the consolidated set otherwise.

The order records are new and owned by CHIM. They override no Skyrim.esm record, add no script,
faction, actor or dialogue, and change nothing until chim.dll fills the quest alias:

  Record            Type  Legacy  CHIM.esp
  CHIM_OrderMode    GLOB  0x800   0x802   0 = no order, 1 = follow, 2 = wait. chim.dll sets it.
  CHIM_OrderFollow  PACK  0x801   0x803   Follow the player. Runs only while CHIM_OrderMode is 1.
  CHIM_OrderWait    PACK  0x802   0x804   Stay within 64 units of the Wait point. Runs only while CHIM_OrderMode is 2.
  CHIM_OrderQuest   QUST  0x803   0x805   Alias 0 "OrderedActor" (optional, actors only) carries both packages.
                                          Alias 1 "WaitPoint" (optional) holds the marker the Wait package uses.

Both packages also require that the actor is not in combat and not in a scene. Their procedure
trees are copied from two stock Skyrim.esm packages, so the user's own Skyrim.esm is read at build
time and the generated plugin is not kept in the repository:

  HowlSummonedWolfFollowPlayer    (0010ACD1) for Follow, with follow distances 96 and 192 units.
  DefaultHoldPositionCurrentLoc64 (000A6854) for Wait, with its location changed to alias 1.

Each template must have exactly the known payload (SHA-256 below); any other Skyrim.esm stops the
build. The template's general and interrupt flags are cleared, its schedule becomes "any time",
and the copied package is owned by CHIM_OrderQuest. Before the plugin is written, it is parsed
again and every record and every safety-bearing field is checked; in consolidated mode every
record of the base CHIM.esp must also be present unchanged, and only the HEDR record count and
next object ID of the header may differ. Any difference stops the build. The same inputs always
give the same bytes. The base file is only read, never written.

Usage: python build_companion_orders.py <Skyrim.esm> <output .esp> (--base <CHIM.esp> | --legacy)
"""
import argparse
import hashlib
import mmap
from pathlib import Path
import struct
from typing import NamedTuple
import zlib


class RecordSet(NamedTuple):
    # The FormIDs of the four order records in one plugin (master index 01: Skyrim.esm only).
    plugin: str
    mode: int
    follow: int
    wait: int
    quest: int


LEGACY = RecordSet("CHIM_CompanionOrders.esp", 0x01000800, 0x01000801, 0x01000802, 0x01000803)
CONSOLIDATED = RecordSet("CHIM.esp", 0x01000802, 0x01000803, 0x01000804, 0x01000805)
LEGACY_NEXT_OBJECT_ID = 0x804
FOLLOW_TEMPLATE = 0x0010ACD1
WAIT_TEMPLATE = 0x000A6854
# SHA-256 of each template's uncompressed record data, as the Skyrim.esm of Skyrim SE 1.6 has it.
TEMPLATE_SHA256 = {
    FOLLOW_TEMPLATE: "783b5b4ee0cfdfa494aa77a106fce586ee4424157f8cae6d13336c3e8dcbcaf4",
    WAIT_TEMPLATE: "e3436a17452b56dc86ad47a9e1405b8cf55e3d74715903ea36c8420d86c2119c",
}
HOLD_RADIUS = 64
FOLLOW_DISTANCES = (96.0, 192.0)
# Condition functions: GetGlobalValue, IsInCombat and IsInScene.
GET_GLOBAL_VALUE = 74
IS_IN_COMBAT = 289
IS_IN_SCENE = 590
# Alias flags: optional (0x2) and matching actors only (0x40000).
ACTOR_ALIAS_FLAGS = 0x00040002
MARKER_ALIAS_FLAGS = 0x00000002
COMPRESSED = 0x00040000
# The header flag of a light plugin, whose own records must use local IDs 0x800 to 0xFFF.
LIGHT_PLUGIN = 0x00000200
LIGHT_ID_LIMIT = 0x1000
ANY_TIME = bytes.fromhex("ffff00ffff00000000000000")
# The fields a generated package may hold; anything else (scripts, idles, combat style) is refused.
PACKAGE_FIELDS = {b"EDID", b"PKDT", b"PSDT", b"CTDA", b"QNAM", b"PKCU", b"ANAM", b"PTDA", b"PLDT", b"CNAM",
                  b"UNAM", b"XNAM", b"POBA", b"POEA", b"POCA", b"INAM", b"PDTO"}


def field(tag, value):
    # One subrecord: tag, 16-bit size, data.
    return struct.pack("<4sH", tag, len(value)) + value


def text(tag, value):
    # A zero-terminated ASCII string subrecord.
    return field(tag, value.encode("ascii") + b"\0")


def record(tag, form_id, payload):
    # One uncompressed record with form version 44, as Skyrim Special Edition writes them.
    return struct.pack("<4sIIIIHH", tag, len(payload), 0, form_id, 0, 44, 0) + payload


def group(tag, payload):
    # One top-level group of records of a single type.
    return struct.pack("<4sI4sIII", b"GRUP", 24 + len(payload), tag, 0, 0, 0) + payload


def fields(data):
    # Splits a record's data into its subrecords. Oversized fields are not expected here.
    offset = 0
    while offset < len(data):
        tag, size = struct.unpack_from("<4sH", data, offset)
        offset += 6
        if tag == b"XXXX" or offset + size > len(data):
            raise ValueError("Unexpected field encoding")
        yield tag, data[offset:offset + size]
        offset += size


def stock_packages(master):
    # Reads the two template packages from the top-level PACK group of Skyrim.esm.
    wanted = set(TEMPLATE_SHA256)
    packages = {}
    with master.open("rb") as file, mmap.mmap(file.fileno(), 0, access=mmap.ACCESS_READ) as data:
        offset = 0
        while offset < len(data):
            tag, size, label = struct.unpack_from("<4sI4s", data, offset)
            if tag == b"GRUP" and label == b"PACK":
                end = offset + size
                offset += 24
                while offset < end:
                    tag, size, flags, form_id = struct.unpack_from("<4sIII", data, offset)
                    if tag != b"PACK":
                        raise ValueError("Unexpected stock package group layout")
                    if form_id in wanted:
                        if form_id in packages:
                            raise ValueError(f"Stock package {form_id:08X} appears twice")
                        payload = data[offset + 24:offset + 24 + size]
                        if flags & COMPRESSED:
                            payload = zlib.decompress(payload[4:])
                        if hashlib.sha256(payload).hexdigest() != TEMPLATE_SHA256[form_id]:
                            raise ValueError(f"Stock package {form_id:08X} differs from the known template")
                        packages[form_id] = list(fields(payload))
                    offset += 24 + size
                break
            offset += size if tag == b"GRUP" else size + 24
    if set(packages) != wanted:
        raise ValueError("The stock Follow or Hold package is missing from Skyrim.esm")
    return packages


def condition(function, param=0, comparison=0.0):
    # "function(param) == comparison", run on the package's actor.
    return field(b"CTDA", struct.pack("<If6I", 0, comparison, function, param, 0, 0, 0, 0xFFFFFFFF))


def gates(ids, mode):
    # The three conditions every generated package has, in this order.
    return [condition(GET_GLOBAL_VALUE, ids.mode, float(mode))[6:], condition(IS_IN_COMBAT)[6:], condition(IS_IN_SCENE)[6:]]


def package(stock, ids, name, mode, wait):
    # A copy of a stock package owned by the order quest and gated on the order mode.
    output = text(b"EDID", name)
    follow_distance = iter(FOLLOW_DISTANCES)
    for tag, value in stock[1:]:
        if tag == b"PKDT":
            neutral = bytearray(value)
            neutral[0:4] = bytes(4)
            neutral[8:10] = bytes(2)
            value = bytes(neutral)
        elif tag == b"PSDT":
            value = ANY_TIME
        elif tag == b"PLDT" and wait:
            value = struct.pack("<III", 8, 1, HOLD_RADIUS)
        elif tag == b"CNAM" and not wait and len(value) == 4:
            value = struct.pack("<f", next(follow_distance))
        output += field(tag, value)
        if tag == b"PSDT":
            output += b"".join(field(b"CTDA", gate) for gate in gates(ids, mode))
            output += field(b"QNAM", struct.pack("<I", ids.quest))
    return output


def alias(number, name, flags, *packages):
    # One reference alias; the packages are the alias's own AI packages (ALPC).
    return (field(b"ALST", struct.pack("<I", number)) + text(b"ALID", name)
            + field(b"FNAM", struct.pack("<I", flags))
            + b"".join(field(b"ALPC", struct.pack("<I", value)) for value in packages)
            + field(b"VTCK", bytes(4)) + field(b"ALED", b""))


def order_records(stock, ids):
    # The four order records with the FormIDs of ids, as whole records keyed by group label.
    mode = text(b"EDID", "CHIM_OrderMode") + field(b"FNAM", b"f") + field(b"FLTV", bytes(4))
    quest = (text(b"EDID", "CHIM_OrderQuest") + field(b"DNAM", struct.pack("<HBBII", 8, 10, 0, 0, 0))
             + field(b"NEXT", b"") + field(b"ANAM", struct.pack("<I", 2))
             + alias(0, "OrderedActor", ACTOR_ALIAS_FLAGS, ids.follow, ids.wait)
             + alias(1, "WaitPoint", MARKER_ALIAS_FLAGS))
    return {
        b"GLOB": record(b"GLOB", ids.mode, mode),
        b"PACK": (record(b"PACK", ids.follow, package(stock[FOLLOW_TEMPLATE], ids, "CHIM_OrderFollow", 1, wait=False))
                  + record(b"PACK", ids.wait, package(stock[WAIT_TEMPLATE], ids, "CHIM_OrderWait", 2, wait=True))),
        b"QUST": record(b"QUST", ids.quest, quest),
    }


def build_legacy(stock):
    # CHIM_CompanionOrders.esp exactly as earlier builds wrote it; every value is fixed.
    header = field(b"HEDR", struct.pack("<fII", 1.7, 7, LEGACY_NEXT_OBJECT_ID))
    header += text(b"CNAM", "Dwemer Dynamics")
    header += text(b"SNAM", "CHIM companion orders: owned Follow and Wait packages.")
    header += text(b"MAST", "Skyrim.esm") + field(b"DATA", bytes(8))
    owned = order_records(stock, LEGACY)
    return (record(b"TES4", 0, header) + group(b"GLOB", owned[b"GLOB"])
            + group(b"PACK", owned[b"PACK"]) + group(b"QUST", owned[b"QUST"]))


def parse(plugin):
    # Splits a plugin into its header record and its top-level groups. Each group is
    # (label, the raw 24-byte group header, [(type, FormID, raw record bytes, fields)]).
    def take(offset):
        tag, size, flags, form_id = struct.unpack_from("<4sIII", plugin, offset)
        end = offset + 24 + size
        if flags & COMPRESSED or end > len(plugin):
            raise ValueError("Unexpected compressed or truncated record")
        return (tag, form_id, plugin[offset:end], list(fields(plugin[offset + 24:end]))), end

    header, offset = take(0)
    if header[0] != b"TES4" or [value for name, value in header[3] if name == b"MAST"] != [b"Skyrim.esm\0"]:
        raise ValueError("The plugin header differs")
    groups = []
    while offset < len(plugin):
        kind, size, label, group_type = struct.unpack_from("<4sI4sI", plugin, offset)
        end = offset + size
        if kind != b"GRUP" or group_type != 0 or end > len(plugin) or label in [name for name, _, _ in groups]:
            raise ValueError("Unexpected top-level layout")
        entries, group_header, offset = [], plugin[offset:offset + 24], offset + 24
        while offset < end:
            entry, offset = take(offset)
            if entry[0] != label:
                raise ValueError("Unexpected record layout")
            entries.append(entry)
        if offset != end:
            raise ValueError("A group overruns its size")
        groups.append((label, group_header, entries))
    return header, groups


def records(plugin, ids, extra=None):
    # Parses the plugin into {FormID: (type, fields)}; it must hold exactly the four order records
    # of ids and the records of extra ({FormID: type}), each once.
    _, groups = parse(plugin)
    found = {}
    for _, _, entries in groups:
        for tag, form_id, _, values in entries:
            if form_id in found:
                raise ValueError(f"FormID {form_id:08X} appears twice")
            found[form_id] = (tag, values)
    expected = dict(extra or {})
    expected.update({ids.mode: b"GLOB", ids.follow: b"PACK", ids.wait: b"PACK", ids.quest: b"QUST"})
    if {form_id: tag for form_id, (tag, _) in found.items()} != expected:
        raise ValueError(f"{ids.plugin} must hold exactly the expected records")
    return found


def header_counts(header):
    # The HEDR values (version, number of records and groups, next object ID) and their offset.
    raw = header[2]
    offset = raw.index(b"HEDR\x0c\x00", 24)
    if [value for name, value in header[3] if name == b"HEDR"] != [raw[offset + 6:offset + 18]]:
        raise ValueError("The plugin header has no single HEDR")
    return struct.unpack_from("<fII", raw, offset + 6), offset + 6


def build_consolidated(stock, base):
    # CHIM.esp: the base plugin's records unchanged, the order records added to the matching
    # groups (GLOB first, PACK right after QUST, as the game's group order has them).
    header, groups = parse(base)
    (_, count, next_id), hedr = header_counts(header)
    base_ids = {form_id for _, _, entries in groups for _, form_id, _, _ in entries}
    labels = [label for label, _, _ in groups]
    if not struct.unpack_from("<I", header[2], 8)[0] & LIGHT_PLUGIN:
        raise ValueError("The base CHIM.esp is no longer a light plugin")
    if count != len(groups) + len(base_ids):
        raise ValueError("The base CHIM.esp header count does not match its records")
    owned = [CONSOLIDATED.mode, CONSOLIDATED.follow, CONSOLIDATED.wait, CONSOLIDATED.quest]
    if base_ids & set(owned) or next_id > owned[0] & 0xFFFFFF or max(owned) & 0xFFFFFF >= LIGHT_ID_LIMIT:
        raise ValueError("The order FormIDs are not free in the base CHIM.esp")
    if b"QUST" not in labels or b"GLOB" in labels or b"PACK" in labels:
        raise ValueError("The base CHIM.esp groups differ from the ones this script can extend")
    added = order_records(stock, CONSOLIDATED)
    body = group(b"GLOB", added[b"GLOB"])
    for label, group_header, entries in groups:
        payload = b"".join(raw for _, _, raw, _ in entries)
        if label == b"QUST":
            payload += added[b"QUST"]
        # The base group's header is kept; only its size follows the new contents.
        body += group_header[:4] + struct.pack("<I", 24 + len(payload)) + group_header[8:] + payload
        if label == b"QUST":
            body += group(b"PACK", added[b"PACK"])
    new_header = bytearray(header[2])
    struct.pack_into("<II", new_header, hedr + 4, count + len(owned) + 2, max(owned) + 1 & 0xFFFFFF)
    return bytes(new_header) + body


def verify_package(values, ids, mode, wait):
    # Every safety-bearing field of one generated package, as chim.dll expects it.
    if not {tag for tag, _ in values} <= PACKAGE_FIELDS:
        raise ValueError("A generated package holds an unexpected field")
    pkdt = only(values, b"PKDT")
    if len(pkdt) != 12 or struct.unpack_from("<I", pkdt)[0] != 0 or pkdt[4] != 0x12 or struct.unpack_from("<H", pkdt, 8)[0] != 0:
        raise ValueError("Package flags are not neutral")
    if only(values, b"PSDT") != ANY_TIME or only(values, b"QNAM") != struct.pack("<I", ids.quest):
        raise ValueError("Package schedule or owner differs")
    if [value for tag, value in values if tag == b"CTDA"] != gates(ids, mode):
        raise ValueError("Package conditions differ")
    if any(value != bytes(len(value)) for tag, value in values if tag in (b"INAM", b"PDTO")):
        raise ValueError("A package runs an idle or a topic")
    if wait:
        if only(values, b"PKCU") != struct.pack("<III", 1, 0x000503D0, 5) or only(values, b"PLDT") != struct.pack("<III", 8, 1, HOLD_RADIUS):
            raise ValueError("The Wait template or location differs")
        if any(tag in (b"PTDA", b"CNAM") for tag, _ in values):
            raise ValueError("The Wait package has an unexpected input")
    else:
        if only(values, b"PKCU") != struct.pack("<III", 6, 0x00019B2C, 4) or only(values, b"PTDA") != struct.pack("<III", 0, 0x14, 0):
            raise ValueError("The Follow template or target differs")
        distances = [struct.unpack("<f", value)[0] for tag, value in values if tag == b"CNAM" and len(value) == 4]
        if distances != list(FOLLOW_DISTANCES) or b"PLDT" in {tag for tag, _ in values}:
            raise ValueError("The Follow distances differ")


def only(values, tag):
    # The single value of tag; none or several stop the build.
    found = [value for name, value in values if name == tag]
    if len(found) != 1:
        raise ValueError(f"Expected exactly one {tag!r}, found {len(found)}")
    return found[0]


def verify(plugin, ids, extra=None):
    # Parses the finished plugin and checks the four order records before it is written.
    found = records(plugin, ids, extra)
    mode = found[ids.mode][1]
    if only(mode, b"FNAM") != b"f" or only(mode, b"FLTV") != bytes(4):
        raise ValueError("The mode global differs")
    verify_package(found[ids.follow][1], ids, 1, wait=False)
    verify_package(found[ids.wait][1], ids, 2, wait=True)
    quest = found[ids.quest][1]
    if b"VMAD" in {tag for tag, _ in quest} or only(quest, b"ANAM") != struct.pack("<I", 2):
        raise ValueError("The quest has a script or other aliases")
    aliases = []
    for tag, value in quest:
        if tag == b"ALST":
            aliases.append({"id": value, "ALPC": []})
        elif aliases and tag == b"FNAM":
            aliases[-1]["flags"] = value
        elif aliases and tag == b"ALPC":
            aliases[-1]["ALPC"].append(value)
    expected = [
        {"id": struct.pack("<I", 0), "ALPC": [struct.pack("<I", ids.follow), struct.pack("<I", ids.wait)], "flags": struct.pack("<I", ACTOR_ALIAS_FLAGS)},
        {"id": struct.pack("<I", 1), "ALPC": [], "flags": struct.pack("<I", MARKER_ALIAS_FLAGS)},
    ]
    if aliases != expected:
        raise ValueError("The quest aliases differ")


def verify_consolidated(plugin, base, stock):
    # CHIM.esp must keep the base header and every base record byte for byte, hold the order
    # records nowhere but in their own groups, and count its records and groups correctly.
    base_header, base_groups = parse(base)
    header, groups = parse(plugin)
    base_records = {form_id: (tag, raw) for _, _, entries in base_groups for tag, form_id, raw, _ in entries}
    verify(plugin, CONSOLIDATED, {form_id: tag for form_id, (tag, _) in base_records.items()})
    (base_version, base_count, _), base_hedr = header_counts(base_header)
    (version, count, next_id), hedr = header_counts(header)
    changed = [index for index in range(len(header[2])) if index >= len(base_header[2]) or header[2][index] != base_header[2][index]]
    if len(header[2]) != len(base_header[2]) or hedr != base_hedr or version != base_version or any(index < hedr + 4 or index >= hedr + 12 for index in changed):
        raise ValueError("The CHIM.esp header differs from the base beyond its counts")
    if count != len(groups) + sum(len(entries) for _, _, entries in groups) or count != base_count + 6:
        raise ValueError("The CHIM.esp header count is wrong")
    if next_id != (CONSOLIDATED.quest & 0xFFFFFF) + 1:
        raise ValueError("The CHIM.esp next object ID is wrong")
    kept = {form_id: (tag, raw) for _, _, entries in groups for tag, form_id, raw, _ in entries if form_id in base_records}
    if kept != base_records:
        raise ValueError("A base CHIM.esp record changed")
    # The base groups keep their order and their records' order; the order records follow them.
    order = [label for label, _, _ in groups]
    if [label for label, _, _ in base_groups] != [label for label in order if label not in (b"GLOB", b"PACK")]:
        raise ValueError("The base CHIM.esp groups changed order")
    for (label, group_header, entries), (_, base_group_header, base_entries) in zip(
            [entry for entry in groups if entry[0] not in (b"GLOB", b"PACK")], base_groups):
        if group_header[8:] != base_group_header[8:] or [raw for _, _, raw, _ in entries[:len(base_entries)]] != [raw for _, _, raw, _ in base_entries]:
            raise ValueError("A base CHIM.esp group changed")
    # The order records are exactly the bytes this script generates for the CHIM.esp FormIDs.
    added = order_records(stock, CONSOLIDATED)
    for label, _, entries in groups:
        new = b"".join(raw for _, form_id, raw, _ in entries if form_id not in base_records)
        if new != added.get(label, b""):
            raise ValueError(f"The {label.decode()} order records differ")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Build the companion order records from the stock Skyrim.esm templates.")
    parser.add_argument("skyrim_esm", type=Path)
    parser.add_argument("output", type=Path)
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--base", type=Path, help="the repository's CHIM.esp; writes CHIM.esp with the order records added")
    target.add_argument("--legacy", action="store_true", help="writes the earlier CHIM_CompanionOrders.esp")
    args = parser.parse_args()
    stock = stock_packages(args.skyrim_esm)
    if args.legacy:
        plugin = build_legacy(stock)
        verify(plugin, LEGACY)
    else:
        # The base is only read; writing over it would lose the repository's CHIM.esp.
        if args.output.resolve() == args.base.resolve():
            parser.error("the output must not be the base CHIM.esp")
        base = args.base.read_bytes()
        plugin = build_consolidated(stock, base)
        verify_consolidated(plugin, base, stock)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(plugin)
    print(f"{args.output.name}: {len(plugin)} bytes SHA256 {hashlib.sha256(plugin).hexdigest()} verified")
