# Monorepo Impact Map

Map changed files to the packages and checks a CI job should consider. The planner follows **reverse dependencies**, so a change to a shared contract selects consumers even when none of their files changed. It explains the selection and falls back to the full declared check set whenever an unowned or global path changes.

No repository checkout, GitHub token, network access, or build system is required. Check names are labels; this program never executes them.

## Try a synthetic monorepo

Requires a C++17 compiler and Make. Tests also use Python 3.

```sh
make
./impact-map --manifest examples/manifest.tsv --changes examples/contracts-change.txt
./impact-map --manifest examples/manifest.tsv --changes examples/global-change.txt --json
make test
```

The first example selects four packages and five distinct checks. The reason for selecting the web app is:

```text
web <= libs/contracts/order.schema.json [schemas -> inventory -> web]
```

The unrelated analytics service and storefront package are omitted. The second example selects everything because the root lockfile changed.

## Define the manifest

Use literal tabs between columns, no header. Blank lines and lines beginning with `#` are ignored. Directive and label matching is case-sensitive.

| Directive | Argument 1 | Argument 2 |
| --- | --- | --- |
| `package` | Package label | Canonical repository-relative directory |
| `check` | Package label | Check label from your CI configuration |
| `depends` | Consumer package | Package it needs |
| `global-file` | Exact repository-relative file | None |
| `global-dir` | Repository-relative directory | None |

- Declare at least one package and at least one check for each package. Checks shared by multiple packages are listed once. Directives can precede declarations.
- Nested package ownership uses the longest matching directory on a slash boundary. A change in `apps/store/native` does not automatically affect `apps/store`; declare a dependency if the parent actually consumes the nested package. `apps/store` will never match `apps/storefront`.
- A `global-dir` matches the directory itself or paths within it, regardless of ownership. A `global-file` only matches the exact path.
- The planner follows dependencies all the way to downstream consumers. The report gives one deterministic shortest chain per impacted package, starting at the changed package. Cycles terminate. Checks and packages are sorted for stable output.

## Supply a changed-file list

Use one repository-relative path per line, with forward slashes. This version accepts printable ASCII including spaces; non-ASCII, control characters, backslashes, drive prefixes, `.` and `..` components, duplicate slashes, and absolute paths are rejected. Empty lines and repeated paths are ignored. Supply `--changes -` for stdin.

A Git-backed CI job can export names before calling the tool. Use `--no-renames` so both the old and new paths of a move are represented; a deleted path does not need to exist on disk.

```sh
git diff --name-only --no-renames origin/main...HEAD > changes.txt &&
  ./impact-map --manifest impact-manifest.tsv --changes changes.txt --json
```

The JSON object has `mode` (`selective` or `full`), `fallback` reasons, selected `packages` with explanation chains, and an array of deduplicated `checks`. In full mode packages have no individual chain; use the fallback reasons. An invalid manifest or malformed list exits with status 2 and prints no plan. A valid full plan is not an error. In either case, production CI can fail closed to its full suite if no valid plan is available.

Keep the manifest complete: the fallback covers unknown **paths**, not missing dependency edges or checks. For CI on untrusted changes, use a trusted manifest and resolve check labels through an allowlist in your pipeline rather than treating them as shell commands.

MIT licensed.
