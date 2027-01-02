# Releasing Celestrian

> Status: **guide** (2026-12-31). What it takes to put a version in
> people's hands: builds, certificates, the release itself. What 1.0 *is*
> lives in tasks.md; the field session in test_harness.md.

## 1. What runs where

| | Runs on | Needs |
|---|---|---|
| macOS | macOS 12 or later, Apple Silicon and Intel | Safari 16.2 or later (it comes with macOS updates; the UI is drawn by it) |
| Windows | 64-bit Windows 10 or later | Microsoft's WebView2 runtime (part of Windows 11; the installer checks) |

The version is one line, `project(Celestrian VERSION …)` in
CMakeLists.txt. The bundle, the installer and the log's first line
follow it.

## 2. Test builds, unsigned

The **Release builds** workflow (`.github/workflows/release.yml`) makes
both packages on GitHub: Actions → Release builds → Run workflow. It also
installs and launches each one. Download them from the run's page.

They are signed by nobody, so each system objects once:

- **macOS:** unzip, then `xattr -dr com.apple.quarantine Celestrian.app`.
- **Windows:** SmartScreen → More info → Run anyway.

They are good for the field session. They are not the release.

## 3. Certificates

**macOS.** An Apple Developer Program membership, then in Xcode or on
Apple's developer site a *Developer ID Application* certificate. Once, on
the Mac that packages:

```bash
xcrun notarytool store-credentials celestrian   # Apple ID, team id, an app-specific password
export CELESTRIAN_SIGN_IDENTITY="Developer ID Application: <name> (<team>)"
export CELESTRIAN_NOTARY_PROFILE=celestrian
```

**Windows.** Since June 2023 a publicly trusted certificate's key has to
live on hardware ([DigiCert](https://knowledge.digicert.com/alerts/code-signings-new-private-key-storage-requirement)),
so do not expect to buy a `.pfx` file. Two ways:

- **Azure Artifact Signing** (it was called Trusted Signing). Open to
  individual developers in the US and Canada only; checking an identity
  takes 1 to 30 business days, so **start here**
  ([quickstart](https://learn.microsoft.com/azure/artifact-signing/quickstart)).
  Needs a paid Azure subscription. Set `CELESTRIAN_SIGN_METADATA` and
  `CELESTRIAN_SIGN_DLIB`
  ([signtool setup](https://learn.microsoft.com/azure/artifact-signing/how-to-signing-integrations)).
- **A certificate on a USB token** from a certificate authority. Set
  `CELESTRIAN_SIGN_SHA1` to its thumbprint.

Neither silences SmartScreen on day one: its warning fades as a signed
file gathers downloads.

## 4. The release

1. `main` holds everything meant to ship, and CI is green.
2. The field session (test_harness.md, "the 1.0 session") passes on
   macOS and on Windows.
3. Package, on each system:

   ```bash
   scripts/full_build.sh dist && scripts/package_macos.sh
   ```
   ```bat
   scripts\full_build.cmd Release && scripts\package_windows.cmd
   ```
4. Open each package on a machine that has never run Celestrian. It
   starts without a security warning on macOS, and asks for the
   microphone once.
5. Tag and publish:

   ```bash
   git tag v1.0.0 && git push origin v1.0.0
   ```
   On GitHub, Releases → Draft a new release → `v1.0.0`; the text is
   [release_notes_1.0.md](release_notes_1.0.md); attach the two files
   from `dist/`. The AGPL asks for the source beside the binary: the
   tag's source archive, which GitHub adds itself.

A dependency added to the build adds its licence to
`THIRD_PARTY_NOTICES.txt`, which ships inside the app.
