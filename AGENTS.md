# FileRelic working rules

1. Verify claims in the current session and paste the last roughly ten lines of real command output. Mark anything unrun NOT VERIFIED with the reason.
2. Never weaken, skip, or delete tests, hard-code expected values to force a pass, or change a checker without showing its error. Prefer a failing regression test before the fix.
3. Keep evidence images read-only and unmounted. Describe recovered bytes as what was read and distinguish signature detection, parsing, and recovery.
4. Make small, logical commits after build and CTest pass. Use imperative subjects under 72 characters. Never push or commit builds, raw images, recovered output, temporary directories, PNGs, or Python caches.
5. Update affected Markdown with code changes and list Markdown checked and changed.
6. Read only Current application state in SESSION_HANDOFF.md and Phases in ROADMAP.md for orientation. Use targeted ranges and tail long output. Avoid rereading edited files.
7. Work one slice at a time: five-line plan, failing test, implementation, verification, docs, and report. Stop and wait for Nikunj's go.
