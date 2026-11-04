{
  description = "Ardour with a native Wayland backend in ydk";

  # Same nixpkgs revision as the one the fork was developed and tested with.
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/c59305bab2065cfecc4944690d9eedbb56f3a9fa";

  outputs =
    { self, nixpkgs }:
    let
      lib = nixpkgs.lib;
      # Only x86_64-linux was built and run. aarch64-linux is declared, not tested.
      systems = [ "x86_64-linux" "aarch64-linux" ];
      forAll = f: lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});

      # The flake source has no .git, so waf reads libs/ardour/revision.cc.
      # The nixpkgs derivation writes that file from `version`.
      rev = self.shortRev or self.dirtyShortRev or "dirty";

      mkArdour =
        pkgs:
        pkgs.ardour.overrideAttrs (old: {
          version = "9.99-wl-0-g${rev}";
          src = self;
          # as-flags.patch and default-plugin-search-paths.patch still apply, so they stay.
          buildInputs = old.buildInputs ++ (with pkgs; [ wayland libxkbcommon ]);
          # No git history in the source, so the tests need no extra setup, but they
          # add a long build step. Run them in the dev shell with ./waf test.
          doCheck = false;
          meta = old.meta // {
            description = "Ardour with a native Wayland backend (set GDK_BACKEND=wayland)";
            homepage = "https://github.com/diegobarrosaraya/ardour";
            mainProgram = "ardour9";
          };
        });
    in
    {
      packages = forAll (pkgs: rec {
        ardour-wayland = mkArdour pkgs;
        default = ardour-wayland;
      });

      overlays.default = final: _prev: { ardour-wayland = self.packages.${final.stdenv.hostPlatform.system}.default; };

      apps = forAll (
        pkgs:
        let
          pkg = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
        in
        {
          default = {
            type = "app";
            meta.description = "Run Ardour";
            program = lib.getExe pkg;
          };
          # X11 stays the default backend of this fork. WAYLAND_DISPLAY alone does not select Wayland.
          wayland = {
            type = "app";
            meta.description = "Run Ardour";
            program = lib.getExe (
              pkgs.writeShellScriptBin "ardour-wayland" ''
                export GDK_BACKEND=wayland
                exec ${lib.getExe pkg} "$@"
              ''
            );
          };
        }
      );

      devShells = forAll (pkgs: {
        default = pkgs.mkShell {
          inputsFrom = [ self.packages.${pkgs.stdenv.hostPlatform.system}.default ];
          packages = with pkgs; [
            wayland wayland.dev wayland-scanner wayland-protocols
            libxkbcommon libxkbcommon.dev libx11 libxext libxi libxrandr libxinerama
            libxcb libpng libjpeg gdk-pixbuf git gdb weston grim imagemagick valgrind xorg-server
          ];
          # AS=as in the environment breaks the Ardour build.
          shellHook = "unset AS";
        };
      });
    };
}
