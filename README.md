# resolume-effects

Open-source FFGL plugins for [Resolume](https://resolume.com) Arena and Avenue, by Triston Yoder; 7 & Co.

| Plugin | Type | What it does |
|---|---|---|
| [Lyric Flip](plugins/LyricFlip/README.md) | Blend mode | Splits a lyric source in half (lyric on top, key below): the key becomes a frosted, mirrored window and the lyric drops into it. Can draw into your Advanced Output slices: 8 slots, each picking slices by name with its own size and position. |
| [Lyric Flip theme](extras/propresenter/LyricFlipTheme/README.md) | ProPresenter theme | "Dynamic Lyric" theme with the lyric line + box layout Lyric Flip expects. |

## Install

Download from [Releases](https://github.com/TristonYoder/resolume-effects/releases):

| Platform | Installer | Portable zip |
|---|---|---|
| macOS (Apple Silicon + Intel) | `Resolume-Effects-<ver>-macOS.pkg` | `resolume-effects-<ver>-macos.zip` |
| Windows (64-bit) | `Resolume-Effects-<ver>-Windows-Setup.exe` | `resolume-effects-<ver>-windows.zip` |

Quit Resolume, run the installer, tick the components you want, then restart Resolume.

- Plugins go into `Documents/Resolume Arena/Extra Effects` and/or `Documents/Resolume Avenue/Extra Effects`
  (whichever exist; Arena if neither does).
- Companion files (docs, ProPresenter themes) go into `Documents/7 & Co Resolume Effects`.

The portable zip has the same files, with an `INSTALL.txt` for manual installs.

### macOS with Nix

One-off install (builds from source, then copies into Resolume's Extra Effects folders):

```bash
nix run github:TristonYoder/resolume-effects
```

Options: `--app "Resolume Avenue"` (repeatable), `--no-extras`, `--uninstall`, `--help`
(pass them after `--`, e.g. `nix run github:TristonYoder/resolume-effects -- --uninstall`).

Declaratively, add the flake as an input (`resolume-effects.url = "github:TristonYoder/resolume-effects";`), then:

```nix
# home-manager
imports = [ inputs.resolume-effects.homeManagerModules.default ];
programs.resolume-effects.enable = true;

# or nix-darwin without home-manager (installs for system.primaryUser)
imports = [ inputs.resolume-effects.darwinModules.default ];
programs.resolume-effects.enable = true;
```

Both reinstall on every switch. Optional settings: `apps = [ "Resolume Arena" ];` and `extras = false;`.
Plugins are copied rather than symlinked, since Resolume needs real bundles; Nix builds them for
your Mac's architecture and ad-hoc signs them.

## Build from source

Requirements: CMake 3.20+, and Xcode command-line tools (macOS) or Visual Studio 2022 (Windows).

```bash
git clone --recursive https://github.com/TristonYoder/resolume-effects.git
cd resolume-effects
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure   # macOS: offscreen render tests
cmake --install build --prefix install                  # plugins land in ./install
```

On macOS, ad-hoc sign a local build before loading it: `codesign --force --sign - install/*.bundle`.

## Releasing

Everything is automated in [`.github/workflows/build.yml`](.github/workflows/build.yml):

- **Every push / pull request:** builds every component for macOS (universal) and Windows (x64), runs
  the render tests, builds both installers and the portable zips, and uploads them as workflow artifacts.
- **Push a tag** (`git tag v2.1.0 && git push origin v2.1.0`): the same, plus signing and notarization
  (when the secrets below are set), then a GitHub Release with everything attached.

Installers are built by [`installer/build.py`](installer/build.py). Run it locally after `cmake --install`:

```bash
python3 installer/build.py --platform macos --install-dir install --version 2.1.0   # -> dist/*.pkg, dist/*.zip
```

### macOS signing secrets (optional, recommended)

Without these, the plugins are ad-hoc signed and the `.pkg` is unsigned, so Gatekeeper warns on
first run (right-click → Open gets past it). With them, the installer is signed and notarized. Add
them under **Settings → Secrets and variables → Actions**:

| Secret | Value |
|---|---|
| `MACOS_CERT_P12` | Your *Developer ID Application* **and** *Developer ID Installer* certificates + keys, exported together as one .p12, base64-encoded (`base64 -i certs.p12 \| pbcopy`) |
| `MACOS_CERT_PASSWORD` | The .p12 export password |
| `MACOS_APP_IDENTITY` | e.g. `Developer ID Application: Your Name (TEAMID)` |
| `MACOS_INSTALLER_IDENTITY` | e.g. `Developer ID Installer: Your Name (TEAMID)` |
| `APPLE_API_KEY_P8` | App Store Connect API key (.p8), base64-encoded. Users and Access → Integrations → Keys |
| `APPLE_API_KEY_ID` | That key's ID |
| `APPLE_API_ISSUER_ID` | The issuer ID shown on the same page |

Windows builds are unsigned; SmartScreen may show "More info → Run anyway" until the installer builds reputation.

## Adding components

Every component is a folder with a `component.json`. The build, installers and release pick it up automatically.

### A new FFGL plugin (effect, blend mode or source)

1. Create `plugins/<Name>/` with your source and a `CMakeLists.txt`:
   `add_ffgl_plugin(<Name> BUNDLE_ID studio.7andco.ffgl.<name> SOURCES <files>)`
2. Add `add_subdirectory(plugins/<Name>)` to the root `CMakeLists.txt`.
3. Add `plugins/<Name>/component.json` and a `README.md` (installed into the Docs folder):
   ```json
   { "id": "myeffect", "name": "My Effect", "kind": "ffgl", "category": "Effects",
     "description": "One line shown in the installer." }
   ```
4. Give it a unique 4-character FFGL plugin ID. Taken: `TYLF` (Lyric Flip).

### Companion files (ProPresenter themes, presets, ...)

Create `extras/<group>/<Name>/` with the files and a `component.json`:

```json
{ "id": "my-theme", "name": "My ProPresenter theme", "kind": "files", "category": "ProPresenter",
  "description": "Shown in the installer.", "files": ["*.protheme", "README.md"],
  "require": ["*.protheme"], "destination": "ProPresenter" }
```

They install to `Documents/7 & Co Resolume Effects/<destination>/<Name>`. `require` makes the build
skip the component until those files exist.

## License

[GNU AGPL-3.0](LICENSE), Copyright © 2026 Triston Yoder; 7 & Co.

Built with the [FFGL SDK](https://github.com/resolume/ffgl) (BSD 3-Clause, included as a git
submodule). Windows builds statically link GLEW. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
Resolume is a trademark of Resolume B.V.; this project is not affiliated with or endorsed by Resolume.
