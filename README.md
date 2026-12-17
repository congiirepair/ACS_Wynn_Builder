# ACS WiFi Builder

ACS WiFi Builder turns a Wi-Fi order into Aruba or Cisco commands that a technician can review and run over SSH. The Windows app also reads controller statistics and retrieves Stations reports from AirWave.

[Latest stable release](https://github.com/congiirepair/ACS_Wynn_Builder/releases/latest) · [Release history](https://github.com/congiirepair/ACS_Wynn_Builder/releases)

## Using the app

On the release page, download `ACS_Wynn_Builder_Update.zip` and its `.sha256` file. Compare the archive's SHA-256 digest with the published checksum before extracting it. Launch `ACS_Wynn_Builder.exe` from the extracted folder. Existing installations can use **Update app**.

| Task | Guide |
| --- | --- |
| Paste an order screenshot and check the selected AP groups | [Order import](docs/ORDER_IMPORT.md) |
| Provision a room, move APs or restore service | [Wynn Towers](docs/ROOMS.md) |
| Check connected clients and each SSID's share | [Controller statistics](docs/STATISTICS.md) |
| Generate, open or delete a report | [Stations AirWave](docs/AIRWAVE.md) |

## Source layout

Use `main` for code review. Each [release tag](https://github.com/congiirepair/ACS_Wynn_Builder/tags) preserves the source tree for that version. Releases through 2.5.14 predate the directory layout below.

For an Aruba order, start with [order entry](src/application/OrderEntry.cpp) and [script preview](src/application/ScriptPreview.cpp). The [Aruba](src/controllers/aruba/ArubaConfig.cpp) and [Cisco](src/controllers/cisco/CiscoConfig.cpp) generators build the commands. [Deployment](src/networking/Deployment.cpp) sends them over SSH. [Room provisioning](src/provisioning/rooms) has its own inventory and execution path.

| Directory | Responsibilities |
| --- | --- |
| [application](src/application) | Startup, site selection, form state and session events |
| [controllers](src/controllers) | Site configuration, validation, Aruba and Cisco commands |
| [networking](src/networking) | Host trust, SSH authentication, shell prompts, command completion and errors |
| [provisioning](src/provisioning) | Local order OCR, venue matching, room planning, verification and cleanup |
| [reporting](src/reporting) | AirWave session, run selection, report generation and PDF viewer |
| [statistics](src/statistics) | Read-only controller queries and per-SSID counts |
| [ui](src/ui) | Forms, validation, AP selection, wizard pages and animation |
| [updates](src/updates) | Release selection, download, SHA-256 check and installation |
| [resources](resources) | Qt resources, default site configuration and AirWave page adapter |
| [tests](tests) | Offline controller responses, UI checks and WebView2 fixtures |

## Build on Windows

Open an x64 Visual Studio Developer PowerShell with MSVC and the Windows SDK. Add the Qt 6.11 MSVC x64 `bin` folder to `PATH` and install the Qt SVG plugin. The qmake project uses C++17 and libssh 0.11.3. See [dependencies](third_party/README.md) and [fonts](resources/fonts/README.md).

Start with the offline checks. They use synthetic controller responses. The WebView2 SDK setup downloads a pinned NuGet package and checks its SHA-256 digest. After setup the checks can run offline.

```powershell
.\scripts\setup_airwave.ps1
.\scripts\check.ps1
```

Add `-Browser` to the check command to exercise report selection and deletion against local WebView2 fixtures.

Run from the repository root. Use separate build folders for different qmake configurations. For a full application build, use the following commands.

```powershell
New-Item -ItemType Directory -Force dist\app | Out-Null
Push-Location dist\app
qmake ..\..\ACS_Wynn_Builder.pro CONFIG+=stable_release
nmake
Pop-Location
```

The full executable supports live changes and checks for updates on startup. Use the test targets for review. A default qmake build omits AirWave and room provisioning. The Visual Studio project builds that smaller variant.

## Operating limits

- Confirm the site, node, VLAN, role and AP scope before deploying. The app sends commands sequentially. A failure can leave earlier commands in effect. Inspect the transcript and refresh controller state before retrying.
- AP moves interrupt service. A return group inferred from its code needs independent verification.
- The editor, clipboard and generated scripts can contain credentials. Use synthetic data for screenshots, test cases and reviews.
- AirWave generation saves a definition on the server. Deleting generated outputs can affect other users.
- If the background animation causes display issues, set `ACS_DISABLE_GPU=1` before launch to force CPU rendering. Turning off animation effects in Windows gives a still background.
- Review site configuration, branding, technician images and third-party terms before redistribution. This repository does not grant a new license.

See the [release process](docs/RELEASE_WORKFLOW.md) for packaging and verification.
