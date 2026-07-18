#!/usr/bin/env bash
#
# gpu-graph-mcp installer. Downloads a prebuilt release binary for this
# platform, or builds from source if no matching asset exists.
#
#   curl -fsSL https://raw.githubusercontent.com/JeremiahM37/gpu-graph-mcp/main/scripts/install.sh | bash
#
# Env overrides:
#   GPU_GRAPH_REPO     owner/repo (default JeremiahM37/gpu-graph-mcp)
#   GPU_GRAPH_VERSION  release tag (default: latest)
#   PREFIX             install prefix (default: $HOME/.local)
set -euo pipefail

REPO="${GPU_GRAPH_REPO:-JeremiahM37/gpu-graph-mcp}"
VERSION="${GPU_GRAPH_VERSION:-latest}"
PREFIX="${PREFIX:-$HOME/.local}"
BINDIR="$PREFIX/bin"
BIN="gpu-graph-mcp"

info() { printf '\033[1;34m==>\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33mwarning:\033[0m %s\n' "$*" >&2; }
err() { printf '\033[1;31merror:\033[0m %s\n' "$*" >&2; exit 1; }

os="$(uname -s)"
arch="$(uname -m)"
case "$os" in
    Linux) plat_os="linux" ;;
    Darwin) plat_os="macos" ;;
    *) err "unsupported OS '$os' (Linux and macOS are supported; Windows is planned)" ;;
esac
case "$arch" in
    x86_64|amd64) plat_arch="x86_64" ;;
    aarch64|arm64) plat_arch="arm64" ;;
    *) err "unsupported architecture '$arch'" ;;
esac
asset="${BIN}-${plat_os}-${plat_arch}"

mkdir -p "$BINDIR"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

resolve_tag() {
    if [ "$VERSION" != "latest" ]; then
        echo "$VERSION"; return
    fi
    curl -fsSL -m 15 "https://api.github.com/repos/$REPO/releases/latest" 2>/dev/null \
        | grep -oE '"tag_name"\s*:\s*"[^"]+"' | head -1 | cut -d'"' -f4
}

# Verify $1 (a file in $tmp) against the release's SHA256SUMS. Returns 0 on a
# confirmed match, 1 when no checksum is available (caller decides), and hard-
# fails on an actual mismatch — a bad digest is never OK to install.
verify_checksum() {
    local file="$1" sums_url="$2" line
    if ! curl -fsSL -m 30 "$sums_url" -o "$tmp/SHA256SUMS" 2>/dev/null; then
        warn "release has no SHA256SUMS; cannot verify $asset"
        return 1
    fi
    line="$(grep -E "^[0-9a-fA-F]{64}[[:space:]]+\*?${asset}\$" "$tmp/SHA256SUMS" || true)"
    if [ -z "$line" ]; then
        warn "SHA256SUMS has no entry for $asset; cannot verify"
        return 1
    fi
    if command -v sha256sum >/dev/null 2>&1; then
        (cd "$(dirname "$file")" && printf '%s\n' "$line" | sha256sum -c - >/dev/null 2>&1) \
            || err "checksum mismatch for $asset — refusing to install (corrupted or tampered download)"
    elif command -v shasum >/dev/null 2>&1; then
        (cd "$(dirname "$file")" && printf '%s\n' "$line" | shasum -a 256 -c - >/dev/null 2>&1) \
            || err "checksum mismatch for $asset — refusing to install (corrupted or tampered download)"
    else
        warn "neither sha256sum nor shasum found; cannot verify $asset"
        return 1
    fi
    info "Checksum verified ($(printf '%s' "$line" | cut -c1-12)...)"
    return 0
}

build_from_source() {
    info "Building from source (needs cmake + a C compiler)."
    command -v cmake >/dev/null || err "cmake not found"
    if [ -n "${GPU_GRAPH_SRC:-}" ]; then
        info "Using local source $GPU_GRAPH_SRC"
        src="$GPU_GRAPH_SRC"
    else
        command -v git >/dev/null || err "git not found"
        info "Cloning $REPO"
        git clone --depth 1 "https://github.com/$REPO" "$tmp/src"
        src="$tmp/src"
    fi
    cmake -S "$src" -B "$tmp/build" -DCMAKE_BUILD_TYPE=Release -DGPU_GRAPH_BUILD_TESTS=OFF >/dev/null
    cmake --build "$tmp/build" --parallel >/dev/null
    install -m 0755 "$tmp/build/$BIN" "$BINDIR/$BIN"
}

tag="$(resolve_tag || true)"
installed=0
if [ -n "${tag:-}" ]; then
    base="https://github.com/$REPO/releases/download/$tag"
    info "Fetching $asset ($tag)"
    if curl -fsSL -m 60 "$base/$asset" -o "$tmp/$asset" 2>/dev/null; then
        # Only install a binary whose SHA-256 matches the release's SHA256SUMS.
        # Unverifiable (no sums / no tool) falls back to building from source;
        # an actual mismatch aborts inside verify_checksum.
        if verify_checksum "$tmp/$asset" "$base/SHA256SUMS"; then
            install -m 0755 "$tmp/$asset" "$BINDIR/$BIN"
            installed=1
        else
            warn "falling back to a source build"
        fi
    fi
fi
[ "$installed" -eq 1 ] || build_from_source

info "Installed to $BINDIR/$BIN"
"$BINDIR/$BIN" --version || true

case ":$PATH:" in
    *":$BINDIR:"*) ;;
    *) printf '\nAdd to PATH:  export PATH="%s:$PATH"\n' "$BINDIR" ;;
esac

cat <<EOF

Register with Claude Code (user scope = available in every project):
    claude mcp add -s user gpu-graph -- $BINDIR/$BIN

Or add to an MCP client config:
    { "mcpServers": { "gpu-graph": { "command": "$BINDIR/$BIN" } } }
EOF
