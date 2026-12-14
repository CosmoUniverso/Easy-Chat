# Release and maintenance

The public maintenance baseline is v0.12.0-beta.1, promoted from DEV4.7. See README.md, CHANGELOG.md and RELEASE_NOTES.md. GitHub Actions builds and tests main and development branches; it does not automatically publish releases. For a new release, use a unique version and tag, run both CI jobs, download artifacts from that exact commit, verify the checksums, and publish via GitHub Releases. Preserve the existing history and releases. Do not force-push or overwrite tags.
