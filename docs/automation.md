# Issue and PR automation

Two GitHub workflows use `anthropics/claude-code-action`:

* `claude-issues.yml`: on a new issue, Claude asks for missing details (vague or empty reports, failed log uploads),
  acknowledges clear ones and labels them.
* `claude-pr-review.yml`: on every non-draft PR, Claude posts one review comment. It never approves or merges and
  never runs PR code; the maintainer merges.

Setup (once): Settings > Secrets and variables > Actions > New repository secret `ANTHROPIC_API_KEY`.
Optional: create labels `bug`, `enhancement`, `question`, `needs-info`, and protect `main` so merging needs a review,
since signed releases are built from it.

Why no auto-merge: releases are signed and the launchers update themselves from them, so an unreviewed merge is a
supply-chain risk.
