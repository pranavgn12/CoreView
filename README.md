# CoreView

CoreView is a lightweight Linux CPU information dashboard for the terminal, built with C++20 and FTXUI. It displays CPU specifications, capabilities, frequencies, temperatures, cache data, sensors, mitigations, and other hardware details in a responsive TUI.

<img width="716" height="483" alt="Screenshot From 2026-12-27 16-08-01" src="https://github.com/user-attachments/assets/3e9209ce-f36b-4cae-b558-8e645b8e92b6" />

## Build on Fedora

Install build tools and Git:

```bash
sudo dnf install gcc-c++ cmake make git
```

Configure and build (CMake downloads FTXUI on the first configure):

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

Run:

```bash
./build/coreview
```

## Controls

- Click a category button, or press `1` through `6`.
- `Esc`: return to the dashboard.
- `r`: refresh detected information.
- `q`: quit.

## Static FTXUI linking

The project requests static FTXUI libraries through `BUILD_SHARED_LIBS=OFF`.
The executable may still dynamically depend on the Linux C/C++ runtime and other
system libraries. Inspect those with:

```bash
ldd ./build/coreview
```

To install the executable locally:

```bash
cmake --install build --prefix "$HOME/.local"
```

## Notes

- CPU information is read from `/proc`, `/sys`, and CPUID where available.
- Sensor, frequency and mitigation information depends on kernel drivers,
  firmware, permissions and CPU support.
- The program reports unavailable values rather than inventing them.
- Build on the oldest Linux distribution you intend to support if you need
  broad glibc compatibility.


## Fully static executable (Fedora, GCC)

The CMake configuration requests `-static` for the final executable. Install
the static runtime development archives first:

```bash
sudo dnf install glibc-static libstdc++-static
```

Then reconfigure and rebuild:

```bash
rm -rf build
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

Inspect the result:

```bash
ldd ./build/coreview
file ./build/coreview
```

For a fully static ELF executable, `ldd` should report:

```text
not a dynamic executable
```

If the linker reports that it cannot find a static archive (for example
`libc.a`), install the corresponding `*-static` development package. A fully
static glibc binary can still have portability limitations; build on the
oldest Linux environment you intend to support and test on the target systems.

## Redesigned interface

The home view now prioritizes the detected CPU summary, then key capability
badges, followed by responsive category buttons. It uses a dark navy palette,
rounded borders, per-category accent colours, and a stronger focused/hovered
button state. The layout adapts to terminal width and height; detail views can be
scrolled with Page Up/Page Down or the mouse wheel.

Controls:

- Click a category button or press `1` through `6`.
- Use the arrow keys to move focus between category buttons and Enter to open.
- Press `Esc` to return to the overview.
- Press `r` to refresh detected values.
- Use Page Up/Page Down or the mouse wheel to scroll detail pages.
- Press `q` to quit.

The actual mouse pointer shape is controlled by the terminal emulator. CoreView
highlights hovered and keyboard-focused buttons, but cannot reliably force a
hand/pointer cursor across terminal emulators.


## Live dashboard behavior

- The summary page refreshes the current CPU frequency and detected CPU temperature
  every 250 ms.
- Temperature is read from CPU-related hwmon sensors when available, with a
  CPU/SOC thermal-zone fallback. Some laptops do not expose a CPU temperature
  sensor to unprivileged applications; in that case CoreView shows
  `Not exposed`.
- Press `Esc`, `Home`, `h`, or `0` to return to the summary page from any detail
  page. Detail pages also include a clickable `Overview / Summary` control.
- Layout is recalculated from the terminal's current width and height and reacts
  to terminal resize events. Very short terminals use a denser summary layout.

CoreView does not force the terminal emulator window to resize. Terminal
emulators differ in whether they accept programmatic resize requests, and an
application should not unexpectedly resize a user's terminal. Instead, CoreView
fits the current terminal and reflows as the user resizes it.


## Navigation and responsive layout

- The detail pages include a clickable `Overview / Summary` button.
- `Esc`, `Home`, `h`, or `0` also return to the summary.
- The application uses the full terminal canvas and recalculates its layout
  from the terminal width and height whenever FTXUI redraws after a resize.
- The dashboard uses a denser layout on short terminals and wraps cards and
  feature badges on narrow terminals.
- The background is explicitly painted across the full terminal canvas so
  unused edge columns do not show the terminal's default background.

## Live readings

Current CPU frequency and the best available CPU temperature reading are
refreshed every 250 ms. CPU temperature prefers CPU-related hwmon sensors and
falls back to CPU/SOC thermal zones. If the kernel or firmware does not expose
a suitable sensor, the UI displays `Not exposed`.

The app adapts to the terminal's current size, but does not forcibly resize the
terminal emulator window. Terminal emulators do not provide a portable,
reliable resize interface; users can resize the window normally and CoreView
will reflow.


## Latest terminal UX behavior

- The initial dashboard opens with no category visually selected.
- Detail pages include an Overview / Summary button; `Esc`, `Home`, `H`, or `0`
  returns to the summary.
- When the terminal is smaller than 100 columns by 30 rows, CoreView asks
  xterm-compatible terminal emulators to resize to 100x30. Terminals that do
  not support window-resize requests simply ignore it; the UI still adapts.
- Frequency and CPU temperature polling continues at 250 ms on the summary
  screen, without a visible live-status banner. Polling pauses on detail pages
  so long text remains stable for selection and copying.
- FTXUI's screen diff updates changed terminal cells instead of clearing and
  repainting the entire terminal. No explicit full-screen clear is used during
  periodic metric refreshes.
- On short terminals, navigation is compacted or hidden in detail views while
  keyboard shortcuts remain available.

Coded by chatgpt, refined and UI and concept planned by me
