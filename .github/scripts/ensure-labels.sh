#!/usr/bin/env bash
# Creates the triage labels if missing (colour/description are refreshed) and prints the allowed names as a JSON array.
# The bot may only apply labels from this list. Needs GH_TOKEN and `issues: write`.
set -uo pipefail
LABELS=(
  "bug|d73a4a|Something is broken"
  "crash|b60205|The game or launcher crashes"
  "enhancement|a2eeef|Feature request or improvement"
  "question|d876e3|Question or support request"
  "needs-info|fbca04|Waiting for more details from the reporter"
  "invalid|e4e669|Spam or not about this project"
  "documentation|0075ca|Docs or README"
  "workflows|ededed|CI, releases or GitHub automation"
  "needs-maintainer-attention|ff7619|Touches networking, updater, signing or releases"
  "area: launcher|c5def5|Launcher, installer or updater"
  "area: networking|c5def5|Sessions, join codes, sync between players"
  "area: cutscenes|c5def5|Cutscenes and story sync"
  "area: setup|c5def5|Install and setup problems"
)
for l in "${LABELS[@]}"; do
  IFS='|' read -r n c d <<<"$l"
  gh label create "$n" --color "$c" --description "$d" --force >/dev/null 2>&1 || true
done
printf '%s\n' "${LABELS[@]}" | cut -d'|' -f1 | jq -R . | jq -sc .
