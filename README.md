# CoreView

CoreView is a lightweight Linux CPU information dashboard for the terminal, built with C++20 and [FTXUI](https://github.com/ArthurSonzogni/FTXUI). It presents CPU specifications, capabilities, frequencies, temperatures, cache data, sensors, mitigations, and other hardware details in a responsive terminal UI.

<img width="716" height="483" alt="CoreView dashboard screenshot" src="https://github.com/user-attachments/assets/3e9209ce-f36b-4cae-b558-8e645b8e92b6">

## Features

- CPU model, specifications, architecture, cache, and feature information
- Live frequency and best available CPU temperature readings
- CPU capabilities and mitigation details
- Hwmon sensor and thermal-zone detection
- Keyboard, mouse, scrolling, and terminal-resize support
- Responsive dashboard and detail layouts for narrow or short terminals
- Human-readable unavailable values instead of estimated or fabricated data

CoreView refreshes frequency and temperature every 250 ms on the summary screen. It pauses metric polling while a detail page is open so that long text remains stable for selection and copying.

## Requirements

- Linux
- CMake 3.20 or newer
- A C++20 compiler
- Git
- `make` or another CMake-supported build tool

On Fedora, install the required tools with:

```bash
sudo dnf install gcc-c++ cmake make git
```

CMake downloads FTXUI v6.1.9 automatically on the first configure.

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./build/coreview
```

To install CoreView for the current user:

```bash
cmake --install build --prefix "$HOME/.local"
"$HOME/.local/bin/coreview"
```

## Controls

| Action | Control |
| --- | --- |
| Open a category | Click it, press `1` through `6`, or use the arrow keys and Enter |
| Return to the summary | `Esc`, `Home`, `h`, `H`, or `0` |
| Refresh detected information | `r` |
| Scroll a detail page | Page Up/Page Down or the mouse wheel |
| Quit | `q` |

The terminal emulator controls the mouse pointer shape. CoreView highlights hovered and keyboard-focused controls but cannot force a pointer cursor consistently across terminal emulators.

## Display behavior

- The layout recalculates from the terminal's current width and height after resize events.
- Narrow terminals wrap cards and feature badges; short terminals use a denser summary layout.
- The full terminal canvas is painted with the application background.
- CoreView adapts to the user's terminal size rather than changing the terminal window size itself.
- Screen updates use FTXUI's diff behavior instead of clearing the entire terminal during metric refreshes.

When a terminal is smaller than 100 columns by 30 rows, xterm-compatible terminals may receive a resize request to 100x30. Terminals that do not support resize requests simply ignore it.

## How data is detected

CoreView reads CPU information from `/proc`, `/sys`, and CPUID where available. Temperature readings prefer CPU-related hwmon sensors and fall back to CPU/SOC thermal zones.

Sensor, frequency, cache, and mitigation information depends on kernel drivers, firmware, permissions, and CPU support. If the kernel or firmware does not expose a suitable sensor, CoreView shows `Not exposed`.

## Linking and static builds

The project requests static FTXUI libraries through `BUILD_SHARED_LIBS=OFF`. The CoreView executable may still use dynamically linked Linux C/C++ runtime libraries. Inspect its dependencies with:

```bash
ldd ./build/coreview
```

On Fedora with GCC, the CMake configuration also requests a fully static executable. Install the static runtime development packages before rebuilding:

```bash
sudo dnf install glibc-static libstdc++-static
rm -rf build
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

Verify the result with:

```bash
ldd ./build/coreview
file ./build/coreview
```

For a fully static ELF executable, `ldd` should report `not a dynamic executable`. If the linker cannot find a static archive such as `libc.a`, install the corresponding `*-static` development package.

Build on the oldest Linux distribution you intend to support if broad glibc compatibility is required. Fully static glibc binaries can still have portability limitations.

## Troubleshooting

### CPU temperature shows `Not exposed`

CoreView could not find a CPU temperature that is readable on your system. Check that:

- your kernel has loaded the appropriate CPU thermal or hwmon driver;
- firmware and hardware expose CPU temperature sensors; and
- your user has permission to read the relevant `/sys` entries.

Not every CPU or laptop exposes a usable temperature sensor.

### FTXUI downloads are unavailable

CMake FetchContent requires network access during the first configure. If dependencies are unavailable, configure the build only after network access or an existing CMake dependency mirror is available.

### A static build cannot link

Install the compiler's and glibc's static development packages. On Fedora, the relevant packages include `glibc-static` and `libstdc++-static`.

## Contributing

Bug reports and pull requests are welcome. Before submitting a change, test it on the build type you changed and include:

- the Linux distribution and CPU used;
- the CoreView build command;
- the observed and expected behavior; and
- relevant terminal emulator and terminal size information.
