## Agent skills

### Issue tracker

Issues and specs live in GitHub Issues (via the `gh` CLI). See `docs/agents/issue-tracker.md`.

### Domain docs

Single-context layout (`GLOSSARY.md` and `docs/adr/` at the repo root). See `docs/agents/domain.md`.

## Design & UI (`impeccable`)

For any frontend/UI design, redesign, critique, audit, polish, or token/design-system work, load and follow the `impeccable` skill before editing UI files.

- Product truth lives in `PRODUCT.md`.
- Visual system & tokens belong in `DESIGN.md` (created during UI design or via `/impeccable document`).
- Always verify rendered UI at shipped sizes and follow `reference/craft-floor.md` before UI edits.

## Verification & FFI Pointers

- Run `./scripts/check.sh` (or `pnpm check`) to verify all automated suites; pass `--with-app-smoke` to include the Tauri `.app` smoke check.
- When editing `native/` or `src-tauri/` FFI, read `docs/architecture/c-abi-seam.md` and `docs/compatibility/exceptions.md`.
- During `/code-review`, check `CODING_STANDARDS.md` (judgement-call rules alongside mechanical CI checks).
