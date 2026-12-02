# Release Strategy

This document describes the process to prepare, build, and publish a new release of the QVD Qt Client.

## Versioning

We follow [Semantic Versioning 2.0.0](https://semver.org/) for the base product version. In short:
* MAJOR when you make incompatible (user‑visible / protocol / CLI) changes.
* MINOR when you add functionality in a backward compatible manner.
* PATCH when you make backward compatible bug fixes.
Flavor suffixes (e.g. `+name`, for builds with an extension) are considered a distribution variant, not part of SemVer core comparison (they are appended after the patch number as a packaging qualifier).

Implementation details:
* Base semantic version: MAJOR.MINOR.PATCH (e.g. 5.1.0)
* Optional flavor suffix is appended at CMake time via the `QVD_VERSION_SUFFIX` option (empty by default).
* RPM: build metadata (UTC timestamp and optional git short hash) is placed in the `Release` field: `0.YYYYMMDDHHMM(.g<hash>)`.
* DEB: build metadata is appended as Debian revision after a dash: `<version>-0.YYYYMMDDHHMM(.g<hash>)`.
* The plain semantic version (with optional suffix) remains stable for dependency expressions; volatile identifiers go only into RPM Release / Debian revision.

## Changelog Maintenance

We keep a human friendly `CHANGELOG.md` at the repo root (Keep a Changelog 1.0.0 format) alongside distro specific packaging changelogs. Each release:
1. Add a new section to `CHANGELOG.md` for the version.
2. Update `Unreleased` section by moving finalized entries under the new version heading.
3. Keep categories when meaningful: Added, Changed, Fixed, Removed, Security, etc.

## Release Checklist

1. Prepare `CHANGELOG.md`:
   - Update the `Unreleased` section.
   - Insert new heading: `## [5.1.0] - YYYY-MM-DD` (use current date UTC).
2. Update version numbers if a bump is needed:
   - Edit `qtclient/CMakeLists.txt` if MAJOR/MINOR/PATCH changes (variables `QVD_VERSION_MAJOR`, `QVD_VERSION_MINOR`, `QVD_VERSION_REVISION`).
   - If only customer build, no bump needed unless functionality changed.
3. Commit changes on `devel` branch:
   - `git add CHANGELOG.md qtclient/CMakeLists.txt`
   - `git commit -m "chore(release): prepare 5.1.0"`
4. Run Jenkins build (devel):
   - Open the `qvd-qt-client` job (view "QVD Qt Client") in the QVD Jenkins.
   - Trigger parameterized build (ensure the DISTROS list is correct).
   - Verify build artifacts (RPM/DEB) have expected version pattern.
5. Merge to `main`:
   - `git checkout main`
   - `git merge --no-ff devel`
   - Resolve conflicts if any.
6. Tag release on `main`:
   - Tag name: `v5.1.0` (prefix `v` + semantic version without build metadata).
   - `git tag -s v5.1.0 -m "QVD Qt Client 5.1.0"` (signing recommended) or `git tag v5.1.0`.
   - `git push origin main --tags`.
7. Run Jenkins build (main) to produce final, tagged artifacts (same job, branch = main):
   - Confirm artifacts include timestamped Release / Debian revision.
8. (Optional) Create a GitHub/GitLab release entry referencing tag `v5.1.0` and pasting the changelog section.
9. (Optional) Announce / distribute.

## Post Release

* Start next cycle: in `CHANGELOG.md` add or reset `## [Unreleased]` section for future work.
* If bumping to next patch or minor, adjust `QVD_VERSION_REVISION` or `QVD_VERSION_MINOR`.

## Automation Notes

* RPM release suffix generated in `packaging/files/rpm/build_nx`.
* DEB version generated in `packaging/files/deb/build`.
* Override timestamp for reproducible build: export `BUILD_TS=YYYYMMDDHHMM` before invoking build scripts.
* Inject git commit inside Debian builds via environment variable `GIT_COMMIT` passed by `build_on_ubuntu*` scripts.


