# Upstream Patches (`native/patches/`)

Local patches applied to pinned upstream sources fetched into `third_party/` live here.

## Policy

- Keep upstream sources unmodified in git (`third_party/` is gitignored).
- Every patch file placed in this directory must also be registered in `upstream-manifest.json#patches` with its rationale and upstream reference.
- Currently `upstream-manifest.json#patches` is empty (`[]`); add entries only when a minimal upstream fix cannot live in `native/common/` or `native/<platform>/`.
- See `docs/compatibility/compatibility-suite.md` for the full vendoring and upgrade policy.
