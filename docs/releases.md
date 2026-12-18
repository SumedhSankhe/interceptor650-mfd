# Releases

How a `live` image becomes a GitHub release (#57). Owner decisions, 2026-12-03:

- The project is Apache-2.0 (`LICENSE`, `NOTICE`).
- Every release is a **pre-release** for now: the unit is not road-qualified. Exception (owner, 2026-12-09): `v0.1.1` is to be published as a full release. The workflow still creates a draft pre-release (`--prerelease`, with "pre-release" in the title and notes), so for `v0.1.1` the owner edits the draft before publishing: untick **Set as a pre-release**, and change the title and the notes banner, which still say pre-release. The workflow and the packaging script are unchanged.
- Versions are `vMAJOR.MINOR.PATCH` tags, staying at `0.x`. The first is `v0.1.0`.

Only `live` is released. Bench, diagnostic and emulator images are never distributed.

## What the tooling does

1. **The owner pushes a tag** `vX.Y.Z` on a commit in `main`.
2. **The [Release workflow](../.github/workflows/release.yml)** checks:
   - the tag's form
   - that the commit is in `main`
   - that no release for the tag exists yet

   It then runs the firmware unit tests and `firmware/build.sh live` in the pinned container, checking that `firmware/build.sh --version` is the tag and that the build left the tree clean.
3. **[`firmware/release_package.py`](../firmware/release_package.py)** refuses the build unless:
   - it is the `ordinary` image built from a clean checkout
   - the manifest's `source.version` and the image's own version are the tag
   - the app is the one the manifest hashes
   - third-party notices were built
   - the app image contains no device-address text such as `AA:BB:CC:DD:EE:FF`

   It then writes `interceptor650-mfd-live-vX.Y.Z.zip` and the release notes. The zip holds:
   - the bootloader, partition table and app
   - the ELF, for decoding backtraces
   - `flash_args` with flat file names and esptool 5 spellings
   - `mfd-build-manifest.json` and `THIRD_PARTY_NOTICES.txt`
   - `LICENSE`, `NOTICE` and `SHA256SUMS`
4. **A separate job creates a draft pre-release** with the zip and the individual files. Only this job can write to the repository, and it runs only for a pushed tag. Nothing is published.

The release notes give the flash commands. `write-flash` writes only the listed regions, so the phone bond in NVS survives. `erase-flash` would remove it.

## Dry run

To test the workflow without a tag, open the Release workflow in the Actions tab, choose **Run workflow** and pick a branch (normally `main`). The dry run:

- builds, checks and packages `live` exactly as for a release, under the build's own version (`firmware/build.sh --version`, such as `v0.0.0-g0123456789ab`)
- skips only the tag checks
- marks the release notes **DRY RUN: not a release**
- uploads the package as a workflow artifact named `release-<version>`, kept for 7 days

It creates no tag and no release, so an agent may start one. Its files are for checking the process, not for distribution.

## Release checklist

Work through this for every draft, and record the result in the release's verification entry.

1. **Before tagging**
   - The commit is in `main`, and its embedded CI run passed.
   - `firmware/build.sh --version` on a clean checkout of that commit prints the version you are about to tag.
   - A [dry run](#dry-run) on `main` at that commit passed. Required before the first release, `v0.1.0`, and after any change to the workflow or packaging.
   - [PROJECT_STATE](PROJECT_STATE.md) describes what the release contains.
2. **Tag and push**
   - `git tag -a vX.Y.Z <commit> -m "live vX.Y.Z"`
   - `git push origin vX.Y.Z`
   - Wait for the Release workflow. If it fails, fix the cause, delete the tag (and the draft, if one was created), and tag again.
3. **Check the draft**
   - Put the release's own text from `docs/release-notes/vX.Y.Z.md` (from `v0.3.0` on) above the generated sections.
   - The title and notes say pre-release.
   - The notes name the tag, the commit and ESP-IDF v5.5.6.
   - The manifest shows `"dirty": false` and `source.version` equal to the tag.
4. **Verify the draft's own files**
   - Download the zip from the draft and run `sha256sum -c SHA256SUMS` in the unzipped directory.
   - Flash those files, not a local build, using the command in the notes.
5. **On the board, stationary**
   - The boot log shows the app version, equal to the tag.
   - The face comes up after the startup animation.
   - The Vgate connects and live values appear.
   - The RE app connects as the Tripper pod and sets the time, without pairing again.
   - The SD ride log is written and downloads over USB.
   - Check anything else the release changes, too.
6. **Privacy**
   - The packaging step has already rejected address text in the image.
   - Confirm that the notes, file names and attachments contain no VIN, phone, adapter or pod identifiers, and no personal data.
7. **Publish**
   - Edit the draft and publish it, leaving **Set as a pre-release** ticked.
   - It is never marked as the latest release.
8. **Record**
   - Add the version, commit, app SHA-256 and the board-check results to the checkpoint and the relevant verification record.
