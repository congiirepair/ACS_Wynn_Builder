# ACS WiFi Builder

Windows desktop client for provisioning Aruba and Cisco WLANs. Technicians can import an order, review the generated CLI, deploy over SSH, inspect controller statistics and retrieve Stations AirWave reports.

## Reviewing a change

For an Aruba order, follow [order entry](src/application/OrderEntry.cpp), [script preview](src/application/ScriptPreview.cpp), [Aruba command generation](src/controllers/aruba/ArubaConfig.cpp) and [deployment](src/networking/Deployment.cpp). The [Cisco generator](src/controllers/cisco/CiscoConfig.cpp) uses the same input validation helpers. The room workflow has a separate inventory and execution path.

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

Use an x64 Visual Studio Developer PowerShell with the Windows SDK, MSVC, Qt 6.11 for MSVC x64 with the Qt SVG plugin and Qt's bin folder on PATH. The qmake project uses C++17. The SSH dependency is libssh 0.11.3. See [dependencies](third_party/README.md) and [fonts](resources/fonts/README.md).

Start with the offline checks. They use synthetic controller responses. The WebView2 SDK setup downloads a pinned NuGet package and checks its SHA-256 digest. After setup the checks can run offline.

```powershell
.\scripts\setup_airwave.ps1
.\scripts\check.ps1
```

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
- Review site configuration, branding, technician images and third-party terms before redistribution. This repository does not grant a new license.

## Guides

[Order import](docs/ORDER_IMPORT.md) · [Room provisioning](docs/ROOMS.md) · [Statistics](docs/STATISTICS.md) · [AirWave](docs/AIRWAVE.md) · [Release process](docs/RELEASE_WORKFLOW.md)
