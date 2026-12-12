#!/bin/bash

# Exit immediately if a command exits with a non-zero status, 
# treat unset variables as errors, and catch errors in pipes.
set -euo pipefail

# 1. Input Validation: Check if BUILDTYPE argument is provided
if [ $# -lt 1 ]; then
    echo "Error: Build type not specified."
    echo "Usage: $0 <Release|Debug|RelWithDebInfo|MinSizeRel>"
    exit 1
fi

BUILDTYPE=$1
BUILDPATH=".build/${BUILDTYPE}"
PROFILEPATH="profiles/linux_x64_gcc13_std23.Make.Static.${BUILDTYPE}"
VENVPATH=".venv"

# 2. Pre-flight checks for mandatory files
if [ ! -f "$PROFILEPATH" ]; then
    echo "Error: Conan profile not found at '$PROFILEPATH'."
    exit 1
fi

if [ ! -f "requirements.txt" ]; then
    echo "Error: requirements.txt not found in the current directory."
    exit 1
fi

if [ -d "${BUILDPATH}" ]; then
    echo "==> Cleaning up build dir ${BUILDPATH}..."
    rm -rf "${BUILDPATH}"
fi

if [ -d "${VENVPATH}" ]; then
    echo "==> Cleaning up python venv dir ${VENVPATH}..."
    rm -rf "${VENVPATH}"
fi

echo "==> Creating Python virtual environment..."
python3 -m venv ${VENVPATH}

echo "==> Activating Python virtual environment..."
source ${VENVPATH}/bin/activate

echo "==> Installing Python requirements..."
python3 -m pip install --upgrade pip > /dev/null
python3 -m pip install "conan>=2.0,<3.0" > /dev/null

echo "==> Running Conan install..."
${VENVPATH}/bin/conan install . --output-folder="$BUILDPATH" --build=missing --profile:build "$PROFILEPATH" --profile:host "$PROFILEPATH"

echo "==> Locating conanbuild.sh..."
CONANBUILD_FILE=$(find "$BUILDPATH" -iname "conanbuild.sh" | head -n 1)
if [ -z "$CONANBUILD_FILE" ]; then
    echo "Error: conanbuild.sh could not be found under '$BUILDPATH' after running Conan."
    exit 1
fi
CONANBUILDPATH=$(dirname "$CONANBUILD_FILE")

# 3. Setup a trap to ensure cleanup happens even if a build/test step fails
cleanup() {
    local exit_code=$?
    echo "==> Running cleanup..."
    
    # Safely try to deactivate conan environment if script was far enough along
    if [ -n "${CONANBUILDPATH:-}" ] && [ -f "${CONANBUILDPATH}/deactivate_conanbuild.sh" ]; then
        source "${CONANBUILDPATH}/deactivate_conanbuild.sh" || true
    fi
    
    # Deactivate python venv if active
    if command -v deactivate &> /dev/null; then
        deactivate || true
    fi
    
    exit $exit_code
}
trap cleanup EXIT

echo "==> Activating Conan libs environment..."
source "${CONANBUILDPATH}/conanbuild.sh"

echo "==> Configuring the project with CMake..."
cmake -S . -B "$BUILDPATH" -G "Unix Makefiles" \
    -DCMAKE_TOOLCHAIN_FILE="${CONANBUILDPATH}/conan_toolchain.cmake" \
    -DCMAKE_BUILD_TYPE="$BUILDTYPE"

echo "==> Building the project..."
cmake --build "$BUILDPATH" --target all

echo "==> Running tests..."
ctest --test-dir "$BUILDPATH" --output-on-failure

cat <<EOF

Running the benchmark test:
  ctest --test-dir $BUILDPATH -R bytespool_bench -V
or:
  $BUILDPATH/tests/bench/bytespool_bench --bytespool_label=<LABEL>

Compare results:
  tests/bench/tools/bench_tool.py compare <baseline.json> <candidate.json>

@note Set the CPU governor to performance before benchmarking to reduce
measurement noise. Restore it to powersave afterward.

Check available governors:
  cpupower frequency-info

Set and restore the governor:
  sudo cpupower frequency-set -g performance
  sudo cpupower frequency-set -g powersave

EOF

echo "==> Build and test pipeline completed successfully!"
