#!/bin/bash
set -e

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# Default to host architecture
HOST_ARCH="$(uname -m)"
if [[ "$HOST_ARCH" == "aarch64" ]]; then
  HOST_ARCH="arm64"
fi
TARGET_ARCH="$HOST_ARCH"
EXTRA_ARGS=()

# Parse arguments
while [[ $# -gt 0 ]]; do
  case "$1" in
    --arch=*)
      TARGET_ARCH="${1#*=}"
      shift
      ;;
    -a|--arch)
      TARGET_ARCH="$2"
      shift 2
      ;;
    arm64|aarch64)
      TARGET_ARCH="arm64"
      shift
      ;;
    x86|x86_64|x64)
      TARGET_ARCH="x86_64"
      shift
      ;;
    -h|--help)
      echo "Usage: $0 [arm64|x86_64] [--arch=arm64|x86_64] [gtest options...]"
      echo ""
      echo "Options:"
      echo "  arm64, --arch=arm64    Run unit tests targeting ARM64 (Native Apple Silicon)"
      echo "  x86_64, --arch=x86_64  Run unit tests targeting x86_64 (via Rosetta on Apple Silicon)"
      echo "  --gtest_filter=...     Filter tests by pattern"
      echo ""
      echo "Examples:"
      echo "  $0 arm64"
      echo "  $0 x86_64"
      echo "  $0 --arch=arm64 --gtest_filter='Path.*'"
      echo ""
      echo "Environment variables:"
      echo "  PCSX2_TEST_DEFINES     Extra -D options passed to core_test compile (e.g. \"-DGS_KICK_VECTOR_DECIDE=1\")"
      echo "  PCSX2_TEST_BUILD_TAG   Suffix for build directory (\$DIR/build/unittests/<arch>-<tag>)"
      exit 0
      ;;
    *)
      EXTRA_ARGS+=("$1")
      shift
      ;;
  esac
done

# Normalize arch
if [[ "$TARGET_ARCH" == "x86" || "$TARGET_ARCH" == "x64" ]]; then
  TARGET_ARCH="x86_64"
elif [[ "$TARGET_ARCH" == "aarch64" ]]; then
  TARGET_ARCH="arm64"
fi

if [[ "$TARGET_ARCH" != "arm64" && "$TARGET_ARCH" != "x86_64" ]]; then
  echo "Error: Unsupported architecture '$TARGET_ARCH'. Choose 'arm64' or 'x86_64'."
  exit 1
fi

BUILD_DIR="$DIR/build/unittests/$TARGET_ARCH${PCSX2_TEST_BUILD_TAG:+-$PCSX2_TEST_BUILD_TAG}"
mkdir -p "$BUILD_DIR"

CORE_TEST_DEFINES=()
if [[ -n "$PCSX2_TEST_DEFINES" ]]; then
  read -r -a CORE_TEST_DEFINES <<< "$PCSX2_TEST_DEFINES"
fi

ARCH_FLAGS="-arch $TARGET_ARCH"

echo "=== Building & Running PCSX2 Unit Tests (Architecture: $TARGET_ARCH) ==="

# 1. Build common_test
echo ""
echo "[1/5] Compiling and running common_test [$TARGET_ARCH]..."
clang++ -std=c++20 $ARCH_FLAGS \
  -I"$DIR" \
  -I"$DIR/common" \
  -I"$DIR/pcsx2" \
  -I"$DIR/3rdparty/include" \
  -I"$DIR/3rdparty/fmt/include" \
  -I"$DIR/3rdparty/fast_float/include" \
  -I"$DIR/3rdparty/googletest/googletest/include" \
  -I"$DIR/3rdparty/googletest/googletest" \
  -I"$DIR/3rdparty/cpuinfo/include" \
  "$DIR/3rdparty/googletest/googletest/src/gtest-all.cc" \
  "$DIR/3rdparty/googletest/googletest/src/gtest_main.cc" \
  "$DIR/3rdparty/fmt/src/format.cc" \
  "$DIR/3rdparty/fmt/src/os.cc" \
  "$DIR/common/Assertions.cpp" \
  "$DIR/common/Console.cpp" \
  "$DIR/common/Error.cpp" \
  "$DIR/common/FileSystem.cpp" \
  "$DIR/common/HostSys.cpp" \
  "$DIR/common/CrashHandler.cpp" \
  "$DIR/common/MemoryInterface.cpp" \
  "$DIR/common/ProgressCallback.cpp" \
  "$DIR/common/Semaphore.cpp" \
  "$DIR/common/SmallString.cpp" \
  "$DIR/common/StringUtil.cpp" \
  "$DIR/common/Timer.cpp" \
  "$DIR/common/Darwin/DarwinMisc.cpp" \
  "$DIR/common/Darwin/DarwinThreads.cpp" \
  "$DIR/tests/ctest/TestStubs.cpp" \
  "$DIR/tests/ctest/common/byteswap_tests.cpp" \
  "$DIR/tests/ctest/common/path_tests.cpp" \
  "$DIR/tests/ctest/common/small_string_tests.cpp" \
  "$DIR/tests/ctest/common/string_util_tests.cpp" \
  -framework Foundation -framework Cocoa -framework IOKit \
  -o "$BUILD_DIR/common_test"

"$BUILD_DIR/common_test" "${EXTRA_ARGS[@]}"

# 2. Build core patch_test
echo ""
if [[ -n "$PCSX2_TEST_DEFINES" ]]; then
  echo "[2/5] Compiling and running core patch_tests [$TARGET_ARCH] ($PCSX2_TEST_DEFINES)..."
else
  echo "[2/5] Compiling and running core patch_tests [$TARGET_ARCH]..."
fi
# Compile the unmapped-physical handlers with PCSX2_DEBUG and PCSX2_DEVBUILD so
# pxFail is live (Assertions.h). Without those macros the old aborting handlers
# would compile to a no-op and this harness would not pin the regression.
clang++ -std=c++20 $ARCH_FLAGS -c -DPCSX2_DEBUG -DPCSX2_DEVBUILD \
  -I"$DIR" \
  -I"$DIR/common" \
  -I"$DIR/pcsx2" \
  -I"$DIR/3rdparty/include" \
  -I"$DIR/3rdparty/fmt/include" \
  "$DIR/pcsx2/vtlbUnmappedPhy.cpp" \
  -o "$BUILD_DIR/vtlbUnmappedPhy.o"
clang++ -std=c++20 $ARCH_FLAGS \
  -DMTVU_NOTIFY_ONLY_WHEN_NEEDED=1 \
  ${CORE_TEST_DEFINES[@]+"${CORE_TEST_DEFINES[@]}"} \
  -I"$DIR" \
  -I"$DIR/common" \
  -I"$DIR/pcsx2" \
  -I"$DIR/3rdparty/include" \
  -I"$DIR/3rdparty/fmt/include" \
  -I"$DIR/3rdparty/fast_float/include" \
  -I"$DIR/3rdparty/googletest/googletest/include" \
  -I"$DIR/3rdparty/googletest/googlemock/include" \
  -I"$DIR/3rdparty/googletest/googletest" \
  -I"$DIR/3rdparty/googletest/googlemock" \
  -I"$DIR/3rdparty/cpuinfo/include" \
  -I"$DIR/3rdparty/libzip/lib" \
  -I"$DIR/3rdparty/libzip/msvc" \
  -I"$DIR/3rdparty/imgui/include" \
  -I"$DIR/3rdparty/freesurround/include" \
  -I"$DIR/3rdparty/freesurround/src" \
  -I"$DIR/3rdparty/soundtouch/soundtouch" \
  -DSOUNDTOUCH_FLOAT_SAMPLES \
  -DST_NO_EXCEPTION_HANDLING \
  "$DIR/3rdparty/googletest/googletest/src/gtest-all.cc" \
  "$DIR/3rdparty/googletest/googlemock/src/gmock-all.cc" \
  "$DIR/3rdparty/googletest/googletest/src/gtest_main.cc" \
  "$DIR/3rdparty/fmt/src/format.cc" \
  "$DIR/3rdparty/fmt/src/os.cc" \
  "$DIR/common/Assertions.cpp" \
  "$DIR/common/Console.cpp" \
  "$DIR/common/Error.cpp" \
  "$DIR/common/FileSystem.cpp" \
  "$DIR/common/HostSys.cpp" \
  "$DIR/common/CrashHandler.cpp" \
  "$DIR/common/MemoryInterface.cpp" \
  "$DIR/common/ProgressCallback.cpp" \
  "$DIR/common/Semaphore.cpp" \
  "$DIR/common/SmallString.cpp" \
  "$DIR/common/StringUtil.cpp" \
  "$DIR/common/Timer.cpp" \
  "$DIR/common/AlignedMalloc.cpp" \
  "$DIR/common/SettingsWrapper.cpp" \
  "$DIR/common/Darwin/DarwinMisc.cpp" \
  "$DIR/common/Darwin/DarwinThreads.cpp" \
  "$DIR/3rdparty/freesurround/src/ChannelMaps.cpp" \
  "$DIR/3rdparty/freesurround/src/FreeSurroundDecoder.cpp" \
  "$DIR/3rdparty/freesurround/src/kiss_fft.cpp" \
  "$DIR/3rdparty/freesurround/src/kiss_fftr.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/AAFilter.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/BPMDetect.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/cpu_detect_x86.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/FIFOSampleBuffer.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/FIRFilter.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/InterpolateCubic.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/InterpolateLinear.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/InterpolateShannon.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/mmx_optimized.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/PeakFinder.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/RateTransposer.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/SoundTouch.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/sse_optimized.cpp" \
  "$DIR/3rdparty/soundtouch/source/SoundTouch/TDStretch.cpp" \
  "$DIR/tests/ctest/TestStubs.cpp" \
  "$DIR/tests/ctest/core/StubHost.cpp" \
  "$DIR/pcsx2/Host/AudioStream.cpp" \
  "$DIR/pcsx2/Patch.cpp" \
  "$DIR/pcsx2/SPU2/ADSR.cpp" \
  "$DIR/pcsx2/SPU2/ReverbResample.cpp" \
  "$DIR/pcsx2/GS/GSBlockId.cpp" \
  "$DIR/pcsx2/GS/GSBlock.cpp" \
  "$DIR/pcsx2/GS/GSLocalMemory.cpp" \
  "$DIR/pcsx2/GS/GSLocalMemoryMultiISA.cpp" \
  "$DIR/pcsx2/GS/GSDrawingContext.cpp" \
  "$DIR/pcsx2/GS/GSDrawingEnvironment.cpp" \
  "$DIR/pcsx2/GS/GSUtil.cpp" \
  "$DIR/pcsx2/GS/GSTables.cpp" \
  "$DIR/pcsx2/GS/GSVector.cpp" \
  "$DIR/pcsx2/GS/GSPerfMon.cpp" \
  "$DIR/tests/ctest/core/GS/GSStateTestStubs.cpp" \
  "$DIR/tests/ctest/core/GS/gs_host_unity.cpp" \
  "$BUILD_DIR/vtlbUnmappedPhy.o" \
  "$DIR/tests/ctest/core/patch_tests.cpp" \
  "$DIR/tests/ctest/core/vtlb_unmapped_phy_tests.cpp" \
  "$DIR/tests/ctest/core/GS/texture_block_index_tests.cpp" \
  "$DIR/tests/ctest/core/GS/kick_chunked_tests.cpp" \
  "$DIR/tests/ctest/core/GS/kick_strip_decide_tests.cpp" \
  "$DIR/tests/ctest/core/GS/kick_strip_walk_tests.cpp" \
  "$DIR/tests/ctest/core/GS/gif_tag_has_ad_tests.cpp" \
  "$DIR/tests/ctest/core/GS/auto_flush_arming_tests.cpp" \
  "$DIR/tests/ctest/core/GS/sw_texture_buffer_tests.cpp" \
  "$DIR/tests/ctest/core/GS/tc_fast_lookup_tests.cpp" \
  "$DIR/tests/ctest/core/GS/tc_keep_source_tests.cpp" \
  "$DIR/tests/ctest/core/GS/tc_ivm_walk_tests.cpp" \
  "$DIR/tests/ctest/core/GS/tc_block_id_tests.cpp" \
  "$DIR/tests/ctest/core/GS/gif_fused_layout_tests.cpp" \
  "$DIR/tests/ctest/core/spu2_neon_mix_tests.cpp" \
  "$DIR/tests/ctest/core/audio_stretch_worker_tests.cpp" \
  "$DIR/tests/ctest/core/mtvu_handoff_tests.cpp" \
  "$DIR/tests/ctest/core/mtvu_pending_kick_tests.cpp" \
  -framework Foundation -framework Cocoa -framework IOKit \
  -o "$BUILD_DIR/core_test"

"$BUILD_DIR/core_test" "${EXTRA_ARGS[@]}"

# 3. Build and run mtvu_thread_test (real VU_Thread + real VIF1transfer)
echo ""
echo "[3/5] Compiling and running mtvu_thread_test [$TARGET_ARCH]..."
for notify_per_transfer in 0 1; do
  for cached_read_pos in 0 1; do
    echo "Running mtvu_thread_test (MTVU_NOTIFY_PER_TRANSFER=$notify_per_transfer, MTVU_CACHED_READ_POS=$cached_read_pos)..."
    clang++ -std=c++20 $ARCH_FLAGS \
      -DMTVU_NOTIFY_PER_TRANSFER=$notify_per_transfer \
      -DMTVU_CACHED_READ_POS=$cached_read_pos \
      -include "$DIR/pcsx2/PrecompiledHeader.h" \
      -I"$DIR" \
      -I"$DIR/common" \
      -I"$DIR/pcsx2" \
      -I"$DIR/3rdparty/include" \
      -I"$DIR/3rdparty/fmt/include" \
      -I"$DIR/3rdparty/fast_float/include" \
      -I"$DIR/3rdparty/googletest/googletest/include" \
      -I"$DIR/3rdparty/googletest/googlemock/include" \
      -I"$DIR/3rdparty/googletest/googletest" \
      -I"$DIR/3rdparty/googletest/googlemock" \
      -I"$DIR/3rdparty/cpuinfo/include" \
      -I"$DIR/3rdparty/libzip/lib" \
      -I"$DIR/3rdparty/libzip/msvc" \
      -I"$DIR/3rdparty/imgui/include" \
      -I"$DIR/3rdparty/freesurround/include" \
      -I"$DIR/3rdparty/freesurround/src" \
      -I"$DIR/3rdparty/soundtouch/soundtouch" \
      "$DIR/3rdparty/googletest/googletest/src/gtest-all.cc" \
      "$DIR/3rdparty/googletest/googletest/src/gtest_main.cc" \
      "$DIR/3rdparty/fmt/src/format.cc" \
      "$DIR/3rdparty/fmt/src/os.cc" \
      "$DIR/common/Assertions.cpp" \
      "$DIR/common/Console.cpp" \
      "$DIR/common/Error.cpp" \
      "$DIR/common/FileSystem.cpp" \
      "$DIR/common/HostSys.cpp" \
      "$DIR/common/CrashHandler.cpp" \
      "$DIR/common/MemoryInterface.cpp" \
      "$DIR/common/ProgressCallback.cpp" \
      "$DIR/common/Semaphore.cpp" \
      "$DIR/common/SmallString.cpp" \
      "$DIR/common/StringUtil.cpp" \
      "$DIR/common/Timer.cpp" \
      "$DIR/common/AlignedMalloc.cpp" \
      "$DIR/common/Darwin/DarwinMisc.cpp" \
      "$DIR/common/Darwin/DarwinThreads.cpp" \
      "$DIR/pcsx2/MTVU.cpp" \
      "$DIR/pcsx2/Vif_Transfer.cpp" \
      "$DIR/tests/ctest/core/mtvu_thread_stubs.cpp" \
      "$DIR/tests/ctest/core/mtvu_thread_tests.cpp" \
      "$DIR/tests/ctest/core/mtvu_thread_flush_tests.cpp" \
      "$DIR/tests/ctest/core/mtvu_cached_read_pos_tests.cpp" \
      -framework Foundation -framework Cocoa -framework IOKit \
      -o "$BUILD_DIR/mtvu_thread_test_${notify_per_transfer}_${cached_read_pos}"

    "$BUILD_DIR/mtvu_thread_test_${notify_per_transfer}_${cached_read_pos}" "${EXTRA_ARGS[@]}"
  done
done

# 4. Build and run gs_device_draw_grouping_test (real GSDevice.cpp with GS_DRAW_GROUPING=1)
echo ""
echo "[4/5] Compiling and running gs_device_draw_grouping_test [$TARGET_ARCH]..."
clang++ -std=c++20 $ARCH_FLAGS \
  -DGS_DRAW_GROUPING=1 \
  -DGS_DEVICE_TEST_STUB_IMGUI \
  -I"$DIR" \
  -I"$DIR/common" \
  -I"$DIR/pcsx2" \
  -I"$DIR/3rdparty/include" \
  -I"$DIR/3rdparty/fmt/include" \
  -I"$DIR/3rdparty/fast_float/include" \
  -I"$DIR/3rdparty/googletest/googletest/include" \
  -I"$DIR/3rdparty/googletest/googlemock/include" \
  -I"$DIR/3rdparty/googletest/googletest" \
  -I"$DIR/3rdparty/googletest/googlemock" \
  -I"$DIR/3rdparty/cpuinfo/include" \
  -I"$DIR/3rdparty/imgui/include" \
  "$DIR/3rdparty/googletest/googletest/src/gtest-all.cc" \
  "$DIR/3rdparty/googletest/googletest/src/gtest_main.cc" \
  "$DIR/3rdparty/fmt/src/format.cc" \
  "$DIR/3rdparty/fmt/src/os.cc" \
  "$DIR/common/Assertions.cpp" \
  "$DIR/common/Console.cpp" \
  "$DIR/common/Error.cpp" \
  "$DIR/common/FileSystem.cpp" \
  "$DIR/common/HostSys.cpp" \
  "$DIR/common/CrashHandler.cpp" \
  "$DIR/common/MemoryInterface.cpp" \
  "$DIR/common/ProgressCallback.cpp" \
  "$DIR/common/Semaphore.cpp" \
  "$DIR/common/SmallString.cpp" \
  "$DIR/common/StringUtil.cpp" \
  "$DIR/common/Timer.cpp" \
  "$DIR/common/AlignedMalloc.cpp" \
  "$DIR/common/Darwin/DarwinMisc.cpp" \
  "$DIR/common/Darwin/DarwinThreads.cpp" \
  "$DIR/tests/ctest/TestStubs.cpp" \
  "$DIR/tests/ctest/core/StubHost.cpp" \
  "$DIR/pcsx2/GS/Renderers/Common/GSDevice.cpp" \
  "$DIR/pcsx2/GS/Renderers/Common/GSTexture.cpp" \
  "$DIR/pcsx2/GS/GSUtil.cpp" \
  "$DIR/pcsx2/GS/GSVector.cpp" \
  "$DIR/tests/ctest/core/GS/GSDeviceDrawGroupingStubs.cpp" \
  "$DIR/tests/ctest/core/GS/gs_device_draw_grouping_tests.cpp" \
  "$DIR/tests/ctest/core/GS/gs_device_ds_as_rt_tests.cpp" \
  -framework Foundation -framework Cocoa -framework IOKit \
  -o "$BUILD_DIR/gs_device_draw_grouping_test"

"$BUILD_DIR/gs_device_draw_grouping_test" "${EXTRA_ARGS[@]}"

# 5. Check GSDeviceOGL.cpp defines its own members for GS_DRAW_GROUPING=0 and 1.
# A frontend may replace this file, so its build cannot show a missing definition here.
echo ""
echo "[5/5] Checking that GSDeviceOGL.cpp defines its own members [$TARGET_ARCH]..."
for draw_grouping in 0 1; do
  clang++ -std=c++20 $ARCH_FLAGS -c -DGS_DRAW_GROUPING=$draw_grouping \
    -I"$DIR" \
    -I"$DIR/common" \
    -I"$DIR/pcsx2" \
    -I"$DIR/3rdparty/include" \
    -I"$DIR/3rdparty/fmt/include" \
    -I"$DIR/3rdparty/fast_float/include" \
    -I"$DIR/3rdparty/cpuinfo/include" \
    -I"$DIR/3rdparty/imgui/include" \
    -I"$DIR/3rdparty/glad/include" \
    -I"$DIR/3rdparty/simpleini/include" \
    "$DIR/pcsx2/GS/Renderers/OpenGL/GSDeviceOGL.cpp" \
    -o "$BUILD_DIR/GSDeviceOGL_${draw_grouping}.o"

  symbols="$(nm -C "$BUILD_DIR/GSDeviceOGL_${draw_grouping}.o")"
  if ! printf '%s\n' "$symbols" | grep -qF ' T GSDeviceOGL::RenderHW('; then
    echo "Error: GSDeviceOGL.cpp (GS_DRAW_GROUPING=$draw_grouping): missing expected symbol T GSDeviceOGL::RenderHW(" >&2
    exit 1
  fi

  undefined="$(printf '%s\n' "$symbols" | grep -F ' U GSDeviceOGL::' || true)"
  if [[ -n "$undefined" ]]; then
    echo "Error: GSDeviceOGL.cpp (GS_DRAW_GROUPING=$draw_grouping) declares members it does not define:" >&2
    printf '%s\n' "$undefined" >&2
    exit 1
  fi

  echo "GSDeviceOGL.cpp (GS_DRAW_GROUPING=$draw_grouping): no undefined GSDeviceOGL members"
done

echo ""
echo "=== All Unit Tests Passed for [$TARGET_ARCH]! ==="
