include(FetchContent)

set(FETCHCONTENT_QUIET OFF)

# ---------------------------------------------------------------------------
# 1. SDL2 (shared library libSDL2.so required by SDLActivity)
# ---------------------------------------------------------------------------
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES ON CACHE BOOL "" FORCE)
set(SDL_VULKAN OFF CACHE BOOL "" FORCE)
set(SDL_HIDAPI ON CACHE BOOL "" FORCE)
set(SDL_AUDIO ON CACHE BOOL "" FORCE)
set(SDL_VIDEO ON CACHE BOOL "" FORCE)
set(SDL_RENDER ON CACHE BOOL "" FORCE)
set(SDL_JOYSTICK ON CACHE BOOL "" FORCE)
set(SDL_HAPTIC ON CACHE BOOL "" FORCE)
set(SDL_SENSOR ON CACHE BOOL "" FORCE)

FetchContent_Declare(
	sdl2
	URL https://github.com/libsdl-org/SDL/archive/refs/tags/release-2.30.11.tar.gz
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(sdl2)

set(SDL2_INCLUDE_DIRS "${sdl2_SOURCE_DIR}/include")
set(SDL2_LIBRARIES SDL2::SDL2)
set(SDL2_INCLUDE_DIR "${sdl2_SOURCE_DIR}/include" CACHE PATH "" FORCE)
set(SDL2_LIBRARY SDL2 CACHE STRING "" FORCE)
if (NOT TARGET SDL2::SDL2-static)
	add_library(SDL2::SDL2-static ALIAS SDL2)
endif()

# ---------------------------------------------------------------------------
# 2. SDL2_image (static, STB backend for PNG/JPG/BMP/TGA)
# ---------------------------------------------------------------------------
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_SAMPLES OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_BACKEND_STB ON CACHE BOOL "" FORCE)
set(SDL2IMAGE_PNG ON CACHE BOOL "" FORCE)
set(SDL2IMAGE_JPG ON CACHE BOOL "" FORCE)
set(SDL2IMAGE_BMP ON CACHE BOOL "" FORCE)
set(SDL2IMAGE_TGA ON CACHE BOOL "" FORCE)
set(SDL2IMAGE_WEBP OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_TIF OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_AVIF OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_JXL OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_LBM OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_PCX OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_PNM OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_QOI OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_SVG OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_XCF OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_XPM OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_XV OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_GIF OFF CACHE BOOL "" FORCE)
set(SDL2IMAGE_VENDORED OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
	sdl2_image
	URL https://github.com/libsdl-org/SDL_image/archive/refs/tags/release-2.8.4.tar.gz
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(sdl2_image)

set(SDL2_IMAGE_INCLUDE_DIRS "${sdl2_image_SOURCE_DIR}/include")
if (TARGET SDL2_image::SDL2_image-static)
	set(SDL2_IMAGE_LIBRARIES SDL2_image::SDL2_image-static)
else()
	set(SDL2_IMAGE_LIBRARIES SDL2_image)
endif()

# ---------------------------------------------------------------------------
# 3. FreeType (static, zlib only)
# ---------------------------------------------------------------------------
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_ZLIB OFF CACHE BOOL "" FORCE)
set(FT_ENABLE_ERROR_STRINGS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
	freetype
	URL https://github.com/freetype/freetype/archive/refs/tags/VER-2-13-3.tar.gz
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(freetype)

set(FREETYPE_INCLUDE_DIRS "${freetype_SOURCE_DIR}/include")
set(FREETYPE_LIBRARIES freetype)

# ---------------------------------------------------------------------------
# 4. libogg + libvorbis (static)
# ---------------------------------------------------------------------------
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(INSTALL_DOCS OFF CACHE BOOL "" FORCE)
set(INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(INSTALL_CMAKE_PACKAGE_MODULE OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
	ogg
	URL https://github.com/xiph/ogg/archive/refs/tags/v1.3.5.tar.gz
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(ogg)

# Help libvorbis find the FetchContent libogg without system packages
set(OGG_INCLUDE_DIR "${ogg_SOURCE_DIR}/include" CACHE PATH "" FORCE)
set(OGG_LIBRARY ogg CACHE STRING "" FORCE)
if (NOT TARGET Ogg::ogg)
	add_library(Ogg::ogg ALIAS ogg)
endif()

FetchContent_Declare(
	vorbis
	URL https://github.com/xiph/vorbis/archive/refs/tags/v1.3.7.tar.gz
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(vorbis)

set(VORBISFILE_INCLUDE_DIRS "${vorbis_SOURCE_DIR}/include" "${ogg_SOURCE_DIR}/include" "${ogg_BINARY_DIR}/include")
set(VORBISFILE_LIBRARIES vorbisfile vorbis ogg)

# ---------------------------------------------------------------------------
# 5. libsigc++-2.0 (static, lightweight direct source compilation)
# ---------------------------------------------------------------------------
FetchContent_Declare(
	sigcpp
	URL https://github.com/libsigcplusplus/libsigcplusplus/releases/download/2.12.1/libsigc++-2.12.1.tar.xz
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE
	SOURCE_SUBDIR "__no_cmake__"
)
FetchContent_MakeAvailable(sigcpp)

set(SIGCPP_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/sigcpp-include")
file(MAKE_DIRECTORY "${SIGCPP_GEN_DIR}")
configure_file(
	"${CMAKE_SOURCE_DIR}/android/thirdparty/sigc++config.h.in"
	"${SIGCPP_GEN_DIR}/sigc++config.h"
	COPYONLY
)

file(GLOB SIGCPP_SOURCES
	"${sigcpp_SOURCE_DIR}/sigc++/*.cc"
	"${sigcpp_SOURCE_DIR}/sigc++/adaptors/*.cc"
	"${sigcpp_SOURCE_DIR}/sigc++/adaptors/lambda/*.cc"
	"${sigcpp_SOURCE_DIR}/sigc++/functors/*.cc"
)

add_library(sigc-2.0 STATIC ${SIGCPP_SOURCES})
target_include_directories(sigc-2.0 PUBLIC
	"${CMAKE_SOURCE_DIR}/android/thirdparty/sigcpp-gen"
	"${SIGCPP_GEN_DIR}"
)
set_target_properties(sigc-2.0 PROPERTIES
	CXX_STANDARD 17
	CXX_STANDARD_REQUIRED ON
)

set(SIGCPP_INCLUDE_DIRS "${CMAKE_SOURCE_DIR}/android/thirdparty/sigcpp-gen" "${SIGCPP_GEN_DIR}")
set(SIGCPP_LIBRARIES sigc-2.0)
