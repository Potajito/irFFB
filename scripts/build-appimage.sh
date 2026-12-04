#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

CONTAINER_NAME="${IRFFB_CONTAINER:-lapr-debian13}"
USE_CONTAINER=1
CLEAN_BUILD=0

for arg in "$@"; do
    case "$arg" in
        --no-container)
            USE_CONTAINER=0
            ;;
        --clean)
            CLEAN_BUILD=1
            ;;
        -h|--help)
            cat <<'EOF'
Usage: scripts/build-appimage.sh [OPTIONS]

Build dist/irFFB-<VERSION>-x86_64.AppImage containing both irffbd and the PySide6 GUI.
The version is read from the repository's VERSION file.

Options:
  --clean          Remove build/appimage before building
  --no-container   Run directly on the current host instead of entering distrobox
  -h, --help       Show this help
EOF
            exit 0
            ;;
        *)
            echo "Unknown option: $arg" >&2
            exit 1
            ;;
    esac
done

in_container() {
    [[ -f /run/.containerenv || -f /.dockerenv || "${IRFFB_IN_CONTAINER:-0}" == "1" ]]
}

if [[ "$USE_CONTAINER" -eq 1 ]] && ! in_container; then
    if command -v distrobox >/dev/null 2>&1; then
        echo "[appimage] Entering distrobox container '${CONTAINER_NAME}'..."
        exec distrobox enter --additional-flags "--user 1000:1000" "${CONTAINER_NAME}" -- env IRFFB_IN_CONTAINER=1 bash "${SCRIPT_DIR}/build-appimage.sh" --no-container "$@"
    fi
fi

ARCH="$(uname -m)"
if [[ "$ARCH" != "x86_64" ]]; then
    echo "Error: AppImage build currently supports x86_64 only (detected: ${ARCH})." >&2
    exit 1
fi

BUILD_ROOT="${ROOT_DIR}/build/appimage"
CMAKE_DIR="${BUILD_ROOT}/cmake"
TOOLS_DIR="${BUILD_ROOT}/tools"
VENV_DIR="${BUILD_ROOT}/.venv"
PYI_DIR="${BUILD_ROOT}/pyinstaller"
APPDIR="${BUILD_ROOT}/AppDir"
DIST_DIR="${ROOT_DIR}/dist"
if [[ ! -f "${ROOT_DIR}/VERSION" ]]; then
    echo "Error: ${ROOT_DIR}/VERSION is required." >&2
    exit 1
fi
BUILD_VERSION="$(< "${ROOT_DIR}/VERSION")"
if [[ ! "${BUILD_VERSION}" =~ ^[0-9]+(\.[0-9]+)+(-[a-zA-Z0-9_.]+)?$ ]]; then
    echo "Error: Invalid version in ${ROOT_DIR}/VERSION: ${BUILD_VERSION}" >&2
    exit 1
fi
OUTPUT_APPIMAGE="${DIST_DIR}/irFFB-${BUILD_VERSION}-x86_64.AppImage"
# Release builds on forks should point back to the repository publishing them.
RELEASE_REPOSITORY="${GITHUB_REPOSITORY:-Potajito/irFFB}"
if [[ ! "${RELEASE_REPOSITORY}" =~ ^[^/]+/[^/]+$ ]]; then
    echo "Error: GITHUB_REPOSITORY must have the form owner/repository." >&2
    exit 1
fi
UPDATE_INFORMATION="gh-releases-zsync|${RELEASE_REPOSITORY%/*}|${RELEASE_REPOSITORY#*/}|latest|irFFB-*-x86_64.AppImage.zsync"

if [[ "$CLEAN_BUILD" -eq 1 ]]; then
    echo "[appimage] Cleaning ${BUILD_ROOT}..."
    rm -rf "${BUILD_ROOT}"
fi

mkdir -p "${CMAKE_DIR}" "${TOOLS_DIR}" "${PYI_DIR}" "${DIST_DIR}"

echo "[appimage] 1/5 Building irffbd (Release, portable x86_64)..."
if command -v cmake >/dev/null 2>&1; then
    cmake -S "${ROOT_DIR}" -B "${CMAKE_DIR}" \
        -DCMAKE_BUILD_TYPE=Release \
        -DIRFFB_PORTABLE=ON
    cmake --build "${CMAKE_DIR}" --target irffbd -j"$(nproc)"
elif [[ -x "${CMAKE_DIR}/irffbd" ]]; then
    echo "[appimage] cmake not found on host, using existing ${CMAKE_DIR}/irffbd"
else
    echo "Error: cmake not found and ${CMAKE_DIR}/irffbd does not exist." >&2
    exit 1
fi

echo "[appimage] 2/5 Ensuring uv is available..."
if command -v uv >/dev/null 2>&1; then
    UV_BIN="$(command -v uv)"
else
    UV_BIN="${TOOLS_DIR}/uv"
    if [[ ! -x "${UV_BIN}" ]]; then
        UV_URL="https://github.com/astral-sh/uv/releases/latest/download/uv-x86_64-unknown-linux-gnu.tar.gz"
        echo "[appimage] Downloading uv from ${UV_URL}..."
        curl -fL "${UV_URL}" -o "${TOOLS_DIR}/uv.tar.gz"
        tar -xzf "${TOOLS_DIR}/uv.tar.gz" -C "${TOOLS_DIR}" --strip-components=1 "uv-x86_64-unknown-linux-gnu/uv"
        rm -f "${TOOLS_DIR}/uv.tar.gz"
        chmod +x "${UV_BIN}"
    fi
fi

echo "[appimage] 3/5 Preparing Python venv with PySide6 + PyInstaller..."
if [[ ! -d "${VENV_DIR}" ]]; then
    "${UV_BIN}" venv --python 3.12 "${VENV_DIR}"
fi
"${UV_BIN}" pip install --python "${VENV_DIR}/bin/python" --upgrade \
    -r "${ROOT_DIR}/gui/requirements.txt" \
    pyinstaller

echo "[appimage] 4/5 Bundling irffb-gui with PyInstaller..."
"${VENV_DIR}/bin/pyinstaller" \
    --noconfirm \
    --clean \
    --onedir \
    --name irffb-gui \
    --paths "${ROOT_DIR}/gui" \
    --collect-submodules ui \
    --collect-submodules tabs \
    --hidden-import ipc_client \
    --hidden-import system_integration \
    --hidden-import versioning \
    --distpath "${PYI_DIR}/dist" \
    --workpath "${PYI_DIR}/work" \
    --specpath "${PYI_DIR}" \
    "${ROOT_DIR}/gui/main.py"

echo "[appimage] 5/5 Assembling AppDir and creating AppImage..."
rm -rf "${APPDIR}"
mkdir -p \
    "${APPDIR}/usr/bin" \
    "${APPDIR}/usr/lib" \
    "${APPDIR}/usr/share/applications" \
    "${APPDIR}/usr/share/icons/hicolor/scalable/apps"

cp "${CMAKE_DIR}/irffbd" "${APPDIR}/usr/bin/irffbd"
strip --strip-unneeded "${APPDIR}/usr/bin/irffbd" || true
chmod +x "${APPDIR}/usr/bin/irffbd"

cp "${ROOT_DIR}/scripts/irffb-proton" "${APPDIR}/usr/bin/irffb-proton"
chmod +x "${APPDIR}/usr/bin/irffb-proton"
mkdir -p "${APPDIR}/usr/share/irffb"
cp "${ROOT_DIR}/udev/99-irffb-uinput.rules" "${APPDIR}/usr/share/irffb/99-irffb-uinput.rules"
cp "${ROOT_DIR}/VERSION" "${APPDIR}/usr/share/irffb/VERSION"
cp "${ROOT_DIR}/VERSION" "${APPDIR}/VERSION"
if [[ -f "${ROOT_DIR}/data/car_calibrations.bin" ]]; then
    cp "${ROOT_DIR}/data/car_calibrations.bin" "${APPDIR}/usr/share/irffb/car_calibrations.bin"
fi

cp -a "${PYI_DIR}/dist/irffb-gui" "${APPDIR}/usr/lib/irffb-gui"
cat > "${APPDIR}/usr/bin/irffb-gui" <<'EOF'
#!/usr/bin/env bash
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "${HERE}/../lib/irffb-gui/irffb-gui" "$@"
EOF
chmod +x "${APPDIR}/usr/bin/irffb-gui"

# The version label in the main window reads the VERSION files copied above at
# runtime. A mismatch means the bundled lookup is broken and the GUI would show
# the fallback instead. Run without $APPDIR, as when an extracted AppImage
# launches AppRun directly.
echo "[appimage] Verifying bundled GUI reports version ${BUILD_VERSION}..."
if ! reported_version="$(QT_QPA_PLATFORM=offscreen env -u APPDIR "${APPDIR}/usr/bin/irffb-gui" --version)"; then
    echo "Error: could not run ${APPDIR}/usr/bin/irffb-gui --version." >&2
    exit 1
fi
if [[ "${reported_version}" != "irFFB Linux v${BUILD_VERSION}" ]]; then
    echo "Error: bundled GUI reports '${reported_version}' but VERSION is '${BUILD_VERSION}'." >&2
    exit 1
fi

cp "${ROOT_DIR}/packaging/appimage/AppRun" "${APPDIR}/AppRun"
chmod +x "${APPDIR}/AppRun"

cp "${ROOT_DIR}/packaging/appimage/irffb.desktop" "${APPDIR}/irffb.desktop"
cp "${ROOT_DIR}/packaging/appimage/irffb.desktop" "${APPDIR}/usr/share/applications/irffb.desktop"

cp "${ROOT_DIR}/packaging/appimage/irffb.svg" "${APPDIR}/usr/share/icons/hicolor/scalable/apps/irffb.svg"
QT_QPA_PLATFORM=offscreen "${VENV_DIR}/bin/python" -c "
from PySide6.QtGui import QImage, QPainter
from PySide6.QtSvg import QSvgRenderer
from PySide6.QtCore import Qt
r = QSvgRenderer('${ROOT_DIR}/packaging/appimage/irffb.svg')
img = QImage(256, 256, QImage.Format.Format_RGBA8888)
img.fill(Qt.GlobalColor.transparent)
p = QPainter(img)
r.render(p)
p.end()
img.save('${APPDIR}/irffb.png')
"
mkdir -p "${APPDIR}/usr/share/icons/hicolor/256x256/apps"
cp "${APPDIR}/irffb.png" "${APPDIR}/usr/share/icons/hicolor/256x256/apps/irffb.png"

if command -v appimagetool >/dev/null 2>&1; then
    APPIMAGETOOL_CMD=(appimagetool)
else
    APPIMAGETOOL_BIN="${TOOLS_DIR}/appimagetool-x86_64.AppImage"
    if [[ ! -x "${APPIMAGETOOL_BIN}" ]]; then
        APPIMAGETOOL_URL="https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage"
        echo "[appimage] Downloading appimagetool from ${APPIMAGETOOL_URL}..."
        curl -fL "${APPIMAGETOOL_URL}" -o "${APPIMAGETOOL_BIN}"
        chmod +x "${APPIMAGETOOL_BIN}"
    fi
    APPIMAGETOOL_CMD=("${APPIMAGETOOL_BIN}" --appimage-extract-and-run)
fi

rm -f "${OUTPUT_APPIMAGE}"
ARCH=x86_64 "${APPIMAGETOOL_CMD[@]}" -u "${UPDATE_INFORMATION}" "${APPDIR}" "${OUTPUT_APPIMAGE}"
chmod +x "${OUTPUT_APPIMAGE}"

echo "[appimage] Done! Built: ${OUTPUT_APPIMAGE}"
ls -lh "${OUTPUT_APPIMAGE}"
