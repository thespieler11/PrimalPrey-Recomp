# RecompLauncher manifest proposal

## Verified

[recomplauncher.json](recomplauncher.json) is a local development draft for the [packaging plan](../../Docs/controls/PACKAGING_PLAN.md). It passed the upstream format-1 JSON schema. It contains no game files, repository identity, fixed source path, commands for the original or save declarations.

The separate [Steam controller template](steam/README.md) has its own validation, application and rollback notes.

## Not verified

The named remaster executable and its launch arguments are proposed. No installed listing, launcher startup or catalog submission. File presence alone cannot verify a build.

## Assumptions

**Apply only by Home Lab AI after Clint approves**, once a native package implements that contract. Copy the draft beside the future `PrimalPreyRecomp.exe` in a new private test package with no existing manifest. Leave the installation, Lab, Phase 1 and native viewer untouched. Revalidate with the current schema. Use RecompLauncher Developer tools to add the local build and inspect the parsed fields. Keep Clint's eyes-on check separate from automated captures.

**Rollback** by selecting the prior package and its compatible private data generation. Stop using the draft entry and retain its directory and diagnostics. No original file needs replacement. Do not distribute or upload the draft.
