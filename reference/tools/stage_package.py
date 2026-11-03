"""Build through existing CMake and stage an explicit canonical client package; never install or overwrite."""

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import struct
import subprocess
import sys


class Package:
    """Owns source selection, build provenance and a new build-contained staging directory."""

    PINS = {
        "commonlibsse": "b93280e832f263dbef44e44cbe2936622a02f91a",
        "httplib": "e4b38653876821e2c7687decc1f27b1f2a4563e2",
        "nlohmann_json": "55f93686c01528224f448c19128836e7df245f72",
    }

    def __init__(self, source, build):
        """Resolve only ordinary source/build paths, and bind all source bytes to one Git commit."""
        self.source = self.ordinary(Path(source).absolute())
        self.build = self.ordinary(Path(build).absolute())
        parts = {part.lower() for part in self.build.parts}
        if "build" not in parts or parts & {"mods", "modlists", "steamapps", "windows", "program files", "program files (x86)"}:
            raise ValueError("build root must be in a dedicated build tree, never a game/mod-manager/system directory")
        if self.build == self.source or self.build.is_relative_to(self.source) or self.source.is_relative_to(self.build):
            raise ValueError("build and source roots must be separate")
        self.commit = self.git("rev-parse", "HEAD").decode().strip()
        self.tree = self.git("rev-parse", "HEAD^{tree}").decode().strip()
        self.files = {}
        for entry in self.git("ls-tree", "-rz", "--full-tree", "HEAD").split(b"\0"):
            if entry:
                metadata, name = entry.split(b"\t", 1)
                mode, kind, oid = metadata.split()
                self.files[name.decode("utf-8")] = (mode, kind, oid)

    @staticmethod
    def ordinary(path):
        """Reject links/junctions in every existing ancestor before touching an output or input."""
        for item in [path, *path.parents]:
            if os.path.lexists(item):
                attributes = getattr(item.lstat(), "st_file_attributes", 0)
                if item.is_symlink() or attributes & 0x400:
                    raise ValueError("links and reparse paths are not allowed")
        return path.resolve()

    def git(self, *arguments):
        """Read repository state as bytes without shell interpolation or checkout line-ending conversion."""
        return subprocess.check_output(["git", "-C", str(self.source), *arguments])

    def blob(self, name):
        """Require exact case and an ordinary tracked blob; worktree/private files are never package sources."""
        if name not in self.files or self.files[name][:2] != (b"100644", b"blob"):
            raise ValueError("package source must be an exact-case regular tracked file: " + name)
        return subprocess.check_output(["git", "-C", str(self.source), "cat-file", "blob", self.files[name][2].decode()])

    @staticmethod
    def digest(data):
        """Use stable SHA256 content identifiers for canonical source, artifacts and manifests."""
        return hashlib.sha256(data).hexdigest()

    @staticmethod
    def encoded(value):
        """Keep receipt/manifest bytes independent of time, output location and directory enumeration order."""
        return (json.dumps(value, indent=4, sort_keys=True, ensure_ascii=True) + "\n").encode("utf-8")

    def build_file(self, relative):
        """Keep receipt-referenced compiler/import/artifact files strictly inside the isolated build tree."""
        name = self.relative_name(relative)
        path = self.ordinary(self.build.joinpath(*name.parts))
        if not path.is_relative_to(self.build) or not path.is_file():
            raise ValueError("required isolated build file is missing")
        return path

    @staticmethod
    def relative_name(value):
        """Use one exact-case portable relative path, excluding Windows aliases and alternate streams."""
        if not isinstance(value, str) or not value or "\\" in value or ":" in value or any(ord(c) < 32 or c in '<>"|?*' for c in value):
            raise ValueError("artifact paths must be canonical relative names")
        name = PurePosixPath(value)
        reserved = {"con", "prn", "aux", "nul", *["com" + str(i) for i in range(1, 10)], *["lpt" + str(i) for i in range(1, 10)]}
        if name.is_absolute() or name.as_posix() != value or ".." in name.parts or any(
            part.endswith((".", " ")) or part.split(".")[0].lower() in reserved for part in name.parts
        ):
            raise ValueError("artifact paths must not traverse or alias another Windows filename")
        return name

    def cache(self):
        """Require the configured source and supported x64 Release dependency mode before attesting a DLL."""
        values = {}
        for line in self.build_file("CMakeCache.txt").read_text(encoding="utf-8").splitlines():
            match = re.match(r"([^/#][^:=]*):[^=]*=(.*)$", line)
            if match:
                values[match[1]] = match[2]
        if Path(values.get("CMAKE_HOME_DIRECTORY", "")).resolve() != self.source:
            raise ValueError("CMake build root belongs to another source checkout")
        if values.get("VCPKG_TARGET_TRIPLET") != "x64-windows-static-md" or values.get("CMAKE_GENERATOR_PLATFORM") != "x64":
            raise ValueError("package build requires x64-windows-static-md and x64; dynamic runtime DLL collection is not implemented")
        if values.get("CHIM_INPUT_DIAGNOSTICS") != "OFF" or values.get("CHIM_BUILD_PLUGIN") != "ON":
            raise ValueError("package requires the real plugin and input diagnostics OFF")
        return values

    def build_dll(self, cmake):
        """Run the real existing CMake target before writing a source-bound local build receipt.

        A local trusted build/receipt is evidence of declared provenance, not a signed supply-chain attestation.
        """
        if self.git("status", "--porcelain").strip():
            raise ValueError("commit tracked changes before building a source-bound package")
        cache = self.cache()
        dependencies = {}
        dependency_paths = {}
        for name, expected in self.PINS.items():
            directory = cache.get("FETCHCONTENT_SOURCE_DIR_" + name.upper()) or cache.get(name + "_SOURCE_DIR")
            if not directory:
                directory = str(self.build / "_deps" / (name + "-src"))
            dependency = self.ordinary(Path(directory).absolute())
            head = subprocess.check_output(["git", "-C", str(dependency), "rev-parse", "HEAD"], text=True).strip()
            dirty = subprocess.check_output(["git", "-C", str(dependency), "status", "--porcelain"])
            if head != expected or dirty.strip():
                raise ValueError("dependency pin or tracked dependency source changed: " + name)
            dependencies[name] = head
            dependency_paths[name] = dependency
        compiler_files = list((self.build / "CMakeFiles").glob("*/CMakeCXXCompiler.cmake"))
        if len(compiler_files) != 1:
            raise ValueError("expected one configured compiler metadata file")
        metadata = self.ordinary(compiler_files[0]).read_text(encoding="utf-8")
        compiler = {}
        for key in ["ID", "VERSION", "COMPILER"]:
            variable = "CMAKE_CXX_COMPILER" + ("_" + key if key != "COMPILER" else "")
            match = re.search(r"set\(" + variable + r' "([^"]+)"\)', metadata)
            if not match:
                raise ValueError("compiler identity/version is missing")
            compiler[key.lower()] = match[1]
        compiler_path = self.ordinary(Path(compiler.pop("compiler")))
        compiler["sha256"] = self.digest(compiler_path.read_bytes())
        subprocess.run([cmake, "--build", str(self.build), "--config", "Release", "--target", "chim", "--parallel", "4"], check=True)
        if self.git("rev-parse", "HEAD").decode().strip() != self.commit or self.git("status", "--porcelain").strip():
            raise ValueError("source changed during build; no receipt written")
        for name, dependency in dependency_paths.items():
            head = subprocess.check_output(["git", "-C", str(dependency), "rev-parse", "HEAD"], text=True).strip()
            dirty = subprocess.check_output(["git", "-C", str(dependency), "status", "--porcelain"])
            if head != self.PINS[name] or dirty.strip():
                raise ValueError("dependency changed during build; no receipt written: " + name)
        dll = self.build_file("Release/chim.dll").read_bytes()
        self.check_dll(dll)
        receipt = {"schema": "chim.dll_build/1", "source_commit": self.commit, "source_tree": self.tree,
            "dll": {"file": "Release/chim.dll", "bytes": len(dll), "sha256": self.digest(dll)},
            "toolchain": {"configuration": "Release", "triplet": "x64-windows-static-md", "generator": cache["CMAKE_GENERATOR"],
                "compiler": compiler, "dependencies": dependencies, "vcpkg_manifest_sha256": self.digest(self.blob("vcpkg.json")),
                "cmake_cache_sha256": self.digest(self.build_file("CMakeCache.txt").read_bytes()),
                "vcpkg_status_sha256": self.digest(self.build_file("vcpkg_installed/vcpkg/status").read_bytes()),
                "working_build_inputs_sha256": self.digest(self.encoded({name: self.digest((self.source / name).read_bytes())
                    for name in sorted(self.files) if name.startswith("src/") or name in {"CMakeLists.txt", "vcpkg.json"}})),
                "cmake_version": subprocess.check_output([cmake, "--version"], text=True).splitlines()[0]}}
        destination = self.build / "chim-build-receipt.json"
        self.ordinary(destination)
        destination.write_bytes(self.encoded(receipt))
        return receipt

    @staticmethod
    def check_dll(data):
        """Reject a missing/non-PE/wrong-architecture artifact; this does not prove a loadable Skyrim plugin."""
        if len(data) < 64 or data[:2] != b"MZ":
            raise ValueError("chim.dll is not a PE artifact")
        offset = struct.unpack_from("<I", data, 0x3c)[0]
        if offset + 24 > len(data) or data[offset:offset + 4] != b"PE\0\0" or struct.unpack_from("<H", data, offset + 4)[0] != 0x8664 or not struct.unpack_from("<H", data, offset + 22)[0] & 0x2000:
            raise ValueError("chim.dll must be an x64 PE DLL")

    def verified_file(self, row, label="artifact"):
        """Match explicit isolated artifact/tool/import bytes to a reviewed receipt without executing tools."""
        if not isinstance(row, dict) or not all(key in row for key in ["file", "sha256"]):
            raise ValueError(label + " hash declaration is missing")
        try:
            data = self.build_file(row["file"]).read_bytes()
        except (ValueError, OSError) as error:
            raise ValueError(label + " file is missing or outside the isolated build tree") from error
        if not data or self.digest(data) != row["sha256"]:
            raise ValueError(label + " bytes do not match their receipt")
        return data

    def optional(self, spec, args):
        """Admit only declared authored sources plus pinned isolated output/review receipts.

        These checks verify bytes and declared provenance; they do not compile or qualify gameplay/ESP records.
        """
        states = {"papyrus": "absent" if not spec["scripts"] else "not_requested", "plugin": "absent" if not spec["plugin"] else "not_requested"}
        payloads = []
        provenance = {}
        if not args.with_scripts and not args.with_plugin:
            return states, payloads, provenance
        if not args.optional_receipt:
            raise ValueError("requested scripts/plugin require a reviewed receipt; scripts also require pinned compiler version/dependencies, flags and ordered imports")
        receipt_data = self.build_file(args.optional_receipt).read_bytes()
        receipt = json.loads(receipt_data)
        if not isinstance(receipt, dict) or receipt.get("schema") != "chim.optional_artifacts/1" or receipt.get("source_commit") != self.commit:
            raise ValueError("optional artifact receipt has wrong schema or source commit")
        provenance["receipt_sha256"] = self.digest(receipt_data)
        if args.with_scripts:
            papyrus = receipt.get("papyrus", {})
            compiler = papyrus.get("compiler", {})
            if not re.fullmatch(r"\d+(?:\.\d+){1,3}", compiler.get("version", "")):
                raise ValueError("requested scripts require a pinned compiler version")
            self.verified_file(compiler, "Papyrus compiler")
            if not papyrus.get("compiler_dependencies") or not papyrus.get("imports") or not papyrus.get("flags"):
                raise ValueError("requested scripts require compiler dependencies, flags and ordered import files")
            for row in papyrus["compiler_dependencies"]:
                self.verified_file(row, "Papyrus compiler dependency")
            self.verified_file(papyrus["flags"], "Papyrus flags")
            for row in papyrus["imports"]:
                self.verified_file(row, "Papyrus import")
            if not spec["scripts"] or {row["source"] for row in papyrus.get("outputs", [])} != set(spec["scripts"]):
                raise ValueError("requested scripts require the exact declared authored PSC/output set; none is currently authored")
            for row in papyrus["outputs"]:
                name = self.relative_name(row["source"])
                if name.parent.as_posix() != "papyrus/Source" or not re.fullmatch(r"CHIM_[A-Za-z0-9_]+\.psc", name.name):
                    raise ValueError("new authored Papyrus sources require papyrus/Source/CHIM_*.psc")
                source = self.blob(row["source"])
                header = re.search(rb"(?im)^\s*Scriptname\s+([A-Za-z0-9_]+)\b", source)
                if self.digest(source) != row.get("source_sha256") or not header or header[1].decode() != name.stem:
                    raise ValueError("Papyrus source/header/hash mismatch")
                if PurePosixPath(row["file"]).name != name.stem + ".pex":
                    raise ValueError("PEX filename/case does not match authored source")
                payloads.append(("Data/Scripts/" + name.stem + ".pex", self.verified_file(row), "git:" + row["source"], False))
            provenance["papyrus_compiler"] = {key: compiler[key] for key in ["version", "sha256"]}
            provenance["ordered_imports_sha256"] = self.digest(self.encoded([
                {key: row[key] for key in ["file", "sha256"]} for row in papyrus["imports"]]))
            states["papyrus"] = "verified_receipt_only"
        if args.with_plugin:
            plugin = receipt.get("plugin", {})
            if spec["plugin"] != "plugin/CHIM.esp" or plugin.get("source") != spec["plugin"]:
                raise ValueError("no declared authoritative plugin/CHIM.esp; filename alone is not authoring proof")
            data = self.blob(spec["plugin"])
            tool = plugin.get("tool", {})
            if not re.fullmatch(r"\d+(?:\.\d+){1,3}", tool.get("version", "")):
                raise ValueError("plugin requires a pinned authoring tool/version and explicit record-review evidence")
            self.verified_file(tool, "plugin authoring tool")
            self.verified_file(plugin.get("record_review", {}), "plugin record review")
            if self.digest(data) != plugin.get("sha256") or plugin.get("review_scope") != "authored_records_and_masters":
                raise ValueError("plugin source hash or declared record/master review is missing")
            payloads.append(("Data/CHIM.esp", data, "reviewed-authoritative-plugin", False))
            provenance["plugin_tool"] = {key: tool[key] for key in ["version", "sha256"]}
            provenance["plugin_record_review_sha256"] = plugin["record_review"]["sha256"]
            states["plugin"] = "verified_receipt_only"
        return states, payloads, provenance

    def stage(self, args):
        """Plan from canonical Git blobs and verified build bytes before creating a new output tree.

        Existing outputs are never merged/deleted; the manifest is written last and marks a complete stage only.
        """
        output = self.ordinary(Path(args.output).absolute() if args.output else self.build / "package")
        if not output.is_relative_to(self.build) or output == self.build or not output.relative_to(self.build).parts[0].startswith("package"):
            raise ValueError("output must be a package-prefixed directory inside the dedicated build root")
        if os.path.lexists(output):
            raise ValueError("output already exists; choose a new package directory (nothing overwritten)")
        receipt = json.loads(self.build_file("chim-build-receipt.json").read_text(encoding="utf-8"))
        if not isinstance(receipt, dict) or set(receipt) != {"schema", "source_commit", "source_tree", "dll", "toolchain"}:
            raise ValueError("DLL receipt has unknown/missing metadata fields; private fields cannot enter the package")
        if receipt.get("schema") != "chim.dll_build/1" or receipt.get("source_commit") != self.commit or receipt.get("source_tree") != self.tree:
            raise ValueError("DLL receipt is stale or belongs to a different exact source; run build first")
        if not isinstance(receipt["dll"], dict) or set(receipt["dll"]) != {"file", "bytes", "sha256"} or receipt["dll"]["file"] != "Release/chim.dll":
            raise ValueError("DLL receipt must identify only the actual Release/chim.dll")
        if not isinstance(receipt["toolchain"], dict):
            raise ValueError("DLL toolchain metadata must be an object")
        dll = self.verified_file(receipt["dll"])
        if len(dll) != receipt["dll"].get("bytes"):
            raise ValueError("DLL size changed")
        self.check_dll(dll)
        if receipt.get("toolchain", {}).get("configuration") != "Release" or receipt["toolchain"].get("triplet") != "x64-windows-static-md":
            raise ValueError("unsupported or incomplete DLL toolchain receipt")
        toolchain = receipt["toolchain"]
        if set(toolchain) != {"configuration", "triplet", "generator", "compiler", "dependencies", "vcpkg_manifest_sha256",
            "cmake_cache_sha256", "vcpkg_status_sha256", "working_build_inputs_sha256", "cmake_version"}:
            raise ValueError("DLL toolchain has unknown/missing metadata fields")
        compiler = toolchain.get("compiler", {})
        if not isinstance(compiler, dict) or set(compiler) != {"id", "version", "sha256"} or toolchain.get("dependencies") != self.PINS or compiler.get("id") != "MSVC" or not re.fullmatch(r"\d+(?:\.\d+){1,3}", compiler.get("version", "")):
            raise ValueError("DLL dependency/compiler identity and version pins are missing")
        if not all(isinstance(value, str) and re.fullmatch(r"[0-9a-f]{64}", value) for value in [compiler["sha256"], toolchain["vcpkg_manifest_sha256"], toolchain["vcpkg_status_sha256"], toolchain["working_build_inputs_sha256"], toolchain["cmake_cache_sha256"]]):
            raise ValueError("DLL source/toolchain hashes must be SHA256 values")
        if toolchain["generator"] != "Visual Studio 17 2022" or not re.fullmatch(r"cmake version [0-9A-Za-z.+_-]{1,48}", toolchain["cmake_version"]):
            raise ValueError("DLL generator/CMake version metadata is unsupported")
        if toolchain.get("vcpkg_manifest_sha256") != self.digest(self.blob("vcpkg.json")):
            raise ValueError("DLL source/toolchain input hashes are missing or changed")
        spec = json.loads(self.blob("packaging/assets.json"))
        if not isinstance(spec, dict) or spec.get("schema") not in {"chim.package_assets/1", "chim.package_assets/2"}:
            raise ValueError("unsupported package asset declaration")
        expected_fields = {"schema", "assets", "scripts", "plugin"}
        if spec["schema"] == "chim.package_assets/2":
            expected_fields.add("mcm_assets")
        if set(spec) != expected_fields:
            raise ValueError("package asset declaration has unknown or missing fields")
        if not isinstance(spec["assets"], list) or not isinstance(spec["scripts"], list) or spec["plugin"] not in {None, "plugin/CHIM.esp"}:
            raise ValueError("asset/script lists and authoritative plugin declaration are malformed")
        mcm_assets = spec.get("mcm_assets", [])
        expected_mcm = {"Data/MCM/Config/CHIM/config.json", "Data/MCM/Config/CHIM/settings.ini"}
        if mcm_assets and (not isinstance(mcm_assets, list) or len(mcm_assets) != 2 or set(mcm_assets) != expected_mcm
            or spec["plugin"] != "plugin/CHIM.esp" or spec["scripts"] != ["papyrus/Source/CHIM_MCMConfig.psc"]):
            raise ValueError("CHIM MCM assets require the exact menu, script and authored plugin")
        if spec["schema"] == "chim.package_assets/2" and not mcm_assets:
            raise ValueError("CHIM MCM asset declaration is missing")
        if mcm_assets:
            config = json.loads(self.blob("Data/MCM/Config/CHIM/config.json"))
            if not isinstance(config, dict) or config.get("modName") != "CHIM":
                raise ValueError("CHIM MCM modName must match CHIM.esp")
            self.blob("Data/MCM/Config/CHIM/settings.ini")
            if args.with_scripts != args.with_plugin:
                raise ValueError("CHIM MCM script and plugin must be requested together")
        for name in spec["scripts"]:
            item = self.relative_name(name)
            if item.parent.as_posix() != "papyrus/Source" or not re.fullmatch(r"CHIM_[A-Za-z0-9_]+\.psc", item.name):
                raise ValueError("declare only authored papyrus/Source/CHIM_*.psc inputs")
            self.blob(name)
        if spec["plugin"]:
            self.blob(spec["plugin"])
        payloads = [("Data/SKSE/Plugins/chim.dll", dll, "cmake:Release/chim.dll", False)]
        for name in spec["assets"]:
            item = self.relative_name(name)
            template = name == "Data/SKSE/Plugins/chim.ini"
            if ".." in item.parts or "\\" in name or not (template or (name.startswith("Data/PrismaUI/views/CHIM4/") and item.suffix in {".css", ".js", ".html", ".png"})):
                raise ValueError("only intentional Prisma assets and the canonical chim.ini template can be staged")
            payloads.append((name, self.blob(name), "git:" + name, template))
        states, optional, provenance = self.optional(spec, args)
        payloads += optional
        if mcm_assets:
            states["mcm"] = "not_requested"
            if args.with_scripts and args.with_plugin:
                payloads.extend((name, self.blob(name), "git:" + name, False) for name in mcm_assets)
                states["mcm"] = "verified_receipt_only"
        payloads.sort(key=lambda row: row[0])
        if len({row[0].casefold() for row in payloads}) != len(payloads):
            raise ValueError("case-insensitive filename collision in package")
        files = [{"path": name, "bytes": len(data), "sha256": self.digest(data), "source": origin, "template": template}
            for name, data, origin, template in payloads]
        manifest = {"schema": "chim.stage_package/1", "source_commit": self.commit, "source_tree": self.tree,
            "dll_build": receipt, "components": states, "files": files, "content_sha256": self.digest(self.encoded(files)),
            "optional_provenance": provenance,
            "scope": "staging only; optional receipts are declared provenance, not compiler/record/gameplay qualification"}
        if args.dry_run:
            return manifest
        output.mkdir(parents=True, exist_ok=False)
        for name, data, _, _ in payloads:
            destination = self.ordinary(output / name)
            destination.parent.mkdir(parents=True, exist_ok=True)
            with destination.open("xb") as file:
                file.write(data)
            if self.digest(destination.read_bytes()) != self.digest(data):
                raise ValueError("staged bytes failed readback; partial output retained without a completion manifest")
        with (output / "manifest.json").open("xb") as file:
            file.write(self.encoded(manifest))
        return manifest


def main():
    """Expose explicit build and dry-run/stage operations, never installation or cleanup commands."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("operation", choices=["build", "stage"])
    parser.add_argument("--source", default=str(Path(__file__).resolve().parents[1]))
    parser.add_argument("--build-root", required=True)
    parser.add_argument("--cmake", default="cmake")
    parser.add_argument("--output")
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--with-scripts", action="store_true")
    parser.add_argument("--with-plugin", action="store_true")
    parser.add_argument("--optional-receipt", help="reviewed receipt relative to the isolated build root")
    args = parser.parse_args()
    if args.operation == "build" and (args.output or args.dry_run or args.with_scripts or args.with_plugin or args.optional_receipt):
        raise ValueError("dry-run/output/optional-component switches belong to stage, not build")
    package = Package(args.source, args.build_root)
    result = package.build_dll(args.cmake) if args.operation == "build" else package.stage(args)
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, TypeError, OSError, subprocess.SubprocessError) as error:
        print("Package refused: " + str(error), file=sys.stderr)
        sys.exit(1)
