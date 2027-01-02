#!/usr/bin/env bash
# Detects whether the current commit requires publishing a new windows.w10p image to GitHub Releases,
# and resolves the exact IMAGE_TAG that should be baked into the APK's BuildConfig.IMAGE_TAG.
#
# Environment inputs (all optional):
#   CURRENT_TAG          Tag being released (e.g. v0.7.5); empty for branch/PR builds.
#   FORCE_PUBLISH        Set to "true" to force needs_image=true.
#   IMAGE_ASSET          Release asset filename to look for (default: windows.w10p).
#   GH_REPO              owner/repo (auto-detected from git remote / gh if unset).
#   GH_TOKEN             GitHub token for `gh api` (optional for public repos).
#   GITHUB_OUTPUT        If set, writes needs_image, image_tag, prev_image_tag, reason.
#   GITHUB_STEP_SUMMARY  If set, appends a Markdown summary table.
set -euo pipefail

W="$(cd "$(dirname "$0")/.." && pwd)"
cd "$W"

CURRENT_TAG="${CURRENT_TAG:-}"
FORCE_PUBLISH="${FORCE_PUBLISH:-false}"
IMAGE_ASSET="${IMAGE_ASSET:-windows.w10p}"

# Files/directories whose changes require publishing a new full windows.w10p image.
# Note: small Windows drivers (kernel/driver), built-in apps (apps/), and patch DLLs are now
# bundled into the APK via app/overlay/ and synced on boot, so changes there no longer force
# users to re-download the large ~670 MB windows.w10p image.
IMAGE_PATHS=(
  crates/w10m-image
  crates/w10m-pack
  scripts/build_image.sh
)

# Up to this commit the changes to IMAGE_PATHS were looked at by hand, and the last published image is still the right one:
# full.toml and own-apps.toml have new checksums and new files (pntd3d, pntcamera, pntmic, pntvideo, pntaac, setup.exe, our own apps), and
# app/overlay/ brings all of them to every installation; each file there was compared with its checksum. The new start of MEDIADATASVC
# is set by the kernel in older images, too (registry.cpp).
# Without this a tag would point the app at an image that nobody has published. It is ignored once a newer image is out.
IMAGE_CHECKED_AT="d429b2bbd3b88eb934351f5bd329df20b6eb37a5"

# Resolve owner/repo.
REPO="${GH_REPO:-}"
if [[ -z "$REPO" ]]; then
  REMOTE_URL="$(git config --get remote.origin.url 2>/dev/null || true)"
  REPO="$(printf '%s' "$REMOTE_URL" | sed -nE 's#.*github\.com[:/]([^/]+/[^/.]+)(\.git)?$#\1#p')"
fi

# Find the most recent published (non-draft) GitHub Release (other than CURRENT_TAG) that already has IMAGE_ASSET
# AND whose git tag exists locally so we can diff against it.
PREV_IMAGE_TAG=""
if [[ -n "$REPO" ]] && command -v gh >/dev/null 2>&1; then
  CANDIDATES="$(
    gh api --paginate "repos/${REPO}/releases?per_page=100" \
      --jq ".[] | select(.draft == false) | select(.assets | any(.name == \"${IMAGE_ASSET}\")) | .tag_name" \
      2>/dev/null || true
  )"
  while IFS= read -r tag; do
    [[ -n "$tag" ]] || continue
    [[ "$tag" != "$CURRENT_TAG" ]] || continue
    if git rev-parse -q --verify "refs/tags/${tag}^{commit}" >/dev/null 2>&1; then
      PREV_IMAGE_TAG="$tag"
      break
    fi
  done <<< "$CANDIDATES"
fi

CHANGED_FILES=""
NEEDS_IMAGE="false"
REASON=""

if [[ "$FORCE_PUBLISH" == "true" ]]; then
  NEEDS_IMAGE="true"
  REASON="forced via workflow_dispatch"
elif [[ -z "$PREV_IMAGE_TAG" ]]; then
  NEEDS_IMAGE="true"
  REASON="no previous GitHub Release contains ${IMAGE_ASSET}"
else
  SINCE="$PREV_IMAGE_TAG"
  if git merge-base --is-ancestor "$PREV_IMAGE_TAG" "$IMAGE_CHECKED_AT" 2>/dev/null \
    && git merge-base --is-ancestor "$IMAGE_CHECKED_AT" HEAD 2>/dev/null; then
    SINCE="$IMAGE_CHECKED_AT"
  fi
  CHANGED_FILES="$(git diff --name-only "${SINCE}..HEAD" -- "${IMAGE_PATHS[@]}" || true)"
  if [[ -n "$CHANGED_FILES" ]]; then
    NEEDS_IMAGE="true"
    REASON="image inputs changed since ${PREV_IMAGE_TAG}"
  else
    NEEDS_IMAGE="false"
    REASON="no image inputs changed since ${PREV_IMAGE_TAG}"
  fi
fi

# Resolve BuildConfig.IMAGE_TAG for the APK:
# - Tag release with image changes -> current tag (will publish windows.w10p to this tag)
# - Otherwise reuse PREV_IMAGE_TAG if one exists (APK/kernel-only hotfix reuses last published image)
# - Fallback for non-tag builds before any image release exists -> appVersion from app/build.gradle.kts
if [[ "$NEEDS_IMAGE" == "true" && -n "$CURRENT_TAG" ]]; then
  IMAGE_TAG="$CURRENT_TAG"
elif [[ -n "$PREV_IMAGE_TAG" ]]; then
  IMAGE_TAG="$PREV_IMAGE_TAG"
else
  APP_VER="$(sed -nE 's/^val appVersion = .*"([0-9]+\.[0-9]+\.[0-9]+)[^"]*".*/\1/p' app/build.gradle.kts | head -n1)"
  IMAGE_TAG="${CURRENT_TAG:-v${APP_VER:-0.0.0}}"
fi

echo "[detect-image] current_tag=${CURRENT_TAG:-<none>}"
echo "[detect-image] prev_image_tag=${PREV_IMAGE_TAG:-<none>}"
echo "[detect-image] needs_image=${NEEDS_IMAGE} (${REASON})"
echo "[detect-image] image_tag=${IMAGE_TAG}"
if [[ -n "$CHANGED_FILES" ]]; then
  echo "[detect-image] changed image files:"
  printf '  %s\n' $CHANGED_FILES
fi

if [[ -n "${GITHUB_OUTPUT:-}" ]]; then
  {
    echo "needs_image=${NEEDS_IMAGE}"
    echo "image_tag=${IMAGE_TAG}"
    echo "prev_image_tag=${PREV_IMAGE_TAG}"
    echo "reason=${REASON}"
  } >> "$GITHUB_OUTPUT"
fi

if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then
  {
    echo "### Windows Image Change Detection"
    echo ""
    echo "| Field | Value |"
    echo "| --- | --- |"
    echo "| Current tag | \`${CURRENT_TAG:-none}\` |"
    echo "| Previous image release | \`${PREV_IMAGE_TAG:-none}\` |"
    echo "| Needs new image | \`${NEEDS_IMAGE}\` |"
    echo "| Resolved \`BuildConfig.IMAGE_TAG\` | \`${IMAGE_TAG}\` |"
    echo "| Reason | ${REASON} |"
    if [[ -n "$CHANGED_FILES" ]]; then
      echo ""
      echo "<details><summary>Changed image-affecting files</summary>"
      echo ""
      printf -- '- `%s`\n' $CHANGED_FILES
      echo ""
      echo "</details>"
    fi
  } >> "$GITHUB_STEP_SUMMARY"
fi
