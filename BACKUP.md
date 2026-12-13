# Local history and proposed backup

## Verified

The original.zip archive in Lab shares H: with the game. Offline hash comparison on 13 December 2026 matched all 1,063 archived and installed files to Lab/manifest.json. Git tracks project code and documentation. Installation data, Lab, dumps, build output and previews are excluded.

## Not verified

No independent offsite copy or offsite recovery has been verified. No push, upload or remote configuration is part of this plan. Git ignore rules are not access controls.

## Assumptions

With Clint's separate approval, create a second local copy on encrypted removable storage and rotate a third encrypted copy to a separate physical location. Include the original archive and manifest, private saves, and a Git bundle of all local refs. Keep diagnostic dumps local by default. Keep recovery keys separately with Clint. Recopy saves and history weekly and after milestones. Retain three generations. Verify archive and bundle hashes after copying, verify bundle references and restore into an empty private directory quarterly. Compare every restored file to the manifest before trusting it. Never restore over the installed game.

Use Git LFS only if future original, distributable project art requires it. Keep installed assets and private evidence outside Git and LFS.
