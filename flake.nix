{
  description = "Preview, inspect and package websites from your terminal";
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  outputs = { self, nixpkgs }: {
    packages = nixpkgs.lib.genAttrs [ "aarch64-darwin" "x86_64-linux" "aarch64-linux" ] (system:
      let pkgs = nixpkgs.legacyPackages.${system}; in {
        default = pkgs.stdenv.mkDerivation {
          pname = "zircon";
          version = "1.2.0";
          src = self;
          nativeBuildInputs = [ pkgs.makeWrapper ];
          makeFlags = [ "CC=cc" ];
          installPhase = ''
            mkdir -p $out/libexec
            cp -r bin/zircon bin/zircon-tools $out/libexec/
            makeWrapper $out/libexec/zircon $out/bin/zircon \
              --prefix PATH : ${pkgs.lib.makeBinPath [ pkgs.python3 pkgs.stdenv.cc ]} \
              --prefix NIX_CFLAGS_COMPILE " " "-I${pkgs.zlib.dev}/include" \
              --prefix NIX_LDFLAGS " " "-L${pkgs.zlib}/lib"
          '';
          doInstallCheck = true;
          installCheckPhase = ''
            $out/bin/zircon doctor examples/dist
            $out/bin/zircon pack examples/dist -o postcard
            ./postcard --verify
          '';
          meta.mainProgram = "zircon";
        };
      });
  };
}
