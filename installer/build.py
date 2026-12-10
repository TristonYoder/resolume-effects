#!/usr/bin/env python3
"""Builds the release installers and portable zip for every component in the repo.

Components are discovered automatically:
  plugins/<Name>/component.json   kind "ffgl"  -> the built plugin from the CMake install dir
  extras/**/component.json        kind "files" -> files next to the manifest (see "files")

Outputs (in --out):
  macOS:   Resolume-Effects-<ver>-macOS.pkg   (one installer, a checkbox per component)
           resolume-effects-<ver>-macos.zip   (portable, manual install)
  Windows: windows/setup.iss                  (compile with Inno Setup's iscc)
           resolume-effects-<ver>-windows.zip

Usage:
  installer/build.py --platform macos   --install-dir install --version 2.0.0 [--out dist]
  installer/build.py --platform windows --install-dir install --version 2.0.0 [--out dist]

Copyright (C) 2026 Triston Yoder; 7 & Co. - AGPL-3.0-or-later
"""
import argparse
import fnmatch
import json
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path
from xml.sax.saxutils import escape

ROOT = Path(__file__).resolve().parent.parent
PRODUCT = "Resolume Effects"
PUBLISHER = "Triston Yoder; 7 & Co."
BUNDLE_PREFIX = "studio.7andco.resolume-effects"
EXTRAS_FOLDER = "7 & Co Resolume Effects"  # under the user's Documents
RESOLUME_APPS = ["Resolume Arena", "Resolume Avenue"]


def log(msg):
    print(msg, flush=True)


def discover(platform, install_dir):
    components = []
    for manifest in sorted(ROOT.glob("plugins/*/component.json")) + sorted(ROOT.glob("extras/**/component.json")):
        meta = json.loads(manifest.read_text())
        meta["dir"] = manifest.parent
        if meta["kind"] == "ffgl":
            name = manifest.parent.name
            artifact = install_dir / (name + (".bundle" if platform == "macos" else ".dll"))
            if not artifact.exists():
                sys.exit("missing build output for %s: %s" % (meta["id"], artifact))
            meta["payload"] = [artifact]
            readme = manifest.parent / "README.md"
            meta["docs"] = [readme] if readme.exists() else []
        elif meta["kind"] == "files":
            files = [p for p in sorted(manifest.parent.iterdir())
                     if p.name not in ("component.json", "Icon\r", ".DS_Store") and any(fnmatch.fnmatch(p.name.lower(), pat.lower()) for pat in meta.get("files", ["*"]))]
            required = meta.get("require", [])
            if required and not any(fnmatch.fnmatch(p.name.lower(), pat.lower()) for p in files for pat in required):
                log("skip %s: none of %s present in %s" % (meta["id"], required, manifest.parent.relative_to(ROOT)))
                continue
            meta["payload"] = files
            meta["docs"] = []
        else:
            sys.exit("unknown kind %r in %s" % (meta["kind"], manifest))
        components.append(meta)
        log("component %-34s %s" % (meta["id"], ", ".join(p.name for p in meta["payload"])))
    if not components:
        sys.exit("no components found")
    return components


JUNK = shutil.ignore_patterns("Icon\r", ".DS_Store", "._*")


def copy(src, dst_dir):
    dst_dir.mkdir(parents=True, exist_ok=True)
    if src.is_dir():
        shutil.copytree(src, dst_dir / src.name, symlinks=True, ignore=JUNK)
    else:
        shutil.copy2(src, dst_dir / src.name)


def common_docs(dst):
    dst.mkdir(parents=True, exist_ok=True)
    shutil.copy2(ROOT / "LICENSE", dst / "LICENSE.txt")
    shutil.copy2(ROOT / "THIRD_PARTY_NOTICES.md", dst / "THIRD_PARTY_NOTICES.md")


def portable_zip(platform, components, version, out):
    """Zip laid out like the user's Documents folder, plus install notes."""
    with tempfile.TemporaryDirectory() as tmp:
        top = Path(tmp) / ("resolume-effects-%s" % version)
        for c in components:
            if c["kind"] == "ffgl":
                for p in c["payload"]:
                    copy(p, top / "Extra Effects")
                for d in c["docs"]:
                    shutil.copy2(d, top / "Extra Effects" / ("%s README.md" % c["dir"].name))
            else:
                for p in c["payload"]:
                    copy(p, top / c.get("destination", "Extras") / c["dir"].name)
        common_docs(top)
        notes = (ROOT / "installer" / ("INSTALL-%s.txt" % platform)).read_text()
        (top / "INSTALL.txt").write_text(notes.replace("{{VERSION}}", version))

        zpath = out / ("resolume-effects-%s-%s.zip" % (version, platform))
        if platform == "macos":
            # ditto preserves bundle structure and code signatures
            subprocess.run(["ditto", "-c", "-k", "--norsrc", "--noextattr", "--keepParent", str(top), str(zpath)], check=True)
        else:
            with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
                for f in sorted(top.rglob("*")):
                    z.write(f, f.relative_to(top.parent))
        log("wrote %s" % zpath)


# ----------------------------------------------------------------------------------------- macOS

POSTINSTALL = r"""#!/bin/bash
# Copies this component from the staging folder into the logged-in user's folders.
set -e
STAGE="/Library/Application Support/7 & Co/Resolume Effects/{id}"
CONSOLE_USER=$(stat -f%Su /dev/console)
USER_HOME=$(dscl . -read "/Users/$CONSOLE_USER" NFSHomeDirectory | awk '{{print $2}}')
# install_into <dest> [subfolder of the stage to copy, default: everything]
install_into() {{
  mkdir -p "$1"
  for item in "$STAGE/${{2:-.}}"/*; do
    rm -rf "$1/$(basename "$item")"
    cp -R "$item" "$1/"
    xattr -dr com.apple.quarantine "$1/$(basename "$item")" 2>/dev/null || true
  done
  chown -R "$CONSOLE_USER" "$1"
}}
{body}
exit 0
"""

FFGL_BODY = r"""installed=0
for app in "Resolume Arena" "Resolume Avenue"; do
  if [ -d "$USER_HOME/Documents/$app" ]; then
    install_into "$USER_HOME/Documents/$app/Extra Effects" plugin; installed=1
  fi
done
# Nothing found: assume Arena, so it's in place when Resolume is first launched.
[ $installed = 1 ] || install_into "$USER_HOME/Documents/Resolume Arena/Extra Effects" plugin
if [ -d "$STAGE/docs" ]; then install_into "$USER_HOME/Documents/{extras}/Docs" docs; fi
"""

FILES_BODY = r"""install_into "$USER_HOME/Documents/{extras}/{dest}/{name}"
"""


def build_macos_pkg(components, version, out, installer_identity):
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        pkgs = tmp / "pkgs"
        pkgs.mkdir()
        choices = []
        for c in components:
            cid = c["id"]
            root = tmp / "roots" / cid
            stage = root / "Library/Application Support/7 & Co/Resolume Effects" / cid
            if c["kind"] == "ffgl":
                for p in c["payload"]:
                    copy(p, stage / "plugin")
                for d in c["docs"]:
                    (stage / "docs").mkdir(parents=True, exist_ok=True)
                    shutil.copy2(d, stage / "docs" / ("%s README.md" % c["dir"].name))
            else:
                for p in c["payload"]:
                    copy(p, stage)

            scripts = tmp / "scripts" / cid
            scripts.mkdir(parents=True)
            body = FFGL_BODY.format(extras=EXTRAS_FOLDER) if c["kind"] == "ffgl" else FILES_BODY.format(
                extras=EXTRAS_FOLDER, dest=c.get("destination", "Extras"), name=c["dir"].name)
            post = scripts / "postinstall"
            post.write_text(POSTINSTALL.format(id=cid, body=body))
            post.chmod(0o755)

            # Plugin bundles must not be "relocatable", or the installer may update a copy it finds
            # elsewhere on disk (e.g. a build folder) instead of installing into the staging folder.
            plist = tmp / ("%s.plist" % cid)
            subprocess.run(["pkgbuild", "--analyze", "--root", str(root), str(plist)], check=True, capture_output=True)
            subprocess.run(["plutil", "-replace", "BundleIsRelocatable", "-bool", "NO", str(plist)], check=False)
            entries = subprocess.run(["plutil", "-convert", "json", "-o", "-", str(plist)], check=True, capture_output=True, text=True).stdout
            for i in range(len(json.loads(entries))):
                subprocess.run(["plutil", "-replace", "%d.BundleIsRelocatable" % i, "-bool", "NO", str(plist)], check=True)

            pkg_id = "%s.%s" % (BUNDLE_PREFIX, cid)
            subprocess.run(["pkgbuild", "--root", str(root), "--install-location", "/",
                            "--component-plist", str(plist), "--scripts", str(scripts),
                            "--identifier", pkg_id, "--version", version,
                            str(pkgs / ("%s.pkg" % cid))], check=True)
            choices.append((c, pkg_id))

        res = tmp / "resources"
        res.mkdir()
        shutil.copy2(ROOT / "LICENSE", res / "LICENSE.txt")
        items = "".join("<li><b>%s</b> - %s</li>" % (escape(c["name"]), escape(c["description"])) for c, _ in choices)
        (res / "welcome.html").write_text(
            "<html><body style='font-family:-apple-system,sans-serif'><h2>%s %s</h2>"
            "<p>by %s</p><p>Includes:</p><ul>%s</ul>"
            "<p>Plugins go into <code>Documents/Resolume Arena/Extra Effects</code> (and Avenue's, if present). "
            "Quit Resolume before installing and restart it afterwards.</p></body></html>"
            % (PRODUCT, version, escape(PUBLISHER), items))

        outline = "".join('<line choice="%s"/>' % c["id"] for c, _ in choices)
        choice_xml = "".join(
            '<choice id="%s" title="%s" description="%s" start_selected="true">'
            '<pkg-ref id="%s"/></choice>'
            % (c["id"], escape(c["name"], {'"': "&quot;"}), escape(c["description"], {'"': "&quot;"}), pid)
            for c, pid in choices)
        refs = "".join('<pkg-ref id="%s" version="%s">%s.pkg</pkg-ref>' % (pid, version, c["id"]) for c, pid in choices)
        dist = tmp / "distribution.xml"
        dist.write_text(
            '<?xml version="1.0" encoding="utf-8"?>'
            '<installer-gui-script minSpecVersion="2">'
            '<title>%s %s</title>'
            '<welcome file="welcome.html"/><license file="LICENSE.txt"/>'
            '<options customize="always" require-scripts="false" hostArchitectures="arm64,x86_64"/>'
            '<domains enable_anywhere="false" enable_currentUserHome="false" enable_localSystem="true"/>'
            '<os-version min="11.0"/>'
            '<choices-outline>%s</choices-outline>%s%s'
            '</installer-gui-script>' % (PRODUCT, version, outline, choice_xml, refs))

        pkg = out / ("Resolume-Effects-%s-macOS.pkg" % version)
        cmd = ["productbuild", "--distribution", str(dist), "--package-path", str(pkgs), "--resources", str(res)]
        if installer_identity:
            cmd += ["--sign", installer_identity, "--timestamp"]
        subprocess.run(cmd + [str(pkg)], check=True)
        log("wrote %s%s" % (pkg, " (signed)" if installer_identity else " (unsigned)"))


# --------------------------------------------------------------------------------------- Windows

def build_windows_iss(components, version, out):
    """Writes an Inno Setup script. Paths inside it are relative to the script's folder."""
    iss_dir = out / "windows"
    payload_root = iss_dir / "payload"
    if payload_root.exists():
        shutil.rmtree(payload_root)
    for c in components:
        if c["kind"] == "ffgl":
            for p in c["payload"]:
                copy(p, payload_root / c["id"] / "plugin")
            for d in c["docs"]:
                (payload_root / c["id"] / "docs").mkdir(parents=True, exist_ok=True)
                shutil.copy2(d, payload_root / c["id"] / "docs" / ("%s README.md" % c["dir"].name))
        else:
            for p in c["payload"]:
                copy(p, payload_root / c["id"])
    common_docs(iss_dir)

    lines = [
        "; Generated by installer/build.py - do not edit by hand.",
        "[Setup]",
        "AppId={{7A3C5E2B-6F1D-4C8E-9B2A-5D7E1F0C3A64}",
        "AppName=%s" % PRODUCT,
        "AppVersion=%s" % version,
        "AppPublisher=%s" % PUBLISHER,
        "AppPublisherURL=https://github.com/TristonYoder/resolume-effects",
        "DefaultDirName={localappdata}\\7 & Co\\Resolume Effects",
        "DisableDirPage=yes",
        "DisableProgramGroupPage=yes",
        "PrivilegesRequired=lowest",
        "ArchitecturesAllowed=x64compatible",
        "ArchitecturesInstallIn64BitMode=x64compatible",
        "LicenseFile=LICENSE.txt",
        "OutputDir=..",
        "OutputBaseFilename=Resolume-Effects-%s-Windows-Setup" % version,
        "Compression=lzma2",
        "SolidCompression=yes",
        "WizardStyle=modern",
        "UninstallDisplayName=%s" % PRODUCT,
        "",
        "[Types]",
        "Name: \"full\"; Description: \"Everything\"",
        "Name: \"custom\"; Description: \"Choose components\"; Flags: iscustom",
        "",
        "[Components]",
    ]
    for c in components:
        lines.append('Name: "%s"; Description: "%s - %s"; Types: full custom' % (
            c["id"].replace("-", "_"), c["name"], c["category"]))
    lines += ["", "[Files]", "; Keep the docs next to the uninstaller", 'Source: "LICENSE.txt"; DestDir: "{app}"',
              'Source: "THIRD_PARTY_NOTICES.md"; DestDir: "{app}"']
    for c in components:
        comp = c["id"].replace("-", "_")
        src = "payload\\%s\\*" % c["id"]
        if c["kind"] == "ffgl":
            for app in RESOLUME_APPS:
                check = "ResolumeInstalled('%s')" % app
                lines.append('Source: "payload\\%s\\plugin\\*"; DestDir: "{userdocs}\\%s\\Extra Effects"; Components: %s; '
                             'Check: %s; Flags: ignoreversion recursesubdirs createallsubdirs' % (c["id"], app, comp, check))
            if c["docs"]:
                lines.append('Source: "payload\\%s\\docs\\*"; DestDir: "{userdocs}\\%s\\Docs"; Components: %s; '
                             'Flags: ignoreversion' % (c["id"], EXTRAS_FOLDER, comp))
        else:
            dest = "{userdocs}\\%s\\%s\\%s" % (EXTRAS_FOLDER, c.get("destination", "Extras"), c["dir"].name)
            lines.append('Source: "%s"; DestDir: "%s"; Components: %s; Flags: ignoreversion recursesubdirs createallsubdirs'
                         % (src, dest, comp))
    lines += [
        "",
        "[Code]",
        "// Install into Arena and/or Avenue if their Documents folder exists; Arena if neither does.",
        "function ResolumeInstalled(App: String): Boolean;",
        "var Arena, Avenue: Boolean;",
        "begin",
        "  Arena := DirExists(ExpandConstant('{userdocs}\\Resolume Arena'));",
        "  Avenue := DirExists(ExpandConstant('{userdocs}\\Resolume Avenue'));",
        "  if App = 'Resolume Arena' then Result := Arena or not Avenue",
        "  else Result := Avenue;",
        "end;",
        "",
    ]
    iss = iss_dir / "setup.iss"
    iss.write_text("\r\n".join(lines), encoding="utf-8-sig")
    log("wrote %s" % iss)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--platform", choices=["macos", "windows"], required=True)
    ap.add_argument("--install-dir", required=True, type=Path)
    ap.add_argument("--version", required=True)
    ap.add_argument("--out", default=ROOT / "dist", type=Path)
    ap.add_argument("--installer-identity", default=os.environ.get("MACOS_INSTALLER_IDENTITY", ""),
                    help="Developer ID Installer identity for signing the .pkg (optional)")
    args = ap.parse_args()

    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    components = discover(args.platform, args.install_dir.resolve())
    portable_zip(args.platform, components, args.version, out)
    if args.platform == "macos":
        build_macos_pkg(components, args.version, out, args.installer_identity)
    else:
        build_windows_iss(components, args.version, out)


if __name__ == "__main__":
    main()
