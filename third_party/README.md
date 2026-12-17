# Build dependencies

The Windows x64 build uses the headers under `libssh/include` and links `libssh/lib/ssh.lib`. The matching runtime set consists of `ssh.dll`, `libcrypto-3-x64.dll` and `libssl-3-x64.dll` under `libssh/bin`. Use the same MSVC x64 libssh 0.11.3 distribution for all four files. Source-only exports omit compiled files. Restore them from an approved dependency bundle before building.

Qt 6.11, MSVC and the Windows SDK are external prerequisites. WebView2 headers and its static loader are staged under `dist/` by [setup_airwave.ps1](../scripts/setup_airwave.ps1). The browser checks require the WebView2 Runtime.

Keep vendor code separate from application changes. Verify redistribution rights and include applicable vendor notices when distributing binaries.
