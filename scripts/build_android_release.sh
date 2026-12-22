#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DIST_DIR="${ROOT_DIR}/dist"
ANDROID_HOME="${ANDROID_HOME:-$HOME/Android/Sdk}"
GRADLE_BIN="${GRADLE_BIN:-/tmp/gradle-8.10.2/bin/gradle}"
ABIS="${PIONEER_ABIS:-arm64-v8a}"

mkdir -p "${DIST_DIR}"

echo "=== [1/2] Packing mobile data bundle ==="
python3 "${ROOT_DIR}/scripts/pack_android_dev_data.py" \
  --output "${DIST_DIR}/pioneer-expanse-android-data.zip"

echo "=== [2/2] Building release APK (${ABIS}) ==="
(
  cd "${ROOT_DIR}/android"
  ANDROID_HOME="${ANDROID_HOME}" "${GRADLE_BIN}" assembleRelease "-PpioneerAbis=${ABIS}" --no-daemon
)

cp -f "${ROOT_DIR}/android/app/build/outputs/apk/release/app-release.apk" \
  "${DIST_DIR}/pioneer-expanse-arm64-release.apk"

echo ""
echo "=== Release Bundle Complete ==="
ls -lh "${DIST_DIR}/pioneer-expanse-arm64-release.apk" "${DIST_DIR}/pioneer-expanse-android-data.zip"
echo ""
echo "Sideload onto connected Android device:"
echo "  adb install -r ${DIST_DIR}/pioneer-expanse-arm64-release.apk"
echo "  adb push ${DIST_DIR}/pioneer-expanse-android-data.zip /data/local/tmp/pioneer-data.zip"
echo "  # Release APKs are non-debuggable (run-as is disabled). Extract via adb shell if permitted,"
echo "  # or copy via USB MTP into Android/data/org.pioneerspacesim.expanse/files/data/:"
echo "  adb shell 'mkdir -p /storage/emulated/0/Android/data/org.pioneerspacesim.expanse/files/data && unzip -qo /data/local/tmp/pioneer-data.zip -d /storage/emulated/0/Android/data/org.pioneerspacesim.expanse/files/data && rm -f /data/local/tmp/pioneer-data.zip'"
