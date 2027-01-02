# Celestrian

A loop recorder that grows into a song. No tempo, no click: the first loop you play sets the bar, and everything after it locks to that. Open source, for macOS and Windows, built with JUCE and a web UI.

## Getting Started

### Prerequisites

- CMake (3.22 or higher)
- A modern C++ compiler (supporting C++20)
- JUCE dependencies (automatically handled via CPM)

### Build Instructions

1. **Configure the project**:
   ```bash
   cmake -B build
   ```

2. **Build the application**:
   ```bash
   cmake --build build --parallel 8
   ```

3. **Run the application**:
   On macOS:
   ```bash
   open build/Celestrian_artefacts/Celestrian.app
   ```

4. **Full Clean Build** (ensures UI files are synced):
   ```bash
   ./scripts/full_build.sh
   ```

   On Windows, from cmd.exe (no Git Bash needed):
   ```bat
   scripts\full_build.cmd
   ```

### Running Unit Tests

Celestrian includes a suite of unit tests built with the `juce::UnitTest` framework.

```bash
# Build the test target
cmake --build build --target CelestrianTests

# Run the tests
./build/CelestrianTests_artefacts/Debug/CelestrianTests
```

### Packaging a release

The whole path, certificates included, is in [docs/release.md](docs/release.md). In short, after `scripts/full_build.sh dist` (macOS, both architectures) or `scripts\full_build.cmd` (Windows):

```bash
scripts/package_macos.sh
```

signs with `CELESTRIAN_SIGN_IDENTITY`, notarizes through the keychain profile in `CELESTRIAN_NOTARY_PROFILE`, staples, and writes `dist/Celestrian-<version>-macos.zip` (`--sign-only` skips notarization). On Windows, `scripts\package_windows.cmd` signs with Azure Artifact Signing, a USB token or a certificate file and builds `dist\Celestrian-<version>-windows-setup.exe` with Inno Setup (`--no-sign` for an unsigned installer). Certificates and passwords live only in your environment, never in the repo.

## Development

- **Source Code**: `src/` (C++20, JUCE 8)
- **UI**: `ui/` (HTML/CSS/JS)
- **Design Docs**: `docs/README.md` (the index; start with `docs/design_language.md`)
- **UI tests**: `cd ui && npm install && npm test` (run the C++ test binary once first — it writes `shared/ui_contract_capture.json`, which the engine-replay test reads)
