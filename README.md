<div align="center">
  <img src="https://github.com/user-attachments/assets/44d0875e-d46f-40eb-88ea-ea89875f2f99" width="100px" alt="OpenRBX logo">

  [Website] | [Wiki] | [Discord] | [Contributing]
</div>

[Website]: https://openrbx.com/
[Wiki]: https://openrbx.com/wiki/
[Discord]: https://discord.gg/2JcBQFxVPv
[Contributing]: CONTRIBUTING.md

# OpenRBX

OpenRBX is a source port of Roblox from December 2007, both the client and the server. It is built from the code recovered by [RBXDecomp](https://github.com/OpenRBX-org/RBXDecomp).

<img width="2559" height="1390" alt="Screenshot 2026-12-13 145626" src="https://github.com/user-attachments/assets/0f1dacd1-b3df-48af-a2d7-14dc2ec23748" />

If you just want to play or host a server, grab one of the builds below. You only have to compile it yourself if you want to work on it.

## Getting OpenRBX

### Download

Builds of the Player, the Studio and the Server are on the [releases page](https://github.com/OpenRBX-org/OpenRBX/releases/tag/continuous).

Keep in mind that none of them include the `content` folder, because we can't ship Roblox's assets. You have to copy it from a 2007 Roblox client, see the [wiki](https://openrbx.com/wiki/) for more information.

### Compiling from Source

| Platform | Setup | Notes |
|----------|-------|-------|
| Windows (x64) | `Setup.bat` | |
| Linux (x64) | `./Setup.sh` | |
| Linux (ARM64) | `./Setup.sh` | |
| Web | [Building for Web](#building-for-web) | Player only |

#### Prerequisites (Windows)

* [Git](https://git-scm.com/downloads)
* [Visual Studio](https://visualstudio.microsoft.com/) 2022 or later with the Desktop development with C++ workload
* [Python](https://www.python.org/downloads/) 3.10 or later

#### Prerequisites (Linux)

* Git
* `sudo` rights

`Setup.sh` installs everything else with `apt` or `dnf`. On other distros you have to install the packages listed in it yourself.

#### Building

```sh
# Clone the repo
git clone https://github.com/OpenRBX-org/OpenRBX.git
```

Then run `Setup.bat` on Windows or `./Setup.sh` on Linux. It configures and builds everything, and you run it again whenever you need to rebuild.

`OpenRBXPlayer`, `OpenRBXStudio` and `WebService` end up in the `build` folder. Just like the downloads, they need a `content` folder next to them.

CMake options can be passed to the setup script, for example `Setup.bat -DCMAKE_BUILD_TYPE=Debug`.

#### Building for Web

There's no setup script for the web build. You need the [Emscripten SDK](https://emscripten.org/docs/getting_started/downloads.html) active in your shell (we use 7.0.5), plus CMake, Ninja and GCC, because the shader compiler still has to be built for your own machine.

```sh
emcmake cmake -S . -B build-web -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-web --target player
```

This gives you `OpenRBXPlayer.html` in `build-web`. Please note that opening it straight from disk won't work, it has to come from a web server that sends the `Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy: require-corp` headers. `emrun` does this:

```sh
emrun build-web/OpenRBXPlayer.html
```

The page asks for the `content` folder when it opens. To package it into the build instead, add `-DOPENRBX_WEB_CONTENT=path/to/content` to the first command.

## Contributing

See the [contributing guide](CONTRIBUTING.md). Bugs and feature requests go to [issues](https://github.com/OpenRBX-org/OpenRBX/issues).

## License

The OpenRBX source code is licensed under the [GNU General Public License v3.0](LICENSE).

This project includes third-party components that are separately licensed.
Those components are not covered by the license above and remain subject to their original licenses.
