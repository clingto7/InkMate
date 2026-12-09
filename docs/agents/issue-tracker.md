# Issue tracker: GitHub

Issues and specs for this repository live in GitHub Issues. Use the `gh` CLI; infer the repository from `git remote -v` and verify the target with `gh repo view` before the first issue operation in a session.

## Conventions

- Create issues with `gh issue create --title "..." --body "..."`.
- Read issues with `gh issue view <number> --json number,title,body,labels,comments`.
- List issues with `gh issue list --state open` and appropriate label filters.
- Use GitHub's native issue dependencies for blockers where available; otherwise record `Blocked by: #<n>` in the issue body.
- Comment, label, and close issues with the corresponding `gh issue` commands.
- File issues only in `clingto7/InkMate` unless the user directs otherwise.

## Pull requests as a request surface

**PRs as a request surface: no.** Pull requests are not treated as incoming feature requests by default.
