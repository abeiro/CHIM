"""Build the CHIM installer with separate settings and theme choices."""

import sys
import xml.etree.ElementTree as ET
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

INSTALLER = Path(__file__).resolve().parent
OVERRIDE = "PrismaUI/views/CHIM4/theme/override.css"
THEMES = {
    "Classic": ("Classic", "Original CHIM styling with three columns, dark panels and gold accents."),
    "Silver": ("SkyUI", "Two columns with compact rows, condensed lettering and silver highlights."),
    "Frosthold": ("NORDIC UI", "Three columns with angular borders, cold steel and bold labels."),
    "Parchment": ("Dear Diary Paper", "An open journal with two columns, red ink and a light chat panel. Other tools use dark leather."),
    "Candlelight": ("Dear Diary Dark Mode", "Two columns of amber lettering on a dark journal page."),
    "Glass": ("Untarnished UI", "Four columns of icons over labels on a translucent charcoal panel."),
    "Gilded": ("Edge UI", "Three columns with diamond icons and fine gold rules."),
}


def package(core: Path, archive: Path, version: str) -> None:
    # The loose deploy can omit compiled scripts. The full installer cannot.
    required = ["CHIM.esp", "SKSE/Plugins/chim.dll", "SKSE/Plugins/chim.ini", OVERRIDE]
    for script in (INSTALLER.parent / "papyrus/Source").glob("*.psc"):
        required.append(f"Scripts/{script.stem}.pex")
    for path in required:
        if not (core / path).is_file() or not (core / path).stat().st_size:
            raise FileNotFoundError(f"Missing required installer file: {path}")

    info = ET.Element("fomod")
    ET.SubElement(info, "Name").text = "CHIM"
    ET.SubElement(info, "Version").text = version
    config = ET.Element("config")
    ET.SubElement(config, "moduleName").text = "CHIM"
    files = ET.SubElement(config, "requiredInstallFiles")
    ET.SubElement(files, "folder", source="Core", destination="")
    steps = ET.SubElement(config, "installSteps", order="Explicit")
    # A merge preserves the player's file only when no selected folder supplies it.
    step = ET.SubElement(steps, "installStep", name="CHIM settings")
    groups = ET.SubElement(step, "optionalFileGroups", order="Explicit")
    group = ET.SubElement(groups, "group", name="Connection and controls", type="SelectExactlyOne")
    choices = ET.SubElement(group, "plugins", order="Explicit")
    keep = ET.SubElement(choices, "plugin", name="Keep existing settings")
    ET.SubElement(keep, "description").text = (
        "For updates, back up chim.ini and choose Merge when prompted. Replace can delete your settings. "
        "This option skips chim.ini. CHIM uses built-in defaults if the file is missing."
    )
    ET.SubElement(keep, "files")
    ET.SubElement(ET.SubElement(keep, "typeDescriptor"), "type", name="Recommended")
    reset = ET.SubElement(choices, "plugin", name="Install default settings")
    ET.SubElement(reset, "description").text = (
        "Choose this for a first installation or an intentional reset. This overwrites chim.ini, "
        "including custom server addresses and controls."
    )
    ET.SubElement(ET.SubElement(reset, "files"), "folder", source="Defaults", destination="")
    ET.SubElement(ET.SubElement(reset, "typeDescriptor"), "type", name="Optional")

    step = ET.SubElement(steps, "installStep", name="CHIM appearance")
    groups = ET.SubElement(step, "optionalFileGroups", order="Explicit")
    group = ET.SubElement(groups, "group", name="Choose one interface theme", type="SelectExactlyOne")
    choices = ET.SubElement(group, "plugins", order="Explicit")

    # Each option owns the same destination, including Classic on reinstalls.
    shared = (INSTALLER / "themes/shared.css").read_bytes()
    temporary = archive.with_suffix(".tmp")
    try:
        with ZipFile(temporary, "w", ZIP_DEFLATED) as output:
            for path in sorted(core.rglob("*")):
                relative = path.relative_to(core).as_posix()
                if path.is_file() and relative != OVERRIDE:
                    folder = "Defaults" if path.name.casefold() == "chim.ini" else "Core"
                    output.write(path, f"{folder}/{relative}")

            for name, (label, description) in THEMES.items():
                preview = f"fomod/previews/{name}.jpg"
                source = f"Themes/{name}/override.css"
                output.write(INSTALLER / "previews" / f"{name}.jpg", preview)
                if name == "Classic":
                    output.write(core / OVERRIDE, source)
                else:
                    palette = (INSTALLER / "themes" / f"{name}.css").read_bytes()
                    output.writestr(source, shared + b"\n" + palette)

                if name != "Classic":
                    description = f"CHIM style inspired by {label}. {description} The original mod is not included or required."
                choice = ET.SubElement(choices, "plugin", name=label)
                ET.SubElement(choice, "description").text = description
                ET.SubElement(choice, "image", path=preview)
                files = ET.SubElement(choice, "files")
                ET.SubElement(files, "folder", source=f"Themes/{name}", destination="PrismaUI/views/CHIM4/theme")
                descriptor = ET.SubElement(choice, "typeDescriptor")
                ET.SubElement(descriptor, "type", name="Recommended" if name == "Classic" else "Optional")

            for filename, root in [("info.xml", info), ("ModuleConfig.xml", config)]:
                output.writestr(f"fomod/{filename}", ET.tostring(root, encoding="utf-8", xml_declaration=True))
        temporary.replace(archive)
    finally:
        temporary.unlink(missing_ok=True)


if __name__ == "__main__":
    package(Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3])
