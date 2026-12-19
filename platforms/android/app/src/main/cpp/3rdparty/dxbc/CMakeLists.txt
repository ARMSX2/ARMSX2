# ARMSX2: the same tree as ARMSX3's 3rdparty/dxbc.
#
# DXVK's DXBC -> SPIR-V translator, as packaged by github.com/PancakeTAS/dxbc (78ab59a8), zlib
# licence (LICENSE.md). Used to turn the compute shaders in the user's own Lossless.dll into
# SPIR-V on the device: Lossless Scaling 3.3 no longer ships ready-made SPIR-V, and LSFG 4 never
# did. Nothing from Lossless Scaling is in this directory.
#
# Altered from the original (marked "ARMSX2:" in the source):
#  - the D3D11 minimum-precision operand hint is decoded instead of dropped, and the ALU results
#    of min16float instructions are decorated RelaxedPrecision, so drivers that honour mediump
#    run the shaders at the half precision they were written for;
#  - util_small_vector.h: an lzcnt call made unambiguous;
#  - armsx2/: the exception boundary the core calls through.

file(GLOB ARMSX2_DXBC_SOURCES
	"${CMAKE_CURRENT_SOURCE_DIR}/src/dxbc/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/spirv/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/util/*.cpp")

add_library(armsx2_dxbc STATIC ${ARMSX2_DXBC_SOURCES} armsx2/dxbc_translate.cpp)
set_target_properties(armsx2_dxbc PROPERTIES
	CXX_STANDARD 20
	CXX_STANDARD_REQUIRED ON
	POSITION_INDEPENDENT_CODE ON
	CXX_VISIBILITY_PRESET hidden
	VISIBILITY_INLINES_HIDDEN ON)
target_include_directories(armsx2_dxbc SYSTEM PRIVATE
	include/dxbc include/spirv include/util include/dxvk)
# Nothing public: the core includes armsx2/dxbc_translate.h by path and needs nothing else from here.
target_include_directories(armsx2_dxbc PRIVATE armsx2)
# The translator throws; the project builds with -fno-exceptions. armsx2/dxbc_translate.cpp
# catches everything, so nothing crosses into the core.
target_compile_options(armsx2_dxbc PRIVATE -fexceptions -w)
target_link_libraries(armsx2_dxbc PRIVATE vulkan-headers)
add_library(3rdparty::dxbc ALIAS armsx2_dxbc)
