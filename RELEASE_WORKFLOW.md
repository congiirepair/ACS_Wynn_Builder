# ACS Wynn Builder Release Workflow

This project now supports two separate GitHub-backed update channels:

- `stable`: normal published releases for coworkers
- `testing`: prerelease builds for work-laptop validation

The app UI now uses a single `UPDATE APP` flow:

- it opens a chooser with up to 10 GitHub releases
- each entry is labeled `latest stable`, `stable`, or `testing`
- coworkers can install an older known-good build when needed

Chooser slot rules (2.4.0 and newer):

- entries are sorted latest stable first, then remaining stables, then testing builds
- when more than 10 releases exist, up to 2 of the 10 slots are reserved for the
  newest testing prereleases, so a prerelease stays visible no matter how many
  stable releases have accumulated
- builds before 2.4.0 truncated to the first 10 entries after sorting, which hid
  every prerelease once 10 or more stable releases existed

## Build And Package

For the full Windows release starting with 2.5.11, use the Qt project with `qmake ACS_Wynn_Builder.pro CONFIG+=stable_release` and `nmake` in a clean build directory. Run `setup_airwave.ps1` first if the WebView2 SDK is missing. This profile includes Room WiFi, AirWave Reports, Statistics and the stable startup update check. Keep the QA and release check flags out of the published executable.

Stage the release executable with the matching Qt, SSH and Windows runtime files, WebView2 notices, `ap_groups.json` and `version.txt`. Zip the contents at the archive root. Verify the archive and checksum before publishing. The older Visual Studio packaging commands below do not enable the complete feature set.

### Legacy Visual Studio packages

Run these commands from PowerShell:

```powershell
# Stable release package
powershell -ExecutionPolicy Bypass -File C:\Users\congi\OneDrive\Desktop\ACS_Wynn_Builder\ACS_Wynn_Builder\package_acs_tool.ps1 -Channel stable

# Testing package with automatic prerelease version suffix
powershell -ExecutionPolicy Bypass -File C:\Users\congi\OneDrive\Desktop\ACS_Wynn_Builder\ACS_Wynn_Builder\package_acs_tool.ps1 -Channel testing

# Testing package with an explicit version label
powershell -ExecutionPolicy Bypass -File C:\Users\congi\OneDrive\Desktop\ACS_Wynn_Builder\ACS_Wynn_Builder\package_acs_tool.ps1 -Channel testing -VersionLabel 2.3.12-testing.1
```

## Packaging Output

The packaging script now creates:

- a runnable install folder on the Desktop
- a channel-specific artifact folder under `dist\artifacts\stable` or `dist\artifacts\testing`
- a fixed updater asset named `ACS_Wynn_Builder_Update.zip`
- a matching SHA-256 file named `ACS_Wynn_Builder_Update.sha256`
- versioned archive copies for history

## GitHub Publish Rules

### Stable Channel

Publish a normal GitHub release and upload:

- `ACS_Wynn_Builder_Update.zip`
- `ACS_Wynn_Builder_Update.sha256`

Use the stable artifact folder:

- `C:\Users\congi\OneDrive\Desktop\ACS_Wynn_Builder\ACS_Wynn_Builder\dist\artifacts\stable`

### Testing Channel

Publish a GitHub prerelease and upload:

- `ACS_Wynn_Builder_Update.zip`
- `ACS_Wynn_Builder_Update.sha256`

Use the testing artifact folder:

- `C:\Users\congi\OneDrive\Desktop\ACS_Wynn_Builder\ACS_Wynn_Builder\dist\artifacts\testing`

Important:

- Keep the asset name exactly `ACS_Wynn_Builder_Update.zip`
- The app expects the testing channel to come from GitHub prereleases
- A testing version should use a prerelease-style label such as `2.3.12-testing` or `2.3.12-testing.1`

## Work Laptop Validation

After publishing a testing prerelease, verify on the VPN-connected work laptop:

1. Launch the current installed app.
2. Click `UPDATE APP`.
3. Confirm the chooser shows at most 10 releases.
4. Confirm the newest stable entry is labeled `latest stable`.
5. Confirm prerelease entries are labeled `testing`.
6. Install the intended update.
7. Reopen the app and confirm the new version from `version.txt`.
8. Test Aruba connect/deploy behavior.
9. Test Cisco connect, WLAN ID check, and deploy behavior.

After publishing a stable release, verify:

1. Click `UPDATE APP`.
2. Confirm the chooser includes the new stable release within the 10 listed options.
3. Confirm it is labeled `latest stable`.
4. Install the update.
5. Confirm coworkers can still choose an older stable build if they need to roll back.

## Recovery Paths

The recovery helpers install the latest stable release only:

- `ACS_Recovery_Tool.exe`
- `Update_ACS_Tool.cmd`
- `Update_ACS_Tool_Browse.cmd`

They all request the GitHub `/releases/latest` endpoint, which never returns a
prerelease. There is no channel selection in these tools. To install a testing
build, use the in-app `UPDATE APP` chooser, or download the prerelease asset
manually and point `Update_ACS_Tool_Browse.cmd` at the downloaded package.

## Version Guidance

Recommended pattern:

- stable: `2.3.13`
- testing: `2.3.13-testing.1`
- next testing revision: `2.3.13-testing.2`

This keeps the testing channel installable even when the base stable version number is the same.
