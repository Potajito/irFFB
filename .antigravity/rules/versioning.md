# Release Versioning Rules

These rules govern version numbering, git tag conventions, and automated release generation for irFFB Native Linux Port.

## 1. Release Cadence & Automated Bumping
- **Baseline**: Initial native Linux release baseline is `2.0` (`v2.0`).
- **Merge-Driven Releases**: Every push or merge to the `main` branch builds the AppImage and publishes a GitHub release.
- **Default Bump (+0.1)**: Unless told otherwise, each release automatically bumps the minor version component by `0.1`:
  - `2.0` -> `2.1` -> `2.2` ... -> `2.9` -> `2.10` ...
- **Naming Conventions**:
  - Git tag format: `v<MAJOR>.<MINOR>` (e.g. `v2.0`, `v2.1`, `v3.0`).
  - GitHub release title: `irFFB Linux v<MAJOR>.<MINOR>` (e.g. `irFFB Linux v2.1`).
  - GitHub release asset: `irFFB-x86_64.AppImage` and `irFFB-x86_64.AppImage.sha256`.

## 2. Override Mechanisms ("Unless Told Otherwise")
The automated `+0.1` bump can be overridden through any of the following mechanisms:

1. **Commit Message Directives**:
   - `[version: X.Y]` or `[release: X.Y]`: Forces the release version directly to `X.Y` (e.g. `[version: 2.5]`).
   - `[bump: major]`: Bumps the major version and resets minor to `0` (e.g. `2.4` -> `3.0`).
   - `[bump: patch]`: Increments a patch version component (e.g. `2.1` -> `2.1.1`).
   - `[skip release]` or `[no release]`: Builds and smoke-tests the AppImage in CI, but skips publishing a release to GitHub.
2. **Pre-Existing Git Tag on HEAD**:
   - If the commit pushed to `main` already has an associated version tag (e.g. manually tagged `v2.1` or `v3.0`), that tag is honored directly.
3. **Manual Workflow Dispatch**:
   - When triggering `release.yml` manually via `workflow_dispatch`, an explicit version can be provided in the `version` input.

## 3. Implementation and Verification
- Logic is implemented in `gui/versioning.py` and wrapped by `tools/determine_release_version.py`.
- Automated test coverage is maintained in `gui/tests/test_versioning.py`.
