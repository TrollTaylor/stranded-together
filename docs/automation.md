# Issue and PR automation

Two GitHub workflows call the Claude API directly (no tools, text only; the workflow posts the reply):

* `claude-issues.yml`: on a new issue, Claude asks for missing details (vague or empty reports, failed log uploads),
  acknowledges clear ones.
* `claude-pr-review.yml`: on every non-draft PR, Claude posts one review comment. It never approves or merges and
  never runs PR code; the maintainer merges.

Auth: workload identity federation (Anthropic Console > Workload identity). No API key secret is stored. The federation rule must allow the events `issues` and `pull_request_target` for this repo on `refs/heads/main`.
Optional: create labels `bug`, `enhancement`, `question`, `needs-info`, and protect `main` so merging needs a review,
since signed releases are built from it.

Why no auto-merge: releases are signed and the launchers update themselves from them, so an unreviewed merge is a
supply-chain risk.

## Discord pings

`discord-notify.yml` posts every new issue and non-draft PR to a staff channel and pings the maintainer. Add the
repository secrets `DISCORD_WEBHOOK_URL` (channel settings > Integrations > Webhooks) and `DISCORD_PING_USER_ID`
(your numeric Discord user id; Developer Mode > right-click yourself > Copy User ID). Titles cannot ping anyone:
`allowed_mentions` permits only that one user.
