# Agent instructions for harbour-shellbeat

Shellbeat is a Sailfish OS music player (Qt 5.6, Silica QML, C++, qmake) that plays music from
local folders and from SSH/SFTP servers. It must pass the Jolla Store (Harbour) validator.

## Commits

- Use [Conventional Commits](https://www.conventionalcommits.org/): `type(scope): summary`, for example
  `feat(sftp): add host key confirmation`, `fix(scanner): skip truncated ID3 frames`,
  `docs: describe server setup`. Types: feat, fix, docs, test, refactor, perf, build, ci, chore.
  Mark breaking changes with `!` or a `BREAKING CHANGE:` footer.
- Commit after every completed change, in small logical commits. Do not leave finished work uncommitted.
- Keep `README.md` (and the `docs/` pages) up to date with every user-visible change: features,
  supported formats, permissions, online features and current limitations.
- Commit author email: `5900968+jussirantala@users.noreply.github.com`.
- The pre-commit hook runs `tools/check.sh --staged`. Run `tools/install-hooks.sh` once after cloning.
  Never bypass it with `--no-verify`; fix the reported problem instead.
- Commit only code that builds. Never commit build output, RPMs, music files, private keys,
  passwords, host names, IP addresses or user names of real servers.

## Build and test

- Build on the phone with qmake (`build/` is ignored). RPM: see the global agent notes for the
  `rpmbuild` flags that work on the phone. Then run the Harbour validator and fix every failure.
- Run the tests in `tests/` before committing changes to scanning, parsing or networking.
- Test fixtures are generated at test time; never add real music to the repository.

## Rules

- Keep Sailjail enabled and use only Harbour-allowed libraries, QML imports and permissions.
  libssh2 is linked statically from `3rdparty/`; keep `THIRD-PARTY-NOTICES.md` up to date.
- Never log or store secrets in plain text outside the app's private data directory.
- English strings use `qsTr()`. Finnish translations are written or reviewed by the session model;
  leave them `type="unfinished"` otherwise.
- `plan.md` is a local, git-ignored plan. Keep it updated but never commit it.
- License: PolyForm Noncommercial 1.0.0 for Shellbeat's own code.
