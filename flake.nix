{
  description = "Resolume Effects: open-source FFGL plugins for Resolume Arena & Avenue (Triston Yoder; 7 & Co.)";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";
    # Same commit as the external/ffgl submodule (flake sources don't include submodules).
    ffgl = {
      url = "github:resolume/ffgl/5b6e07840277df9ec35a228b9eb067636316350f";
      flake = false;
    };
  };

  outputs = { self, nixpkgs, ffgl }:
    let
      inherit (nixpkgs) lib;
      systems = [ "aarch64-darwin" "x86_64-darwin" ];
      forAllSystems = f: lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});

      # Single source of truth for the version: RFX_VERSION in CMakeLists.txt.
      version = builtins.head (builtins.match ''.*set\(RFX_VERSION "([^"]+)".*'' (builtins.readFile ./CMakeLists.txt));

      mkPackage = pkgs: pkgs.stdenv.mkDerivation {
        pname = "resolume-effects";
        inherit version;
        src = lib.cleanSource ./.;

        nativeBuildInputs = [ pkgs.cmake pkgs.jq ];
        cmakeFlags = [
          "-DFFGL_DIR=${ffgl}"
          "-DRFX_VERSION=${version}"
          "-DRFX_BUILD_TESTS=OFF"
          "-DCMAKE_OSX_ARCHITECTURES=${if pkgs.stdenv.hostPlatform.isAarch64 then "arm64" else "x86_64"}"
        ];

        # Layout: $out/Extra Effects/*.bundle and $out/share/resolume-effects/{Docs,<extras destination>}
        postInstall = ''
          share="$out/share/resolume-effects"
          mkdir -p "$out/Extra Effects" "$share/Docs"
          mv "$out"/*.bundle "$out/Extra Effects/"

          for dir in "$src"/plugins/*/; do
            name=$(basename "$dir")
            [ -f "$dir/README.md" ] && cp "$dir/README.md" "$share/Docs/$name README.md"
          done

          # Companion files: every extras/**/component.json of kind "files".
          find "$src/extras" -name component.json | while read -r manifest; do
            dir=$(dirname "$manifest"); name=$(basename "$dir")
            dest=$(jq -r '.destination // "Extras"' "$manifest")
            mkdir -p "$share/$dest/$name"
            jq -r '.files[]' "$manifest" | while read -r pattern; do
              for f in "$dir"/$pattern; do [ -e "$f" ] && cp -R "$f" "$share/$dest/$name/"; done
            done
          done

          cp "$src/LICENSE" "$src/THIRD_PARTY_NOTICES.md" "$share/"
        '';

        meta = {
          description = "FFGL plugins for Resolume Arena & Avenue (Lyric Flip blend mode, ...)";
          homepage = "https://github.com/TristonYoder/resolume-effects";
          license = lib.licenses.agpl3Plus;
          platforms = systems;
        };
      };

      # Copies the plugins into Resolume's Extra Effects folder(s) and companion files into
      # ~/Documents/7 & Co Resolume Effects. Copies (not symlinks), since the store is read-only and
      # Resolume expects real bundles it can scan.
      mkInstaller = pkgs: pkg: pkgs.writeShellApplication {
        name = "resolume-effects-install";
        runtimeInputs = [ pkgs.coreutils ];
        text = ''
          usage() {
            cat <<EOF
          Usage: resolume-effects-install [--app "Resolume Arena"]... [--no-extras] [--uninstall]

          Installs ${pkg.name} into ~/Documents/<app>/Extra Effects. Without --app, installs into
          every Resolume app folder that exists (Arena if none do). Restart Resolume afterwards.
          EOF
          }
          apps=(); extras=1; uninstall=0
          while [ $# -gt 0 ]; do
            case "$1" in
              --app) apps+=("$2"); shift 2 ;;
              --no-extras) extras=0; shift ;;
              --uninstall) uninstall=1; shift ;;
              -h|--help) usage; exit 0 ;;
              *) echo "unknown option: $1" >&2; usage >&2; exit 1 ;;
            esac
          done

          docs="$HOME/Documents"
          if [ ''${#apps[@]} -eq 0 ]; then
            for app in "Resolume Arena" "Resolume Avenue"; do [ -d "$docs/$app" ] && apps+=("$app"); done
            [ ''${#apps[@]} -gt 0 ] || apps=("Resolume Arena")
          fi

          # put <src> <dest dir>: replace dest/<name> with a writable copy of src
          put() {
            mkdir -p "$2"
            rm -rf "''${2:?}/$(basename "$1")"
            if [ $uninstall = 0 ]; then
              cp -R --no-preserve=ownership "$1" "$2/"
              chmod -R u+w "$2/$(basename "$1")"
              echo "installed $2/$(basename "$1")"
            else
              echo "removed $2/$(basename "$1")"
            fi
          }

          for app in "''${apps[@]}"; do
            for bundle in "${pkg}/Extra Effects/"*; do put "$bundle" "$docs/$app/Extra Effects"; done
          done

          if [ $extras = 1 ]; then
            target="$docs/7 & Co Resolume Effects"
            for item in "${pkg}/share/resolume-effects/"*; do
              if [ -d "$item" ]; then
                for sub in "$item"/*; do put "$sub" "$target/$(basename "$item")"; done
              else
                put "$item" "$target"
              fi
            done
          fi
          [ $uninstall = 1 ] || echo "Done. Restart Resolume to load the plugins."
        '';
      };

      # Shared module options for home-manager and nix-darwin.
      moduleOptions = { lib, pkgs, ... }: {
        enable = lib.mkEnableOption "Resolume Effects FFGL plugins";
        package = lib.mkOption {
          type = lib.types.package;
          default = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
          description = "The resolume-effects package to install.";
        };
        apps = lib.mkOption {
          type = lib.types.listOf lib.types.str;
          default = [ ];
          example = [ "Resolume Arena" "Resolume Avenue" ];
          description = "Resolume apps to install into. Empty = every app folder that exists (Arena if none).";
        };
        extras = lib.mkOption {
          type = lib.types.bool;
          default = true;
          description = "Also install companion files (docs, ProPresenter themes) into ~/Documents/7 & Co Resolume Effects.";
        };
      };

      installArgs = cfg:
        lib.concatMapStringsSep " " (a: "--app ${lib.escapeShellArg a}") cfg.apps
        + lib.optionalString (!cfg.extras) " --no-extras";
    in
    {
      packages = forAllSystems (pkgs: rec {
        resolume-effects = mkPackage pkgs;
        installer = mkInstaller pkgs resolume-effects;
        default = resolume-effects;
      });

      # nix run github:TristonYoder/resolume-effects            -> install
      # nix run github:TristonYoder/resolume-effects -- --help  -> options
      apps = forAllSystems (pkgs: {
        default = {
          type = "app";
          program = "${self.packages.${pkgs.stdenv.hostPlatform.system}.installer}/bin/resolume-effects-install";
          meta.description = "Install Resolume Effects into Resolume's Extra Effects folder";
        };
      });

      # home-manager: programs.resolume-effects.enable = true;
      homeManagerModules.default = { config, lib, pkgs, ... }:
        let cfg = config.programs.resolume-effects; in {
          options.programs.resolume-effects = moduleOptions { inherit lib pkgs; };
          config = lib.mkIf cfg.enable {
            home.activation.resolumeEffects = lib.hm.dag.entryAfter [ "writeBoundary" ] ''
              run ${mkInstaller pkgs cfg.package}/bin/resolume-effects-install ${installArgs cfg}
            '';
          };
        };

      # nix-darwin (no home-manager): installs for system.primaryUser on every switch.
      darwinModules.default = { config, lib, pkgs, ... }:
        let cfg = config.programs.resolume-effects; in {
          options.programs.resolume-effects = moduleOptions { inherit lib pkgs; };
          config = lib.mkIf cfg.enable {
            system.activationScripts.postActivation.text = ''
              echo "installing Resolume Effects for ${config.system.primaryUser}..." >&2
              sudo --user=${lib.escapeShellArg config.system.primaryUser} --set-home \
                ${mkInstaller pkgs cfg.package}/bin/resolume-effects-install ${installArgs cfg}
            '';
          };
        };

      formatter = forAllSystems (pkgs: pkgs.nixfmt);
    };
}
