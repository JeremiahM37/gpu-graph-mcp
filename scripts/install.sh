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

resolve_tag() {
    if [ "$VERSION" != "latest" ]; then
        echo "$VERSION"; return
    fi
    curl -fsSL -m 15 "https://api.github.com/repos/$REPO/releases/latest" 2>/dev/null \
        | grep -oE '"tag_name"\s*:\s*"[^"]+"' | head -1 | cut -d'"' -f4
}

build_from_source() {
    info "Building from source (needs cmake + a C compiler)."
    command -v cmake >/dev/null || err "cmake not found"
    tmp="$(mktemp -d)"
    trap 'rm -rf "$tmp"' EXIT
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
    url="https://github.com/$REPO/releases/download/$tag/$asset"
    info "Fetching $asset ($tag)"
    if curl -fsSL -m 60 "$url" -o "$BINDIR/$BIN" 2>/dev/null; then
        chmod +x "$BINDIR/$BIN"
        installed=1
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
