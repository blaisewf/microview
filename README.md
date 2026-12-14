# MicroView

Minimal, full-screen USB microscope viewer for **Linux, Windows and macOS**.
Native C, SDL3, GPU scaling, no Electron, no frameworks.

- Full-screen by default
- Highest camera resolution and frame rate available
- GPU linear interpolation (e.g. 640×480 → 1920×1080 or your monitor size)
- **Ctrl + mouse wheel** zoom anchored at the cursor
- Drag to pan, double-click / `0` to reset
- Automatic camera reconnect
- Static builds, no runtime dependencies (see releases)

## Install (Linux, prebuilt)

Download `MicroView-<version>-linux-x86_64.tar.gz` from
[Releases](https://github.com/blaisewf/microview/releases), extract it and run:

```sh
tar xzf MicroView-*.tar.gz
cd MicroView-*
./install.sh          # installs to ~/.local
```

Then launch **MicroView** from your application menu, or run `microview`.

## Install (Windows, prebuilt)

Download `MicroView-<version>-windows-x86_64.zip`, extract it and run
`MicroView.exe`. Windows SmartScreen may warn about an unknown publisher:
choose *More info → Run anyway*.

## Install (macOS, prebuilt, Apple Silicon)

Download `MicroView-<version>-macos-arm64.zip`, extract it and drag
`MicroView.app` into *Applications*. The first time, right-click the app and
choose *Open* (Gatekeeper warning), then allow camera access when asked.

## Build

Requirements: CMake ≥ 3.20, a C11 compiler and SDL3 ≥ 3.2.
If SDL3 is not found, CMake downloads and builds it automatically.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/microview
```

Useful options:

```sh
./build/microview --list              # list cameras and formats
./build/microview --device 1          # use the second camera
./build/microview --size 1920x1080    # window size (default)
./build/microview --windowed          # start windowed
```

## Controls

| Action | Input |
|---|---|
| Zoom at cursor | **Ctrl + mouse wheel** |
| Pan when zoomed | Left-drag |
| Reset zoom | Double-click, or `0` |
| Full screen | `F11` |
| Leave full screen | `Esc` |
| Quit | `Q` |

## Notes on quality

The camera is opened at its largest supported format and highest frame rate.
Everything is then scaled on the GPU with linear filtering; upscaling does not
invent detail, but it preserves the full sensor image without compression.
On a 1920×1080 display the default window is exactly 1920×1080.

## Why not HiView?

HiView is a Windows application. Wine has no DirectShow/V4L2 video capture
support, so it cannot see USB microscopes. MicroView talks to the camera
natively through SDL3 (V4L2 / Media Foundation / AVFoundation).

## License

MIT. See [LICENSE](LICENSE).

---

# MicroView (Español)

Visor minimalista a pantalla completa para microscopios USB, nativo y
multiplataforma (Linux, Windows, macOS).

- Pantalla completa por defecto y resolución máxima de la cámara.
- Interpolación GPU (640×480 → 1920×1080 o la resolución del monitor).
- **Ctrl + rueda** para hacer zoom donde está el cursor.
- Arrastrar para mover, doble clic o `0` para reiniciar el zoom.
- Reconexión automática si se desconecta la cámara.

Instalación en Linux desde la release:

```sh
tar xzf MicroView-*.tar.gz
cd MicroView-*
./install.sh
```

En Windows basta con descomprimir el `.zip` y ejecutar `MicroView.exe`
(SmartScreen → *Más información → Ejecutar de todas formas*). En macOS
(Apple Silicon) arrastra `MicroView.app` a *Aplicaciones* y ábrelo con clic
derecho → *Abrir* la primera vez; concede acceso a la cámara.

Compilar:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/microview
```
