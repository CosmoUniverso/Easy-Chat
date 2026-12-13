DEV4.7: use the accompanying echat-push-dev4.7.sh. It fast-forwards the existing development branch from the verified DEV4.5 checkpoint (including DEV4.6); no main merge or release publication. See docs/FIELD_DEV4_7.md.

# EChat 0.12.0-dev4.1 — repository integration

Beta candidate, not an approved release. First obtain user Fedora validation and desktop smoke test. Do not upload archives, local profiles, credentials, build output or `.git`.

1. Clone https://github.com/CosmoUniverso/Easy-Chat.git, fetch origin and inspect current main. At preparation time main was 843cad0f9dff4d29c0eebf611cd139b482a0beb0 (PR #1 merge). If main has changed, reconcile new commits first.
2. Create a fresh branch from origin/main (e.g. develop/v0.12.0-beta1), overlay the validated cumulative sources and review the diff. No force push, no reset of main, no replacement of repository history. Preserve contributor's 165 Chinese source/translation pairs and original merge ancestry.
3. Run CTest and review the full diff, including workflow and packaging. Commit changes on that branch. Push the branch, open a PR to main and run the manual Windows/Linux build workflow; it produces artifacts, not releases. Review results before merging. If a new conflict appears, resolve it without deleting contributors' work.
4. After approval, merge PR and create a prerelease tag only on the tested merge commit. The candidate version must be updated consistently before release; do not label it stable. Disclose Internet client disabled, QUIC not tested on Fedora and executable plugins unsupported. Preserve old releases and tags.

No remote changes were made preparing DEV4.
