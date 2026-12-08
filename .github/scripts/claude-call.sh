#!/usr/bin/env bash
# claude-call.sh SYSTEM_FILE USER_FILE -> prints Claude's text reply.
# Authenticates with the ANTHROPIC_API_KEY secret when set, otherwise with workload identity federation (GitHub OIDC -> short-lived Anthropic token); no stored key.
# Needs `permissions: id-token: write`. The model gets no tools: it only returns text.
set -euo pipefail
sys_file=$1; user_file=$2

if [ -n "${ANTHROPIC_API_KEY:-}" ]; then
  auth=(-H "x-api-key: $ANTHROPIC_API_KEY")
else
  jwt=$(curl -sS -H "Authorization: Bearer $ACTIONS_ID_TOKEN_REQUEST_TOKEN"     "$ACTIONS_ID_TOKEN_REQUEST_URL&audience=https://api.anthropic.com" | jq -er .value)
  echo "::add-mask::$jwt"
  access=$(jq -n --arg jwt "$jwt" --arg rule "$ANTHROPIC_FEDERATION_RULE_ID" --arg org "$ANTHROPIC_ORGANIZATION_ID"       --arg sa "$ANTHROPIC_SERVICE_ACCOUNT_ID" --arg ws "$ANTHROPIC_WORKSPACE_ID"       '{grant_type:"urn:ietf:params:oauth:grant-type:jwt-bearer",assertion:$jwt,federation_rule_id:$rule,
        organization_id:$org,service_account_id:$sa,workspace_id:$ws}'     | curl -sS https://api.anthropic.com/v1/oauth/token -H "content-type: application/json" --data @-     | jq -er '.access_token // error(tojson)')
  echo "::add-mask::$access"
  auth=(-H "authorization: Bearer $access")
fi

body=$(jq -n --rawfile sys "$sys_file" --rawfile usr "$user_file" --arg model "${CLAUDE_MODEL:-claude-sonnet-5-5}" \
    '{model:$model,max_tokens:1500,system:$sys,messages:[{role:"user",content:$usr}]}')

# Up to 2 tries: an empty or errored reply is retried once; the raw reply goes to the log if it still has no text.
for attempt in 1 2; do
  resp=$(curl -sS https://api.anthropic.com/v1/messages "${auth[@]}" \
      -H "anthropic-version: 2023-06-01" -H "content-type: application/json" --data "$body") || resp=""
  text=$(printf '%s' "$resp" | jq -r 'select(.type=="message") | [.content[]? | select(.type=="text") | .text] | join("")' 2>/dev/null || true)
  if [ -n "${text//[[:space:]]/}" ]; then printf '%s\n' "$text"; exit 0; fi
  echo "attempt $attempt gave no text: $(printf '%s' "$resp" | head -c 600)" >&2
  sleep 3
done
exit 1
