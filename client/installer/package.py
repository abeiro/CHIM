"""Build the CHIM installer from a fresh mod folder, keeping theme choices out of the core files."""

import sys
import xml.etree.ElementTree as ET
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

INSTALLER = Path(__file__).resolve().parent
OVERRIDE = "PrismaUI/views/CHIM4/theme/override.css"
THEMES = {
    "Classic": "Original CHIM styling with three columns, dark panels and gold accents.",
    "Silver": "Two columns with compact rows, condensed lettering and silver highlights.",
    "Frosthold": "Three columns with angular borders, cold steel and bold labels.",
    "Parchment": "An open journal with two columns, red ink and a light chat panel. Other tools use dark leather.",
    "Candlelight": "Two columns of amber lettering on a dark journal page.",
    "Glass": "Four columns of icons over labels on a translucent charcoal panel.",
    "Gilded": "Three columns with diamond icons and fine gold rules.",
    "Slate": "Two columns with soft grey outlines and restrained monochrome highlights.",
    "Bloodstone": "Three columns with deep crimson highlights on charcoal.",
    "Starlight": "Three columns with pale gold titles and cool blue accents.",
    "Ashland": "Two columns with warm stone borders and ivory lettering.",
    "Rosewood": "Three columns with wood tones, brass dividers and gold labels.",
    "Dwemer": "Four columns with turquoise light and aged brass frames.",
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
                    output.write(path, f"Core/{relative}")

            for name, description in THEMES.items():
                preview = f"fomod/previews/{name}.jpg"
                source = f"Themes/{name}/override.css"
                output.write(INSTALLER / "previews" / f"{name}.jpg", preview)
                if name == "Classic":
                    output.write(core / OVERRIDE, source)
                else:
                    palette = (INSTALLER / "themes" / f"{name}.css").read_bytes()
                    output.writestr(source, shared + b"\n" + palette)

                choice = ET.SubElement(choices, "plugin", name=name)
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
