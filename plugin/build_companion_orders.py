"""Builds CHIM_CompanionOrders.esp, the records behind the Follow, Wait and Sit companion orders.

The plugin holds only new records, owned by CHIM. It overrides no Skyrim.esm record, adds no
script, faction, actor or dialogue, and changes nothing until chim.dll fills its quest alias:

  CHIM_OrderMode    GLOB 0x800  0 = no order, 1 = follow, 2 = wait, 3 = sit. chim.dll sets it.
  CHIM_OrderFollow  PACK 0x801  Follow the player. Runs only while CHIM_OrderMode is 1.
  CHIM_OrderWait    PACK 0x802  Stay within 64 units of the Wait point. Runs only while CHIM_OrderMode is 2.
  CHIM_OrderQuest   QUST 0x803  Alias 0 "OrderedActor" (optional, actors only) carries the three packages.
                                Alias 1 "WaitPoint" (optional) holds the Wait marker or the seat.
  CHIM_OrderSit     PACK 0x804  Sit on the furniture in alias 1. Runs only while CHIM_OrderMode is 3.

Every package also requires that the actor is not in combat and not in a scene. Their procedure
trees are copied from three stock Skyrim.esm packages, so the user's own Skyrim.esm is read at
build time and the generated plugin is not kept in the repository:

  HowlSummonedWolfFollowPlayer    (0010ACD1) for Follow, with follow distances 96 and 192 units.
  DefaultHoldPositionCurrentLoc64 (000A6854) for Wait, with its location changed to alias 1.
  CWFinaleEnemyLeaderSitThrone    (000659E6) for Sit (SitTarget template), with its target changed
                                             to alias 1.

Each template must have exactly the known payload (SHA-256 below); any other Skyrim.esm stops the
build. The template's general and interrupt flags are cleared, its schedule becomes "any time",
and the copied package is owned by CHIM_OrderQuest. Before the plugin is written, verify() parses
it again and checks every record and every safety-bearing field; any difference stops the build.
The same Skyrim.esm always gives the same bytes.

Usage: python build_companion_orders.py <Skyrim.esm> <output .esp>
"""
import argparse
import hashlib
import mmap
from pathlib import Path
import struct
import zlib

PLUGIN_NAME = "CHIM_CompanionOrders.esp"
# Local FormIDs with the plugin's master index (01: the only master is Skyrim.esm).
MODE = 0x01000800
FOLLOW = 0x01000801
WAIT = 0x01000802
QUEST = 0x01000803
SIT = 0x01000804
NEXT_OBJECT_ID = 0x805
FOLLOW_TEMPLATE = 0x0010ACD1
WAIT_TEMPLATE = 0x000A6854
SIT_TEMPLATE = 0x000659E6
# SHA-256 of each template's uncompressed record data, as the Skyrim.esm of Skyrim SE 1.6 has it.
TEMPLATE_SHA256 = {
    FOLLOW_TEMPLATE: "783b5b4ee0cfdfa494aa77a106fce586ee4424157f8cae6d13336c3e8dcbcaf4",
    WAIT_TEMPLATE: "e3436a17452b56dc86ad47a9e1405b8cf55e3d74715903ea36c8420d86c2119c",
    SIT_TEMPLATE: "424018c9d742c8287ee58c15059cb2393ec3b5db72f96fe21003722d62e27cfd",
}
# The package kinds the generator writes, and the order mode each one runs in.
FOLLOW_KIND, WAIT_KIND, SIT_KIND = 1, 2, 3
# Package target types (PTDA): a specific reference, or a reference alias of the owning quest.
TARGET_REFERENCE = 0
TARGET_ALIAS = 4
# Alias packages of higher-priority quests are evaluated first. 100 puts CHIM's order packages above
# the vanilla follower quest (DialogueFollower) and the usual follower frameworks, so a follower obeys
# an order while it lasts; with the mode at 0 none of them runs and the follower package takes over.
QUEST_PRIORITY = 100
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
        raise ValueError("The stock Follow, Hold or Sit package is missing from Skyrim.esm")
    return packages


def condition(function, param=0, comparison=0.0):
    # "function(param) == comparison", run on the package's actor.
    return field(b"CTDA", struct.pack("<If6I", 0, comparison, function, param, 0, 0, 0, 0xFFFFFFFF))


def gates(mode):
    # The three conditions every generated package has, in this order.
    return [condition(GET_GLOBAL_VALUE, MODE, float(mode))[6:], condition(IS_IN_COMBAT)[6:], condition(IS_IN_SCENE)[6:]]


def package(stock, name, kind):
    # A copy of a stock package owned by the order quest and gated on the order mode (its kind).
    output = text(b"EDID", name)
    follow_distance = iter(FOLLOW_DISTANCES)
    for tag, value in stock[1:]:
        if tag in (b"QNAM", b"CTDA"):
            # The template's own owner quest and conditions are replaced by CHIM's below.
            continue
        if tag == b"PKDT":
            neutral = bytearray(value)
            neutral[0:4] = bytes(4)
            neutral[8:10] = bytes(2)
            value = bytes(neutral)
        elif tag == b"PSDT":
            value = ANY_TIME
        elif tag == b"PLDT" and kind == WAIT_KIND:
            value = struct.pack("<III", 8, 1, HOLD_RADIUS)
        elif tag == b"CNAM" and kind == FOLLOW_KIND and len(value) == 4:
            value = struct.pack("<f", next(follow_distance))
        elif tag == b"PTDA" and kind == SIT_KIND:
            value = struct.pack("<III", TARGET_ALIAS, 1, 0)
        output += field(tag, value)
        if tag == b"PSDT":
            output += b"".join(field(b"CTDA", gate) for gate in gates(kind))
            output += field(b"QNAM", struct.pack("<I", QUEST))
    return output


def alias(number, name, flags, *packages):
    # One reference alias; the packages are the alias's own AI packages (ALPC).
    return (field(b"ALST", struct.pack("<I", number)) + text(b"ALID", name)
            + field(b"FNAM", struct.pack("<I", flags))
            + b"".join(field(b"ALPC", struct.pack("<I", value)) for value in packages)
            + field(b"VTCK", bytes(4)) + field(b"ALED", b""))


def build(master):
    # Assembles the whole plugin; every record is new and every value is fixed.
    stock = stock_packages(master)
    header = field(b"HEDR", struct.pack("<fII", 1.7, 7, NEXT_OBJECT_ID))
    header += text(b"CNAM", "Dwemer Dynamics")
    header += text(b"SNAM", "CHIM companion orders: owned Follow, Wait and Sit packages.")
    header += text(b"MAST", "Skyrim.esm") + field(b"DATA", bytes(8))
    mode = text(b"EDID", "CHIM_OrderMode") + field(b"FNAM", b"f") + field(b"FLTV", bytes(4))
    packages = (record(b"PACK", FOLLOW, package(stock[FOLLOW_TEMPLATE], "CHIM_OrderFollow", FOLLOW_KIND))
                + record(b"PACK", WAIT, package(stock[WAIT_TEMPLATE], "CHIM_OrderWait", WAIT_KIND))
                + record(b"PACK", SIT, package(stock[SIT_TEMPLATE], "CHIM_OrderSit", SIT_KIND)))
    quest = (text(b"EDID", "CHIM_OrderQuest") + field(b"DNAM", struct.pack("<HBBII", 8, QUEST_PRIORITY, 0, 0, 0))
             + field(b"NEXT", b"") + field(b"ANAM", struct.pack("<I", 2))
             + alias(0, "OrderedActor", ACTOR_ALIAS_FLAGS, FOLLOW, WAIT, SIT)
             + alias(1, "WaitPoint", MARKER_ALIAS_FLAGS))
    return (record(b"TES4", 0, header) + group(b"GLOB", record(b"GLOB", MODE, mode))
            + group(b"PACK", packages) + group(b"QUST", record(b"QUST", QUEST, quest)))


def records(plugin):
    # Parses the plugin back into {FormID: (type, fields)}; it must hold exactly the five records.
    def take(offset):
        tag, size, flags, form_id = struct.unpack_from("<4sIII", plugin, offset)
        if flags & COMPRESSED:
            raise ValueError("Unexpected compressed record")
        return tag, form_id, list(fields(plugin[offset + 24:offset + 24 + size])), offset + 24 + size

    tag, _, header, offset = take(0)
    if tag != b"TES4" or [value for name, value in header if name == b"MAST"] != [b"Skyrim.esm\0"]:
        raise ValueError("The plugin header differs")
    found = {}
    while offset < len(plugin):
        kind, size, label = struct.unpack_from("<4sI4s", plugin, offset)
        end, offset = offset + size, offset + 24
        if kind != b"GRUP" or end > len(plugin):
            raise ValueError("Unexpected top-level layout")
        while offset < end:
            tag, form_id, values, offset = take(offset)
            if tag != label or form_id in found:
                raise ValueError("Unexpected record layout")
            found[form_id] = (tag, values)
    if {form_id: tag for form_id, (tag, _) in found.items()} != {MODE: b"GLOB", FOLLOW: b"PACK", WAIT: b"PACK", QUEST: b"QUST", SIT: b"PACK"}:
        raise ValueError("The plugin must hold exactly the five CHIM records")
    return found


def only(values, tag):
    # The single value of tag; none or several stop the build.
    found = [value for name, value in values if name == tag]
    if len(found) != 1:
        raise ValueError(f"Expected exactly one {tag!r}, found {len(found)}")
    return found[0]


def verify_package(values, kind):
    # Every safety-bearing field of one generated package, as chim.dll expects it. kind is also the
    # order mode the package runs in.
    if not {tag for tag, _ in values} <= PACKAGE_FIELDS:
        raise ValueError("A generated package holds an unexpected field")
    pkdt = only(values, b"PKDT")
    if len(pkdt) != 12 or struct.unpack_from("<I", pkdt)[0] != 0 or pkdt[4] != 0x12 or struct.unpack_from("<H", pkdt, 8)[0] != 0:
        raise ValueError("Package flags are not neutral")
    if only(values, b"PSDT") != ANY_TIME or only(values, b"QNAM") != struct.pack("<I", QUEST):
        raise ValueError("Package schedule or owner differs")
    if [value for tag, value in values if tag == b"CTDA"] != gates(kind):
        raise ValueError("Package conditions differ")
    if any(value != bytes(len(value)) for tag, value in values if tag in (b"INAM", b"PDTO")):
        raise ValueError("A package runs an idle or a topic")
    if kind == WAIT_KIND:
        if only(values, b"PKCU") != struct.pack("<III", 1, 0x000503D0, 5) or only(values, b"PLDT") != struct.pack("<III", 8, 1, HOLD_RADIUS):
            raise ValueError("The Wait template or location differs")
        if any(tag in (b"PTDA", b"CNAM") for tag, _ in values):
            raise ValueError("The Wait package has an unexpected input")
    elif kind == SIT_KIND:
        # SitTarget (000A9277): the seat is alias 1; its float and bool inputs keep the template's values.
        if only(values, b"PKCU") != struct.pack("<III", 3, 0x000A9277, 2) or only(values, b"PTDA") != struct.pack("<III", TARGET_ALIAS, 1, 0):
            raise ValueError("The Sit template or target differs")
        if b"PLDT" in {tag for tag, _ in values} or [value for tag, value in values if tag == b"CNAM"] != [bytes(4), bytes(1)]:
            raise ValueError("The Sit package has an unexpected input")
    else:
        if only(values, b"PKCU") != struct.pack("<III", 6, 0x00019B2C, 4) or only(values, b"PTDA") != struct.pack("<III", TARGET_REFERENCE, 0x14, 0):
            raise ValueError("The Follow template or target differs")
        distances = [struct.unpack("<f", value)[0] for tag, value in values if tag == b"CNAM" and len(value) == 4]
        if distances != list(FOLLOW_DISTANCES) or b"PLDT" in {tag for tag, _ in values}:
            raise ValueError("The Follow distances differ")


def verify(plugin):
    # Parses the finished plugin and checks it before it is written.
    found = records(plugin)
    mode = found[MODE][1]
    if only(mode, b"FNAM") != b"f" or only(mode, b"FLTV") != bytes(4):
        raise ValueError("The mode global differs")
    verify_package(found[FOLLOW][1], FOLLOW_KIND)
    verify_package(found[WAIT][1], WAIT_KIND)
    verify_package(found[SIT][1], SIT_KIND)
    quest = found[QUEST][1]
    if only(quest, b"DNAM")[2] != QUEST_PRIORITY:
        raise ValueError("The quest priority differs")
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
        {"id": struct.pack("<I", 0), "ALPC": [struct.pack("<I", FOLLOW), struct.pack("<I", WAIT), struct.pack("<I", SIT)],
         "flags": struct.pack("<I", ACTOR_ALIAS_FLAGS)},
        {"id": struct.pack("<I", 1), "ALPC": [], "flags": struct.pack("<I", MARKER_ALIAS_FLAGS)},
    ]
    if aliases != expected:
        raise ValueError("The quest aliases differ")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Build " + PLUGIN_NAME + " from the stock Skyrim.esm templates.")
    parser.add_argument("skyrim_esm", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    plugin = build(args.skyrim_esm)
    verify(plugin)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(plugin)
    print(f"{args.output.name}: {len(plugin)} bytes SHA256 {hashlib.sha256(plugin).hexdigest()} verified")
