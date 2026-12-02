#!/usr/bin/env bash
# build-sftp-server.sh
# Build the sftp-server binary from the bundled openssh tarball.
#
# New behavior required by packaging team:
# - Build in-place under the directory where this script (and the tarball)
#   live (SCRIPT_DIR) unless a BUILD_DIR is explicitly provided.
# - Do NOT use a temporary build directory; do not remove the build tree.
# - Do NOT copy the resulting binary out of the build tree. The script will
#   rename any produced 'sftp' to 'sftp-server' in-place so downstream steps
#   can pick it up.
#
# Usage:
#   ./build-sftp-server.sh                       # build in-script-dir
#   ./build-sftp-server.sh TARBALL [BUILD_DIR]   # BUILD_DIR is optional

set -euo pipefail
IFS=$'\n\t'

ORIG_PWD="$(pwd)"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

# Defaults
tarball_arg=""
build_dir_arg=""

# Parse args: accept positional tarball and optional build_dir
while [ $# -gt 0 ]; do
  case "$1" in
    -h|--help)
      echo "Usage: $0 [TARBALL] [BUILD_DIR]"
      exit 0
      ;;
    --*)
      echo "Unknown option: $1" >&2
      exit 2
      ;;
    *)
      if [ -z "$tarball_arg" ]; then
        tarball_arg="$1"
      elif [ -z "$build_dir_arg" ]; then
        build_dir_arg="$1"
      else
        echo "Unexpected extra argument: $1" >&2
        exit 2
      fi
      shift
      ;;
  esac
done

# Resolve the tarball path. If tarball_arg is empty, search SCRIPT_DIR for openssh-*.tar.gz
if [ -n "$tarball_arg" ]; then
  if [[ "$tarball_arg" = /* ]]; then
    if [ -f "$tarball_arg" ]; then
      TARBALL_PATH="$tarball_arg"
    else
      echo "ERROR: specified tarball '$tarball_arg' not found" >&2
      exit 2
    fi
  else
    # Prefer caller's working directory (ORIG_PWD), then SCRIPT_DIR
    if [ -f "$ORIG_PWD/$tarball_arg" ]; then
      TARBALL_PATH="$ORIG_PWD/$tarball_arg"
    elif [ -f "$SCRIPT_DIR/$tarball_arg" ]; then
      TARBALL_PATH="$SCRIPT_DIR/$tarball_arg"
    else
      echo "ERROR: specified tarball '$tarball_arg' not found (tried '$ORIG_PWD/$tarball_arg' and '$SCRIPT_DIR/$tarball_arg')" >&2
      exit 2
    fi
  fi
else
  # Look for openssh-*.tar.gz in the script directory
  matches=( "$SCRIPT_DIR"/openssh-*.tar.gz )
  if [ -f "${matches[0]}" ]; then
    if [ ${#matches[@]} -gt 1 ]; then
      echo "ERROR: multiple openssh tarballs found in $SCRIPT_DIR, please provide the exact name:" >&2
      printf '  %s\n' "${matches[@]}" >&2
      exit 2
    fi
    TARBALL_PATH="${matches[0]}"
  else
    echo "ERROR: no openssh tarball (openssh-*.tar.gz) found in $SCRIPT_DIR" >&2
    exit 2
  fi
fi

# Work from the script dir for verification files
cd "$SCRIPT_DIR"

SHAFILE="$SCRIPT_DIR/SHA256SUM"
ASC="$TARBALL_PATH.asc"
RELEASE_KEY="$SCRIPT_DIR/RELEASE_KEY.asc"

# Verify SHA256
if [ ! -f "$SHAFILE" ]; then
  echo "ERROR: $SHAFILE not found in $SCRIPT_DIR" >&2
  exit 2
fi
expected_line=$(grep -F " $(basename "$TARBALL_PATH")" "$SHAFILE" || true)
if [ -z "$expected_line" ]; then
  echo "ERROR: $SHAFILE does not contain an entry for $(basename "$TARBALL_PATH")" >&2
  exit 2
fi
# write to a temp file located in script dir to avoid cross-filesystem issues
tmpsha="$(mktemp --tmpdir="$SCRIPT_DIR" openssh-sha.XXXX)"
printf '%s\n' "$expected_line" > "$tmpsha"
if ! sha256sum -c "$tmpsha" >/dev/null 2>&1; then
  echo "ERROR: SHA256 check failed for $TARBALL_PATH" >&2
  rm -f "$tmpsha"
  exit 2
fi
rm -f "$tmpsha"
echo "SHA256 verified for $(basename "$TARBALL_PATH")"

# Verify GPG signature if present
if [ -f "$ASC" ]; then
  if [ ! -f "$RELEASE_KEY" ]; then
    echo "ERROR: release key $RELEASE_KEY not found in $SCRIPT_DIR" >&2
    exit 2
  fi
  GNUPGHOME=$(mktemp -d)
  chmod 700 "$GNUPGHOME"
  export GNUPGHOME
  if ! gpg --batch --quiet --import "$RELEASE_KEY" >/dev/null 2>&1; then
    echo "ERROR: failed to import GPG release key" >&2
    rm -rf "$GNUPGHOME"
    exit 2
  fi
  if ! gpg --batch --verify "$ASC" "$TARBALL_PATH" >/dev/null 2>&1; then
    echo "ERROR: GPG signature verification FAILED for $TARBALL_PATH" >&2
    rm -rf "$GNUPGHOME"
    exit 2
  fi
  echo "GPG signature verified"
  rm -rf "$GNUPGHOME"
else
  echo "WARNING: signature file $ASC not found; skipping GPG verification" >&2
fi

# Decide BUILD_DIR: user-provided or SCRIPT_DIR (in-place build)
if [ -n "$build_dir_arg" ]; then
  if [[ "$build_dir_arg" = /* ]]; then
    BUILD_DIR="$build_dir_arg"
  else
    BUILD_DIR="$ORIG_PWD/$build_dir_arg"
  fi
  mkdir -p "$BUILD_DIR"
else
  BUILD_DIR="$SCRIPT_DIR"
fi

echo "Building in $BUILD_DIR (source tarball: $TARBALL_PATH)"
cd "$BUILD_DIR"

# Determine srctree name robustly without causing SIGPIPE failures
first_line="$(tar -tf "$TARBALL_PATH" | head -n1 || true)"
srctree_name="${first_line%/}"
if [ -z "$srctree_name" ]; then
  echo "ERROR: cannot determine top-level directory inside tarball" >&2
  exit 2
fi

# If source tree does not already exist in BUILD_DIR, extract it here
if [ ! -d "$BUILD_DIR/$srctree_name" ]; then
  echo "Extracting $TARBALL_PATH -> $BUILD_DIR"
  tar -xf "$TARBALL_PATH" -C "$BUILD_DIR"
fi
cd "$BUILD_DIR/$srctree_name"

# Configure and build
CONFIG_FLAGS=("--without-openssl" "--without-zlib" "--libexecdir=/usr/lib/qvd/bin" "--prefix=/usr")
if [ ! -x ./configure ]; then
  echo "ERROR: ./configure not found or not executable in $(pwd)" >&2
  exit 2
fi

./configure "${CONFIG_FLAGS[@]}"

jobs=1
if command -v nproc >/dev/null 2>&1; then
  jobs=$(nproc)
fi
# Force a rebuild of sftp-server target
echo "Running make -B -j$jobs sftp-server (or fallback to sftp)"
if ! make -B -j"$jobs" sftp-server; then
  echo "sftp-server target failed, trying sftp target"
  make -B -j"$jobs" sftp
fi

# Locate produced binary and rename in-place if needed
found=""
# broaden search: match any executable whose name starts with 'sftp'
found=$(find . -type f -executable -name 'sftp*' -print -quit 2>/dev/null || true)
if [ -z "$found" ]; then
  # fallback: search deeper but limit to reasonable number
  found=$(find . -maxdepth 6 -type f -executable \( -name 'sftp-server' -o -name 'sftp' \) -print -quit || true)
fi
if [ -z "$found" ]; then
  echo "ERROR: build finished but no sftp or sftp-server binary found in build tree" >&2
  # Print some helpful diagnostics
  echo "Diagnostic: listing top-level built executables (maxdepth 3)" >&2
  find . -maxdepth 3 -type f -executable -printf '%p %s\n' >&2 || true
  exit 2
fi

bn="$(basename "$found")"
dirn="$(dirname "$found")"
if [ "$bn" = "sftp" ]; then
  mv -f "$found" "$dirn/sftp-server"
  echo "Renamed $dirn/sftp -> $dirn/sftp-server"
  found="$dirn/sftp-server"
else
  echo "Found sftp-server at: $found"
fi

# Do NOT copy the binary out; leave it in the build tree for downstream packaging
echo "Build complete; sftp-server is at: $found"

# Return to original working directory
cd "$ORIG_PWD" || true

exit 0
