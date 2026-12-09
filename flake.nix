# this flake is for building and developing rayx
#
# overview of commands:
# `nix build`     # build the rayx library from source and put result in ./result (symlink to nix store): lib/ with
#                 # librayx-core, share/RAYX/Data with its data
# `nix develop`   # development environment (provides build tools and dependencies)
#
# usage (local):
# nix (build|develop) [path/to/rayx[#target]]
# e.g.:
# `nix build`                 # the library from the current directory
# `nix build .#rayx-cuda`     # the library with cuda support
#
# usage (remote)
# `nix (build|develop) git+https://github.com/hz-b/rayx[?ref=(branchname|commithash)][#target]`
# e.g.:
# `nix build git+https://github.com/hz-b/rayx?ref=v1.2.0#rayx-cuda`   # a specific tagged release with cuda support
#
# development:
# `nix develop`                 # gcc 14, the toolchain the packages are built with
# `nix develop .#clang21`       # gcc14 and clang21 are the supported compilers
# `nix develop .#gcc14-cuda`    # gcc 14 with nvcc
# add -i (--ignore-environment) to build: otherwise cmake also finds libraries installed on your system, such as
# hdf5, and mixes their headers with the shell's:
# `nix develop -i .#clang21`
# build type, cuda and openmp are cmake options, e.g. in a shell:
# `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DRAYX_ENABLE_CUDA=OFF`

{
  description = "RAYX - An optics simulation software for synchrotron applications";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-25.05";
    self.submodules = true;
  };

  outputs = { self, nixpkgs }:
    let
      version = "1.1.0";
      supportedSystems = [ "x86_64-linux" ]; # TODO: add support for "x86_64-darwin" "aarch64-linux" "aarch64-darwin"
      forAllSystems = nixpkgs.lib.genAttrs supportedSystems;
      nixpkgsFor = forAllSystems (system: import nixpkgs { inherit system; });
      unfreeNixpkgsFor = forAllSystems (system: import nixpkgs { inherit system; config.allowUnfree = true; });

      # the supported compilers. each is a dev shell of the same name, which the ci builds and tests in
      toolchainsFor = forAllSystems (system:
        let
          pkgs = nixpkgsFor.${system};
        in
        {
          # builds the packages as well
          gcc14 = {
            inherit (pkgs) stdenv;
            openmp = pkgs.llvmPackages.openmp;
            cudaPackages = unfreeNixpkgsFor.${system}.cudaPackages;
          };
          clang21 = {
            inherit (pkgs.llvmPackages_21) stdenv openmp;
            cudaPackages = null; # nvcc is only used with gcc
          };
        });
    in {
      # the rayx library
      # usage:
      # nix build
      # nix build .#rayx-cuda
      packages = forAllSystems (system:
        let
          src = self; # ./.
          pkgs = nixpkgsFor.${system};
          inherit (toolchainsFor.${system}.gcc14) stdenv cudaPackages openmp;

          commonNativeBuildInputs = with pkgs; [
            git
            cmake
            ninja
          ];

          commonBuildInputs = [
            pkgs.hdf5
            openmp
          ];

          commonCmakeConfigureFlags = ''
            -DCMAKE_BUILD_TYPE=Release \
            -DRAYX_REQUIRE_CUDA=ON \
            -DRAYX_ENABLE_OPENMP=ON \
            -DRAYX_REQUIRE_OPENMP=ON \
            -DRAYX_ENABLE_H5=ON \
            -DRAYX_REQUIRE_H5=ON \
            -DRAYX_WERROR=OFF
          '';

          # the library, its headers' dependencies stay in the build: what cmake --install puts into a prefix, librayx-core
          # and its data
          mkRayx = { pname, cuda }: stdenv.mkDerivation {
            inherit pname version src;

            nativeBuildInputs = commonNativeBuildInputs;
            buildInputs = pkgs.lib.optionals cuda [
              cudaPackages.cuda_cudart
              cudaPackages.cuda_nvcc
              cudaPackages.cuda_cccl
            ] ++ commonBuildInputs;

            configurePhase = ''
              cmake -S . -B build -G "Ninja" \
                -DRAYX_ENABLE_CUDA=${if cuda then "ON" else "OFF"} \
                -DRAYX_BUILD_RAYX_TESTS=OFF \
                -DCMAKE_SKIP_BUILD_RPATH=ON \
                -DCMAKE_INSTALL_PREFIX=$out \
                ${commonCmakeConfigureFlags}
            '';

            buildPhase = ''
              cmake --build build --verbose
            '';

            installPhase = ''
              runHook preInstall
              cmake --install build
              runHook postInstall
            '';

            meta.description = "rayx, a library for tracing beamlines at synchrotron light sources";
          };
        in
        rec {
          rayx = mkRayx { pname = "rayx"; cuda = false; };
          rayx-cuda = mkRayx { pname = "rayx-cuda"; cuda = true; };
          default = rayx;
        }
      );

      # development environments, one per supported compiler
      # usage:
      # nix develop
      # nix develop .#clang21
      # TODO: put this into shell.nix and reference it here, to get more compatibility with nix-direnv
      devShells = forAllSystems (system:
        let
          pkgs = nixpkgsFor.${system};
          toolchains = toolchainsFor.${system};
          inherit (nixpkgs) lib;

          mkDevShell = toolchain: { cuda ? false }:
            pkgs.mkShell.override { inherit (toolchain) stdenv; } {
              nativeBuildInputs = with pkgs; [
                cmake
                ninja
                git
                gdb
                valgrind
                llvmPackages.clang-tools # clangd for format.sh
                python313
                python313Packages.pip
                python313Packages.numpy
                python313Packages.h5py
                python313Packages.matplotlib
              ] ++ lib.optionals cuda [ toolchain.cudaPackages.cuda_nvcc ];

              buildInputs = [ pkgs.hdf5 toolchain.openmp ]
                ++ lib.optionals cuda (with toolchain.cudaPackages; [ cuda_cudart cuda_cccl cuda_gdb ]);

              hardeningDisable = [ "fortify" ]; # fortify warns about every unoptimized (debug) compile

              # nvcc must compile host code with the compiler of the shell
              shellHook = lib.optionalString cuda ''
                export CUDAHOSTCXX="$(command -v "$CXX")"
              '';
            };
        in
        rec {
          gcc14 = mkDevShell toolchains.gcc14 { };
          gcc14-cuda = mkDevShell toolchains.gcc14 { cuda = true; };
          clang21 = mkDevShell toolchains.clang21 { };
          default = gcc14;
        }
      );
    };
}
