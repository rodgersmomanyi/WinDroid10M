# Contributing

Reports from real phones help most: which phone, which Android, how far Windows came, and the log.


## Code

- Match the code around it. Comments say why, not what.
- A system call without an implementation reports itself in the log and fails; it never pretends to have worked.
- Kernel changes come with a test in `kernel/tests` if a small Windows program can show the difference.
- Texts that users see exist in English and Simplified Chinese (`app/src/main/res/values`, `values-zh-rCN`).

## Before a pull request

```
for c in crates/*/; do cargo test --locked --manifest-path "$c/Cargo.toml"; done
kernel/scripts/build.sh
(cd app && ./gradlew assembleRelease)
scripts/check_tree.py
```

Say what you ran and what you saw, on which phone or virtual machine, and what you could not test. If an AI wrote part of it, say
which one.

Claude reads each pull request and posts a review as `github-actions` (*WinDroid Bot*), again after a push, three times at most; the
maintainer can start more. It is advice and can be wrong: answer it where it is, and the next round reads the answer. Drafts are left
alone. The rules it goes by are in
[.github/review/prompt.md](.github/review/prompt.md).

## Licence and sign-off

WinDroid is under the GNU GPL, version 3 ([LICENSE](LICENSE)). You keep your copyright, and everyone receives your work under that
licence. Third-party code keeps its own ([THIRD-PARTY.md](THIRD-PARTY.md)).

Sign off your commits (`git commit -s`). The line certifies the [Developer Certificate of Origin](https://developercertificate.org):
that you may contribute the work under this licence. GitHub's noreply address is fine.
