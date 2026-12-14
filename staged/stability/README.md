# Proposed disposable Play-Test settings

## Verified

[trials.csv](trials.csv) lists the ten changed values in nine [test cards](../../Docs/stability/BISECT_PLAN.md). Each SHA-256 was computed in memory from the incident config with only that card's quoted values replaced by their original.zip values. S3 has two rows and one final hash. No game files, saves or executable patches are staged.

## Not verified

No card has been applied or launched. The current A/B launcher pins the incident file set. It cannot select S1–S9. The hashes describe pre-launch bytes only. A rewritten config or an ignored option could invalidate a comparison.

## Assumptions

### Apply · lead only after Clint approves the named test

1. Use an isolated Play-Test profile in a new disposable copy. Keep original.zip, the installation, incident snapshot, existing trials and the pinned A/B profile untouched. First obtain lead-supported variant selection and a distinct card label in the run log. Preserve all existing input checks. If unavailable, stop at Phase 1.
2. Start with the [incident config](../../Docs/stability/SETTINGS.md) whose SHA-256 is `9F579000C9C5DEE10189A96F3348E8F3A973FDA17ED72DC7BFF12663A45C94C7`. Select one step ID. Match each listed `set` key and incident value exactly once. Substitute only its quoted value. Preserve CRLF, spaces, order and encoding. For S3 prepare both lines together in memory.
3. Verify the result against the card hash and compare the full file inventory with the incident control. Only `config.cfg` may differ. Keep incident trophies and the original wrapper, backup config and Prefs fixed. Reject any mismatch. Retain before and after records. Clint alone starts Play-Test.

### Roll back

Stop selecting the test card. Retain its copy and logs. For the next attempt select a fresh unmodified incident control, verify the incident hash above and require zero inventory differences from that control. No restoration over the installation or prior trials is necessary. Flag any original drift and stop for lead review.
