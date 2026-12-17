# Build and release

Use [the qmake build](../README.md#build-on-windows) for the full Windows application. The legacy Visual Studio solution and [package script](../scripts/package_acs_tool.ps1) build the smaller variant without AirWave or room provisioning. The script stages into a new folder under `dist/packages` by default and refuses an existing target.

## Verify before packaging

1. Run [check.ps1](../scripts/check.ps1) and the [AirWave browser checks](AIRWAVE.md). Verify the intended build configuration in the generated makefile.
2. Start a clean build with `CONFIG+=stable_release`. Exclude `offline_qa`, `qa_tests`, `release_checks` and `room_checks` from a live executable.
3. Stage the executable, matching Qt and SSH runtime files, Windows runtime dependencies, vendor notices, `resources/ap_groups.json` and `version.txt`. Check that the version matches the release label. Keep local settings and test data out of the package.
4. Zip the staging directory contents at the archive root as `ACS_Wynn_Builder_Update.zip`. Generate `ACS_Wynn_Builder_Update.sha256` from the finished ZIP. Extract into a clean directory and a copy of the previous installation. Compare the extracted payload with the staged files.
5. Publish only after release approval. Verify the public ZIP against the staged digest and confirm the intended channel in the updater.

## Stable releases

Publish stable builds with numeric version tags. Keep work in progress local or in unpublished drafts. The app checks for newer stable versions on launch. **Update app** shows up to ten published versions, with the latest stable release first. Publishing a prerelease would also expose it in the chooser.

Title each release `ACS WiFi Builder <version>`. Group notes by feature and describe what changed for the technician. Call out service interruptions, permanent changes, and any checks still needed on live equipment.

Keep the ten most recently published stable releases and their matching tags public. After verifying a new release, back up the oldest tag and release metadata before returning that release to draft. Confirm the draft still contains both files before retiring its public tag. Verify the public list, latest download, and checksum again. Never move a published tag to a different commit.

The updater checks allowed download hosts and the archive digest. It does not enforce a publisher signature. The separate recovery utilities in `ACS_Recovery_Tool` retrieve the latest stable release and can replace an installation. They do not perform the in-app checksum check. Keep them out of routine test runs.

Installing an older app changes local software only. Controller changes and AirWave operations require separate verification.
