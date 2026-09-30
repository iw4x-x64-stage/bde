# Contributing to obe

This guide describes how to contribute to `obe`, from finding
something to work on to getting a pull request merged.

## Getting started

Issues are the place to start. Any open issue is up for grabs once you say in
it that you are working on it.

If you want to make a change that has no issue yet, open one first and
describe what you have in mind, unless the change is small (a typo or an
obvious bug, for example). This way the approach is agreed on before any code
is written. For questions that are not about a specific change, ask on
[Discord](https://discord.com/invite/pV2qJscTXf).

## Development

`obe` is built with [build2](https://build2.org). The Development
section of [README.md](../README.md) lists the requirements and the commands
to set up a build configuration. If you are new to build2, the
[build2 toolchain introduction](https://build2.org/build2-toolchain/doc/build2-toolchain-intro.xhtml)
explains the workflow.

The repository holds four packages, each in the directory named after it:
`obe` (the server, with its unit tests next to the sources as `*.test.cxx`
and its functional tests in `obe/obe/testscript`), `libobe` (the protocol
library), `libobe-web` (the web server interface, whose sources are in
`libobe-web/libobe/web/`), and `libobe-mod` (the Apache module and the
dashboard, whose sources are in `libobe-mod/libobe/mod/`). The libraries
have their tests in their `tests/` subprojects. `libobe-web` and
`libobe-mod` build against the Apache development files, which come from
the system package manager (see README.md).

The `AUTHORS` and `.mailmap` files are generated from the `identities`
register by the `authors` and `mailmap` tools of
[toolchain](https://github.com/iw4x-x64-stage/toolchain). Change the register,
not the generated files.

Work on a branch of your fork of the repository and keep it up to date with
`main` by rebasing it. The history is linear, so a branch with merge commits
cannot be merged.

## Commits

Pull requests are merged by rebasing, so each commit of a pull request ends
up in the history as it is. Each commit therefore makes one self-contained
change that builds and passes the tests on its own. If a later commit fixes
an earlier one, fold it into the commit it fixes (`git commit --fixup` and
`git rebase --autosquash`) and force-push the branch.

The commit message is a subject line in the imperative mood, without a
trailing period, that says what the commit does. It starts with `Add` (new
features), `Change` (changes to existing functionality), `Deprecate`
(features about to be removed), `Remove` (removed features), `Fix` (bug
fixes), or `Security` (vulnerability fixes). For example:

```
Add identities
Change license to AGPL-3.0-only
```

The history of the repository has plenty of examples to follow.

## Tests

Every change that affects behavior comes with a test, and every bug fix comes
with a test that fails without the fix. The tests are written in
[Testscript](https://build2.org/build2/doc/build2-testscript-manual.xhtml)
and run with `bdep test` (or `b test` in a forwarded configuration).

Give each test an explicit id (for example, `: missing-name`), with a summary
if it tests a failure. A test checks one thing at a time. Where the output
legitimately varies (a path, a system error message), match it with a
regular expression. The diagnostics of a program are part of what the tests
check, so they are never ignored.

## Continuous integration

Before opening a pull request, run the tests on other platforms as well.
`bdep ci` submits the packages of the repository, at the current commit of
the branch, to the build2 CI service at [ci.cppget.org](https://ci.cppget.org)
and prints a link to the results:

```
git push origin <branch>
bdep ci
```

The branch has to be pushed first, since the CI service builds it from the
repository the branch is in (your fork, normally). A pull request is merged
only once its CI results are clean.

## Pull requests

A pull request targets `main` and makes one change, which its description
explains together with the reason for it. Link the issue it resolves (with
`Closes #<number>`, the issue is closed when the pull request is merged).

A maintainer reviews the pull request and may ask for changes. Push them as
new commits while the review is in progress, if that makes them easier to
follow, and fold them into the commits they change before the pull request
is merged.

## Licensing

By contributing to `obe`, you agree that your contribution is licensed under
its license, the GNU Affero General Public License, version 3 (see
`LICENSE.md`). `obe` is a port of obe-rust, which is licensed under the same
terms, and not the IW4x Linking Exception, which is why it differs from most
IW4x repositories.

Files copied from, or derived from, brep stay under the MIT license and say
so in their header. Changes to such a file are made under the same MIT terms
(see `LEGAL`).

Only contribute work that you have the right to license this way. If a
change includes code from elsewhere, say so in the pull request, together
with its origin and license.

## Security

Please report security vulnerabilities privately. See
[SECURITY.md](SECURITY.md) for how.
