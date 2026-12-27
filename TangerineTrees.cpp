// TangerineTrees: OpenGL terrain inspection and remaster plugin for Tribes 1.40 (AfterHope 1.41 exe).
//
// Features (v1.0.1):
//  - Hooks SimTerrain::RenderImage::render via its vtable slot (0x00667940 -> 0x00534ef0),
//    chaining cleanly with prior hooks and returning immediately to untouched stock rendering
//    whenever disabled (Mode 0).
//  - Reuses 100% of Tribes 1.40's live TerrainRenderState (*0x00753d1c) geomorphed vertices,
//    edge subdivision tree, LOD tiers, visibility haze (+0x4058), baked RGB444 lightmap
//    (TerrainBlock +0x0c), and exact terrain TMat3F transform (this +0xc4) — zero geometry change.
//  - Reads live MaterialMap (256x256 [flags, matIdx]) and TS::MaterialList (fType, elasticity,
//    friction, filename, live GFXBitmap*) directly from Tribes memory.
//  - Loads optional hi-res override PNGs from plugins\TangerineTrees\textures\<stem>.png and
//    matched normal/roughness/AO maps (<stem>_nrm.png) plus world-space micro-detail textures
//    (plugins\TangerineTrees\detail\detail_{grass,sand,path,concrete}.png) via WIC.
//  - Modes:
//      Mode 0: Stock (untouched original renderer)
//      Mode 1: Physical Material (gameplay fType: SoftEarth, Sand, PackedEarth, Concrete, etc.)
//      Mode 2: Grenade Elasticity Heatmap (live TS::Material::getElasticity)
//      Mode 3: LOD / Render Tier (Near Level 0 vs. Mid-range CPU composite vs. Far overview)
//      Mode 4: Orientation & Transition Tiles (uniform base vs. corner transitions vs. paths)
//      Mode 5: Remaster (Texture2DArray + world detail + normals/roughness/AO + stock lightmap)
//
// Console commands:
//  TangerineTrees::Enable() / Disable() / Toggle()
//  TangerineTrees::Mode(0..5) / NextMode()
//  TangerineTrees::SetAlpha(0..1)
//  TangerineTrees::SetGrid(0|1)
//  TangerineTrees::SetAniso(1..16)
//  TangerineTrees::SetDetail(0..2)
//  TangerineTrees::SetNormals(0..2)
//  TangerineTrees::SetLighting(0..2)
//  TangerineTrees::SetSunDir(x, y, z | map)
//  TangerineTrees::SetHillShadow(0..1)
//  TangerineTrees::SetSkyBlend(0..1)
//  TangerineTrees::SetSkyClamp(0|1)
//  TangerineTrees::SetAtmoFog(0..2)
//  TangerineTrees::SetOcclusion(0..2)
//  TangerineTrees::SetSkyAmbient(0..1)
//  TangerineTrees::SetWorldHaze(0|1)
//  TangerineTrees::SetMist(0|1)
//  TangerineTrees::SetFacets(0..2)
//  TangerineTrees::SetEdges(0..2)
//  TangerineTrees::SetPolyGrid(0..2)
//  TangerineTrees::SetPicmip(0..9)
//  TangerineTrees::SetSaturation(0..2)
//  TangerineTrees::SetShadowLift(0..1)
//  TangerineTrees::SetShapeLight(0|1)
//  TangerineTrees::SetShapeSkyFill(0..3)
//  TangerineTrees::SetShapeSpec(0..3)
//  TangerineTrees::SetShapeRim(0..1)
//  TangerineTrees::SetHoldParts(0|1)
//  TangerineTrees::SetSoftParticles(0..3)
//  TangerineTrees::SetSunShafts(0..1)
//  TangerineTrees::SetWeather(0..2)
//  TangerineTrees::SetBounce(0..2)
//  TangerineTrees::SetReflect(0..2)
//  TangerineTrees::Preset(nameOrIndex) / NextPreset() / ListPresets()
//  TangerineTrees::Save() / SavePrefs() / Load() / LoadPrefs() / ResetPrefs()
//  TangerineTrees::Bench([frames], [label])
//  TangerineTrees::Reload()
//  TangerineTrees::Info()
//  TangerineTrees::DumpMaterials()
//
// Preferences:
//  - Starts enabled automatically (Mode 5, preset "balanced").
//  - Auto-loads plugins\TangerineTrees.ini on startup; run TangerineTrees::Save() to save.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincodec.h>
#include <gl/GL.h>
#include <ctype.h>
#include <emmintrin.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <array>
#include <list>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "opengl32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")

static const char* VERSION = "1.0.1";

// ---------------------------------------------------------------------------------------
// Tribes 1.40 addresses (AfterHope 1.41 exe, image base 0x400000).

static void** const CONSOLE = (void**)0x006e284c;
static void** const ENDFRAME_SLOT = (void**)0x00660c64;           // SimGame::endFrame vtable slot
static void** const TERRAIN_RENDER_SLOT = (void**)0x00667940;     // SimTerrain::RenderImage::render vtable slot
static void* const TERRAIN_RENDER_ORIG = (void*)0x00534ef0;       // SimTerrain::RenderImage::render
static void* const SET_DEPTH_MODE = (void*)0x00423390;            // OpenGL GFXSurface vtable +0x144
static void** const INTERIOR_RENDER_SLOT = (void**)0x0065aa34;    // InteriorShape::RenderImage::render vtable slot
#ifndef TANGERINE_TEST
static void* const INTERIOR_RENDER_ORIG = (void*)0x0049d610;      // InteriorShape::RenderImage::render
static const char* const GFX_HAS_VERTEX_ARRAYS = (const char*)0x00701318; // engine detected GL >= 1.1
static const char* const GFX_USE_VERTEX_ARRAYS = (const char*)0x006c712c; // engine vertex-array switch
static const int* const GFX_MIN_ARRAY_INDICES = (const int*)0x006c7130; // smaller batches use one blended glBegin pass per layer
// Moveables (elevators) are DTS shapes: ShapeBase draws its main image (ShapeBase+0x2ac) through this slot, and every
// shape batch reaches the engine's draw flush, OpenGL::Surface::drawSurfaceToBitmap, through the Surface vtable.
static void** const SHAPE_RENDER_SLOT = (void**)0x00649ae0;       // ShapeBase::RenderImage::render vtable slot
static void* const SHAPE_RENDER_ORIG = (void*)0x004d4a20;         // ShapeBase::RenderImage::render
static void** const SURFACE_FLUSH_SLOT = (void**)0x006477a8;      // OpenGL::Surface vtable +0x34
static void* const SURFACE_FLUSH_ORIG = (void*)0x00424790;        // OpenGL::Surface::drawSurfaceToBitmap
static const void* const MOVEABLE_VTABLE = (const void*)0x0065c5bc;
#else
static const char kTestArrays = 1;
static const int kTestMinArray = 0;
static const char* const GFX_HAS_VERTEX_ARRAYS = &kTestArrays;
static const char* const GFX_USE_VERTEX_ARRAYS = &kTestArrays;
static const int* const GFX_MIN_ARRAY_INDICES = &kTestMinArray;
#endif
static void* const SET_HAZE_COLOR = (void*)0x004207c0;            // GFXSurface::setHazeColor(const float rgb[3])
static void** TERRAIN_RENDER_STATE_PTR = (void**)0x00753d1c;       // TerrainRenderState*; not const for the tests
static const float* const TERRAIN_LIGHTS = (const float*)0x00753d60; // the terrain render's point lights, 9 floats each
static const float* const DEFAULT_MAT_PROPS = (const float*)0x00756b08; // [fType*2]=friction, [fType*2+1]=elasticity

typedef void(__cdecl* PrintFn)(void* console, int level, const char* format, ...);
typedef void(__stdcall* SetVariableFn)(const char* name, const char* value);
typedef const char*(__stdcall* GetVariableFn)(const char* name);
typedef const char*(__cdecl* CommandFn)(void* console, int id, int argc, const char** argv);
typedef void(__thiscall* AddCommandFn)(void* console, int id, const char* name, CommandFn fn, int priv);
typedef void(__thiscall* TerrainRenderFn)(void* self, void* rc);
typedef void(__thiscall* SetHazeColorFn)(void* surface, const float* rgb);

static const PrintFn consolePrintf = (PrintFn)0x00403a10;
static const SetVariableFn setVariable = (SetVariableFn)0x00403310;
static const GetVariableFn getVariable = (GetVariableFn)0x00403400;
static const AddCommandFn addCommand = (AddCommandFn)0x00403600;
static const SetHazeColorFn setSurfaceHazeColor = (SetHazeColorFn)SET_HAZE_COLOR;

static HMODULE gDllModule = NULL;

static bool isReadableMemoryRange(const void* addr, size_t len) {
	if (!addr || len == 0) return false;
	const uintptr_t start = (uintptr_t)addr;
	if (start + len < start) return false;
	uintptr_t cur = start;
	const uintptr_t end = start + len;
	while (cur < end) {
		MEMORY_BASIC_INFORMATION mbi;
		if (VirtualQuery((LPCVOID)cur, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
		if (mbi.State != MEM_COMMIT) return false;
		const DWORD prot = mbi.Protect & 0xFFu;
		if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
		const bool readable = (prot == PAGE_READONLY || prot == PAGE_READWRITE ||
			prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READ ||
			prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
		if (!readable) return false;
		const uintptr_t regEnd = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
		if (regEnd <= cur) return false;
		cur = regEnd;
	}
	return true;
}

static bool isAddressInImage(const BYTE* base, DWORD imageSize, const void* addr, size_t len) {
	const uintptr_t b = (uintptr_t)base;
	const uintptr_t a = (uintptr_t)addr;
	if (a < b || a + len < a) return false;
	return (a - b) + len <= (uintptr_t)imageSize;
}

static bool isSupportedTribesExe() {
	static const BYTE expectedTerrain[12] = {
		0x81, 0xec, 0x84, 0x00, 0x00, 0x00, 0x55, 0x8b, 0xe9, 0x8b, 0x85, 0xc0
	};
	static const BYTE expectedDepth[4] = { 0x8b, 0x44, 0x24, 0x04 };
	HMODULE exeMod = GetModuleHandleA(NULL);
	if ((DWORD)(uintptr_t)exeMod != 0x400000u) return false;

	// Validate PE image bounds and committed readability before inspecting fixed addresses (M02).
	const BYTE* base = (const BYTE*)exeMod;
	if (!isReadableMemoryRange(base, sizeof(IMAGE_DOS_HEADER))) return false;
	const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)base;
	if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0x1000) return false;
	if (!isReadableMemoryRange(base + dos->e_lfanew, sizeof(IMAGE_NT_HEADERS))) return false;
	const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
	if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
	const DWORD imgSize = nt->OptionalHeader.SizeOfImage;

	if (!isAddressInImage(base, imgSize, TERRAIN_RENDER_ORIG, sizeof(expectedTerrain))) return false;
	if (!isAddressInImage(base, imgSize, SET_DEPTH_MODE, sizeof(expectedDepth))) return false;
	if (!isAddressInImage(base, imgSize, ENDFRAME_SLOT, sizeof(void*))) return false;
	if (!isAddressInImage(base, imgSize, TERRAIN_RENDER_SLOT, sizeof(void*))) return false;
	if (!isReadableMemoryRange(TERRAIN_RENDER_ORIG, sizeof(expectedTerrain))) return false;
	if (!isReadableMemoryRange(SET_DEPTH_MODE, sizeof(expectedDepth))) return false;
	if (!isReadableMemoryRange(ENDFRAME_SLOT, sizeof(void*))) return false;
	if (!isReadableMemoryRange(TERRAIN_RENDER_SLOT, sizeof(void*))) return false;

	if (memcmp(TERRAIN_RENDER_ORIG, expectedTerrain, sizeof(expectedTerrain)) != 0) return false;
	if (memcmp(SET_DEPTH_MODE, expectedDepth, sizeof(expectedDepth)) != 0) return false;
	return true;
}

#ifndef TANGERINE_TEST
// Structure-fog hook targets, checked separately so a mismatch disables only this feature, not the plugin.
// The slot's current value is deliberately not compared: another plugin may already be chained there.
static bool isInteriorHookSupported() {
	static const BYTE expected[12] = {
		0x81, 0xec, 0x90, 0x00, 0x00, 0x00, 0x53, 0x55, 0x56, 0x8b, 0xe9, 0x57
	};
	return isReadableMemoryRange(INTERIOR_RENDER_ORIG, sizeof(expected)) &&
		isReadableMemoryRange(INTERIOR_RENDER_SLOT, sizeof(void*)) &&
		isReadableMemoryRange(GFX_HAS_VERTEX_ARRAYS, 1) &&
		isReadableMemoryRange(GFX_USE_VERTEX_ARRAYS, 1) &&
		isReadableMemoryRange(GFX_MIN_ARRAY_INDICES, sizeof(int)) &&
		memcmp(INTERIOR_RENDER_ORIG, expected, sizeof(expected)) == 0;
}
#endif

// Console line type: 0 is the engine's normal text (CMDConsole::printf, echo), 1 the colour it uses for
// "Unknown command" and script errors. Keep 1 for real problems so they stand out.
static void printType(int type, const char* fmt, const char* a, const char* b) {
#ifdef TANGERINE_TEST
	(void)type;
	fprintf(stderr, fmt, a, b);
	fputc('\n', stderr);
#else
	if (*CONSOLE)
		consolePrintf(*CONSOLE, type, fmt, a, b);
#endif
}
static void print(const char* fmt, const char* a = "", const char* b = "") { printType(0, fmt, a, b); }
static void warn(const char* fmt, const char* a = "", const char* b = "") { printType(1, fmt, a, b); }

// ---------------------------------------------------------------------------------------
// Minimal OpenGL 3.3 compatibility + Texture2DArray + Anisotropy extension loader.

#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER                  0x8B30
#define GL_VERTEX_SHADER                    0x8B31
#define GL_COMPILE_STATUS                   0x8B81
#define GL_LINK_STATUS                      0x8B82
#define GL_INFO_LOG_LENGTH                  0x8B84
#define GL_CURRENT_PROGRAM                  0x8B8D
#define GL_TEXTURE0                         0x84C0
#define GL_TEXTURE1                         0x84C1
#define GL_TEXTURE2                         0x84C2
#define GL_TEXTURE3                         0x84C3
#define GL_TEXTURE4                         0x84C4
#define GL_TEXTURE5                         0x84C5
#define GL_TEXTURE6                         0x84C6
#define GL_TEXTURE7                         0x84C7
#define GL_TEXTURE8                         0x84C8
#define GL_TEXTURE9                         0x84C9
#define GL_R8                               0x8229
#define GL_RED                              0x1903
#define GL_RGBA32F                          0x8814
#define GL_ACTIVE_TEXTURE                   0x84E0
#define GL_CLAMP_TO_EDGE                    0x812F
#define GL_ARRAY_BUFFER                     0x8892
#define GL_ELEMENT_ARRAY_BUFFER             0x8893
#define GL_ARRAY_BUFFER_BINDING             0x8894
#define GL_ELEMENT_ARRAY_BUFFER_BINDING     0x8895
#define GL_PIXEL_PACK_BUFFER                0x88EB
#define GL_PIXEL_UNPACK_BUFFER              0x88EC
#define GL_PIXEL_PACK_BUFFER_BINDING        0x88ED
#define GL_PIXEL_UNPACK_BUFFER_BINDING      0x88EF
#define GL_STREAM_DRAW                      0x88E0
#define GL_STATIC_DRAW                      0x88E4
#define GL_DEPTH_COMPONENT16                0x81A5
#define GL_DEPTH_CLAMP                      0x864F
#define GL_STREAM_READ                      0x88E1
#define GL_READ_ONLY                        0x88B8
#define GL_SYNC_GPU_COMMANDS_COMPLETE       0x9117
#define GL_TIMEOUT_EXPIRED                  0x911B
#define GL_TEXTURE_BASE_LEVEL               0x813C
#define GL_TEXTURE_MAX_LEVEL                0x813D
#define GL_DEPTH_COMPONENT24                0x81A6
#define GL_TEXTURE_COMPARE_MODE             0x884C
#define GL_VERTEX_ARRAY_BINDING             0x85B5
#define GL_SAMPLER_BINDING                  0x8919
#define GL_DEPTH_STENCIL                    0x84F9
#define GL_UNSIGNED_INT_24_8                0x84FA
#define GL_DEPTH24_STENCIL8                 0x88F0
#define GL_DEPTH_STENCIL_TEXTURE_MODE       0x90EA
#define GL_BLEND_DST_RGB                    0x80C8
#define GL_BLEND_SRC_RGB                    0x80C9
#define GL_BLEND_DST_ALPHA                  0x80CA
#define GL_BLEND_SRC_ALPHA                  0x80CB
#define GL_CONSTANT_ALPHA                   0x8003
#define GL_BLEND_COLOR                      0x8005
#define GL_FUNC_ADD                         0x8006
#define GL_BLEND_EQUATION_RGB               0x8009
#define GL_BLEND_EQUATION_ALPHA             0x883D
#define GL_RG                               0x8227
#define GL_RG8                              0x822B
#define GL_TEXTURE_SWIZZLE_A                0x8E45
#define GL_TEXTURE_2D_ARRAY                 0x8C1A
#define GL_TEXTURE_BINDING_2D_ARRAY         0x8C1D
#define GL_COMPRESSED_RGBA_BPTC_UNORM       0x8E8C
#define GL_TEXTURE_MAX_ANISOTROPY_EXT       0x84FE
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT   0x84FF
#define GL_FRAMEBUFFER                      0x8D40
#define GL_READ_FRAMEBUFFER                 0x8CA8
#define GL_DRAW_FRAMEBUFFER                 0x8CA9
#define GL_DRAW_FRAMEBUFFER_BINDING         0x8CA6
#define GL_READ_FRAMEBUFFER_BINDING         0x8CAA
#define GL_COLOR_ATTACHMENT0                0x8CE0
#define GL_FRAMEBUFFER_COMPLETE             0x8CD5
#endif

typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;
typedef ptrdiff_t GLintptr;

typedef GLuint(APIENTRY* PFNGLCREATESHADERPROC)(GLenum);
typedef void(APIENTRY* PFNGLSHADERSOURCEPROC)(GLuint, GLsizei, const GLchar**, const GLint*);
typedef void(APIENTRY* PFNGLCOMPILESHADERPROC)(GLuint);
typedef void(APIENTRY* PFNGLGETSHADERIVPROC)(GLuint, GLenum, GLint*);
typedef void(APIENTRY* PFNGLGETSHADERINFOLOGPROC)(GLuint, GLsizei, GLsizei*, GLchar*);
typedef void(APIENTRY* PFNGLDELETESHADERPROC)(GLuint);
typedef GLuint(APIENTRY* PFNGLCREATEPROGRAMPROC)(void);
typedef void(APIENTRY* PFNGLATTACHSHADERPROC)(GLuint, GLuint);
typedef void(APIENTRY* PFNGLLINKPROGRAMPROC)(GLuint);
typedef void(APIENTRY* PFNGLGETPROGRAMIVPROC)(GLuint, GLenum, GLint*);
typedef void(APIENTRY* PFNGLGETPROGRAMINFOLOGPROC)(GLuint, GLsizei, GLsizei*, GLchar*);
typedef void(APIENTRY* PFNGLUSEPROGRAMPROC)(GLuint);
typedef void(APIENTRY* PFNGLDELETEPROGRAMPROC)(GLuint);
typedef GLboolean(APIENTRY* PFNGLISPROGRAMPROC)(GLuint);
typedef GLint(APIENTRY* PFNGLGETUNIFORMLOCATIONPROC)(GLuint, const GLchar*);
typedef void(APIENTRY* PFNGLUNIFORM1FPROC)(GLint, GLfloat);
typedef void(APIENTRY* PFNGLUNIFORM1IPROC)(GLint, GLint);
typedef void(APIENTRY* PFNGLUNIFORM2FPROC)(GLint, GLfloat, GLfloat);
typedef void(APIENTRY* PFNGLUNIFORM3FPROC)(GLint, GLfloat, GLfloat, GLfloat);
typedef void(APIENTRY* PFNGLUNIFORM4FVPROC)(GLint, GLsizei, const GLfloat*);
typedef void(APIENTRY* PFNGLACTIVETEXTUREPROC)(GLenum);
typedef void(APIENTRY* PFNGLBINDSAMPLERPROC)(GLuint, GLuint);
typedef void(APIENTRY* PFNGLBLENDFUNCSEPARATEPROC)(GLenum, GLenum, GLenum, GLenum);
typedef void(APIENTRY* PFNGLBLENDEQUATIONSEPARATEPROC)(GLenum, GLenum);
typedef void(APIENTRY* PFNGLBLENDCOLORPROC)(GLfloat, GLfloat, GLfloat, GLfloat);
typedef void(APIENTRY* PFNGLGENBUFFERSPROC)(GLsizei, GLuint*);
typedef void(APIENTRY* PFNGLBINDBUFFERPROC)(GLenum, GLuint);
typedef void(APIENTRY* PFNGLBUFFERDATAPROC)(GLenum, GLsizeiptr, const void*, GLenum);
typedef void(APIENTRY* PFNGLBUFFERSUBDATAPROC)(GLenum, GLintptr, GLsizeiptr, const void*);
typedef GLboolean(APIENTRY* PFNGLISBUFFERPROC)(GLuint);
typedef void*(APIENTRY* PFNGLMAPBUFFERPROC)(GLenum, GLenum);
typedef GLboolean(APIENTRY* PFNGLUNMAPBUFFERPROC)(GLenum);
typedef struct __GLsync* GLsync;
typedef GLsync(APIENTRY* PFNGLFENCESYNCPROC)(GLenum, GLbitfield);
typedef GLenum(APIENTRY* PFNGLCLIENTWAITSYNCPROC)(GLsync, GLbitfield, unsigned __int64);
typedef void(APIENTRY* PFNGLDELETESYNCPROC)(GLsync);
typedef void(APIENTRY* PFNGLDELETEBUFFERSPROC)(GLsizei, const GLuint*);
typedef void(APIENTRY* PFNGLGENVERTEXARRAYSPROC)(GLsizei, GLuint*);
typedef void(APIENTRY* PFNGLBINDVERTEXARRAYPROC)(GLuint);
typedef void(APIENTRY* PFNGLDELETEVERTEXARRAYSPROC)(GLsizei, const GLuint*);
typedef GLboolean(APIENTRY* PFNGLISVERTEXARRAYPROC)(GLuint);
typedef void(APIENTRY* PFNGLENABLEVERTEXATTRIBARRAYPROC)(GLuint);
typedef void(APIENTRY* PFNGLVERTEXATTRIBPOINTERPROC)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
typedef void(APIENTRY* PFNGLVERTEXATTRIB4FPROC)(GLuint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void(APIENTRY* PFNGLTEXIMAGE3DPROC)(GLenum, GLint, GLint, GLsizei, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*);
typedef void(APIENTRY* PFNGLTEXSUBIMAGE3DPROC)(GLenum, GLint, GLint, GLint, GLint, GLsizei, GLsizei, GLsizei, GLenum, GLenum, const void*);
typedef void(APIENTRY* PFNGLCOMPRESSEDTEXIMAGE2DPROC)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void*);
typedef void(APIENTRY* PFNGLGENERATEMIPMAPPROC)(GLenum);
typedef void(APIENTRY* PFNGLGENFRAMEBUFFERSPROC)(GLsizei, GLuint*);
typedef void(APIENTRY* PFNGLBINDFRAMEBUFFERPROC)(GLenum, GLuint);
typedef void(APIENTRY* PFNGLDELETEFRAMEBUFFERSPROC)(GLsizei, const GLuint*);
typedef void(APIENTRY* PFNGLFRAMEBUFFERTEXTURE2DPROC)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum(APIENTRY* PFNGLCHECKFRAMEBUFFERSTATUSPROC)(GLenum);
typedef void(APIENTRY* PFNGLBLITFRAMEBUFFERPROC)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);

struct GLFuncs {
	PFNGLCREATESHADERPROC glCreateShader;
	PFNGLSHADERSOURCEPROC glShaderSource;
	PFNGLCOMPILESHADERPROC glCompileShader;
	PFNGLGETSHADERIVPROC glGetShaderiv;
	PFNGLGETSHADERINFOLOGPROC glGetShaderInfoLog;
	PFNGLDELETESHADERPROC glDeleteShader;
	PFNGLCREATEPROGRAMPROC glCreateProgram;
	PFNGLATTACHSHADERPROC glAttachShader;
	PFNGLLINKPROGRAMPROC glLinkProgram;
	PFNGLGETPROGRAMIVPROC glGetProgramiv;
	PFNGLGETPROGRAMINFOLOGPROC glGetProgramInfoLog;
	PFNGLUSEPROGRAMPROC glUseProgram;
	PFNGLDELETEPROGRAMPROC glDeleteProgram;
	PFNGLISPROGRAMPROC glIsProgram;
	PFNGLGETUNIFORMLOCATIONPROC glGetUniformLocation;
	PFNGLUNIFORM1FPROC glUniform1f;
	PFNGLUNIFORM1IPROC glUniform1i;
	PFNGLUNIFORM2FPROC glUniform2f;
	PFNGLUNIFORM3FPROC glUniform3f;
	PFNGLUNIFORM4FVPROC glUniform4fv; // optional: building anti-tiling
	PFNGLACTIVETEXTUREPROC glActiveTexture;
	PFNGLBINDSAMPLERPROC glBindSampler;
	PFNGLBLENDFUNCSEPARATEPROC glBlendFuncSeparate;
	PFNGLBLENDEQUATIONSEPARATEPROC glBlendEquationSeparate;
	PFNGLBLENDCOLORPROC glBlendColor; // optional: bloom on model screens
	PFNGLGENBUFFERSPROC glGenBuffers;
	PFNGLBINDBUFFERPROC glBindBuffer;
	PFNGLBUFFERDATAPROC glBufferData;
	PFNGLBUFFERSUBDATAPROC glBufferSubData;
	PFNGLISBUFFERPROC glIsBuffer;
	PFNGLMAPBUFFERPROC glMapBuffer;
	PFNGLUNMAPBUFFERPROC glUnmapBuffer;
	PFNGLFENCESYNCPROC glFenceSync;
	PFNGLCLIENTWAITSYNCPROC glClientWaitSync;
	PFNGLDELETESYNCPROC glDeleteSync;
	PFNGLDELETEBUFFERSPROC glDeleteBuffers;
	PFNGLGENVERTEXARRAYSPROC glGenVertexArrays;
	PFNGLBINDVERTEXARRAYPROC glBindVertexArray;
	PFNGLDELETEVERTEXARRAYSPROC glDeleteVertexArrays;
	PFNGLISVERTEXARRAYPROC glIsVertexArray;
	PFNGLENABLEVERTEXATTRIBARRAYPROC glEnableVertexAttribArray;
	PFNGLVERTEXATTRIBPOINTERPROC glVertexAttribPointer;
	PFNGLENABLEVERTEXATTRIBARRAYPROC glDisableVertexAttribArray; // optional, with the next: walls' own lightmap edges
	PFNGLVERTEXATTRIB4FPROC glVertexAttrib4f;
	PFNGLTEXIMAGE3DPROC glTexImage3D;
	PFNGLTEXSUBIMAGE3DPROC glTexSubImage3D;
	PFNGLCOMPRESSEDTEXIMAGE2DPROC glCompressedTexImage2D; // optional, NULL without BC7: packed textures
	PFNGLGENERATEMIPMAPPROC glGenerateMipmap;
	PFNGLGENFRAMEBUFFERSPROC glGenFramebuffers;
	PFNGLBINDFRAMEBUFFERPROC glBindFramebuffer;
	PFNGLDELETEFRAMEBUFFERSPROC glDeleteFramebuffers;
	PFNGLFRAMEBUFFERTEXTURE2DPROC glFramebufferTexture2D;
	PFNGLCHECKFRAMEBUFFERSTATUSPROC glCheckFramebufferStatus;
	PFNGLBLITFRAMEBUFFERPROC glBlitFramebuffer;
	float maxAniso;
	bool hasFboBlit;
	bool hasPbo;
	bool hasSync;
	bool hasSamplers;
	bool hasSeparateBlend;
	bool hasSeparateBlendEq;
	bool ready;
};

static GLFuncs glfn;

static PROC validGLProc(PROC proc) {
	const ULONG_PTR v = (ULONG_PTR)proc;
	return (v <= 3 || v == (ULONG_PTR)-1) ? NULL : proc;
}

static bool hasGlExtension(const char* exts, const char* target) {
	if (!exts || !target || !target[0]) return false;
	const size_t tlen = strlen(target);
	const char* p = exts;
	while (*p) {
		while (*p == ' ') ++p;
		const char* start = p;
		while (*p && *p != ' ') ++p;
		if ((size_t)(p - start) == tlen && memcmp(start, target, tlen) == 0) return true;
	}
	return false;
}

static bool loadGLFuncs() {
	memset(&glfn, 0, sizeof(glfn));
#define LOAD_GL(name, type) glfn.name = (type)validGLProc(wglGetProcAddress(#name))
	LOAD_GL(glCreateShader, PFNGLCREATESHADERPROC);
	LOAD_GL(glShaderSource, PFNGLSHADERSOURCEPROC);
	LOAD_GL(glCompileShader, PFNGLCOMPILESHADERPROC);
	LOAD_GL(glGetShaderiv, PFNGLGETSHADERIVPROC);
	LOAD_GL(glGetShaderInfoLog, PFNGLGETSHADERINFOLOGPROC);
	LOAD_GL(glDeleteShader, PFNGLDELETESHADERPROC);
	LOAD_GL(glCreateProgram, PFNGLCREATEPROGRAMPROC);
	LOAD_GL(glAttachShader, PFNGLATTACHSHADERPROC);
	LOAD_GL(glLinkProgram, PFNGLLINKPROGRAMPROC);
	LOAD_GL(glGetProgramiv, PFNGLGETPROGRAMIVPROC);
	LOAD_GL(glGetProgramInfoLog, PFNGLGETPROGRAMINFOLOGPROC);
	LOAD_GL(glUseProgram, PFNGLUSEPROGRAMPROC);
	LOAD_GL(glDeleteProgram, PFNGLDELETEPROGRAMPROC);
	LOAD_GL(glIsProgram, PFNGLISPROGRAMPROC);
	LOAD_GL(glGetUniformLocation, PFNGLGETUNIFORMLOCATIONPROC);
	LOAD_GL(glUniform1f, PFNGLUNIFORM1FPROC);
	LOAD_GL(glUniform1i, PFNGLUNIFORM1IPROC);
	LOAD_GL(glUniform2f, PFNGLUNIFORM2FPROC);
	LOAD_GL(glUniform3f, PFNGLUNIFORM3FPROC);
	LOAD_GL(glUniform4fv, PFNGLUNIFORM4FVPROC);
	LOAD_GL(glActiveTexture, PFNGLACTIVETEXTUREPROC);
	LOAD_GL(glBindSampler, PFNGLBINDSAMPLERPROC);
	LOAD_GL(glBlendFuncSeparate, PFNGLBLENDFUNCSEPARATEPROC);
	LOAD_GL(glBlendEquationSeparate, PFNGLBLENDEQUATIONSEPARATEPROC);
	LOAD_GL(glBlendColor, PFNGLBLENDCOLORPROC);
	LOAD_GL(glGenBuffers, PFNGLGENBUFFERSPROC);
	LOAD_GL(glBindBuffer, PFNGLBINDBUFFERPROC);
	LOAD_GL(glBufferData, PFNGLBUFFERDATAPROC);
	LOAD_GL(glBufferSubData, PFNGLBUFFERSUBDATAPROC);
	LOAD_GL(glIsBuffer, PFNGLISBUFFERPROC);
	LOAD_GL(glMapBuffer, PFNGLMAPBUFFERPROC);
	LOAD_GL(glUnmapBuffer, PFNGLUNMAPBUFFERPROC);
	LOAD_GL(glFenceSync, PFNGLFENCESYNCPROC);
	LOAD_GL(glClientWaitSync, PFNGLCLIENTWAITSYNCPROC);
	LOAD_GL(glDeleteSync, PFNGLDELETESYNCPROC);
	LOAD_GL(glDeleteBuffers, PFNGLDELETEBUFFERSPROC);
	LOAD_GL(glGenVertexArrays, PFNGLGENVERTEXARRAYSPROC);
	LOAD_GL(glBindVertexArray, PFNGLBINDVERTEXARRAYPROC);
	LOAD_GL(glDeleteVertexArrays, PFNGLDELETEVERTEXARRAYSPROC);
	LOAD_GL(glIsVertexArray, PFNGLISVERTEXARRAYPROC);
	LOAD_GL(glEnableVertexAttribArray, PFNGLENABLEVERTEXATTRIBARRAYPROC);
	LOAD_GL(glVertexAttribPointer, PFNGLVERTEXATTRIBPOINTERPROC);
	LOAD_GL(glDisableVertexAttribArray, PFNGLENABLEVERTEXATTRIBARRAYPROC);
	LOAD_GL(glVertexAttrib4f, PFNGLVERTEXATTRIB4FPROC);
	LOAD_GL(glTexImage3D, PFNGLTEXIMAGE3DPROC);
	LOAD_GL(glTexSubImage3D, PFNGLTEXSUBIMAGE3DPROC);
	LOAD_GL(glCompressedTexImage2D, PFNGLCOMPRESSEDTEXIMAGE2DPROC);
	LOAD_GL(glGenerateMipmap, PFNGLGENERATEMIPMAPPROC);
	LOAD_GL(glGenFramebuffers, PFNGLGENFRAMEBUFFERSPROC);
	LOAD_GL(glBindFramebuffer, PFNGLBINDFRAMEBUFFERPROC);
	LOAD_GL(glDeleteFramebuffers, PFNGLDELETEFRAMEBUFFERSPROC);
	LOAD_GL(glFramebufferTexture2D, PFNGLFRAMEBUFFERTEXTURE2DPROC);
	LOAD_GL(glCheckFramebufferStatus, PFNGLCHECKFRAMEBUFFERSTATUSPROC);
	LOAD_GL(glBlitFramebuffer, PFNGLBLITFRAMEBUFFERPROC);
#undef LOAD_GL

	glfn.maxAniso = 1.0f;
	const char* exts = (const char*)glGetString(GL_EXTENSIONS);
	if (hasGlExtension(exts, "GL_EXT_texture_filter_anisotropic")) {
		GLfloat ma = 1.0f;
		glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &ma);
		if (ma >= 1.0f && ma <= 64.0f) glfn.maxAniso = ma;
	}
	if (!hasGlExtension(exts, "GL_ARB_texture_compression_bptc")) glfn.glCompressedTexImage2D = NULL;

	glfn.hasFboBlit = glfn.glGenFramebuffers && glfn.glBindFramebuffer &&
		glfn.glDeleteFramebuffers && glfn.glFramebufferTexture2D &&
		glfn.glCheckFramebufferStatus && glfn.glBlitFramebuffer;
	glfn.hasPbo = glfn.glGenBuffers && glfn.glBindBuffer && glfn.glBufferData &&
		glfn.glMapBuffer && glfn.glUnmapBuffer && glfn.glDeleteBuffers;
	glfn.hasSync = glfn.glFenceSync && glfn.glClientWaitSync && glfn.glDeleteSync;
	glfn.hasSamplers = glfn.glBindSampler != NULL;
	glfn.hasSeparateBlend = glfn.glBlendFuncSeparate != NULL;
	glfn.hasSeparateBlendEq = glfn.glBlendEquationSeparate != NULL;

	glfn.ready = glfn.glCreateShader && glfn.glShaderSource && glfn.glCompileShader &&
		glfn.glGetShaderiv && glfn.glGetShaderInfoLog && glfn.glDeleteShader &&
		glfn.glCreateProgram && glfn.glAttachShader && glfn.glLinkProgram &&
		glfn.glGetProgramiv && glfn.glGetProgramInfoLog && glfn.glUseProgram &&
		glfn.glDeleteProgram && glfn.glGetUniformLocation && glfn.glUniform1f &&
		glfn.glUniform1i && glfn.glUniform2f && glfn.glUniform3f && glfn.glActiveTexture &&
		glfn.glGenBuffers && glfn.glBindBuffer && glfn.glBufferData &&
		glfn.glBufferSubData && glfn.glDeleteBuffers &&
		glfn.glGenVertexArrays && glfn.glBindVertexArray && glfn.glDeleteVertexArrays &&
		glfn.glEnableVertexAttribArray && glfn.glVertexAttribPointer &&
		glfn.glTexImage3D && glfn.glTexSubImage3D && glfn.glGenerateMipmap;
	return glfn.ready;
}

// ---------------------------------------------------------------------------------------
// Test builds only (build.cmd gputime): where a frame's time goes. GPU_MARK gives the graphics card's time since the
// mark before to a name (NULL: only a start), read eight frames late so that nothing waits; CPU_MARK gives a name the
// processor's time until its scope ends. Bench prints both a frame.
#ifdef TT_GPU_TIME
static std::map<std::string, double> gGpuMs, gCpuMs; // sums since Bench started
static std::vector<std::pair<const char*, GLuint>> gGpuMarks[8];
static unsigned gGpuFrame = 0;
static void gpuMark(const char* name) {
	typedef void(APIENTRY* GenFn)(GLsizei, GLuint*);
	typedef void(APIENTRY* StampFn)(GLuint, GLenum);
	static const GenFn gen = (GenFn)wglGetProcAddress("glGenQueries");
	static const StampFn stamp = (StampFn)wglGetProcAddress("glQueryCounter");
	GLuint id = 0;
	gen(1, &id);
	stamp(id, 0x8E28 /* GL_TIMESTAMP */);
	gGpuMarks[gGpuFrame % 8].push_back({ name, id });
}
static void gpuFrame() {
	if (!wglGetCurrentContext()) return;
	typedef void(APIENTRY* ResultFn)(GLuint, GLenum, unsigned __int64*);
	typedef void(APIENTRY* DeleteFn)(GLsizei, const GLuint*);
	static const ResultFn result = (ResultFn)wglGetProcAddress("glGetQueryObjectui64v");
	static const DeleteFn del = (DeleteFn)wglGetProcAddress("glDeleteQueries");
	if (!result || !del) return;
	unsigned __int64 before = 0, now = 0;
	for (const auto& mark : gGpuMarks[++gGpuFrame % 8]) {
		result(mark.second, 0x8866 /* GL_QUERY_RESULT */, &now);
		if (mark.first) gGpuMs[mark.first] += (double)(now - before) / 1e6;
		before = now;
		del(1, &mark.second);
	}
	gGpuMarks[gGpuFrame % 8].clear();
}
struct CpuMark {
	double& sum;
	LARGE_INTEGER start;
	explicit CpuMark(double& s) : sum(s) { QueryPerformanceCounter(&start); }
	~CpuMark() {
		LARGE_INTEGER end, perSecond;
		QueryPerformanceCounter(&end);
		QueryPerformanceFrequency(&perSecond);
		sum += 1000.0 * (double)(end.QuadPart - start.QuadPart) / (double)perSecond.QuadPart;
	}
};
#define GPU_MARK(name) gpuMark(name)
#define GPU_FRAME() gpuFrame()
#define CPU_JOIN2(a, b) a##b
#define CPU_JOIN(a, b) CPU_JOIN2(a, b) // a name of its own for each mark in a function
#define CPU_MARK(name) static double& CPU_JOIN(cpuSum, __LINE__) = gCpuMs[name]; \
	const CpuMark CPU_JOIN(cpuMark, __LINE__)(CPU_JOIN(cpuSum, __LINE__))
#else
#define GPU_MARK(name) ((void)0)
#define GPU_FRAME() ((void)0)
#define CPU_MARK(name) ((void)0)
#endif

// ---------------------------------------------------------------------------------------
// Shared terrain data helpers & image utilities.

struct TerrainEdge {
	uint16_t v0;
	uint16_t v1;
	uint16_t midV;
	uint16_t childEdge;
};

struct DiagVert {
	float x, y, z;
	float haze;
	float tier;    // 0 = Level 0, 1 = Mid-range composite, 2 = Far overview
	float sqLevel; // 0..8
	float nx, ny, nz; // Smooth classic terrain-local vertex normal (unit, nz > 0)
	float occ;        // Macro terrain concavity/ridge occlusion (~0.78..1.08)
};

struct MaterialRecord {
	uint8_t index;
	uint8_t fType;
	float elasticity;
	float friction;
	uint8_t tileClass; // 0 = uniform base, 1 = corner transition, 2 = path/special
	uint8_t hasOverride;
	uint32_t squareCount;
	char mapFile[33];
};

static const char* materialTypeName(int fType) {
	switch (fType) {
	case 0:  return "Default";
	case 1:  return "Concrete";
	case 2:  return "Carpet";
	case 3:  return "Metal";
	case 4:  return "Glass";
	case 5:  return "Plastic";
	case 6:  return "Wood";
	case 7:  return "Marble";
	case 8:  return "Snow";
	case 9:  return "Ice";
	case 10: return "Sand";
	case 11: return "Mud";
	case 12: return "Stone";
	case 13: return "SoftEarth";
	case 14: return "PackedEarth";
	default: return "Unknown";
	}
}

static void fallbackDefaultMatProps(int fType, float& outFriction, float& outElasticity) {
	switch (fType) {
	case 0:  outFriction = 1.0f; outElasticity = 1.0f; break;
	case 1:  outFriction = 1.3f; outElasticity = 0.8f; break;
	case 2:  outFriction = 2.0f; outElasticity = 0.4f; break;
	case 3:  outFriction = 0.6f; outElasticity = 1.4f; break;
	case 4:  outFriction = 0.5f; outElasticity = 1.6f; break;
	case 5:  outFriction = 1.0f; outElasticity = 1.0f; break;
	case 6:  outFriction = 1.3f; outElasticity = 0.75f; break;
	case 7:  outFriction = 1.0f; outElasticity = 1.2f; break;
	case 8:  outFriction = 0.5f; outElasticity = 0.4f; break;
	case 9:  outFriction = 0.2f; outElasticity = 1.2f; break;
	case 10: outFriction = 2.0f; outElasticity = 0.2f; break;
	case 11: outFriction = 1.5f; outElasticity = 0.2f; break;
	case 12: outFriction = 1.0f; outElasticity = 1.3f; break;
	case 13: outFriction = 1.4f; outElasticity = 0.6f; break;
	case 14: outFriction = 1.0f; outElasticity = 0.9f; break;
	default: outFriction = 1.0f; outElasticity = 1.0f; break;
	}
}

static std::string lowerStemOf(const char* filePath) {
	if (!filePath || !filePath[0]) return std::string();
	const char* base = filePath;
	for (const char* p = filePath; *p; ++p) {
		if (*p == '/' || *p == '\\') base = p + 1;
	}
	std::string stem;
	for (const char* p = base; *p && *p != '.'; ++p) {
		stem.push_back((char)tolower((unsigned char)*p));
	}
	return stem;
}

static uint8_t classifyTileName(const char* mapFile) {
	std::string stem = lowerStemOf(mapFile);
	while (!stem.empty() && isdigit((unsigned char)stem.back())) stem.pop_back();
	if (stem.size() != 5) return 2;
	for (char c : stem) {
		if (c < 'a' || c > 'z') return 2;
	}
	if (stem.compare(1, 4, "road") == 0 || stem.compare(1, 4, "path") == 0 || stem.compare(1, 4, "logo") == 0)
		return 2;
	if (stem[2] == stem[1] && stem[3] == stem[1] && stem[4] == stem[1]) return 0;
	return 1;
}

// Bilinear resize RGBA8 (clamped edges — Tribes tiles are non-self-tiling!).
static void resizeRgbaBilinear(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh) {
	if (sw == dw && sh == dh) {
		memcpy(dst, src, (size_t)dw * (size_t)dh * 4);
		return;
	}
	for (int y = 0; y < dh; ++y) {
		float sy = ((float)y + 0.5f) * (float)sh / (float)dh - 0.5f;
		int y0 = (int)floorf(sy);
		float fy = sy - (float)y0;
		int y1 = y0 + 1;
		if (y0 < 0) y0 = 0; else if (y0 >= sh) y0 = sh - 1;
		if (y1 < 0) y1 = 0; else if (y1 >= sh) y1 = sh - 1;
		const uint8_t* row0 = src + (size_t)y0 * (size_t)sw * 4;
		const uint8_t* row1 = src + (size_t)y1 * (size_t)sw * 4;
		uint8_t* outRow = dst + (size_t)y * (size_t)dw * 4;
		for (int x = 0; x < dw; ++x) {
			float sx = ((float)x + 0.5f) * (float)sw / (float)dw - 0.5f;
			int x0 = (int)floorf(sx);
			float fx = sx - (float)x0;
			int x1 = x0 + 1;
			if (x0 < 0) x0 = 0; else if (x0 >= sw) x0 = sw - 1;
			if (x1 < 0) x1 = 0; else if (x1 >= sw) x1 = sw - 1;
			const uint8_t* p00 = row0 + (size_t)x0 * 4;
			const uint8_t* p10 = row0 + (size_t)x1 * 4;
			const uint8_t* p01 = row1 + (size_t)x0 * 4;
			const uint8_t* p11 = row1 + (size_t)x1 * 4;
			for (int c = 0; c < 4; ++c) {
				float top = p00[c] + (p10[c] - p00[c]) * fx;
				float bot = p01[c] + (p11[c] - p01[c]) * fx;
				float val = top + (bot - top) * fy;
				int iv = (int)(val + 0.5f);
				outRow[x * 4 + c] = (uint8_t)(iv < 0 ? 0 : (iv > 255 ? 255 : iv));
			}
		}
	}
}

// Exact sRGB <-> linear lookup tables for 100% energy-preserving CPU mipmap generation.
// Eliminates the gamma-space mip darkening that creates a subtle ~10-15m bright ring around the player.
struct SrgbLut {
	float toLin[256];
	uint8_t toSrgb[4097];
	bool init;
};
static SrgbLut gSrgbLut = {};

static void ensureSrgbLut() {
	if (gSrgbLut.init) return;
	for (int i = 0; i < 256; ++i) {
		float s = (float)i / 255.0f;
		gSrgbLut.toLin[i] = (s <= 0.04045f) ? (s / 12.92f) : powf((s + 0.055f) / 1.055f, 2.4f);
	}
	for (int i = 0; i <= 4096; ++i) {
		float l = (float)i / 4096.0f;
		float s = (l <= 0.0031308f) ? (l * 12.92f) : (1.055f * powf(l, 1.0f / 2.4f) - 0.055f);
		int iv = (int)(s * 255.0f + 0.5f);
		gSrgbLut.toSrgb[i] = (uint8_t)(iv < 0 ? 0 : (iv > 255 ? 255 : iv));
	}
	gSrgbLut.init = true;
}

static int calcMipLevels(int res) {
	int levels = 1;
	while (res > 1) { res >>= 1; levels++; }
	return levels;
}

// Build full mip chain (level 0..levels-1) for an RGBA8 sRGB square tile in linear light.
static void buildLinearSrgbMipChain(const uint8_t* baseRgba, int res, std::vector<std::vector<uint8_t>>& outMips) {
	ensureSrgbLut();
	const int levels = calcMipLevels(res);
	outMips.clear();
	outMips.resize((size_t)levels);

	// Level 0: verbatim sRGB RGBA8
	outMips[0].assign(baseRgba, baseRgba + (size_t)res * (size_t)res * 4);

	// Convert level 0 to linear float RGB for energy-preserving box downsampling
	std::vector<float> curLin((size_t)res * (size_t)res * 3);
	const size_t pxCount = (size_t)res * (size_t)res;
	for (size_t p = 0; p < pxCount; ++p) {
		curLin[p * 3 + 0] = gSrgbLut.toLin[baseRgba[p * 4 + 0]];
		curLin[p * 3 + 1] = gSrgbLut.toLin[baseRgba[p * 4 + 1]];
		curLin[p * 3 + 2] = gSrgbLut.toLin[baseRgba[p * 4 + 2]];
	}

	int curW = res;
	std::vector<float> nextLin;
	for (int lvl = 1; lvl < levels; ++lvl) {
		const int nw = (curW > 1) ? (curW >> 1) : 1;
		nextLin.resize((size_t)nw * (size_t)nw * 3);
		outMips[(size_t)lvl].resize((size_t)nw * (size_t)nw * 4);
		uint8_t* dst = outMips[(size_t)lvl].data();

		for (int y = 0; y < nw; ++y) {
			const int sy0 = (std::min)(y * 2, curW - 1);
			const int sy1 = (std::min)(y * 2 + 1, curW - 1);
			for (int x = 0; x < nw; ++x) {
				const int sx0 = (std::min)(x * 2, curW - 1);
				const int sx1 = (std::min)(x * 2 + 1, curW - 1);
				const float* p00 = &curLin[((size_t)sy0 * (size_t)curW + (size_t)sx0) * 3];
				const float* p10 = &curLin[((size_t)sy0 * (size_t)curW + (size_t)sx1) * 3];
				const float* p01 = &curLin[((size_t)sy1 * (size_t)curW + (size_t)sx0) * 3];
				const float* p11 = &curLin[((size_t)sy1 * (size_t)curW + (size_t)sx1) * 3];
				const size_t di = (size_t)y * (size_t)nw + (size_t)x;
				for (int c = 0; c < 3; ++c) {
					float avg = 0.25f * (p00[c] + p10[c] + p01[c] + p11[c]);
					nextLin[di * 3 + (size_t)c] = avg;
					int li = (int)(avg * 4096.0f + 0.5f);
					if (li < 0) li = 0; else if (li > 4096) li = 4096;
					dst[di * 4 + (size_t)c] = gSrgbLut.toSrgb[li];
				}
				dst[di * 4 + 3] = 255;
			}
		}
		curLin.swap(nextLin);
		curW = nw;
	}
}

// Pixels kept outside the game's 2 GB address space: a page-file section takes none of it while no view of it is open,
// the way expanded memory was switched in by banks. It still takes RAM.
struct PixelBank {
	std::shared_ptr<void> section; // empty: nothing stored
	size_t bytes = 0;
};

// Stores the levels one after the other. An empty bank when Windows has no memory for it.
static PixelBank bankPixels(const std::vector<std::vector<uint8_t>>& levels) {
	PixelBank bank;
	size_t bytes = 0;
	for (const std::vector<uint8_t>& level : levels) bytes += level.size();
	HANDLE h = bytes ? CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, (DWORD)bytes, NULL) : NULL;
	if (!h) return bank;
	const std::shared_ptr<void> section(h, CloseHandle);
	uint8_t* view = (uint8_t*)MapViewOfFile(h, FILE_MAP_WRITE, 0, 0, 0);
	if (!view) return bank;
	uint8_t* at = view;
	for (const std::vector<uint8_t>& level : levels) {
		memcpy(at, level.data(), level.size());
		at += level.size();
	}
	UnmapViewOfFile(view);
	bank.section = section;
	bank.bytes = bytes;
	return bank;
}

// The stored bytes while the result lives; NULL when the bank is empty or no address range is free.
static std::shared_ptr<const uint8_t> openBank(const PixelBank& bank) {
	const void* view = bank.section ? MapViewOfFile(bank.section.get(), FILE_MAP_READ, 0, 0, 0) : NULL;
	return view ? std::shared_ptr<const uint8_t>((const uint8_t*)view, UnmapViewOfFile) : nullptr;
}

// Decoded terrain pictures, so Alt-Tab GL context recreations upload directly from RAM with zero disk I/O, PNG decoding
// and mipmap recomputation (~15ms instead of ~1.5s!). At most 256 MB, the oldest map's go first. A cached picture's
// pixels are in its bank: the mip chain at mipRes, or the picture alone (mipRes 0).
struct CachedImage {
	uint64_t fileSize;
	uint64_t mtime;
	uint64_t lastEpoch;
	size_t approxBytes;
	int w;
	int h;
	std::vector<uint8_t> rgba;
	int mipRes;
	std::vector<std::vector<uint8_t>> mips;
	PixelBank bank;
};
static std::map<std::string, CachedImage> gImageCache;
static size_t gImageCacheBytes = 0;
static uint64_t gCacheEpoch = 1;
static const size_t kMaxImageCacheBytes = 256u * 1024u * 1024u;

static size_t calcCachedImageBytes(const CachedImage& img) {
	size_t bytes = img.rgba.size() + img.bank.bytes;
	for (size_t i = 0; i < img.mips.size(); ++i) bytes += img.mips[i].size();
	return bytes;
}

static void clearImageCache() {
	gImageCache.clear();
	gImageCacheBytes = 0;
}

static void putCachedImage(const std::string& path, CachedImage&& img) {
	img.lastEpoch = gCacheEpoch;
	img.approxBytes = calcCachedImageBytes(img);
	auto it = gImageCache.find(path);
	if (it != gImageCache.end()) {
		if (gImageCacheBytes >= it->second.approxBytes)
			gImageCacheBytes -= it->second.approxBytes;
		else
			gImageCacheBytes = 0;
		gImageCacheBytes += img.approxBytes;
		it->second = std::move(img);
	} else {
		gImageCacheBytes += img.approxBytes;
		gImageCache.emplace(path, std::move(img));
	}
}

static void evictImageCacheIfNeeded() {
	while (gImageCacheBytes > kMaxImageCacheBytes) {
		auto oldest = gImageCache.end();
		for (auto it = gImageCache.begin(); it != gImageCache.end(); ++it) {
			// Never evict entries actively used by the current map epoch.
			if (it->second.lastEpoch >= gCacheEpoch) continue;
			if (oldest == gImageCache.end() || it->second.lastEpoch < oldest->second.lastEpoch) {
				oldest = it;
			}
		}
		if (oldest == gImageCache.end()) break;
		if (gImageCacheBytes >= oldest->second.approxBytes)
			gImageCacheBytes -= oldest->second.approxBytes;
		else
			gImageCacheBytes = 0;
		gImageCache.erase(oldest);
	}
}

struct WicSession {
	bool coTried;
	bool didInit;
	bool coFailed;
	IWICImagingFactory* factory;
	WicSession() : coTried(false), didInit(false), coFailed(false), factory(NULL) {}
	~WicSession() {
		if (factory) factory->Release();
		if (didInit) CoUninitialize();
	}
	bool ensure() {
		if (factory) return true;
		if (coFailed) return false;
		if (!coTried) {
			coTried = true;
			HRESULT hrInit = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
			if (hrInit == S_OK || hrInit == S_FALSE) {
				didInit = true;
			} else if (hrInit != RPC_E_CHANGED_MODE) {
				coFailed = true;
				return false;
			}
		}
		HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
			IID_PPV_ARGS(&factory));
		if (FAILED(hr)) { factory = NULL; return false; }
		return true;
	}
};

static bool queryFileStamp(const std::string& path, uint64_t& outSize, uint64_t& outMtime) {
	WIN32_FILE_ATTRIBUTE_DATA fad;
	if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fad)) return false;
	outSize = ((uint64_t)fad.nFileSizeHigh << 32) | (uint64_t)fad.nFileSizeLow;
	outMtime = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) | (uint64_t)fad.ftLastWriteTime.dwLowDateTime;
	return true;
}

// Ultra-fast 24-byte PNG IHDR probe (no decoding) to learn square image resolution on main thread in ~5us.
static bool probePngDimensions(const std::string& path, int& outW, int& outH) {
	FILE* fp = NULL;
	if (fopen_s(&fp, path.c_str(), "rb") != 0 || !fp) return false;
	uint8_t hdr[24] = {};
	size_t n = fread(hdr, 1, sizeof(hdr), fp);
	fclose(fp);
	if (n < 24) return false;
	static const uint8_t kSig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
	if (memcmp(hdr, kSig, 8) != 0) return false;
	if (hdr[12] != 'I' || hdr[13] != 'H' || hdr[14] != 'D' || hdr[15] != 'R') return false;
	int w = ((int)hdr[16] << 24) | ((int)hdr[17] << 16) | ((int)hdr[18] << 8) | (int)hdr[19];
	int h = ((int)hdr[20] << 24) | ((int)hdr[21] << 16) | ((int)hdr[22] << 8) | (int)hdr[23];
	if (w < 4 || h < 4 || w > 2048 || h > 2048) return false;
	outW = w;
	outH = h;
	return true;
}

// Decode a PNG/BMP file into a standalone CachedImage via a caller-owned WicSession (thread-safe).
static bool decodeImageRgbaWic(WicSession& wic, const std::string& path, CachedImage& outImg) {
	uint64_t fSize = 0, fMtime = 0;
	if (!queryFileStamp(path, fSize, fMtime)) return false;
	if (!wic.ensure()) return false;

	int wlen = MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, NULL, 0);
	if (wlen <= 1) return false;
	std::wstring wpath((size_t)wlen, L'\0');
	MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, &wpath[0], wlen);

	IWICBitmapDecoder* decoder = NULL;
	IWICBitmapFrameDecode* frame = NULL;
	IWICFormatConverter* conv = NULL;
	CachedImage img;
	img.fileSize = fSize;
	img.mtime = fMtime;
	img.w = img.h = img.mipRes = 0;
	bool ok = false;

	HRESULT hr = wic.factory->CreateDecoderFromFilename(wpath.c_str(), NULL, GENERIC_READ,
		WICDecodeMetadataCacheOnDemand, &decoder);
	if (SUCCEEDED(hr) && decoder) {
		hr = decoder->GetFrame(0, &frame);
	}
	if (SUCCEEDED(hr) && frame) {
		UINT w = 0, h = 0;
		hr = frame->GetSize(&w, &h);
		if (SUCCEEDED(hr) && w >= 4 && h >= 4 && w <= 2048 && h <= 2048) {
			hr = wic.factory->CreateFormatConverter(&conv);
			if (SUCCEEDED(hr) && conv) {
				hr = conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA,
					WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom);
				if (SUCCEEDED(hr)) {
					img.rgba.resize((size_t)w * (size_t)h * 4);
					hr = conv->CopyPixels(NULL, w * 4, (UINT)img.rgba.size(), img.rgba.data());
					if (SUCCEEDED(hr)) {
						img.w = (int)w;
						img.h = (int)h;
						ok = true;
					}
				}
			}
		}
	}

	if (conv) conv->Release();
	if (frame) frame->Release();
	if (decoder) decoder->Release();
	if (!ok) return false;

	outImg = std::move(img);
	return true;
}

// Background decode + linear-mipmap worker job (zero render-thread stalls on map load!).
struct AsyncDecodeJob {
	struct Req {
		std::string path;
		bool needLinearMips;
	};
	int targetRes;
	std::vector<Req> reqs;
	std::vector<CachedImage> results;
	std::vector<uint8_t> okFlags;
	volatile LONG cancel;
	volatile LONG done;
	HANDLE thread;
};

// Starts a loading thread. On a PC with few cores it takes turns with the game itself, so there it steps aside: on two
// cores the slowest frames while textures load went from 31 to 19 ms. With more cores it does not, or another program
// that uses them all could keep the textures from arriving.
static HANDLE startLoader(LPTHREAD_START_ROUTINE work, void* job) {
	const HANDLE t = CreateThread(NULL, 0, work, job, 0, NULL);
	DWORD_PTR ours = 0, all = 0;
	int cores = 0;
	for (GetProcessAffinityMask(GetCurrentProcess(), &ours, &all); ours; ours &= ours - 1) ++cores;
	if (t && cores <= 4) SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL);
	return t;
}

static DWORD WINAPI asyncDecodeWorker(LPVOID param) {
	AsyncDecodeJob* job = (AsyncDecodeJob*)param;
	WicSession wic;
	const int targetRes = job->targetRes;
	std::vector<uint8_t> resizeBuf;
	job->results.resize(job->reqs.size());
	job->okFlags.assign(job->reqs.size(), 0);
	for (size_t i = 0; i < job->reqs.size(); ++i) {
		if (InterlockedCompareExchange(&job->cancel, 0, 0) != 0) break;
		// Tribes has a 2 GB address space: out of memory, the rest stay undecoded (stock) instead of closing the game.
		try {
			CachedImage img;
			if (decodeImageRgbaWic(wic, job->reqs[i].path, img) && img.w == img.h) {
				if (InterlockedCompareExchange(&job->cancel, 0, 0) != 0) break;
				if (job->reqs[i].needLinearMips) {
					if (img.w == targetRes && img.h == targetRes) {
						buildLinearSrgbMipChain(img.rgba.data(), targetRes, img.mips);
					} else {
						resizeBuf.resize((size_t)targetRes * (size_t)targetRes * 4);
						resizeRgbaBilinear(img.rgba.data(), img.w, img.h, resizeBuf.data(), targetRes, targetRes);
						buildLinearSrgbMipChain(resizeBuf.data(), targetRes, img.mips);
					}
					img.mipRes = targetRes;
				} else {
					img.mips.push_back(std::move(img.rgba));
				}
				img.bank = bankPixels(img.mips);
				std::vector<uint8_t>().swap(img.rgba);
				std::vector<std::vector<uint8_t>>().swap(img.mips);
				job->okFlags[i] = img.bank.section != nullptr;
				job->results[i] = std::move(img);
			}
		} catch (...) {
			job->results[i] = CachedImage();
			std::vector<uint8_t>().swap(resizeBuf);
			break;
		}
	}
	InterlockedExchange(&job->done, 1);
	return 0;
}

static bool isImageCachedAndFresh(const std::string& path, bool needMips, int targetRes) {
	auto it = gImageCache.find(path);
	if (it == gImageCache.end() || !it->second.bank.section || it->second.mipRes != (needMips ? targetRes : 0)) return false;
	it->second.lastEpoch = gCacheEpoch;
	return true;
}

static std::string getPluginSubdir(const char* sub) {
	char path[MAX_PATH] = {};
	if (gDllModule && GetModuleFileNameA(gDllModule, path, MAX_PATH) > 0) {
		char* slash = strrchr(path, '\\');
		if (slash) {
			strcpy_s(slash + 1, sizeof(path) - (size_t)(slash + 1 - path), sub);
			return std::string(path);
		}
	}
	return std::string("plugins\\") + sub;
}

// The picture folders under root that hold no PNG: only the DLL was copied, or the update ZIP went onto a fresh install.
// The plugin then runs on the game's own textures, which looks like a poor remaster instead of a broken install.
static std::string emptyPictureFolders(const std::string& root) {
	std::string empty;
	for (const char* sub : { "textures", "detail", "buildings" }) {
		WIN32_FIND_DATAA fd;
		HANDLE h = FindFirstFileA((root + "\\" + sub + "\\*.png").c_str(), &fd);
		if (h != INVALID_HANDLE_VALUE) FindClose(h);
		else empty += (empty.empty() ? "" : ", ") + std::string(sub);
	}
	return empty;
}

// On an unknown exe the console's address cannot be trusted, so the reason goes into a file beside the DLL.
// Called from DllMain: kernel32 only.
static void writeWrongExeNote(const std::string& path) {
	char exe[MAX_PATH] = {};
	GetModuleFileNameA(NULL, exe, MAX_PATH - 1);
	const std::string text = std::string("TangerineTrees ") + VERSION +
		" did not start, because it does not recognise this program:\r\n" + exe +
		"\r\nIt needs the AfterHope 1.41 Tribes.exe (Tribes 1.40). The game runs as if the plugin were not installed.\r\n";
	HANDLE f = CreateFileA(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (f == INVALID_HANDLE_VALUE) return;
	DWORD written = 0;
	WriteFile(f, text.data(), (DWORD)text.size(), &written, NULL);
	CloseHandle(f);
}

static std::string getTextureOverrideDir() {
	return getPluginSubdir("TangerineTrees\\textures");
}

static std::string getDetailTextureDir() {
	return getPluginSubdir("TangerineTrees\\detail");
}

static void scanOverrideTextures(const std::string& dir, std::map<std::string, std::string>& outByStem) {
	outByStem.clear();
	std::string pattern = dir + "\\*.png";
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return;
	do {
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
		std::string stem = lowerStemOf(fd.cFileName);
		if (!stem.empty()) {
			outByStem[stem] = dir + "\\" + fd.cFileName;
		}
	} while (FindNextFileA(h, &fd));
	FindClose(h);
}

// Decode Tribes 1.40 GFXBitmap (24-bit RGB or 32-bit RGBA, top-down mip 0 at +0x30) into RGBA8.
static bool extractGfxBitmapRgba(const char* gfxBmp, std::vector<uint8_t>& outRgba, int& outW, int& outH) {
	if (!gfxBmp) return false;
	const int w = *(const int*)(gfxBmp + 0x10);
	const int h = *(const int*)(gfxBmp + 0x14);
	const int stride = *(const int*)(gfxBmp + 0x18);
	const int bpp = *(const int*)(gfxBmp + 0x1c);
	const uint8_t* bits = *(const uint8_t* const*)(gfxBmp + 0x30);
	if (!bits || w < 4 || h < 4 || w > 2048 || h > 2048 || stride < w) return false;
	if (bpp != 24 && bpp != 32) return false;

	outW = w;
	outH = h;
	outRgba.resize((size_t)w * (size_t)h * 4);
	const int bytesPerPx = (bpp == 32) ? 4 : 3;
	for (int y = 0; y < h; ++y) {
		const uint8_t* srcRow = bits + (size_t)y * (size_t)stride * (size_t)bytesPerPx;
		uint8_t* dstRow = outRgba.data() + (size_t)y * (size_t)w * 4;
		if (bpp == 32) {
			memcpy(dstRow, srcRow, (size_t)w * 4);
		} else {
			for (int x = 0; x < w; ++x) {
				dstRow[x * 4 + 0] = srcRow[x * 3 + 0];
				dstRow[x * 4 + 1] = srcRow[x * 3 + 1];
				dstRow[x * 4 + 2] = srcRow[x * 3 + 2];
				dstRow[x * 4 + 3] = 255;
			}
		}
	}
	return true;
}

// Exact match to Tribes 1.40 0x00426720: 16-bit RGB444 terrain lightmap with low nibble | 0x0f.
static bool extractLightmapRgb(const char* lmBmp, std::vector<uint8_t>& outRgb, int& outW, int& outH) {
	if (!lmBmp) return false;
	const int w = *(const int*)(lmBmp + 0x10);
	const int h = *(const int*)(lmBmp + 0x14);
	const int bpp = *(const int*)(lmBmp + 0x1c);
	const uint16_t* bits = *(const uint16_t* const*)(lmBmp + 0x30);
	if (!bits || w != 256 || h != 256 || bpp != 16) return false;

	outW = w;
	outH = h;
	outRgb.resize((size_t)w * (size_t)h * 3);
	for (int i = 0; i < w * h; ++i) {
		const uint16_t px = bits[i];
		outRgb[i * 3 + 0] = (uint8_t)(((px >> 4) & 0xf0u) | 0x0fu);
		outRgb[i * 3 + 1] = (uint8_t)((px & 0xf0u) | 0x0fu);
		outRgb[i * 3 + 2] = (uint8_t)(((px << 4) & 0xf0u) | 0x0fu);
	}
	return true;
}

static inline void pushVertUnchecked(std::vector<DiagVert>& out, std::vector<uint16_t>* outIds,
	const float* verts, const float* hazeVals,
	uint16_t vIdx, float tier, float sqLevel) {
	const float* p = verts + (size_t)vIdx * 4;
	DiagVert dv;
	dv.x = p[0];
	dv.y = p[1];
	dv.z = p[2];
	dv.haze = hazeVals ? hazeVals[vIdx] : 1.0f;
	dv.tier = tier;
	dv.sqLevel = sqLevel;
	dv.nx = 0.0f;
	dv.ny = 0.0f;
	dv.nz = 1.0f;
	dv.occ = 1.0f;
	out.push_back(dv);
	if (outIds) outIds->push_back(vIdx);
}

// Atomic triangle push: guarantees out.size() % 3 == 0 so gl_VertexID % 3 & mesh alignment never skew.
static inline void pushTri(std::vector<DiagVert>& out, std::vector<uint16_t>* outIds,
	const float* verts, const float* hazeVals,
	uint16_t i0, uint16_t i1, uint16_t i2, int vertCount, float tier, float sqLevel) {
	if ((int)i0 >= vertCount || (int)i1 >= vertCount || (int)i2 >= vertCount) return;
	pushVertUnchecked(out, outIds, verts, hazeVals, i0, tier, sqLevel);
	pushVertUnchecked(out, outIds, verts, hazeVals, i1, tier, sqLevel);
	pushVertUnchecked(out, outIds, verts, hazeVals, i2, tier, sqLevel);
}

// Exact match to Tribes 1.40 0x00576fd0 (emitLevel0Square).
static void emitLevel0Square(const uint16_t* sq, const TerrainEdge* edges, int edgeCount,
	const float* verts, const float* hazeVals, int vertCount,
	float tier, std::vector<DiagVert>& out, std::vector<uint16_t>* outIds = NULL) {
	if (!sq || sq[0] >= (uint32_t)edgeCount || sq[2] >= (uint32_t)edgeCount) return;
	uint16_t v[4];
	v[0] = edges[sq[0]].v0;
	v[1] = edges[sq[0]].v1;
	v[3] = edges[sq[2]].v0;
	v[2] = edges[sq[2]].v1;
	const uint8_t sqFlags = *((const uint8_t*)sq + 0x0e);
	if (sqFlags & 1) {
		uint16_t tmp = v[0];
		v[0] = v[1];
		v[1] = v[2];
		v[2] = v[3];
		v[3] = tmp;
	}
	pushTri(out, outIds, verts, hazeVals, v[0], v[1], v[2], vertCount, tier, 0.0f);
	pushTri(out, outIds, verts, hazeVals, v[0], v[2], v[3], vertCount, tier, 0.0f);
}

// Exact match to Tribes 1.40 0x00577f40 (emitSubdividedSquare -> triangle fan).
static void emitSubdividedSquare(const uint16_t* sq, const TerrainEdge* edges, int edgeCount,
	const float* verts, const float* hazeVals, int vertCount,
	float tier, std::vector<DiagVert>& out, std::vector<uint16_t>* outIds = NULL) {
	if (!sq) return;
	uint16_t loopVerts[512];
	int loopCount = 0;
	const uint8_t sqLevelByte = *((const uint8_t*)sq + 0x0c);
	const uint8_t sqFlags = *((const uint8_t*)sq + 0x0e);
	const float sqLevel = (float)sqLevelByte;

	for (int c = 0; c < 4; ++c) {
		const int side = (sqFlags & 1) ? ((c + 1) & 3) : c;
		uint32_t stack[64];
		int sp = 0;
		uint32_t eIdx = sq[side];
		int guard = 0;

		while (guard++ < 512) {
			if (eIdx >= (uint32_t)edgeCount) break;
			const TerrainEdge& e = edges[eIdx];
			if (e.midV > 0xfffdu) {
				const uint16_t vIdx = (side < 2) ? e.v0 : e.v1;
				if (loopCount < 512) loopVerts[loopCount++] = vIdx;
				if (sp == 0) break;
				eIdx = stack[--sp];
			} else {
				const uint32_t child = e.childEdge;
				if (sp >= 64) break;
				if (side < 2) {
					stack[sp++] = child + 1;
					eIdx = child;
				} else {
					stack[sp++] = child;
					eIdx = child + 1;
				}
			}
		}
	}

	if (loopCount < 3) return;
	for (int k = 1; k + 1 < loopCount; ++k) {
		pushTri(out, outIds, verts, hazeVals, loopVerts[0], loopVerts[k], loopVerts[k + 1], vertCount, tier, sqLevel);
	}
}

static inline void pushTriIdx(std::vector<uint16_t>& indices,
	uint16_t i0, uint16_t i1, uint16_t i2, int vertCount) {
	if ((int)i0 >= vertCount || (int)i1 >= vertCount || (int)i2 >= vertCount) return;
	indices.push_back(i0);
	indices.push_back(i1);
	indices.push_back(i2);
}

// A level-0 square's two triangles written at out, skipping one whose vertex is out of range. Returns 0, 3 or 6.
static inline int emitLevel0SquareTo(const uint16_t* sq, const TerrainEdge* edges, int edgeCount,
	int vertCount, uint16_t* out) {
	if (!sq || sq[0] >= (uint32_t)edgeCount || sq[2] >= (uint32_t)edgeCount) return 0;
	uint16_t v[4];
	v[0] = edges[sq[0]].v0;
	v[1] = edges[sq[0]].v1;
	v[3] = edges[sq[2]].v0;
	v[2] = edges[sq[2]].v1;
	const uint8_t sqFlags = *((const uint8_t*)sq + 0x0e);
	if (sqFlags & 1) {
		uint16_t tmp = v[0];
		v[0] = v[1]; v[1] = v[2]; v[2] = v[3]; v[3] = tmp;
	}
	int n = 0;
	if ((int)v[0] < vertCount && (int)v[1] < vertCount && (int)v[2] < vertCount) {
		out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
		n = 3;
	}
	if ((int)v[0] < vertCount && (int)v[2] < vertCount && (int)v[3] < vertCount) {
		out[n] = v[0]; out[n + 1] = v[2]; out[n + 2] = v[3];
		n += 3;
	}
	return n;
}

// Appends n level-0 squares, sizing the list once instead of growing it per triangle.
static void emitLevel0ListIdx(const uint16_t* const* list, int n, const TerrainEdge* edges, int edgeCount,
	int vertCount, std::vector<uint16_t>& indices) {
	const size_t base = indices.size();
	indices.resize(base + (size_t)n * 6);
	uint16_t* out = indices.data() + base;
	for (int s = 0; s < n; ++s) out += emitLevel0SquareTo(list[s], edges, edgeCount, vertCount, out);
	indices.resize((size_t)(out - indices.data()));
}

static void emitSubdividedSquareIdx(const uint16_t* sq, const TerrainEdge* edges, int edgeCount,
	int vertCount, std::vector<uint16_t>& indices) {
	if (!sq) return;
	uint16_t loopVerts[512];
	int loopCount = 0;
	const uint8_t sqFlags = *((const uint8_t*)sq + 0x0e);
	for (int c = 0; c < 4; ++c) {
		const int side = (sqFlags & 1) ? ((c + 1) & 3) : c;
		uint32_t stack[64];
		int sp = 0;
		uint32_t eIdx = sq[side];
		int guard = 0;
		while (guard++ < 512) {
			if (eIdx >= (uint32_t)edgeCount) break;
			const TerrainEdge& e = edges[eIdx];
			if (e.midV > 0xfffdu) {
				const uint16_t vIdx = (side < 2) ? e.v0 : e.v1;
				if (loopCount < 512) loopVerts[loopCount++] = vIdx;
				if (sp == 0) break;
				eIdx = stack[--sp];
			} else {
				const uint32_t child = e.childEdge;
				if (sp >= 64) break;
				if (side < 2) { stack[sp++] = child + 1; eIdx = child; }
				else { stack[sp++] = child; eIdx = child + 1; }
			}
		}
	}
	if (loopCount < 3) return;
	for (int k = 1; k + 1 < loopCount; ++k) {
		pushTriIdx(indices, loopVerts[0], loopVerts[k], loopVerts[k + 1], vertCount);
	}
}

static inline float fastHorizLen(float dx, float dy, float minLen) {
	float len;
	if (dx == 0.0f) len = fabsf(dy);
	else if (dy == 0.0f) len = fabsf(dx);
	else len = sqrtf(dx * dx + dy * dy);
	return len > minLen ? len : minLen;
}

// One triangle's share of its corners' sums [face normal xyz, slopes to the other two corners, count].
// a, b and c point at x, y, z.
static inline void addTriangle(const float* a, const float* b, const float* c, float* p0, float* p1, float* p2,
	float minLen) {
	const float e1x = b[0] - a[0], e1y = b[1] - a[1], e1z = b[2] - a[2];
	const float e2x = c[0] - a[0], e2y = c[1] - a[1], e2z = c[2] - a[2];
	const float e3x = c[0] - b[0], e3y = c[1] - b[1], e3z = c[2] - b[2];
	float fnx = e1y * e2z - e1z * e2y;
	float fny = e1z * e2x - e1x * e2z;
	float fnz = e1x * e2y - e1y * e2x;
	if (fnz < 0.0f) { fnx = -fnx; fny = -fny; fnz = -fnz; }

	const float sAB = e1z / fastHorizLen(e1x, e1y, minLen);
	const float sAC = e2z / fastHorizLen(e2x, e2y, minLen);
	const float sBC = e3z / fastHorizLen(e3x, e3y, minLen);

	p0[0] += fnx; p0[1] += fny; p0[2] += fnz; p0[3] += sAB + sAC; p0[4] += 2.0f;
	p1[0] += fnx; p1[1] += fny; p1[2] += fnz; p1[3] += -sAB + sBC; p1[4] += 2.0f;
	p2[0] += fnx; p2[1] += fny; p2[2] += fnz; p2[3] += -sAC - sBC; p2[4] += 2.0f;
}

// Unit normal and concavity occlusion from one vertex's sums.
static inline void finishVertex(const float* p, float* n, float* occOut) {
	const float len2 = p[0] * p[0] + p[1] * p[1] + p[2] * p[2];
	if (len2 > 1e-10f) {
		const float inv = 1.0f / sqrtf(len2);
		n[0] = p[0] * inv; n[1] = p[1] * inv; n[2] = p[2] * inv;
	} else {
		n[0] = 0.0f; n[1] = 0.0f; n[2] = 1.0f;
	}
	float occ = 1.0f;
	if (p[4] > 0.5f) {
		occ = 1.0f - (p[3] / p[4]) * 0.45f;
		if (occ < 0.78f) occ = 0.78f;
		if (occ > 1.07f) occ = 1.07f;
	}
	*occOut = occ;
}

// Indexed smooth normal + concavity computation directly into unique-vertex buffer (zero scatter pass).
static void computeSmoothNormalsIndexed(std::vector<DiagVert>& uVerts, const std::vector<uint16_t>& indices,
	int vertCount, float squareSize, std::vector<float>& accum) {
	if (indices.empty() || vertCount <= 0 || (int)uVerts.size() < vertCount) return;
	accum.assign((size_t)vertCount * 5, 0.0f);
	const float minLen = (std::max)(squareSize, 1.0f);
	const size_t n = indices.size();
	for (size_t i = 0; i + 2 < n; i += 3) {
		const uint16_t i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];
		addTriangle(&uVerts[i0].x, &uVerts[i1].x, &uVerts[i2].x,
			&accum[(size_t)i0 * 5], &accum[(size_t)i1 * 5], &accum[(size_t)i2 * 5], minLen);
	}
	for (int v = 0; v < vertCount; ++v) {
		DiagVert& dst = uVerts[v];
		finishVertex(&accum[(size_t)v * 5], &dst.nx, &dst.occ);
	}
}

static const int kHillShadowSize = 512;

static float sampleHeightWrapped(const float* h, float gx, float gy, bool yMajor) {
	// gx, gy stay >= -256 during marching (tMax = 128), so +256 avoids negative truncation and floorf calls.
	const float px = gx + 256.0f, py = gy + 256.0f;
	const int ix = (int)px, iy = (int)py;
	const float fx = px - (float)ix, fy = py - (float)iy;
	const int x0 = ix & 255, y0 = iy & 255;
	const int x1 = (ix + 1) & 255, y1 = (iy + 1) & 255;
	const float* r0 = yMajor ? (h + y0 * 257) : NULL;
	const float* r1 = yMajor ? (h + y1 * 257) : NULL;
	const float h00 = yMajor ? r0[x0] : h[x0 * 257 + y0];
	const float h10 = yMajor ? r0[x1] : h[x1 * 257 + y0];
	const float h01 = yMajor ? r1[x0] : h[x0 * 257 + y1];
	const float h11 = yMajor ? r1[x1] : h[x1 * 257 + y1];
	return (h00 + (h10 - h00) * fx) * (1.0f - fy) + (h01 + (h11 - h01) * fx) * fy;
}

// Computes soft terrain self-shadows (512x512 R8, 255=lit, 0=shadowed) from the 257x257 height grid.
// Uses wrapped bilinear heights, a gentle slope bias, Quilez-style penumbra, and early exit above maxH.
static void buildHillShadows(const float* h, float squareSize, bool yMajor, const float sunDir[3],
	std::vector<uint8_t>& out) {
	out.assign((size_t)kHillShadowSize * kHillShadowSize, 255);
	const float sq = squareSize > 0.001f ? squareSize : 8.0f;
	const float sx = sunDir[0], sy = sunDir[1], sz = sunDir[2];
	const float lenSq = sx * sx + sy * sy + sz * sz;
	if (!isfinite(lenSq) || lenSq < 1e-6f) return;
	const float inv = 1.0f / sqrtf(lenSq);
	const float lx = sx * inv, ly = sy * inv;
	const float lz = sz * inv < 0.04f ? 0.04f : sz * inv; // clamp horizon sun so rays still clear ridges cleanly
	const float hLen = sqrtf(lx * lx + ly * ly);
	if (hLen < 1e-4f) return; // straight overhead: no hill shadows

	float maxH = -1e30f;
	for (int i = 0; i < 257 * 257; ++i) {
		if (isfinite(h[i]) && h[i] > maxH) maxH = h[i];
	}
	if (!isfinite(maxH)) return;

	const float hx = lx / hLen, hy = ly / hLen;
	const float slopeZ = (lz / hLen) * sq; // vertical metres per horizontal grid square
	const float bias = 0.04f * sq + 0.15f;
	const float kPenumbra = 8.0f;
	const float tMax = 128.0f; // grid squares (1024 m on an 8 m map)
	const float invSq = 1.0f / sq;

	for (int syi = 0; syi < kHillShadowSize; ++syi) {
		const float gy = (float)syi * 0.5f;
		uint8_t* row = &out[(size_t)syi * kHillShadowSize];
		for (int sxi = 0; sxi < kHillShadowSize; ++sxi) {
			const float gx = (float)sxi * 0.5f;
			const float zStart = sampleHeightWrapped(h, gx, gy, yMajor) + bias;
			if (zStart >= maxH) continue;
			float vis = 1.0f;
			float t = 0.75f;
			while (t <= tMax) {
				const float rayZ = zStart + slopeZ * t;
				if (rayZ > maxH) break;
				const float hz = sampleHeightWrapped(h, gx + hx * t, gy + hy * t, yMajor);
				const float dz = hz - rayZ;
				if (dz >= 0.0f) {
					vis = 0.0f;
					break;
				}
				const float clear = (-dz) * invSq / t * kPenumbra;
				if (clear < vis) vis = clear;
				t += 0.75f + t * 0.04f;
			}
			const float s = vis < 0.0f ? 0.0f : (vis > 1.0f ? 1.0f : vis);
			const float sm = s * s * (3.0f - 2.0f * s);
			row[sxi] = (uint8_t)(sm * 255.0f + 0.5f);
		}
	}
}

// The same normals and concavity for every grid point of the full-detail mesh, once per map, so the terrain pass
// need not rebuild them each frame. Full-detail squares alternate their diagonal in a checkerboard
// (TerrainBlock::buildGridMap). h: the block's 257x257 heights. out: 256x256 RGBA (normal, concavity); the grid
// wraps at 256 like the lightmap.
static void buildMapNormals(const float* h, float squareSize, bool yMajor, bool evenMain, std::vector<float>& out) {
	std::vector<float> acc(256 * 256 * 5, 0.0f);
	const float minLen = (std::max)(squareSize, 1.0f);
	const int cx[4] = { 0, 1, 1, 0 }, cy[4] = { 0, 0, 1, 1 }; // corners anticlockwise
	for (int y = 0; y < 256; ++y)
		for (int x = 0; x < 256; ++x) {
			// Diagonal from corner 0 to 2 when main, else 1 to 3.
			const int s = ((((x + y) & 1) == 0) == evenMain) ? 0 : 1;
			float p[4][3];
			float* sum[4];
			for (int i = 0; i < 4; ++i) {
				const int gx = x + cx[i], gy = y + cy[i];
				p[i][0] = (float)gx * squareSize;
				p[i][1] = (float)gy * squareSize;
				p[i][2] = yMajor ? h[gy * 257 + gx] : h[gx * 257 + gy];
				sum[i] = &acc[(size_t)(((gy & 255) << 8) | (gx & 255)) * 5];
			}
			const int a = s, b = (s + 1) & 3, c = (s + 2) & 3, d = (s + 3) & 3;
			addTriangle(p[a], p[b], p[c], sum[a], sum[b], sum[c], minLen);
			addTriangle(p[a], p[c], p[d], sum[a], sum[c], sum[d], minLen);
		}
	out.resize(256 * 256 * 4);
	for (int i = 0; i < 256 * 256; ++i) finishVertex(&acc[(size_t)i * 5], &out[(size_t)i * 4], &out[(size_t)i * 4 + 3]);
}

// Compute smooth area-weighted classic heightfield vertex normals AND scale-invariant macro
// terrain concavity/ridge occlusion directly from the exact emitted TerrainRenderState mesh.
static void computeSmoothNormals(std::vector<DiagVert>& verts, const std::vector<uint16_t>& ids,
	int vertCount, float squareSize, std::vector<float>& accum) {
	if (verts.empty() || ids.size() != verts.size() || vertCount <= 0) return;
	// Pack 5 floats per vertex: [nx, ny, nz, slopeConcavitySum, neighborCount]
	accum.assign((size_t)vertCount * 5, 0.0f);

	const float minLen = (std::max)(squareSize, 1.0f);
	const size_t n = verts.size();
	for (size_t i = 0; i + 2 < n; i += 3) {
		const DiagVert& a = verts[i];
		const DiagVert& b = verts[i + 1];
		const DiagVert& c = verts[i + 2];
		const float e1x = b.x - a.x, e1y = b.y - a.y, e1z = b.z - a.z;
		const float e2x = c.x - a.x, e2y = c.y - a.y, e2z = c.z - a.z;
		const float e3x = c.x - b.x, e3y = c.y - b.y, e3z = c.z - b.z;
		float fnx = e1y * e2z - e1z * e2y;
		float fny = e1z * e2x - e1x * e2z;
		float fnz = e1x * e2y - e1y * e2x;
		if (fnz < 0.0f) { fnx = -fnx; fny = -fny; fnz = -fnz; }

		// Normalize vertical delta by horizontal edge length so concavity is identical across L0, Mid & Far LODs!
		const float sAB = e1z / fastHorizLen(e1x, e1y, minLen);
		const float sAC = e2z / fastHorizLen(e2x, e2y, minLen);
		const float sBC = e3z / fastHorizLen(e3x, e3y, minLen);

		const uint16_t i0 = ids[i], i1 = ids[i + 1], i2 = ids[i + 2];
		if ((int)i0 < vertCount) {
			float* p = &accum[(size_t)i0 * 5];
			p[0] += fnx; p[1] += fny; p[2] += fnz;
			p[3] += sAB + sAC; p[4] += 2.0f;
		}
		if ((int)i1 < vertCount) {
			float* p = &accum[(size_t)i1 * 5];
			p[0] += fnx; p[1] += fny; p[2] += fnz;
			p[3] += -sAB + sBC; p[4] += 2.0f;
		}
		if ((int)i2 < vertCount) {
			float* p = &accum[(size_t)i2 * 5];
			p[0] += fnx; p[1] += fny; p[2] += fnz;
			p[3] += -sAC - sBC; p[4] += 2.0f;
		}
	}

	for (int v = 0; v < vertCount; ++v) {
		float* p = &accum[(size_t)v * 5];
		const float len2 = p[0] * p[0] + p[1] * p[1] + p[2] * p[2];
		if (len2 > 1e-10f) {
			const float inv = 1.0f / sqrtf(len2);
			p[0] *= inv; p[1] *= inv; p[2] *= inv;
		} else {
			p[0] = 0.0f; p[1] = 0.0f; p[2] = 1.0f;
		}
		// Scale-invariant concavity: positive in valley troughs (neighbors higher), negative on ridge crests
		float occ = 1.0f;
		if (p[4] > 0.5f) {
			const float conc = p[3] / p[4];
			occ = 1.0f - conc * 0.45f;
			if (occ < 0.78f) occ = 0.78f;
			if (occ > 1.07f) occ = 1.07f;
		}
		p[3] = occ;
	}

	for (size_t i = 0; i < n; ++i) {
		const uint16_t id = ids[i];
		if ((int)id < vertCount) {
			const float* p = &accum[(size_t)id * 5];
			verts[i].nx = p[0];
			verts[i].ny = p[1];
			verts[i].nz = p[2];
			verts[i].occ = p[3];
		}
	}
}

// ---------------------------------------------------------------------------------------
// GLSL 330 compatibility unified diagnostic + Mode 5 Remaster shader.

static const char* TERRAIN_VERT_SRC =
"#version 330 compatibility\n"
"layout(location = 0) in vec3 aPos;\n"
"layout(location = 1) in float aHaze;\n"
"layout(location = 2) in float aTier;\n"
"layout(location = 3) in float aSqLevel;\n"
"layout(location = 4) in vec3 aNormal;\n"
"layout(location = 5) in float aOcc;\n"
"out vec3 vLocalPos;\n"
"out float vHaze;\n"
"out float vTier;\n"
"out float vSqLevel;\n"
"out vec3 vNormal;\n"
"out float vOcc;\n"
"out vec3 vViewDirLocal;\n"
"out vec3 vViewPos;\n"
"out float vViewDist;\n"
"out vec3 vBary;\n"
"uniform sampler2D uMapNormals;\n"      // unit 8: 256x256 RGBA32F per-map normal (xyz) + concavity (w)
"uniform int uHasMapNormals;\n"
"uniform float uSquareSize;\n"
"void main() {\n"
"    vLocalPos = aPos;\n"
"    vHaze = aHaze;\n"
"    vTier = aTier;\n"
"    vSqLevel = aSqLevel;\n"
"    vNormal = aNormal;\n"
"    vOcc = aOcc;\n"
"    if (uHasMapNormals != 0) {\n"
"        vec4 nm = texelFetch(uMapNormals, ivec2(floor(aPos.xy / max(uSquareSize, 0.001) + 0.5)) & 255, 0);\n"
"        vNormal = nm.xyz;\n"
"        vOcc = nm.w;\n"
"    }\n"
"    vec3 viewPos = (gl_ModelViewMatrix * vec4(aPos, 1.0)).xyz;\n"
"    vViewPos = viewPos;\n"
"    vViewDist = length(viewPos);\n"
"    vec3 vView = -viewPos;\n"
"    mat3 mv3 = mat3(gl_ModelViewMatrix);\n"
"    vViewDirLocal = vec3(dot(mv3[0], vView), dot(mv3[1], vView), dot(mv3[2], vView));\n"
"    int vid = gl_VertexID % 3;\n"
"    vBary = (vid == 0) ? vec3(1.0, 0.0, 0.0) : ((vid == 1) ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0));\n"
"    gl_Position = gl_ModelViewProjectionMatrix * vec4(aPos, 1.0);\n"
"}\n";

static const char* TERRAIN_FRAG_SRC =
"#version 330 compatibility\n"
"uniform sampler2D uMatMap;\n"          // unit 0: 256x256 RGB8 (R=flags, G=matIdx, B=denseSlice)
"uniform sampler2D uPhysLut;\n"         // unit 1: 256x1 RGBA8 (R=fType, G=elast/2, B=frict/2.5, A=tileClass)
"uniform sampler2DArray uTileArray;\n"  // unit 2: NxNxC RGBA8 trilinear+aniso clamped albedo array
"uniform sampler2D uLightMap;\n"        // unit 3: 256x256 RGB8 stock baked terrain lightmap (GL_REPEAT)
"uniform sampler2DArray uNormalArray;\n"// unit 4: NxNxC RGBA8 (R=nx, G=ny, B=roughness, A=microAO)
"uniform sampler2DArray uDetailArray;\n"// unit 5: 512x512x6 RGBA8 world-space micro-detail (grass,sand,path,conc,snow,ice)
"uniform sampler2D uSkyTex;\n"          // unit 6: 256x128 mipmapped live rendered sky snapshot (stock or MarmaladeSkies)
"uniform int uMode;\n"                  // 1=PhysMat, 2=Elasticity, 3=LODTier, 4=Orient/Trans, 5=Remaster
"uniform int uHasTileArray;\n"
"uniform int uHasNormalArray;\n"
"uniform int uHasDetailArray;\n"
"uniform int uHasSkyTex;\n"
"uniform int uTileSliceCount;\n"
"uniform float uSquareSize;\n"
"uniform float uAlpha;\n"
"uniform int uShowGrid;\n"
"uniform vec3 uHazeColor;\n"
"uniform float uDetailStrength;\n"
"uniform float uNormalStrength;\n"
"uniform float uLightingStrength;\n"
"uniform vec3 uSunDir;\n"
"uniform vec2 uViewportOrigin;\n"
"uniform vec2 uViewportSize;\n"
"uniform float uSkyBlend;\n"
"uniform int uSkyClamp;\n"
"uniform float uAtmoFog;\n"
"uniform float uHazeDist;\n"
"uniform float uVisDist;\n"
"uniform float uOcclusionStrength;\n"
"uniform float uSkyAmbient;\n"
"uniform float uFacetStrength;\n"
"uniform float uEdgeStrength;\n"
"uniform float uPolyGridStrength;\n"
"uniform float uPicmip;\n"
"uniform float uSaturation;\n"
"uniform float uShadowLift;\n"
"uniform float uStockSky;\n"           // 1 = the sky below the horizon is the map's flat haze colour (stock skies)
"uniform int uMist;\n"                 // 1 = haze bank behind the terrain (drawMist)
"uniform vec2 uMistFade;\n"            // heights above the camera, at uVisDist, where the bank starts and finishes thinning
"uniform sampler2D uSceneTex;\n"       // what is behind the terrain: sky + haze bank (unit 7), or just the sky (unit 6)
"uniform int uDynCount;\n"             // the engine's dynamic lights on terrain this frame (flags, shots, explosions)
"uniform vec4 uDynPos[31];\n"          // terrain-local position, radius squared
"uniform vec4 uDynCol[31];\n"
"uniform float uDynBloom;\n"           // bloom strength of what those lights add (bloom.csv row \"lights\"), 0 = no mark
"uniform vec3 uSkySunMul;\n"           // sky sun colour multiplier (1,1,1 = map's own)
"uniform vec3 uSkyAmbMul;\n"           // sky ambient colour multiplier (1,1,1 = map's own)
"uniform sampler2D uHillShadowTex;\n"  // unit 9: 512x512 R8 height-grid hill shadow visibility
"uniform int uHasHillShadow;\n"
"uniform float uHillShadow;\n"

"in vec3 vLocalPos;\n"
"in float vHaze;\n"
"in float vTier;\n"
"in float vSqLevel;\n"
"in vec3 vNormal;\n"
"in float vOcc;\n"
"in vec3 vViewDirLocal;\n"
"in vec3 vViewPos;\n"
"in float vViewDist;\n"
"in vec3 vBary;\n"
"out vec4 fragColor;\n";

// What rain and snow leave on the ground and on buildings, for the terrain and the building program. Before it they
// declare uSkyTex, a small copy of the sky, and uHazeColor. "eye": eye space.
static const char* WET_SRC =
"uniform float uWet;\n"           // above 0, up to 1: it rains; below 0: it snows (moveWet)
"uniform float uWetTime;\n"       // seconds, the fraction alone
"uniform int uWetDebug;\n"        // 1: what a roof keeps dry is red
"uniform vec4 uWetMap[3];\n"      // eye space to the cover map's clip space, by rows
"uniform sampler2D uCover;\n"     // unit 10: how far the rain falls before it meets a roof or the ground
"uniform sampler2D uSeen;\n"      // unit 11: the view before, nearly finished
"uniform sampler2D uSeenDepth;\n" // unit 12: its depth
"uniform vec4 uSeenMap[3];\n"     // eye space to that view's eye space, by rows
"uniform vec4 uSeenProj;\n"       // its projection [0], [5], [8], [9]
"uniform vec4 uSeenVp;\n"         // 0..1 across it to the texture: scale, offset
"uniform vec2 uSeenDist;\n"       // depth d there is 1 / (x d + y) metres away; 0: there is no such view
"// How much of the rain reaches this spot: 0 under a roof, 1 in the open. Beyond the map: beyond. drift: how much\n"
"// blows in under a roof high above, like a floating platform; 0 for floors, which may be in a tall hall.\n"
"float rainReach(vec3 eye, float beyond, float drift) {\n"
"    vec3 m = vec3(dot(uWetMap[0], vec4(eye, 1.0)), dot(uWetMap[1], vec4(eye, 1.0)), dot(uWetMap[2], vec4(eye, 1.0)));\n"
"    float edge = max(abs(m.x), abs(m.y));\n"
"    if (edge > 0.95) return beyond;\n"
"    // The ground itself is in the map too, in full detail: metres of slack, more where the drawn one is coarser.\n"
"    m.z -= (0.8 + 2.5 * edge) / 300.0;\n"
"    float open = 0.0;\n"
"    for (int i = 0; i < 12; ++i) {\n"  // a soft edge
"        float a = 2.4 * float(i), r = 0.012 * sqrt((float(i) + 0.5) / 12.0);\n"
"        float above = 300.0 * (m.z + 1.0 - 2.0 * textureLod(uCover, (m.xy + r * vec2(cos(a), sin(a))) * 0.5 + 0.5, 0.0).r);\n"
"        open += above <= 0.0 ? 1.0 : drift * smoothstep(10.0, 30.0, above);\n"
"    }\n"
"    return mix(open / 12.0, beyond, smoothstep(0.75, 0.95, edge));\n"
"}\n"
"vec3 wetHash(vec2 p, uint k) {\n"
"    uvec3 v = uvec3(uvec2(ivec2(p) + 65536), k) * 1664525u + 1013904223u;\n"
"    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;\n"
"    v ^= v >> 16u;\n"
"    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;\n"
"    return vec3(v >> 8u) / 16777216.0;\n"
"}\n"
"float wetNoise(vec2 p) {\n"
"    vec2 i = floor(p), f = p - i;\n"
"    f = f * f * (3.0 - 2.0 * f);\n"
"    return mix(mix(wetHash(i, 7u).x, wetHash(i + vec2(1.0, 0.0), 7u).x, f.x),\n"
"               mix(wetHash(i + vec2(0.0, 1.0), 7u).x, wetHash(i + 1.0, 7u).x, f.x), f.y);\n"
"}\n"
"// Rings that drops make in a puddle: how far the water leans.\n"
"vec2 wetRings(vec2 p) {\n"
"    vec2 lean = vec2(0.0);\n"
"    for (uint k = 0u; k < 2u; ++k) {\n"
"        vec2 q = p / 0.5 + float(k) * vec2(0.37, 0.71), c = floor(q);\n"
"        vec3 h = wetHash(c, k);\n"
"        vec2 d = q - c - 0.35 - 0.3 * h.yz;\n"
"        float age = fract(uWetTime + h.x), r = max(length(d), 1e-3), out_ = r - 0.35 * age;\n"
"        lean += d / r * sin(out_ * 45.0) * (1.0 - smoothstep(0.0, 0.1, abs(out_))) * (1.0 - age);\n"
"    }\n"
"    return lean;\n"
"}\n"
"// Follows a mirrored ray through the view before: what it meets there, else the sky given. start: 0..1 of a step.\n"
"vec3 wetMirror(vec3 eye, vec3 dir, vec3 sky, float start) {\n"
"    if (uSeenDist.x == 0.0) return sky;\n"
"    vec3 a = vec3(dot(uSeenMap[0], vec4(eye, 1.0)), dot(uSeenMap[1], vec4(eye, 1.0)), dot(uSeenMap[2], vec4(eye, 1.0)));\n"
"    vec3 d = vec3(dot(uSeenMap[0].xyz, dir), dot(uSeenMap[1].xyz, dir), dot(uSeenMap[2].xyz, dir));\n"
"    a += d * (0.05 - 0.01 * a.z);\n"          // clear of the water itself
"    if (a.z > -0.3) return sky;\n"
"    vec3 b = a + d * (d.z > 0.0 ? min(800.0, -0.8 * a.z / d.z) : 800.0);\n" // never past the camera
"    vec2 from = uSeenProj.xy * a.xy / -a.z - uSeenProj.zw, way = uSeenProj.xy * b.xy / -b.z - uSeenProj.zw - from;\n"
"    way = mix(vec2(-1.0), vec2(1.0), greaterThanEqual(way, vec2(0.0))) * max(abs(way), vec2(1e-6));\n"
"    vec2 room = (sign(way) - from) / way;\n"  // how far to the edge of the screen
"    float most = min(1.0, min(room.x, room.y)), last = -a.z;\n"
"    if (most <= 0.0) return sky;\n"
"    vec2 near = vec2(-1.0 / a.z, -1.0 / b.z), at;\n"
"    float before = 0.0;\n"
"    for (int i = 0; i < 48; ++i) {\n"         // nearly even steps on the screen
"        float f = most * pow((float(i) + start) / 48.0, 1.3);\n"
"        at = from + way * f;\n"
"        float ray = 1.0 / mix(near.x, near.y, f);\n"
"        float behind = ray - 1.0 / (uSeenDist.x * textureLod(uSeenDepth, (at * 0.5 + 0.5) * uSeenVp.xy + uSeenVp.zw, 0.0).r + uSeenDist.y);\n"
"        if (behind > 0.0 && behind < ray - last + 0.5 + 0.05 * ray) {\n"
"            float lo = before, hi = f;\n"
"            for (int k = 0; k < 5; ++k) {\n"
"                float mid = 0.5 * (lo + hi);\n"
"                vec2 there = from + way * mid;\n"
"                float gap = 1.0 / mix(near.x, near.y, mid) - 1.0 / (uSeenDist.x * textureLod(uSeenDepth, (there * 0.5 + 0.5) * uSeenVp.xy + uSeenVp.zw, 0.0).r + uSeenDist.y);\n"
"                if (gap > 0.0) { hi = mid; at = there; behind = gap; } else lo = mid;\n"
"            }\n"
"            vec2 rim = smoothstep(vec2(0.8), vec2(1.0), abs(at));\n"
"            // The ground beside the water shows shade: its picture holds the water's own colour, again and again.\n"
"            float met = 1.0 / mix(near.x, near.y, hi), clear = d.z < -0.05 ? smoothstep(1.0, 4.0, (met + a.z) / -d.z) : 1.0;\n"
"            vec3 there3 = textureLod(uSeen, (at * 0.5 + 0.5) * uSeenVp.xy + uSeenVp.zw, 0.0).rgb;\n"
"            float sure = 0.8 * (1.0 - smoothstep(0.5, 1.0, behind / (0.5 + 0.05 * met))) * (1.0 - max(rim.x, rim.y));\n"
"            return mix(sky, mix(0.45 * sky, there3, clear), sure);\n"
"        }\n"
"        last = ray;\n"
"        before = f;\n"
"    }\n"
"    return sky;\n"
"}\n"
"// What a wet surface reflects, over its finished light: a thin film, more on bare and smooth ones (soil), and puddles.\n"
"// N, up: the surface's normal and the world's up, eye space; at: metres along it; day: how much of the sky it sees.\n"
"void wetShine(inout vec3 col, vec3 eye, vec3 N, vec3 up, vec2 at, float wet, float soil, float puddle, float day, bool hasSky) {\n"
"    float dist = length(eye);\n"
"    vec3 V = -eye / max(dist, 1e-3), lean = vec3(0.0);\n"
"    if (puddle > 0.01 && dist < 30.0) lean = mat3(gl_ModelViewMatrix) * vec3(wetRings(at) * (0.22 * puddle * (1.0 - dist / 30.0)), 0.0);\n"
"    N = normalize(N + lean);\n" // a puddle lies along the ground: a level mirror on a slope would show the slope itself
"    float facing = 1.0 - clamp(dot(N, V), 0.0, 1.0), f2 = facing * facing, f5 = f2 * f2 * facing;\n"
"    float film = wet * mix(0.35, 1.0, soil) * min(0.02 + 0.40 * f5, 0.20) * (1.0 - 0.7 * smoothstep(40.0, 200.0, dist));\n"
"    float pool = min(0.18 + 0.82 * f2 * facing, 0.75) * (1.0 - 0.5 * smoothstep(60.0, 250.0, dist));\n"
"    vec3 R = reflect(-V, N), sky = uHazeColor;\n"
"    R += up * max(0.03 - dot(R, up), 0.0);\n"
"    if (hasSky) {\n"
"        vec4 clip = gl_ProjectionMatrix * vec4(R, 0.0);\n"
"        vec2 uv = clip.w > 1e-3 ? clip.xy / clip.w * 0.5 + 0.5 : vec2(0.5, 2.0), seen = clamp(uv, vec2(0.02), vec2(0.98, 0.95));\n"
"        float off = clamp(3.0 * length(uv - seen), 0.0, 1.0);\n"
"        sky = mix(textureLod(uSkyTex, seen, mix(4.5, 0.5, puddle)).rgb, textureLod(uSkyTex, vec2(0.5, 0.84), 6.0).rgb, off);\n"
"    }\n"
"    sky *= day;\n"
"    float shows = smoothstep(0.21, 0.29, pool * puddle);\n" // seen from above it is too faint to be worth its time
"    if (shows > 0.0) {\n" // hills and buildings; two rays, for softer edges
"        float start = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
"        R = normalize(R);\n"
"        sky = mix(sky, 0.5 * (wetMirror(eye, R, sky, start) + wetMirror(eye, R, sky, fract(start + 0.5))), shows);\n"
"    }\n"
"    col = mix(col, sky, mix(film, pool, puddle));\n"
"}\n"
"// How thick snow lies, 0..1: uneven, with a few bare spots. at: metres. Each layer is turned, so no squares show.\n"
"float snowPatches(vec2 at) {\n"
"    const mat2 turn = mat2(0.8, 0.6, -0.6, 0.8);\n"
"    vec2 b = turn * at, c = turn * b;\n"
"    return smoothstep(0.18, 0.58, 0.5 * wetNoise(at / 4.1) + 0.3 * wetNoise(b / 1.3) + 0.2 * wetNoise(c / 0.31));\n"
"}\n"
"const vec3 SNOW = vec3(0.92, 0.94, 0.97);\n"
"\n";

static const char* TERRAIN_MAIN_SRC =
"// Exact top-down GFXBitmap UV mapping verified against Tribes 1.40 0x00576a40 for all 8 orientations.\n"
"vec2 authoredTileUv(vec2 cellUv, int orient) {\n"
"    float u = cellUv.x;\n"
"    float v = 1.0 - cellUv.y;\n"
"    if ((orient & 1) != 0) { float t = u; u = v; v = 1.0 - t; }\n"
"    if ((orient & 4) != 0) { v = 1.0 - v; }\n"
"    if ((orient & 2) != 0) { u = 1.0 - u; }\n"
"    return vec2(u, v);\n"
"}\n"
"\n"
"// Continuous derivative transform matching authoredTileUv (eliminates cell-border mip spikes).\n"
"vec2 authoredTileGrad(vec2 dGrid, int orient) {\n"
"    float du = dGrid.x;\n"
"    float dv = -dGrid.y;\n"
"    if ((orient & 1) != 0) { float t = du; du = dv; dv = -t; }\n"
"    if ((orient & 4) != 0) { dv = -dv; }\n"
"    if ((orient & 2) != 0) { du = -du; }\n"
"    return vec2(du, dv);\n"
"}\n"
"\n"
"vec3 physTypeColor(int fType) {\n"
"    if (fType == 13) return vec3(0.20, 0.72, 0.28); // SoftEarth (0.60)\n"
"    if (fType == 10) return vec3(0.95, 0.70, 0.14); // Sand (0.20)\n"
"    if (fType == 14) return vec3(0.92, 0.20, 0.62); // PackedEarth (0.90)\n"
"    if (fType == 1)  return vec3(0.18, 0.82, 0.90); // Concrete (0.80)\n"
"    if (fType == 12) return vec3(0.32, 0.48, 0.88); // Stone (1.30)\n"
"    if (fType == 8)  return vec3(0.90, 0.94, 0.98); // Snow (0.40)\n"
"    if (fType == 9)  return vec3(0.55, 0.90, 1.00); // Ice (1.20)\n"
"    if (fType == 11) return vec3(0.55, 0.34, 0.18); // Mud (0.20)\n"
"    return vec3(0.68, 0.35, 0.90);\n"
"}\n"
"\n"
"vec3 elasticityColor(float e) {\n"
"    float t = clamp((e - 0.15) / 0.85, 0.0, 1.0);\n"
"    vec3 c0 = vec3(0.12, 0.32, 0.92);\n"
"    vec3 c1 = vec3(0.18, 0.80, 0.38);\n"
"    vec3 c2 = vec3(0.98, 0.82, 0.14);\n"
"    vec3 c3 = vec3(0.96, 0.20, 0.18);\n"
"    if (t < 0.45) return mix(c0, c1, t / 0.45);\n"
"    if (t < 0.75) return mix(c1, c2, (t - 0.45) / 0.30);\n"
"    return mix(c2, c3, (t - 0.75) / 0.25);\n"
"}\n"
"\n"
"// Smooth per-pixel archetype weights (grass, sand, path, concrete) for world-space micro-detail.\n"
"vec4 classifyDetailWeights(vec3 alb, int fType, int tileClass) {\n"
"    float cmax = max(alb.r, max(alb.g, alb.b));\n"
"    float cmin = min(alb.r, min(alb.g, alb.b));\n"
"    float chroma = cmax - cmin;\n"
"    float wConc = (1.0 - smoothstep(0.055, 0.135, chroma)) * (fType == 1 || fType == 12 || chroma < 0.07 ? 1.0 : 0.0);\n"
"    float rg = alb.r - alb.g;\n"
"    float rb = alb.r - alb.b;\n"
"    float nonGreenWarm = smoothstep(0.025, 0.065, rg) * smoothstep(0.04, 0.10, rb);\n"
"    float warmEarth = smoothstep(0.08, 0.20, rg + (alb.b - 0.28) * 0.35);\n"
"    if (fType == 1 || fType == 10 || fType == 11 || fType == 12 || fType == 13 || fType == 14) {\n"
"        warmEarth = max(warmEarth, nonGreenWarm);\n"
"    }\n"
"    if (fType == 12) {\n"
"        // Stone / desert canyon bedrock & alpine scree: mineral grain, never grass blades.\n"
"        wConc = max(wConc, 0.55 * nonGreenWarm);\n"
"    }\n"
"    float isPathHue = smoothstep(0.16, 0.26, rg) * smoothstep(0.28, 0.38, rb);\n"
"    float pathBias = (tileClass == 2 || fType == 14 || fType == 12) ? 1.0 : 0.0;\n"
"    float wPath = warmEarth * max(isPathHue, pathBias * smoothstep(0.04, 0.14, rg));\n"
"    float wSand = max(warmEarth - wPath, 0.0);\n"
"    float wGrass = max(1.0 - warmEarth, 0.0);\n"
"    vec4 w = vec4(wGrass, wSand, wPath, 0.0) * (1.0 - wConc) + vec4(0.0, 0.0, 0.0, wConc);\n"
"    float s = w.x + w.y + w.z + w.w;\n"
"    return (s > 1e-4) ? (w / s) : vec4(1.0, 0.0, 0.0, 0.0);\n"
"}\n"
"\n"
"// Sample one terrain cell's albedo + world-XY normal/roughness/AO with seamless extrapolation\n"
"// across natural-terrain 8m cell borders (periodic wrap on base tiles, mirror on transition tiles).\n"
"void sampleCellPbr(ivec2 cCell, vec2 cLocalUv, vec2 dGridX, vec2 dGridY, bool wantNrm, bool isNeighbor,\n"
"                   out vec3 outAlb, out vec2 outNrmXY, out float outRough, out float outAO, out bool outNatural) {\n"
"    vec4 mm = texelFetch(uMatMap, cCell & 255, 0);\n"
"    int cOrient = int(floor(mm.r * 255.0 + 0.5)) & 7;\n"
"    int cMatIdx = int(floor(mm.g * 255.0 + 0.5));\n"
"    int cSlice = clamp(int(floor(mm.b * 255.0 + 0.5)), 0, max(uTileSliceCount - 1, 0));\n"
"    vec4 lut = texelFetch(uPhysLut, ivec2(cMatIdx, 0), 0);\n"
"    int cFType = int(floor(lut.r * 255.0 + 0.5));\n"
"    int cClass = int(floor(lut.a * 255.0 + 0.5));\n"
"    outNatural = (cClass <= 1 && cFType != 1);\n"
"    vec2 rawUv = authoredTileUv(cLocalUv, cOrient);\n"
"    vec2 uv = rawUv;\n"
"    vec2 nFlip = vec2(1.0);\n"
"    if (isNeighbor) {\n"
"        if (cClass == 0) {\n"
"            uv = fract(rawUv);\n"
"        } else {\n"
"            uv = vec2(1.0) - abs(vec2(1.0) - mod(rawUv, 2.0));\n"
"            if (rawUv.x < 0.0 || rawUv.x > 1.0) nFlip.x = -1.0;\n"
"            if (rawUv.y < 0.0 || rawUv.y > 1.0) nFlip.y = -1.0;\n"
"        }\n"
"    }\n"
"    vec2 duvX = authoredTileGrad(dGridX, cOrient);\n"
"    vec2 duvY = authoredTileGrad(dGridY, cOrient);\n"
"    vec2 sDuvX = duvX;\n"
"    vec2 sDuvY = duvY;\n"
"    if (uPicmip > 0.001) {\n"
"        float tileTexW = max(float(textureSize(uTileArray, 0).x), 1.0);\n"
"        float minStep = exp2(clamp(uPicmip, 0.0, 9.0)) / tileTexW;\n"
"        float lenX = length(sDuvX);\n"
"        float lenY = length(sDuvY);\n"
"        if (lenX < minStep) sDuvX = (lenX > 1e-6) ? (sDuvX * (minStep / lenX)) : vec2(minStep, 0.0);\n"
"        if (lenY < minStep) sDuvY = (lenY > 1e-6) ? (sDuvY * (minStep / lenY)) : vec2(0.0, minStep);\n"
"    }\n"
"    outAlb = textureGrad(uTileArray, vec3(uv, float(cSlice)), sDuvX, sDuvY).rgb;\n"
"    outNrmXY = vec2(0.0);\n"
"    outRough = 0.86;\n"
"    outAO = 0.94;\n"
"    if (wantNrm && uHasNormalArray != 0) {\n"
"        vec4 ns = textureGrad(uNormalArray, vec3(uv, float(cSlice)), duvX, duvY);\n"
"        vec2 nTex = (ns.rg * 2.0 - 1.0) * nFlip;\n"
"        vec2 jX = authoredTileGrad(vec2(1.0, 0.0), cOrient);\n"
"        vec2 jY = authoredTileGrad(vec2(0.0, 1.0), cOrient);\n"
"        outNrmXY = vec2(dot(nTex, jX), dot(nTex, jY));\n"
"        outRough = ns.b;\n"
"        outAO = ns.a;\n"
"    }\n"
"}\n"
"\n"
"void main() {\n"
"    vec2 grid = vLocalPos.xy / max(uSquareSize, 0.001);\n"
"    vec2 dGridX = dFdx(grid);\n"
"    vec2 dGridY = dFdy(grid);\n"
"    ivec2 cell = ivec2(floor(grid)) & 255;\n"
"    vec2 cellUv = fract(grid);\n"
"\n"
"    vec4 mm = texelFetch(uMatMap, cell, 0);\n"
"    int flags = int(floor(mm.r * 255.0 + 0.5));\n"
"    int matIdx = int(floor(mm.g * 255.0 + 0.5));\n"
"    int denseSlice = int(floor(mm.b * 255.0 + 0.5));\n"
"    int orient = flags & 7;\n"
"\n"
"    vec4 lut = texelFetch(uPhysLut, ivec2(matIdx, 0), 0);\n"
"    int fType = int(floor(lut.r * 255.0 + 0.5));\n"
"    float elasticity = lut.g * 2.0;\n"
"    int tileClass = int(floor(lut.a * 255.0 + 0.5));\n"
"\n"
"    // Mode 5: Remaster Pipeline (Step 2 Albedo + Step 3 World Detail + Step 4 Normals/Roughness/Lighting)\n"
"    if (uMode == 5) {\n"
"        if (uHasTileArray == 0 || uTileSliceCount <= 0) discard;\n"
"        // The haze bank (uMist) is drawn in the fog colour alone: skip the surface it never shows.\n"
"        vec3 col = vec3(0.0);\n"
"        vec3 dynAdd = vec3(0.0);\n"   // what the moving lights add, for the bloom mark at the end
"        if (uMist == 0) {\n"
"        bool wantNrm = (uNormalStrength > 0.001 || uLightingStrength > 0.001) && (uHasNormalArray != 0);\n"
"        vec3 albedo;\n"
"        vec2 baseNrmXY;\n"
"        float baseRough;\n"
"        float baseAO;\n"
"        bool nat00;\n"
"        sampleCellPbr(cell, cellUv, dGridX, dGridY, wantNrm, false, albedo, baseNrmXY, baseRough, baseAO, nat00);\n"
"\n"
"        // C1 cross-cell natural-terrain seam feathering across 8m square borders & 4-tile corners:\n"
"        // Eliminates close-up 1st-person rotation/variant seams on high-relief rock/clay/grass while\n"
"        // keeping roads, concrete pads, logos, and tile interiors 100% razor-sharp & untouched.\n"
"        // Fast-path skips anisotropic neighbor fetches whenever an identical seamless base tile borders itself.\n"
"        // Picmip flattens each tile towards one colour, so there is no texture seam left to hide and the\n"
"        // blend only smears grass into dirt across every border near the camera. Fade it out with picmip.\n"
"        float featherAmt = 1.0 - smoothstep(2.0, 6.0, uPicmip);\n"
"        if (nat00 && vViewDist < 70.0 && featherAmt > 0.001) {\n"
"            const float B = 0.12;\n"
"            float dx = min(cellUv.x, 1.0 - cellUv.x);\n"
"            float dy = min(cellUv.y, 1.0 - cellUv.y);\n"
"            float bx = (dx < B) ? (0.5 * featherAmt * (1.0 - smoothstep(0.0, B, dx))) : 0.0;\n"
"            float by = (dy < B) ? (0.5 * featherAmt * (1.0 - smoothstep(0.0, B, dy))) : 0.0;\n"
"            if (bx > 0.001 || by > 0.001) {\n"
"                int sx = (cellUv.x < 0.5) ? -1 : 1;\n"
"                int sy = (cellUv.y < 0.5) ? -1 : 1;\n"
"                bool wantNbrNrm = wantNrm && (vViewDist < 55.0);\n"
"                float wSelf = (1.0 - bx) * (1.0 - by);\n"
"                vec3 accAlb = vec3(0.0);\n"
"                vec2 accNrm = vec2(0.0);\n"
"                float accRough = 0.0;\n"
"                float accAO = 0.0;\n"
"                float wNbr = 0.0;\n"
"                if (bx > 0.001) {\n"
"                    ivec2 nc = cell + ivec2(sx, 0);\n"
"                    vec4 nmm = texelFetch(uMatMap, nc & 255, 0);\n"
"                    int nOrient = int(floor(nmm.r * 255.0 + 0.5)) & 7;\n"
"                    int nMatIdx = int(floor(nmm.g * 255.0 + 0.5));\n"
"                    if (tileClass == 0 && nMatIdx == matIdx && nOrient == orient) {\n"
"                        wSelf += bx * (1.0 - by);\n"
"                    } else {\n"
"                        vec3 a10; vec2 n10; float r10, o10; bool nat10;\n"
"                        sampleCellPbr(nc, cellUv - vec2(float(sx), 0.0), dGridX, dGridY, wantNbrNrm, true, a10, n10, r10, o10, nat10);\n"
"                        if (nat10) {\n"
"                            float sim = 1.0 - smoothstep(0.18, 0.40, length(a10 - albedo));\n"
"                            float w10 = bx * (1.0 - by) * sim;\n"
"                            accAlb += a10 * w10; accNrm += n10 * w10; accRough += r10 * w10; accAO += o10 * w10; wNbr += w10;\n"
"                        }\n"
"                    }\n"
"                }\n"
"                if (by > 0.001) {\n"
"                    ivec2 nc = cell + ivec2(0, sy);\n"
"                    vec4 nmm = texelFetch(uMatMap, nc & 255, 0);\n"
"                    int nOrient = int(floor(nmm.r * 255.0 + 0.5)) & 7;\n"
"                    int nMatIdx = int(floor(nmm.g * 255.0 + 0.5));\n"
"                    if (tileClass == 0 && nMatIdx == matIdx && nOrient == orient) {\n"
"                        wSelf += (1.0 - bx) * by;\n"
"                    } else {\n"
"                        vec3 a01; vec2 n01; float r01, o01; bool nat01;\n"
"                        sampleCellPbr(nc, cellUv - vec2(0.0, float(sy)), dGridX, dGridY, wantNbrNrm, true, a01, n01, r01, o01, nat01);\n"
"                        if (nat01) {\n"
"                            float sim = 1.0 - smoothstep(0.18, 0.40, length(a01 - albedo));\n"
"                            float w01 = (1.0 - bx) * by * sim;\n"
"                            accAlb += a01 * w01; accNrm += n01 * w01; accRough += r01 * w01; accAO += o01 * w01; wNbr += w01;\n"
"                        }\n"
"                    }\n"
"                }\n"
"                if (bx > 0.001 && by > 0.001) {\n"
"                    ivec2 nc = cell + ivec2(sx, sy);\n"
"                    vec4 nmm = texelFetch(uMatMap, nc & 255, 0);\n"
"                    int nOrient = int(floor(nmm.r * 255.0 + 0.5)) & 7;\n"
"                    int nMatIdx = int(floor(nmm.g * 255.0 + 0.5));\n"
"                    if (tileClass == 0 && nMatIdx == matIdx && nOrient == orient) {\n"
"                        wSelf += bx * by;\n"
"                    } else {\n"
"                        vec3 a11; vec2 n11; float r11, o11; bool nat11;\n"
"                        sampleCellPbr(nc, cellUv - vec2(float(sx), float(sy)), dGridX, dGridY, wantNbrNrm, true, a11, n11, r11, o11, nat11);\n"
"                        if (nat11) {\n"
"                            float sim = 1.0 - smoothstep(0.18, 0.40, length(a11 - albedo));\n"
"                            float w11 = bx * by * sim;\n"
"                            accAlb += a11 * w11; accNrm += n11 * w11; accRough += r11 * w11; accAO += o11 * w11; wNbr += w11;\n"
"                        }\n"
"                    }\n"
"                }\n"
"                if (wNbr > 1e-5) {\n"
"                    float invW = 1.0 / max(wSelf + wNbr, 1e-4);\n"
"                    albedo = (albedo * wSelf + accAlb) * invW;\n"
"                    baseNrmXY = (baseNrmXY * wSelf + accNrm) * invW;\n"
"                    baseRough = (baseRough * wSelf + accRough) * invW;\n"
"                    baseAO = (baseAO * wSelf + accAO) * invW;\n"
"                }\n"
"            }\n"
"        }\n"
"        // Exact Tribes 1.40 lightmap UV (0x005755b0: (grid + 0.5) / 256.0) + display-space base.\n"
"        vec3 light = texture(uLightMap, (grid + 0.5) / 256.0).rgb;\n"
"        // Soft height-grid hill shadows (computed once per map/sun). Applied softly so already-dark\n"
"        // baked valleys are not crushed, and before sky tint so shadows take the sky's ambient hue.\n"
"        float hillVis = 1.0;\n"
"        if (uHasHillShadow != 0 && uHillShadow > 0.001) {\n"
"            hillVis = texture(uHillShadowTex, (grid * 2.0 + 0.5) / 512.0).r;\n"
"            float lmHillLum = dot(light, vec3(0.299, 0.587, 0.114));\n"
"            float litArea = smoothstep(0.18, 0.58, lmHillLum);\n"
"            light *= mix(1.0, mix(0.42, 1.0, hillVis), clamp(uHillShadow, 0.0, 1.0) * litArea);\n"
"        }\n"
"        // Sky-driven sun/ambient colour (capped <= map brightness on CPU; 1,1,1 when map's own).\n"
"        // Applied before dynAdd so moving flag/disc lights still stand out in dusk and night skies.\n"
"        {\n"
"            float lmBaseLum = dot(light, vec3(0.299, 0.587, 0.114));\n"
"            float lmSunF = smoothstep(0.18, 0.62, lmBaseLum);\n"
"            light *= mix(uSkyAmbMul, uSkySunMul, lmSunF);\n"
"        }\n"
"        // Dynamic lights as the engine adds them to its lightmap copy (0x005742c0): colour * (1 - d^2/r^2), clamped.\n"
"        for (int i = 0; i < uDynCount; ++i) {\n"
"            vec3 d = vLocalPos - uDynPos[i].xyz;\n"
"            dynAdd += uDynCol[i].rgb * max(1.0 - dot(d, d) / uDynPos[i].w, 0.0);\n"
"        }\n"
"        light = min(light + dynAdd, vec3(1.0));\n"
"        if (abs(uSaturation - 1.0) > 0.001) {\n"
"            float aLum = dot(albedo, vec3(0.299, 0.587, 0.114));\n"
"            albedo = clamp(mix(vec3(aLum), albedo, clamp(uSaturation, 0.0, 2.0)), 0.0, 1.0);\n"
"        }\n"
"        if (uShadowLift > 0.001) {\n"
"            float lift = clamp(uShadowLift, 0.0, 1.0);\n"
"            albedo = mix(albedo, vec3(0.68), lift * 0.18);\n"
"            light = mix(light, mix(vec3(0.42), vec3(0.92), light), lift);\n"
"        }\n"
"\n"
"        // Step 3: Linear-energy-neutral continuous world-space micro-detail (zero close-range brightness ring).\n"
"        vec2 detNrmWorld = vec2(0.0);\n"
"        float detRoughDelta = 0.0;\n"
"        float detailFade = 1.0 - smoothstep(6.0, 55.0, vViewDist);\n"
"        if (uHasDetailArray != 0 && uDetailStrength > 0.001 && detailFade > 0.005) {\n"
"            // 2.22m world repeat (incommensurate with 8.0m tile grid) with smooth trilinear+aniso filtering.\n"
"            vec2 detUv = vLocalPos.xy * 0.45;\n"
"            vec4 acc = vec4(0.0);\n"
"            float lumAlb = dot(albedo, vec3(0.299, 0.587, 0.114));\n"
"            float coolCyan = min(albedo.g, albedo.b) - albedo.r;\n"
"            float isSnowPx = (fType == 8 || fType == 9) ? smoothstep(0.55, 0.76, lumAlb) : (smoothstep(0.76, 0.86, lumAlb) * smoothstep(-0.02, 0.02, albedo.b - albedo.r));\n"
"            float isIcePx = ((fType == 9) ? 1.0 : 0.0) * smoothstep(0.015, 0.06, coolCyan);\n"
"            float wIceDet = (fType == 9) ? max(isIcePx, smoothstep(0.45, 0.75, lumAlb) * 0.75) : 0.0;\n"
"            float wSnowDet = max(isSnowPx - wIceDet, 0.0);\n"
"            float wCold = clamp(wSnowDet + wIceDet, 0.0, 1.0);\n"
"            if (wSnowDet > 0.01) acc += wSnowDet * texture(uDetailArray, vec3(detUv, 4.0));\n"
"            if (wIceDet > 0.01) acc += wIceDet * texture(uDetailArray, vec3(detUv, 5.0));\n"
"            if (wCold < 0.99) {\n"
"                vec4 dw = classifyDetailWeights(albedo, fType, tileClass) * (1.0 - wCold);\n"
"                if (dw.x > 0.01) acc += dw.x * texture(uDetailArray, vec3(detUv, 0.0));\n"
"                if (dw.y > 0.01) acc += dw.y * texture(uDetailArray, vec3(detUv, 1.0));\n"
"                if (dw.z > 0.01) acc += dw.z * texture(uDetailArray, vec3(detUv, 2.0));\n"
"                if (dw.w > 0.01) acc += dw.w * texture(uDetailArray, vec3(detUv, 3.0));\n"
"            }\n"
"            float detAmt = detailFade * uDetailStrength;\n"
"            // Apply detail modulation in linear light so average emitted luminance is 100% invariant with distance!\n"
"            // (a^2.2 * k)^(1/2.2) is a * k^(1/2.2): one power instead of six. 0.00187 is where 1e-6 of linear light ends.\n"
"            float detLin = clamp(1.0 + (acc.r - 0.5) * 0.40 * detAmt, 0.72, 1.28);\n"
"            albedo = max(max(albedo, vec3(1e-4)) * pow(detLin, 1.0 / 2.2), vec3(0.00187));\n"
"            detNrmWorld = (acc.gb - 0.5) * 2.0 * detAmt;\n"
"            detRoughDelta = (acc.a - 0.5) * 0.08 * detAmt;\n"
"        }\n"
"\n"
"        // Rain: soaked ground is darker and smoother, and level or hollow ground has puddles. What they reflect is added\n"
"        // after the lighting.\n"
"        float wet = uWet > 0.001 ? uWet * rainReach(vViewPos, 1.0, 1.0) : 0.0, puddle = 0.0, soil = 0.0;\n"
"        if (uWet < -0.001) {\n" // fresh snow on what is not white already
"            float up = vNormal.z * inversesqrt(max(dot(vNormal, vNormal), 1e-8));\n"
"            float white = smoothstep(0.30, 0.60, min(albedo.r, min(albedo.g, albedo.b)));\n"
"            float lies = -uWet * rainReach(vViewPos, 1.0, 1.0) * smoothstep(0.75, 0.95, up) * snowPatches(vLocalPos.xy);\n"
"            albedo = mix(albedo, SNOW, 0.6 * lies * (1.0 - white));\n"
"        }\n"
"        if (wet > 0.001) {\n"
"            bool cold = fType == 8 || fType == 9;\n"
"            if (cold) wet *= 0.4;\n"
"            soil = smoothstep(-0.02, 0.10, albedo.r - albedo.g);\n" // bare earth soaks darker and shines more than grass
"            float up = vNormal.z * inversesqrt(max(dot(vNormal, vNormal), 1e-8));\n"
"            float pool = 0.65 * wetNoise(vLocalPos.xy / 6.0) + 0.35 * wetNoise(vLocalPos.xy / 1.7) + 0.6 * (1.0 - vOcc) + 0.5 * (0.94 - baseAO) + 0.10 * soil - 0.05;\n"
"            if (!cold) puddle = wet * smoothstep(0.61, 0.65, pool) * smoothstep(0.985, 0.996, up);\n"
"            albedo *= 1.0 - mix(0.26, 0.38, soil) * wet;\n"
"            albedo = mix(albedo, 0.45 * albedo + vec3(0.095, 0.080, 0.064), puddle);\n" // muddy water over it
"        }\n"
"\n"
"        // Step 4: Per-material normal map, roughness, micro-AO & exact zero-mean stock-anchored lighting.\n"
"        col = albedo * light;\n"
"        if (uNormalStrength > 0.001 || uLightingStrength > 0.001) {\n"
"            float nLen2 = dot(vNormal, vNormal);\n"
"            vec3 Nmacro = (nLen2 > 1e-8) ? (vNormal * inversesqrt(nLen2)) : vec3(0.0, 0.0, 1.0);\n"
"            vec3 tRaw = vec3(1.0, 0.0, 0.0) - Nmacro * Nmacro.x;\n"
"            vec3 T = (dot(tRaw, tRaw) > 1e-6) ? normalize(tRaw) : vec3(0.0, 1.0, 0.0);\n"
"            vec3 B = normalize(cross(Nmacro, T));\n"
"\n"
"            vec2 nWorldXY = baseNrmXY;\n"
"            float rough = clamp((baseRough + detRoughDelta) * (1.0 - 0.35 * wet), 0.25, 0.98);\n"
"            float microAO = baseAO;\n"
"\n"
"            // Gently taper high-freq normal amplitude at extreme distance so hazy ridges stay silky smooth.\n"
"            float nrmDistFade = mix(0.35, 1.0, 1.0 - smoothstep(45.0, 150.0, vViewDist));\n"
"            vec2 nTotal = (nWorldXY + detNrmWorld * 0.20) * (0.85 * uNormalStrength * nrmDistFade * (1.0 - puddle));\n"
"            vec3 N = normalize(Nmacro + T * nTotal.x + B * nTotal.y);\n"
"\n"
"            float lLen2 = dot(uSunDir, uSunDir);\n"
"            vec3 L = (lLen2 > 1e-8) ? (uSunDir * inversesqrt(lLen2)) : vec3(0.0, 0.0, 1.0);\n"
"            float vLen2 = dot(vViewDirLocal, vViewDirLocal);\n"
"            vec3 V = (vLen2 > 1e-8) ? (vViewDirLocal * inversesqrt(vLen2)) : vec3(0.0, 0.0, 1.0);\n"
"            vec3 lv = L + V;\n"
"            vec3 H = (dot(lv, lv) > 1e-6) ? normalize(lv) : Nmacro;\n"
"\n"
"            float lmLum = dot(light, vec3(0.299, 0.587, 0.114));\n"
"            float sunVis = smoothstep(0.20, 0.65, lmLum) * mix(1.0, hillVis, clamp(uHillShadow, 0.0, 1.0));\n"
"            float ndlMacro = max(dot(Nmacro, L), 0.0);\n"
"\n"
"            // Strictly zero-mean tangent-plane micro-relief in linear light:\n"
"            // preserves exact macro slope brightness & hue at ALL distances and preset strengths!\n"
"            float microDot = (dot(T, L) * nTotal.x + dot(B, L) * nTotal.y) * inversesqrt(1.0 + 0.35 * dot(nTotal, nTotal));\n"
"            float bumpLin = clamp(1.0 + microDot * 1.75 * sunVis, 0.45, 1.65);\n"
"\n"
"            // Subtle micro-AO crevice depth (centered at 0.94 so average brightness stays locked).\n"
"            float aoFactor = mix(1.0, clamp(microAO / 0.94, 0.74, 1.08), clamp(uLightingStrength, 0.0, 1.5) * 0.80);\n"
"\n"
"            // Roughness-gated mineral specular: zero plastic glare/blueish cast on matte grass (rough >= 0.80);\n"
"            // restrained warm sunlit glint only on smoother sand, compacted dirt & concrete.\n"
"            float gloss = clamp(1.0 - rough, 0.0, 1.0);\n"
"            float specMask = smoothstep(0.18, 0.52, gloss);\n"
"            float specPow = mix(18.0, 64.0, gloss * gloss);\n"
"            float ndh = clamp(dot(N, H), 0.0, 1.0);\n"
"            float f1 = clamp(1.0 - clamp(dot(Nmacro, V), 0.0, 1.0), 0.0, 1.0);\n"
"            float f2 = f1 * f1;\n"
"            float fresnel = f2 * f2 * f1;\n"
"            float specTerm = pow(max(ndh, 1e-6), specPow) * specMask * (0.095 * gloss * gloss) * (0.55 + 0.45 * fresnel);\n"
"            specTerm *= sunVis * smoothstep(0.05, 0.25, ndlMacro) * uLightingStrength;\n"
"\n"
"            // The relief scales linear light, by one power as above.\n"
"            vec3 litCol = max(albedo * light * (aoFactor * pow(bumpLin, 1.0 / 2.2)), vec3(0.00187));\n"
"            float sunMax = max(uSkySunMul.r, max(uSkySunMul.g, uSkySunMul.b));\n"
"            vec3 sunSpecTint = (sunMax > 0.05) ? (uSkySunMul / sunMax) : vec3(1.0);\n"
"            vec3 specBase = ((fType == 8 || fType == 9) ? vec3(0.92, 0.98, 1.05) : vec3(1.04, 0.97, 0.84))\n"
"                * mix(vec3(1.0), sunSpecTint, 0.65);\n"
"            vec3 specTint = mix(specBase, albedo * 1.35 + vec3(0.15), 0.40);\n"
"            col = litCol + specTint * specTerm;\n"
"        }\n"
"\n"
"        // The water on it reflects the sky: a little from above, much at a low angle. Where the view does not show that\n"
"        // part of the sky, its blurred colour. Far ground is all at a low angle, so there it fades.\n"
"        if (wet > 0.001) {\n"
"            mat3 mv = mat3(gl_ModelViewMatrix);\n"
"            vec3 Nw = mv * (normalize(vNormal) + vec3((baseNrmXY + detNrmWorld * 0.4) * (0.5 * (1.0 - puddle)), 0.0));\n"
"            float day = mix(0.45, 1.0, smoothstep(0.1, 0.6, dot(light, vec3(0.299, 0.587, 0.114))));\n" // dark hollows see less of it
"            wetShine(col, vViewPos, normalize(Nw), normalize(mv[2]), vLocalPos.xy, wet, soil, puddle, day, uHasSkyTex != 0);\n"
"        }\n"
"\n"
"        // Step 5a: Subtle macro terrain concavity/ridge occlusion (deepens valleys, lifts crests cleanly).\n"
"        if (uOcclusionStrength > 0.001) {\n"
"            float macroOcc = mix(1.0, clamp(vOcc, 0.78, 1.07), clamp(uOcclusionStrength, 0.0, 2.0) * 0.85);\n"
"            col *= macroOcc;\n"
"        }\n"
"\n"
"        // Step 5a+: Optional competitive readability cues - flat polygon-face contrast,\n"
"        // bold crisp 8m square grid borders (matching competitive grid packs while keeping full\n"
"        // remastered terrain detail), and subtle inner triangle-fold diagonal creases.\n"
"        if (uFacetStrength > 0.001) {\n"
"            float nmLen2 = dot(vNormal, vNormal);\n"
"            vec3 Nmac = (nmLen2 > 1e-8) ? (vNormal * inversesqrt(nmLen2)) : vec3(0.0, 0.0, 1.0);\n"
"            vec3 fCross = cross(dFdx(vLocalPos), dFdy(vLocalPos));\n"
"            float fcLen2 = dot(fCross, fCross);\n"
"            vec3 Nface = (fcLen2 > 1e-12) ? (fCross * inversesqrt(fcLen2)) : Nmac;\n"
"            if (Nface.z < 0.0) Nface = -Nface;\n"
"            float lkLen2 = dot(uSunDir, uSunDir);\n"
"            vec3 Lkey = (lkLen2 > 1e-8) ? (uSunDir * inversesqrt(lkLen2)) : vec3(0.0, 0.0, 1.0);\n"
"            vec3 Lside = normalize(vec3(-Lkey.y, Lkey.x, 0.35));\n"
"            float fDelta = (dot(Nface, Lkey) - dot(Nmac, Lkey)) * 1.35 + (dot(Nface, Lside) - dot(Nmac, Lside)) * 0.90;\n"
"            float fSlope = (dot(Nface, Lkey) - 0.65) * 0.32 + (dot(Nface, Lside) - 0.32) * 0.18;\n"
"            float fMul = clamp(1.0 + (fDelta + fSlope) * 0.72 * clamp(uFacetStrength, 0.0, 2.0), 0.62, 1.42);\n"
"            col *= fMul;\n"
"        }\n"
"        if (uEdgeStrength > 0.001) {\n"
"            vec3 bfw = max(fwidth(vBary), vec3(1e-4));\n"
"            vec3 ed = vBary / bfw;\n"
"            float edgeLine = 1.0 - smoothstep(0.0, 1.35, min(ed.x, min(ed.y, ed.z)));\n"
"            float maxFw = max(bfw.x, max(bfw.y, bfw.z));\n"
"            float edgeFade = (1.0 - smoothstep(0.055, 0.20, maxFw)) * (1.0 - smoothstep(140.0, 260.0, vViewDist));\n"
"            col = mix(col, vec3(0.02, 0.02, 0.025), edgeLine * edgeFade * clamp(uEdgeStrength * 0.36, 0.0, 0.85));\n"
"        }\n"
"        if (uPolyGridStrength > 0.001) {\n"
"            // Analytic world-space pristine 8m square grid (exact box-filter coverage AA):\n"
"            // Bold solid black border (~14cm) up close like competitive bordered tiles; naturally tapers\n"
"            // into delicate proportional lines at mid-range without thickening into dark graph paper!\n"
"            vec2 fwUV = max(fwidth(grid) * 2.0, vec2(1e-4));\n"
"            float lineW = clamp(0.018 * uPolyGridStrength, 0.004, 0.055);\n"
"            vec2 drawW = clamp(vec2(lineW), fwUV, vec2(0.5));\n"
"            vec2 gridUV = abs(fract(grid + 0.5) * 2.0 - 1.0);\n"
"            vec2 grid2 = vec2(1.0) - smoothstep(drawW - fwUV * 0.75, drawW + fwUV * 0.75, gridUV);\n"
"            grid2 *= pow(clamp(vec2(lineW) / drawW, vec2(1e-5), vec2(1.0)), vec2(0.72));\n"
"            grid2 = mix(grid2, vec2(0.0), smoothstep(vec2(0.16), vec2(0.48), fwUV));\n"
"            float sqLine = max(grid2.x, grid2.y);\n"
"            float gridOpacity = clamp(sqLine * 0.92, 0.0, 0.94);\n"
"            col = mix(col, vec3(0.02, 0.02, 0.025), gridOpacity);\n"
"        }\n"
"\n"
"        // Step 5b: Restrained sky-hemisphere ambient fill in shadows (strictly chroma-limited so\n"
"        // grass/sand/dirt stay immediately distinguishable even under strong purple/colored skies).\n"
"        if (uHasSkyTex != 0 && uSkyAmbient > 0.001) {\n"
"            float lmLum2 = dot(light, vec3(0.299, 0.587, 0.114));\n"
"            float shadowWeight = 1.0 - smoothstep(0.22, 0.70, lmLum2);\n"
"            vec3 skyAvg = textureLod(uSkyTex, vec2(0.5, 0.84), 6.0).rgb;\n"
"            float sLum = dot(skyAvg, vec3(0.299, 0.587, 0.114));\n"
"            vec3 skySoft = mix(vec3(max(sLum, 0.08)), skyAvg, 0.30);\n"
"            col += albedo * skySoft * (0.14 * shadowWeight * clamp(uSkyAmbient, 0.0, 1.0));\n"
"        }\n"
"        if (uWetDebug != 0 && uWet != 0.0) col = mix(vec3(1.0, 0.0, 0.0), col, rainReach(vViewPos, 1.0, 1.0));\n"
"        } // uMist == 0\n"
"\n"
"        // Step 5c: Two-layer per-pixel sky-blended fog:\n"
"        //   Uses exact per-pixel 2D horizontal distance (length(vViewDirLocal.xy)) against Tribes'\n"
"        //   live [hazeDist, visibleDist] with map-scaled Layer 1 valley mist, horizon-anchored\n"
"        //   scatter (never pulling bright overhead nebula clouds down onto mid-range hills), and\n"
"        //   a back-loaded far dissolve curve so tall mountains emerge cohesively instead of bottom-up.\n"
"        {\n"
"            float fragDist = length(vViewPos);\n"
"            float horizDist = length(vViewDirLocal.xy);\n"
"            float relHeight = -vViewDirLocal.z;\n"
"            float uLinear;\n"
"            float atmoStart = 65.0;\n"
"            float atmoEnd = 340.0;\n"
"            if (uVisDist > 1.0 && uVisDist > uHazeDist + 1.0) {\n"
"                float farSpan = uVisDist - uHazeDist;\n"
"                float clipMargin = min(clamp(farSpan * 0.08, 12.0, 32.0), farSpan * 0.20);\n"
"                float farEnd = max(uVisDist - clipMargin, uHazeDist + 8.0);\n"
"                // Use 2D horizontal distance (with 3D guard only near clip edge) so tall peaks\n"
"                // aren't penalized for elevation while far tiles still dissolve before culling.\n"
"                float dFog = max(horizDist, fragDist - 24.0);\n"
"                uLinear = clamp((dFog - uHazeDist) / max(farEnd - uHazeDist, 1.0), 0.0, 1.0);\n"
"                // Scale Layer 1 mist range to the map's actual visibleDistance (e.g. 300m on\n"
"                // DangerousCrossing vs 750m+ on open LT maps) so mountain bases share the same\n"
"                // gentle atmosphere as upper slopes.\n"
"                atmoStart = min(65.0, uVisDist * 0.15);\n"
"                atmoEnd = min(340.0, uVisDist * 0.62);\n"
"            } else {\n"
"                uLinear = 1.0 - clamp(vHaze, 0.0, 1.0);\n"
"            }\n"
"            // Smooth C1 front-biased Hermite curve: zero slope at BOTH uLinear=0 (no sharp fog-line\n"
"            // kink at hazeDist) AND uLinear=1 (ultra-soft emergence at farEnd, hiding Tribes' coarse\n"
"            // visibleDistance clip sphere instead of creating a steep pop-in cliff like u^3).\n"
"            float tH = uLinear * uLinear * (3.0 - 2.0 * uLinear);\n"
"            float farFog = tH * (1.5 - 0.5 * tH);\n"
"            // Layer 1: Ground-hugging atmospheric perspective & valley mist (thicker in valleys,\n"
"            // lighter on elevated crests so ridges rise cleanly out of the mist).\n"
"            float layer1 = 0.0;\n"
"            if (uAtmoFog > 0.001) {\n"
"                float distAtmo = smoothstep(atmoStart, max(atmoEnd, atmoStart + 1.0), horizDist);\n"
"                float rayEl = clamp(relHeight / max(fragDist, 1.0), -1.0, 1.0);\n"
"                float heightMod = mix(1.40, 0.50, smoothstep(-0.15, 0.14, rayEl));\n"
"                layer1 = clamp(distAtmo * heightMod * 0.20 * clamp(uAtmoFog, 0.0, 2.0), 0.0, 0.45);\n"
"            }\n"
"            // Both layers together are never clearer than the engine's own haze for this map\n"
"            // (vHaze: 1 = clear, 0 = fogged): (1 - layer1) * (1 - farFog) <= vHaze.\n"
"            farFog = max(farFog, 1.0 - clamp(vHaze, 0.0, 1.0) / (1.0 - layer1));\n"
"            vec3 atmoFogCol = uHazeColor;\n"
"            vec3 farFogCol = uHazeColor;\n"
"            // Six samples of the sky for the colour of the fog: not where there is none, which is nearly all the ground\n"
"            // that someone standing on it sees.\n"
"            if (uHasSkyTex != 0 && uSkyBlend > 0.001 && (layer1 > 0.0 || farFog > 0.0 || uMist != 0)) {\n"
"                float skyB = clamp(uSkyBlend, 0.0, 1.0);\n"
"                vec2 screenUv = clamp((gl_FragCoord.xy - uViewportOrigin) / max(uViewportSize, vec2(1.0)), 0.0, 1.0);\n"
"                vec3 rayLocal = -vViewDirLocal;\n"
"                // Project horizontal horizon along this pixel's azimuth to anchor Layer 1 mist to\n"
"                // the horizon band, while Layer 2 far dissolve (skyExactUv) samples the exact live\n"
"                // sky at screenUv.y directly behind each ridge even when pitched downward.\n"
"                float horizonUvY = 0.0;\n"
"                if (abs(gl_ProjectionMatrix[3][3]) < 0.5) {\n"
"                    vec4 clipH = gl_ModelViewProjectionMatrix * vec4(rayLocal.x, rayLocal.y, 0.0, 0.0);\n"
"                    if (clipH.w > 1e-4) {\n"
"                        horizonUvY = clamp((clipH.y / clipH.w) * 0.5 + 0.5, 0.0, 0.96);\n"
"                    } else {\n"
"                        horizonUvY = (rayLocal.z < 0.0) ? 0.96 : 0.02;\n"
"                    }\n"
"                }\n"
"                float safeY = clamp(max(screenUv.y, horizonUvY + 0.02), 0.02, 0.98);\n"
"                vec2 skyExactUv = vec2(screenUv.x, (uSkyClamp != 0) ? safeY : screenUv.y);\n"
"                // Anchor Layer 1 atmospheric mist tightly to the horizon band instead of sampling\n"
"                // bright high-overhead nebula/aurora clouds onto mid-distance mountain faces.\n"
"                float horizBandY = clamp(horizonUvY + 0.04, 0.04, 0.90);\n"
"                vec2 skyBroadUv = vec2(screenUv.x, mix(horizBandY, safeY, 0.35));\n"
"\n"
"                // Wide horizontal blur: one tap per column leaves vertical streaks in open haze.\n"
"                vec3 skyBroad = vec3(0.0);\n"
"                for (int i = -2; i <= 2; ++i)\n"
"                    skyBroad += textureLod(uSkyTex, skyBroadUv + vec2(float(i) * 0.06, 0.0), 4.0).rgb * (3.0 - abs(float(i))) / 9.0;\n"
"                float broadLum = dot(skyBroad, vec3(0.299, 0.587, 0.114));\n"
"                // Keep Layer 1 atmospheric mist grounded and softly desaturated so mid-range fog\n"
"                // never glows brighter/more neon than the terrain beneath a vibrant nebula sky.\n"
"                vec3 skyAtmo = mix(vec3(broadLum), skyBroad, 0.62) * mix(0.84, 1.0, smoothstep(0.45, 0.75, broadLum));\n"
"                skyAtmo = max(skyAtmo, vec3(0.015, 0.018, 0.028));\n"
"\n"
"                // Luminance-adapt bright daytime stock haze when rendered under a dark night sky\n"
"                // so daytime map fog never bleaches dark MarmaladeSkies ridges into gray cutouts.\n"
"                float stockLum = max(dot(uHazeColor, vec3(0.299, 0.587, 0.114)), 1e-4);\n"
"                float adaptW = smoothstep(0.0, 0.5, skyB);\n"
"                float targetLum = mix(stockLum, min(stockLum, broadLum * 1.15 + 0.02), adaptW);\n"
"                vec3 stockAdapted = uHazeColor * (targetLum / stockLum);\n"
"                atmoFogCol = mix(stockAdapted, skyAtmo, skyB);\n"
"\n"
"                // Layer 2 per-pixel sky dissolve feathers in across the outer horizon rim\n"
"                // (farFog 0.80..0.99, the same onset as structures) so a hill keeps its outline from\n"
"                // base to peak, never turning see-through under a tower that is still solid, and dissolves\n"
"                // seamlessly into exactly what is behind each ridge at the clip edge: the haze bank, which\n"
"                // is this same colour without the dissolve, or the sky above it.\n"
"                float dissolveT = (uMist != 0) ? 0.0 : smoothstep(0.80, 0.99, farFog);\n"
"                float exactLod = mix(3.2, 1.7, dissolveT);\n"
"                vec3 skyExact = textureLod(uSceneTex, skyExactUv, exactLod).rgb;\n"
"                float farSkyWeight = 1.0 - pow(1.0 - skyB, 1.0 + 3.0 * dissolveT);\n"
"                // Stock skies end in a flat band of the map's haze colour. Use that, not the clouds above it.\n"
"                vec3 farTargetCol = mix(mix(atmoFogCol, uHazeColor, uStockSky), skyExact, dissolveT);\n"
"                farFogCol = mix(mix(stockAdapted, uHazeColor, uStockSky), farTargetCol, farSkyWeight);\n"
"            }\n"
"            col = mix(col, atmoFogCol, layer1);\n"
"            // Layer 2: Far distance sky-dissolve fog (exact Beer-Lambert transmittance with Layer 1).\n"
"            col = (uMist != 0) ? farFogCol : mix(col, farFogCol, farFog);\n"
"        }\n"
"        float mistA = 1.0;\n"
"        if (uMist != 0) {\n"
"            mistA -= smoothstep(uMistFade.x, uMistFade.y, -vViewDirLocal.z * uVisDist / max(length(vViewDirLocal.xy), 1e-3));\n"
"            col += (fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5) / 255.0;\n" // dither: no bands
"        }\n"
"        // Bloom mark (alpha below 0.7, as buildings mark glow): as strong as the light the moving lights add, fading in haze.\n"
"        float mark = uMist == 0 ? clamp(dot(dynAdd, vec3(0.299, 0.587, 0.114)) * uDynBloom * clamp(vHaze, 0.0, 1.0), 0.0, 1.0) : 0.0;\n"
"        if (mark > 0.0) mistA = 0.7 * (1.0 - mark);\n"
"        fragColor = vec4(clamp(col, 0.0, 1.0), mistA);\n"
"        return;\n"
"    }\n"
"\n"
"    // Modes 1..4: Diagnostic Views\n"
"\n"
"    vec3 col = vec3(0.5);\n"
"    if (uMode == 1) {\n"
"        col = physTypeColor(fType);\n"
"        if (tileClass == 1) {\n"
"            float stripe = step(0.5, fract((cellUv.x + cellUv.y) * 4.0));\n"
"            col *= mix(0.84, 1.06, stripe);\n"
"        }\n"
"    } else if (uMode == 2) {\n"
"        col = elasticityColor(elasticity);\n"
"    } else if (uMode == 3) {\n"
"        int tier = int(floor(vTier + 0.5));\n"
"        if (tier == 0) col = vec3(0.18, 0.80, 0.30);\n"
"        else if (tier == 1) col = vec3(0.96, 0.62, 0.14);\n"
"        else col = vec3(0.92, 0.22, 0.22);\n"
"        if (tier == 1) col *= clamp(1.12 - vSqLevel * 0.09, 0.55, 1.05);\n"
"    } else {\n"
"        if (tileClass == 0) col = vec3(0.24, 0.56, 0.34);\n"
"        else if (tileClass == 1) col = vec3(0.94, 0.68, 0.18);\n"
"        else col = vec3(0.88, 0.24, 0.72);\n"
"        vec2 ouv = authoredTileUv(cellUv, orient);\n"
"        float d = length(ouv - vec2(0.22, 0.22));\n"
"        if (d < 0.08) col = vec3(1.0, 1.0, 1.0);\n"
"    }\n"
"\n"
"    vec3 dpx = dFdx(vLocalPos);\n"
"    vec3 dpy = dFdy(vLocalPos);\n"
"    vec3 dCross = cross(dpx, dpy);\n"
"    float dcLen2 = dot(dCross, dCross);\n"
"    vec3 nrm = (dcLen2 > 1e-12) ? (dCross * inversesqrt(dcLen2)) : vec3(0.0, 0.0, 1.0);\n"
"    if (nrm.z < 0.0) nrm = -nrm;\n"
"    float sun = clamp(dot(nrm, normalize(vec3(0.50, 0.35, 0.79))), 0.0, 1.0);\n"
"    float shade = mix(0.68, 1.12, sun);\n"
"    col *= mix(1.0, shade, clamp(uAlpha, 0.0, 1.0));\n"
"\n"
"    if (uShowGrid != 0) {\n"
"        vec2 fw = max(fwidth(grid), vec2(1e-4));\n"
"        vec2 edgeDist = min(cellUv, 1.0 - cellUv) / fw;\n"
"        float line = 1.0 - clamp(min(edgeDist.x, edgeDist.y) / 1.25, 0.0, 1.0);\n"
"        float gridFade = clamp(1.0 - max(fw.x, fw.y) * 2.5, 0.0, 1.0);\n"
"        col = mix(col, vec3(0.06, 0.06, 0.08), line * gridFade * 0.75);\n"
"    }\n"
"\n"
"    col = mix(uHazeColor, col, clamp(vHaze, 0.0, 1.0));\n"
"\n"
"    fragColor = vec4(col, clamp(uAlpha, 0.0, 1.0));\n"
"}\n";

// ---------------------------------------------------------------------------------------
// Runtime state & GL resources.

static int gMode = 5;          // 0=Stock, 1=PhysMat, 2=Elasticity, 3=LODTier, 4=Orient, 5=Remaster (auto-on)
static int gLastActiveMode = 5;
static float gAlpha = 0.55f;
static bool gShowGrid = true;
static float gAniso = 8.0f;
static bool gAnisoDirty = false;
static float gDetailStrength = 0.85f;
static float gNormalStrength = 0.95f;
static float gLightingStrength = 0.85f;
static const float kFallbackSunDir[3] = { -0.6124f, 0.3536f, 0.7071f }; // DangerousCrossing baked sun (az=60, inc=45)
static float gSunDir[3] = {}; // only used while a custom direction is set
static bool gCustomSunDirSet = false;
struct SkyLightingInfo {
	unsigned int size;
	int active;
	float sunDir[3];
	float sunColor[3];
	float ambientColor[3];
	float weight;
	int hasMapLight;
	float mapSunColor[3];
	float mapAmbientColor[3];
};
typedef int(__cdecl* GetMsLightingFn)(SkyLightingInfo* out);
static ULONGLONG gNextMsProbeMs = 0;
static bool gSkyLightActive = false;
static bool gSkySunValid = false;
static float gSkyLightSunDir[3] = {};
static float gSkyLightSunColor[3] = { 0.70f, 0.70f, 0.70f };
static float gSkyLightSunMul[3] = { 1.0f, 1.0f, 1.0f };
static float gSkyLightAmbMul[3] = { 1.0f, 1.0f, 1.0f };
static float gSkyLightWeight = 0.0f;
static LARGE_INTEGER gSkyLightTick = {};
static float gSkyBlend = 0.85f;
static bool gSkyClamp = false;
static float gAtmoFog = 1.00f;
static float gOcclusionStrength = 0.90f;
static float gSkyAmbient = 0.38f;
static float gFacetStrength = 0.0f;
static float gEdgeStrength = 0.0f;
static float gPolyGridStrength = 0.0f;
static float gPicmip = 0.0f;
static float gSaturation = 1.0f;
static float gShadowLift = 0.0f;
static bool gWorldHazeSync = true;
static bool gMist = true; // haze bank at the map's visibleDistance for terrain to emerge from (shows no terrain shape)
static float gSkyHorizAvg[3] = { 0.5f, 0.5f, 0.5f };
static bool gHasSkyAvg = false;
static float gStockSky = 0.0f; // eases to 1 while the sky below the horizon is the map's flat haze colour
static unsigned int gSkyAvgFrame = 0;
static LARGE_INTEGER gSkySnapFreq = {};
static LARGE_INTEGER gLastSkyBlitTick = {};
static LARGE_INTEGER gLastSkyPboTick = {};
static bool gSkyBlitValid = false;
static bool gSkyPboTimerInit = false;
static GLint gLastSkyVp[2] = { 0, 0 };
static GLuint gSkyPbo[2] = { 0, 0 };
static bool gSkyPboPrimed[2] = { false, false };
static int gSkyPboIdx = 0;
static float gFrameStockHaze[3] = { 0.5f, 0.5f, 0.5f };
static bool gHasFrameStockHaze = false;
static float gMapStockHaze[3] = { 0.5f, 0.5f, 0.5f };
static bool gHasMapStockHaze = false;
static float gLastWrittenWorldHaze[3] = { -1.0f, -1.0f, -1.0f };
static bool gHasLastWrittenWorldHaze = false;
static float gLastTrsHazeDist = 0.0f;
static float gLastTrsVisDist = 0.0f;
static bool gForceReupload = false;
static bool gDumpRequested = false;

// Reserved high GL texture IDs ('TT' = 0x5454) so we never collide with Tribes 1.40's
// manual low texture IDs or MarmaladeSkies (0x4D53xxxx) across Alt-Tab context recreations.
static const GLuint TEX_ID_MATMAP  = 0x54540001u;
static const GLuint TEX_ID_PHYSLUT = 0x54540002u;
static const GLuint TEX_ID_TILES   = 0x54540003u;
static const GLuint TEX_ID_LIGHT   = 0x54540004u;
static const GLuint TEX_ID_NORMALS = 0x54540005u;
static const GLuint TEX_ID_DETAIL  = 0x54540006u;
static const GLuint TEX_ID_SKY     = 0x54540007u;
static const GLuint TEX_ID_SCENE   = 0x54540008u;
static const GLuint TEX_ID_MAPNORMALS = 0x54540009u;
static const GLuint TEX_ID_SMOOTH = 0x5454000Au;    // the 3D view with its edges smoothed, for sharpening to read
static const GLuint TEX_ID_FXAA = 0x5454000Bu;      // copy of the 3D view for the FXAA pass
static const GLuint TEX_ID_BLOOM_A = 0x5454000Cu;   // bloom, a quarter of the view: glow, then blurred
static const GLuint TEX_ID_BLOOM_B = 0x5454000Du;   // bloom's half-blurred step
static const GLuint TEX_ID_AO_DEPTH = 0x5454000Eu;  // copy of the 3D view's depth for ambient occlusion
static const GLuint TEX_ID_AO_A = 0x5454000Fu;      // ambient occlusion (r) and its distance (g, b), then blurred
static const GLuint TEX_ID_AO_B = 0x54540010u;      // ambient occlusion's half-blurred step
static const GLuint TEX_ID_LUT = 0x54540011u;       // the colour grade's look-up table, as its strip image
static const GLuint TEX_ID_HILLSHADOW = 0x54540012u; // 512x512 R8 height-grid hill shadows
static const GLuint TEX_ID_FX_DEPTH = 0x54540013u;   // copy of opaque scene depth for soft particles
static const GLuint TEX_ID_GROUND_DEPTH = 0x54540014u;
static const GLuint TEX_ID_GROUND_COLOR = 0x54540015u;
static const GLuint TEX_ID_BLD_MASK = 0x54540016u;   // the view's depth and stencil, read as stencil: building pixels
static const GLuint TEX_ID_SUN_MAP = 0x54540017u;    // depth of the view's shapes as the sun sees them
static const GLuint TEX_ID_SUN_BLOCK = 0x54540018u;  // depth of the first building or terrain surface the sun meets
static const GLuint TEX_ID_BOUNCE_CLEAN = 0x54540019u;  // the view before its first see-through draw
static const GLuint TEX_ID_BOUNCE_SRC = 0x5454001Au;    // light bounce, half the view: its colour and distance
static const GLuint TEX_ID_BOUNCE_FACING = 0x5454001Bu; // its surfaces' facing
static const GLuint TEX_ID_BOUNCE_A = 0x5454001Cu;      // the light arriving at each pixel, then smoothed
static const GLuint TEX_ID_BOUNCE_B = 0x5454001Du;      // the half-smoothed step
static const GLuint TEX_ID_BOUNCE_DEPTH = 0x5454001Eu;  // the depth that goes with TEX_ID_BOUNCE_CLEAN
static const GLuint TEX_ID_COVER = 0x54540020u;         // depth of the first roof or ground that rain and snow meet
static const GLuint TEX_ID_HEAR = 0x54540021u;          // small copies of its middle: buildings only, all, and walls
static const GLuint TEX_ID_LAMP_MASKS = 0x54550000u;    // and on: the glow masks of partly lit lamps, by gBldLights index
static const GLuint TEX_ID_RELIEFS = 0x54560000u;       // and on: the building remasters' reliefs, by gBldMasters index

// Interior (building/bridge) pass. Reproduces the engine's base * lightmap + haze layers, including its
// per-vertex fog amount (0x0050dee0), and changes only the fog COLOUR: as fog nears 100% it moves from
// the flat world haze colour to the sky directly behind each pixel.
static const char* STRUCT_VERT_SRC =
"#version 330 compatibility\n"
"uniform float uHazeDist;\n"
"uniform float uVisDist;\n"
"out vec2 vBaseUv;\n"
"out vec2 vLightUv;\n"
"out float vVis;\n"
// For anti-tiling: the building's own vertex position (exact, whatever the camera does) and the eye-space one
// (small numbers near the camera, so its screen derivatives are precise).
"out vec3 vLocal;\n"
"out vec3 vEye;\n"
// The wall's own part of the lightmap sheet, min and max (beginLightBox). Not given (0, 0, 0, 1): the whole sheet.
"layout(location = 7) in vec4 aLightBox;\n"
"flat out vec4 vLightBox;\n"
"void main() {\n"
"    gl_Position = ftransform();\n" // depth-identical to fixed-function passes
"    vBaseUv = gl_MultiTexCoord0.xy;\n"
"    vLightUv = gl_MultiTexCoord1.xy;\n"
"    vLightBox = aLightBox.z > aLightBox.x ? aLightBox : vec4(0.0, 0.0, 1.0, 1.0);\n"
"    vLocal = gl_Vertex.xyz;\n"
"    vEye = (gl_ModelViewMatrix * vec4(gl_Vertex.xyz, 1.0)).xyz;\n"
"    float d = length(vEye);\n"
"    float u = clamp((uVisDist - d) / (uVisDist - uHazeDist), 0.0, 1.0);\n"
"    vVis = u * u;\n"
"}\n";

static const char* STRUCT_FRAG_SRC =
"#version 330 compatibility\n"
"uniform sampler2D uBase;\n"   // unit 0
"uniform sampler2D uLight;\n"  // unit 1
"uniform sampler2D uSkyTex;\n" // unit 6
"uniform sampler2D uRelief;\n"  // unit 7: the relief of the batch's building remaster, RG = height slope
"uniform float uReliefStrength;\n" // 0 = off
"uniform float uGlowStrength;\n"   // 0 = off; relief BA = glow halo, core
"uniform float uBldDebug;\n"       // 1: swapped textures tinted green, the engine's own magenta; 2: relief light
"uniform vec3 uSunEye;\n"          // toward the map's sun, eye space
"uniform vec3 uUpEye;\n"           // world up, eye space
"uniform float uSunOn;\n"          // 1: relief lit through the wall's own normal; 0: from the texture's top left
"uniform float uSunReal;\n"        // 1: uSunEye is the map's own sun (highlights allowed)
"uniform float uShine;\n"          // 0 = no shine
"uniform float uBloomOut;\n"       // marks written in alpha: 1 glow cores for the bloom pass, 2 metal for reflections, 3 both
"uniform float uLamps;\n"          // 1: highlights from the lamp the lightmap brightens towards, where the sun does not reach
// The batch's building remaster (setBatchMaster). [0]: 1 if it has one, with its relief on unit 7; its material, metal *
// 16 + roughness, 0..15 each (0 = none, more above it, see `item`); its anti-tiling turns (-1: none). [1]: its
// anti-tiling frame x, y and lock x, y.
"uniform vec4 uMaster[2];\n"
"uniform vec3 uHazeColor;\n"
"uniform float uSkyWeight;\n"
"uniform vec3 uSkySunMul;\n"
"uniform vec3 uSkyAmbMul;\n"
"uniform vec2 uViewportOrigin;\n"
"uniform vec2 uViewportSize;\n"
// Anti-tiling, ported from the DTS Skinner's T1 Maps preview (viewer.js ANTI_TILE_MAP) for the masters in antitile.csv.
"uniform float uAtSeed;\n" // 0..1020, one per copy of a building: copies share texture coordinates
"in vec2 vBaseUv;\n"
"in vec2 vLightUv;\n"
"flat in vec4 vLightBox;\n"
"in float vVis;\n"
"in vec3 vLocal;\n"
"in vec3 vEye;\n"
"out vec4 fragColor;\n"
"const uvec2 AT_K = uvec2(1597334677u, 3812015801u);\n"
"float atMix(uint h) {\n"
"    h = (h ^ (h >> 16u)) * 2246822519u;\n"
"    return float(h ^ (h >> 13u)) / 4294967295.0;\n"
"}\n"
"float atHash(vec2 p) {\n"
"    uvec2 q = uvec2(ivec2(floor(p)) + 65536) * AT_K;\n"
"    return atMix(q.x ^ q.y);\n"
"}\n"
// Noise between the hashes of (x + 1013 z, y + 1013 z) at the eight corners around p: their products differ by constants.
"float atNoise(vec3 p) {\n"
"    vec3 i = floor(p), f = fract(p);\n"
"    f = f * f * (3.0 - 2.0 * f);\n"
"    uvec2 a = uvec2(ivec2(i.xy + 1013.0 * i.z) + 65536) * AT_K, b = a + AT_K, c = a + 1013u * AT_K, d = c + AT_K;\n"
"    return mix(mix(mix(atMix(a.x ^ a.y), atMix(b.x ^ a.y), f.x), mix(atMix(a.x ^ b.y), atMix(b.x ^ b.y), f.x), f.y),\n"
"               mix(mix(atMix(c.x ^ c.y), atMix(d.x ^ c.y), f.x), mix(atMix(c.x ^ d.y), atMix(d.x ^ d.y), f.x), f.y), f.z);\n"
"}\n"
// One of the 8 turns and mirrors of a square, k = 0..7, numbered in GL's t-down texture space (antitile.csv's turns too).
"mat2 atTurn(float k) {\n"
"    float q = mod(k, 4.0);\n"
"    mat2 m = q == 1.0 ? mat2(0, 1, -1, 0) : q == 2.0 ? mat2(-1, 0, 0, -1) : q == 3.0 ? mat2(0, -1, 1, 0) : mat2(1, 0, 0, 1);\n"
"    return k >= 4.0 ? mat2(-1, 0, 0, 1) * m : m;\n"
"}\n"
"mat2 atAllowedTurn(float h, uint bits) {\n"
"    if (bits == 255u) return atTurn(h < 1.0 ? floor(h * 8.0) : 0.0);\n" // all of them: what the loops would find
"    int count = 0;\n" // GLSL 3.30 has no bitCount
"    for (int i = 0; i < 8; i++) count += int((bits >> uint(i)) & 1u);\n"
"    int pick = int(h * float(count));\n"
"    float k = 0.0;\n"
"    for (int i = 0; i < 8; i++) if (((bits >> uint(i)) & 1u) == 1u && pick-- == 0) k = float(i);\n"
"    return atTurn(k);\n"
"}\n"
// Relief sampled through m: its slope turns with the picture.
"vec4 atRelief(vec2 uv, mat2 m, vec2 dx, vec2 dy) {\n"
"    vec4 r = textureGrad(uRelief, uv, m * dx, m * dy);\n"
"    r.rg = transpose(m) * (r.rg * 2.0 - 1.0) * 0.5 + 0.5;\n"
"    return r;\n"
"}\n"
// Plain stone at one noise octave (cells 2^-oc world units): two samples shifted, along the axes that are not locked,
// by a slow noise over the building's own position, blended where the noise steps.
"void atSample(float n, bool turn, vec2 dx, vec2 dy, out vec3 col, out vec4 rel) {\n"
"    mat2 m = turn ? atAllowedTurn(atHash(vec2(n, 91.0)), uint(uMaster[0].z)) : mat2(1, 0, 0, 1);\n"
"    vec2 uv = m * vBaseUv + sin(vec2(3.0, 7.0) * n) * (1.0 - uMaster[1].zw);\n"
"    col = textureGrad(uBase, uv, m * dx, m * dy).rgb;\n"
"    rel = atRelief(uv, m, dx, dy);\n"
"}\n"
"void atBlend(float oc, vec2 dx, vec2 dy, vec3 mean, out vec3 col, out vec4 rel) {\n"
"    bool turn = uMaster[1].z + uMaster[1].w < 0.5;\n" // stone that may move any way may also turn
"    vec3 p = vLocal + uAtSeed * vec3(5.0, 11.0, 3.0);\n"
"    float l = atNoise(p * exp2(oc) + 31.0 * oc) * 8.0, ia = floor(l), f = fract(l);\n"
// The nearer sample first. Where the other one would get no weight even if it were white, this one is all there is.
"    bool second = f >= 0.5;\n"
"    vec3 s; vec4 r;\n"
"    atSample(second ? ia + 1.0 : ia, turn, dx, dy, col, rel);\n"
"    if ((second ? 1.0 - f : f) + 0.1 * (3.0 - col.r - col.g - col.b) <= 0.35) return;\n"
"    atSample(second ? ia : ia + 1.0, turn, dx, dy, s, r);\n"
"    vec3 d = second ? s - col : col - s;\n"
"    float w = smoothstep(0.35, 0.65, f - 0.1 * (d.r + d.g + d.b)), k = second ? 1.0 - w : w;\n"
// A blend of two unrelated samples is flatter than either: rescale its difference from the mean colour.
"    float gain = turn ? inversesqrt(w * w + (1.0 - w) * (1.0 - w)) : 1.0;\n"
"    col = clamp(mean + (mix(col, s, k) - mean) * gain, 0.0, 1.0);\n"
"    rel = mix(rel, r, k);\n"
"}\n"
// A panel (frame > 0) keeps the original across its frame band; inside, each repeat shows the texture turned or
// mirrored. A texture locked both ways turns each repeat only where its lines stay (turns). A plain texture blends
// two samples shifted by a slow noise over world position, along the axes that are not locked.
"void antiTile(inout vec4 base, inout vec4 rel, vec2 dx, vec2 dy, vec3 wx, vec3 wy) {\n"
"    vec2 frame = uMaster[1].xy, lock = uMaster[1].zw;\n"
"    uint turns = uint(uMaster[0].z);\n"
"    bool fixedLines = lock.x + lock.y > 1.5;\n"
"    if (frame.x > 0.0 || fixedLines) {\n"
"        vec2 cell = floor(vBaseUv), f = vBaseUv - cell;\n"
"        float h = atHash(cell + 17.0 + 7.0 * uAtSeed), k = floor(h * 8.0);\n"
"        if (abs(frame.x - frame.y) > 0.0001) k = 2.0 * floor(k * 0.5);\n" // not square: no quarter turns
"        mat2 m = atTurn(k);\n"
"        if (fixedLines) m = atAllowedTurn(h, turns);\n"
"        else if (lock.x + lock.y > 0.5) m = mod(k, 2.0) == 0.0 ? mat2(1, 0, 0, 1) : lock.y > 0.5 ? mat2(-1, 0, 0, 1) : mat2(1, 0, 0, -1);\n"
"        vec2 uv = cell + 0.5 + m * (f - 0.5);\n"
"        vec2 edge = min(f, 1.0 - f) / max(frame, 1e-6);\n"
"        float t = frame.x > 0.0 ? smoothstep(1.0, 1.6, min(edge.x, edge.y)) : 1.0;\n"
// Repeats under a few pixels (far off, or seen edge-on) would sparkle as each pixel picks a different one's turn;
// that small, the turns cannot be seen anyway.
"        t *= 1.0 - smoothstep(0.25, 0.5, max(length(dx), length(dy)));\n"
"        base.rgb = mix(base.rgb, textureGrad(uBase, uv, m * dx, m * dy).rgb, t);\n"
"        rel = mix(rel, atRelief(uv, m, dx, dy), t);\n"
"        return;\n"
"    }\n"
"    float tiles = sqrt(abs(dx.x * dy.y - dx.y * dy.x) / max(length(cross(wx, wy)), 1e-12));\n" // tiles per world unit
// Patches about half a tile across, never smaller than 16 pixels along the pixel's longest footprint (far off or
// edge-on they grow instead of shimmering). The scale comes from screen derivatives, which carry rounding errors at
// Tribes' texture coordinates, so it only weights the finished results of the two whole octaves around it: an error
// there moves colours by as little, where scaling the noise by it moved whole patches every frame.
"    float o = min(log2(tiles * 1.4), -log2(16.0 * max(max(length(wx), length(wy)), 1e-6))), oc = floor(o);\n"
"    vec3 c0, c1; vec4 r0, r1;\n"
"    vec3 mean = textureLod(uBase, vBaseUv, 16.0).rgb;\n"
"    atBlend(oc, dx, dy, mean, c0, r0);\n"
"    atBlend(oc + 1.0, dx, dy, mean, c1, r1);\n"
"    base.rgb = mix(c0, c1, o - oc);\n"
"    rel = mix(r0, r1, o - oc);\n"
"}\n";

// Building lighting shared by walls (after STRUCT_FRAG_SRC) and elevators (after SHAPE_FRAG_SRC). It reads vEye, the
// eye-space position, and the uniforms uReliefStrength, uSunEye, uUpEye, uSunReal, uShine, uSkyTex and uSkyWeight.
static const char* BLD_LIGHT_SRC =
// Relief lit through the wall's own normal: the relief's height slope g (per texel, along u and v) tilts the face normal
// along the texture's directions on the wall, and the light changes by how much more or less the tilted normal faces the
// sun and the sky than the flat wall did. The engine's lightmap already holds the flat wall's light, so only the change
// is applied. Sun only where the wall faces it and the lightmap is bright (dim = shadow or indoors); sky everywhere.
// N: the flat wall's normal, nb: leaned by the relief; false where the wall is seen exactly edge-on.
"bool reliefNormal(vec2 g, vec3 wx, vec3 wy, vec2 dx, vec2 dy, out vec3 N, out vec3 nb) {\n"
"    vec3 n0 = cross(wx, wy);\n"
"    float nn = dot(n0, n0);\n"
"    N = vec3(0.0, 0.0, 1.0); nb = N;\n"
"    if (nn < 1e-24) return false;\n"
"    N = n0 * inversesqrt(nn);\n"
"    if (dot(N, vEye) > 0.0) N = -N;\n" // the side the camera sees
// Gradients of u and v along the wall, from the screen derivatives; the same whichever way the screen basis turns.
"    vec3 gu = (dx.x * cross(wy, n0) + dy.x * cross(n0, wx)) / nn;\n"
"    vec3 gv = (dx.y * cross(wy, n0) + dy.y * cross(n0, wx)) / nn;\n"
"    vec3 tu = gu * inversesqrt(max(dot(gu, gu), 1e-24));\n"
"    vec3 tv = gv * inversesqrt(max(dot(gv, gv), 1e-24));\n"
"    nb = normalize(N - uReliefStrength * (g.x * tu + g.y * tv));\n"
"    return true;\n"
"}\n"
// How much the sun reaches this texel: the wall faces it and the lightmap is bright (dim = shadow or indoors).
"float sunReach(vec3 N, float lmax) {\n"
"    return smoothstep(-0.05, 0.2, dot(N, uSunEye)) * smoothstep(0.2, 0.6, lmax);\n"
"}\n"
"float sunShade(vec3 N, vec3 nb, float lmax) {\n"
"    return 1.0 + sunReach(N, lmax) * (dot(nb, uSunEye) - dot(N, uSunEye)) + 0.5 * (dot(nb, uUpEye) - dot(N, uUpEye));\n"
"}\n"
// Shine from materials.csv, added to the baked look (the texture already holds the surface's own colour):
// - the map's sun as a highlight (normalised Blinn-Phong, Schlick Fresnel), only where the sun reaches, at the
//   lightmap's colour and brightness, which stand in for the sun's;
// - for metal, the sky's blurred colour reflected, stronger at grazing angles and when smooth, only for reflections
//   pointing up, also at the lightmap's colour.
// Metal tints both by the texture's colour; other surfaces reflect 4% (more at grazing angles), untinted.
// The highlight of one light from direction Ld (eye space) on the leaned normal nb, per unit of light.
"vec3 highlight(float code, vec3 base, vec3 nb, vec3 Ld) {\n"
"    float metal = floor(code / 16.0) / 15.0, rough = mod(code, 16.0) / 15.0;\n"
"    vec3 V = normalize(-vEye);\n"
"    vec3 F0 = mix(vec3(0.04), base, metal);\n"
"    float a = rough * rough;\n"
"    float p = max(2.0 / max(a * a, 1e-4) - 2.0, 1.0);\n"
"    vec3 hv = Ld + V;\n"
"    float h2 = dot(hv, hv);\n"
"    if (h2 <= 1e-12) return vec3(0.0);\n"
"    vec3 H = hv * inversesqrt(h2);\n"
"    float nh = max(dot(nb, H), 0.0);\n"
"    vec3 Fs = F0 + (1.0 - F0) * pow(1.0 - max(dot(V, H), 0.0), 5.0);\n"
"    return (p + 2.0) / 8.0 * pow(nh, p) * Fs;\n"
"}\n"
"vec3 shine(float code, vec3 base, vec3 light, float lmax, vec3 N, vec3 nb) {\n"
"    float metal = floor(code / 16.0) / 15.0, rough = mod(code, 16.0) / 15.0;\n"
"    vec3 V = normalize(-vEye);\n"
"    vec3 F0 = mix(vec3(0.04), base, metal);\n"
"    vec3 s = uSunReal * sunReach(N, lmax) * highlight(code, base, nb, uSunEye) * light;\n"
"    vec3 R = reflect(-V, nb);\n"
"    vec3 Fv = F0 + (1.0 - F0) * pow(1.0 - max(dot(nb, V), 0.0), 5.0);\n"
"    vec3 sky = textureLod(uSkyTex, vec2(0.5, 0.84), 6.0).rgb;\n"
"    s += metal * (1.0 - rough) * smoothstep(-0.2, 0.4, dot(R, uUpEye)) * Fv * sky * light;\n" // no fresh sky: black
"    return min(uShine * s, vec3(1.0));\n"
"}\n";

static const char* STRUCT_MAIN_SRC =
"void main() {\n"
"    bool swapped = uMaster[0].x > 0.5;\n"
"    bool stone = swapped && uMaster[0].z >= 0.0 && uMaster[1].x <= 0.0 && uMaster[1].z + uMaster[1].w <= 1.5;\n" // antiTile looks it up
"    vec4 base = stone ? vec4(0.0, 0.0, 0.0, 1.0) : texture(uBase, vBaseUv);\n"
"    vec2 dx = dFdx(vBaseUv), dy = dFdy(vBaseUv);\n"
"    vec3 wx = dFdx(vEye), wy = dFdy(vEye);\n"
"    vec2 lx = dFdx(vLightUv), ly = dFdy(vLightUv);\n"
"    float shade = 1.0;\n"
"    vec3 glint = vec3(0.0);\n"
"    vec4 light = texture(uLight, vLightUv);\n"
"    float lMax0 = max(light.r, max(light.g, light.b));\n"
"    float lMin0 = min(light.r, min(light.g, light.b));\n"
"    float lampKeep = smoothstep(0.18, 0.50, lMax0 - lMin0);\n" // keep strongly coloured indoor base lamps
"    float lSunF = smoothstep(0.20, 0.65, lMax0);\n"
"    vec3 bSkyMul = mix(uSkyAmbMul, uSkySunMul, lSunF);\n"
"    float bSkyLum = dot(bSkyMul, vec3(0.299, 0.587, 0.114));\n"
"    vec3 bSkyTint = (bSkyLum > 0.001) ? (bSkyMul / bSkyLum) : vec3(1.0);\n"
"    vec3 litDiff = light.rgb * mix(bSkyTint, vec3(1.0), lampKeep * 0.75);\n"
"    float vis = clamp(vVis, 0.0, 1.0);\n"
"    vec4 r = vec4(0.5, 0.5, 0.0, 0.0);\n"
"    if (swapped && !stone && uReliefStrength + uGlowStrength > 0.0) r = texture(uRelief, vBaseUv);\n"
"    if (swapped && uMaster[0].z >= 0.0) antiTile(base, r, dx, dy, wx, wy);\n"
     // What materials.csv and bloom.csv say of this texture. 65536 on top: it has a glass mask, kept where the glow's halo
     // would be. Its glass takes no highlight (a guessed lamp was a pale blob on a black pane), only the reflections.
"    float item = uMaster[0].y;\n"
"    bool glass = item > 65535.5 && r.b > 0.5;\n"
"    if (item > 65535.5) { item -= 65536.0; r.b = 0.0; }\n"
"    vec4 col = vec4(base.rgb * litDiff, base.a * light.a);\n"
"    if (uReliefStrength + uGlowStrength > 0.0 && swapped) {\n"
"        vec2 g = r.rg * 2.0 - 1.0;\n"
"        // Glow core: the painted light at full brightness, keeping the lightmap's colour (white diffusers are\n"
"        // tinted red or cyan by it); where the lightmap is nearly black, the light's own colour.\n"
"        float lmax = lMax0;\n"
"        vec3 tint = mix(vec3(1.0), light.rgb / max(lmax, 0.02), smoothstep(0.02, 0.1, lmax));\n"
"        vec3 lit = base.rgb * mix(litDiff, tint, r.a * min(uGlowStrength, 1.0) * vis);\n"
"        // Zero-mean relief, lit by the map's sun and sky, or else from the texture's top left like its painted bevels.\n"
"        vec3 N, nb;\n"
"        bool geo = reliefNormal(g, wx, wy, dx, dy, N, nb);\n"
"        bool faced = uSunOn > 0.5 && geo;\n"
"        shade = clamp(faced ? sunShade(N, nb, lmax) : uSunOn > 0.5 ? 1.0 : 1.0 + uReliefStrength * 0.7071 * (g.x + g.y),\n"
"            0.5, 1.5);\n"
"        lit *= shade;\n"
"        float code = glass ? 0.0 : mod(item, 256.0);\n"
"        if (faced && code > 0.5 && uShine > 0.0) glint = shine(code, base.rgb, litDiff, lmax, N, nb);\n"
// Lamps: the lightmap holds no light direction, but it brightens towards its lamp. Its brightness one texel either
// side, along the lightmap's u and v, gives the relative change per texel, turned into a direction along the wall;
// the lamp's light leans from the wall's normal that way. Where the lightmap is even there is no direction (no
// highlight), and where the map's sun reaches, the sun's highlight is used instead. Where the lightmap peaks (falls off
// both ways) the slope is zero too, but there the lamp is straight in front: the light is along the normal.
"        if (geo && code > 0.5 && uShine > 0.0 && uLamps > 0.5) {\n"
"            vec2 lt = 1.0 / vec2(textureSize(uLight, 0));\n"
"            const vec3 Y = vec3(0.299, 0.587, 0.114);\n"
"            float l0 = max(dot(textureLod(uLight, vLightUv, 0.0).rgb, Y), 0.01);\n"
// The engine packs many walls' lightmaps into one sheet: stop at this wall's own edge, or the next wall's light reads
// as a lamp.
"            vec2 hi = min(vLightUv + lt, vLightBox.zw), lo = max(vLightUv - lt, vLightBox.xy);\n"
"            float up = dot(textureLod(uLight, vec2(hi.x, vLightUv.y), 0.0).rgb, Y);\n"
"            float um = dot(textureLod(uLight, vec2(lo.x, vLightUv.y), 0.0).rgb, Y);\n"
"            float vp = dot(textureLod(uLight, vec2(vLightUv.x, hi.y), 0.0).rgb, Y);\n"
"            float vm = dot(textureLod(uLight, vec2(vLightUv.x, lo.y), 0.0).rgb, Y);\n"
"            vec2 s = vec2(up - um, vp - vm) / (l0 * max((hi - lo) / lt, 0.05));\n"
"            float peak = max(2.0 - (up + um + vp + vm) / (2.0 * l0), 0.0);\n"
"            vec3 c0 = cross(wx, wy);\n"
"            float n0 = max(dot(c0, c0), 1e-24);\n"
"            vec3 au = (lx.x * cross(wy, c0) + ly.x * cross(c0, wx)) / n0;\n"
"            vec3 av = (lx.y * cross(wy, c0) + ly.y * cross(c0, wx)) / n0;\n"
"            vec3 along = s.x * au * inversesqrt(max(dot(au, au), 1e-24)) + s.y * av * inversesqrt(max(dot(av, av), 1e-24));\n"
"            float sure = smoothstep(0.02, 0.1, length(s) + peak) * (1.0 - uSunReal * sunReach(N, lmax));\n"
"            vec3 Ld = normalize(N + 6.0 * along);\n"
"            glint += sure * highlight(code, base.rgb, nb, Ld) * litDiff * uShine;\n"
"            glint = min(glint, vec3(1.0));\n"
"        }\n"
"        lit += glint;\n"
"        // Halo: the light's colour (its blurred texture, at full brightness) spills onto the texels around it,\n"
"        // not onto the light itself, which is already at full brightness and would clip to white.\n"
"        if (r.b > 0.0) {\n"
"            vec3 hue = textureLod(uBase, vBaseUv, 3.0).rgb * tint;\n"
"            lit += hue / max(max(hue.r, max(hue.g, hue.b)), 0.02) * (r.b * (1.0 - r.a) * 0.5 * uGlowStrength * vis);\n"
"        }\n"
"        // Everything stays before the fog mix and fades with vis: no light reads clearer through haze.\n"
"        col = vec4(lit, light.a);\n"
"    }\n"
"    // Rain and snow on floors and roofs under the open sky. Past the cover map only the lightmap tells rooms from it.\n"
"    float white = 0.0;\n"
"    if (uWet != 0.0) {\n"
"        vec3 Nf = cross(wx, wy);\n"
"        Nf *= inversesqrt(max(dot(Nf, Nf), 1e-24));\n"
"        if (dot(Nf, vEye) > 0.0) Nf = -Nf;\n"
"        float up = dot(Nf, uUpEye);\n"
"        if (up > 0.3) {\n"
"            float reach = rainReach(vEye, smoothstep(0.25, 0.5, lMax0), 0.0), lies = abs(uWet) * reach;\n"
"            if (uWet > 0.0) {\n"
"                float wet = lies * smoothstep(0.3, 0.6, up);\n"
"                float pool = 0.65 * wetNoise(vLocal.xy / 3.1) + 0.35 * wetNoise(vLocal.xy / 0.9);\n"
"                float puddle = wet * smoothstep(0.57, 0.63, pool) * smoothstep(0.985, 0.996, up);\n"
"                col.rgb *= 1.0 - (0.28 * wet + 0.15 * puddle) * (1.0 - r.a);\n"
"                float day = mix(0.45, 1.0, smoothstep(0.1, 0.6, dot(litDiff, vec3(0.299, 0.587, 0.114))));\n"
"                wetShine(col.rgb, vEye, Nf, uUpEye, vLocal.xy, wet, 0.7, puddle, day, uSkyWeight > 0.001);\n"
"            } else {\n"
"                white = 0.85 * lies * smoothstep(0.55, 0.85, up) * snowPatches(vLocal.xy) * (1.0 - r.a);\n"
"                col.rgb = mix(col.rgb, SNOW * litDiff, white);\n"
"            }\n"
"            if (uWetDebug != 0) col.rgb = mix(vec3(1.0, 0.0, 0.0), col.rgb, reach);\n"
"        }\n"
"    }\n"
"    // Starts at 80% fog (200 m of 300) so mid-range silhouettes keep their v0.6.2 contrast.\n"
"    float w = smoothstep(0.80, 0.99, 1.0 - vis) * uSkyWeight;\n"
"    vec3 fog = uHazeColor;\n"
"    if (w > 0.0)\n"
"        fog = mix(fog, textureLod(uSkyTex, (gl_FragCoord.xy - uViewportOrigin) / uViewportSize, 1.7 * (1.0 - w)).rgb, w);\n"
"    fragColor = vec4(mix(fog, col.rgb, vis), col.a);\n"
     // Bloom mark: a glow core leaves alpha below 0.7 (0 at full glow) for the post pass. Nothing else in the frame
     // writes alpha that low: blending over an opaque frame leaves at least 0.75.
     // bloom.csv scales a texture's mark: item carries (1 - strength) * 100 above the material (x256).
"    float bloomK = 1.0 - floor(item / 256.0) / 100.0;\n"
     // For the reflections: alpha 235 + roughness (0..15) for metal, 251 for glass, read only on pixels the stencil says
     // are building.
"    float metalCode = mod(item, 256.0);\n"
"    if (uBloomOut > 1.5 && (glass || metalCode > 127.5) && white < 0.3) fragColor.a = (glass ? 251.0 : 235.0 + mod(metalCode, 16.0)) / 255.0;\n"
"    if (mod(uBloomOut, 2.0) > 0.5 && r.a * vis * bloomK > 0.004) fragColor.a = 0.7 * (1.0 - r.a * vis * bloomK);\n"
"    if (uBldDebug > 2.5)\n"
"        fragColor.rgb = glint;\n"
"    else if (uBldDebug > 1.5)\n"
"        fragColor.rgb = vec3(0.5 * shade);\n"
"    else if (uBldDebug > 0.5)\n"
"        fragColor.rgb = mix(fragColor.rgb, swapped ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 1.0), 0.4);\n"
"}\n";

// Shared GL fixed-function lighting loop (directional types 1/5/6, point types 2/3/4).
// Used in vertex shader for uLightMode == 2 (stock parity) and in fragment shader for uLightMode == 1 (per-pixel).
static const char* SHAPE_LIGHT_SRC =
"void evalGlLights(vec3 posEye, vec3 nEye, int lightMask, out vec3 ambOut, out vec3 diffOut) {\n"
"    vec3 amb = gl_LightModel.ambient.rgb;\n"
"    vec3 diff = vec3(0.0);\n"
"    for (int i = 0; i < 8; ++i) {\n"
"        if ((lightMask & (1 << i)) == 0) continue;\n"
"        vec4 lp = gl_LightSource[i].position;\n"
"        amb += gl_LightSource[i].ambient.rgb;\n"
"        vec3 L;\n"
"        float att = 1.0;\n"
"        if (lp.w == 0.0) {\n"
"            float l2 = dot(lp.xyz, lp.xyz);\n"
"            L = (l2 > 1e-12) ? (lp.xyz * inversesqrt(l2)) : vec3(0.0, 0.0, 1.0);\n"
"        } else {\n"
"            vec3 d = lp.xyz - posEye;\n"
"            float dist2 = dot(d, d);\n"
"            float dist = sqrt(max(dist2, 1e-12));\n"
"            L = d / dist;\n"
"            float denom = gl_LightSource[i].constantAttenuation\n"
"                        + gl_LightSource[i].linearAttenuation * dist\n"
"                        + gl_LightSource[i].quadraticAttenuation * dist2;\n"
"            att = (denom > 1e-6) ? (1.0 / denom) : 1.0;\n"
"        }\n"
"        diff += gl_LightSource[i].diffuse.rgb * (max(dot(nEye, L), 0.0) * att);\n"
"    }\n"
"    ambOut = amb;\n"
"    diffOut = diff;\n"
"}\n";

static const char* SHAPE_VERT_HEAD_SRC =
"#version 330 compatibility\n"
"uniform int uLightMode;\n"
"uniform int uLightMask;\n"
"out vec3 vEyeIn;\n"
"out vec3 vNormalEye;\n"
"out vec2 vBaseUv;\n"
"out vec2 vHazeUv;\n"
"out vec4 vVertCol;\n";

static const char* SHAPE_VERT_MAIN_SRC =
"void main() {\n"
"    gl_Position = ftransform();\n"
"    vEyeIn = (gl_ModelViewMatrix * gl_Vertex).xyz;\n"
"    vNormalEye = gl_NormalMatrix * gl_Normal;\n"
"    vBaseUv = gl_MultiTexCoord0.xy;\n"
"    vHazeUv = gl_MultiTexCoord1.xy;\n"
"    if (uLightMode == 2) {\n"
"        float n2 = dot(vNormalEye, vNormalEye);\n"
"        vec3 N = (n2 > 1e-12) ? (vNormalEye * inversesqrt(n2)) : vec3(0.0, 0.0, 1.0);\n"
"        vec3 amb = vec3(0.0), diff = vec3(0.0);\n"
"        evalGlLights(vEyeIn, N, uLightMask, amb, diff);\n"
"        vVertCol = vec4(clamp((amb + diff) * gl_Color.rgb, 0.0, 1.0), gl_Color.a);\n"
"    } else {\n"
"        vVertCol = gl_Color;\n"
"    }\n"
"}\n";

// Shape pass (players, vehicles, weapons, turrets, items, static shapes, moveables): extends the elevator/door
// program with per-pixel GL lighting (uLightMode == 1), luminance-neutral sky fill, and optional rim light (off by
// default). uLightMode == 2 evaluates stock vertex lighting; uLightMode == 0 passes gl_Color through unlit.
static const char* SHAPE_FRAG_SRC =
"#version 330 compatibility\n"
"uniform sampler2D uBase;\n"
"uniform sampler2D uHaze;\n"
"uniform sampler2D uSkyTex;\n"
"uniform sampler2D uRelief;\n"
"uniform float uReliefStrength;\n"
"uniform float uBldDebug;\n"
"uniform float uHasHaze;\n"
"uniform float uSkyWeight;\n"
"uniform vec2 uViewportOrigin;\n"
"uniform vec2 uViewportSize;\n"
"uniform vec3 uSunEye;\n"
"uniform vec3 uUpEye;\n"
"uniform float uSunOn;\n"
"uniform float uSunReal;\n"
"uniform float uShine;\n"
"uniform vec4 uMaster[2];\n" // as in STRUCT_FRAG_SRC, without the anti-tiling
"uniform int uLightMode;\n"
"uniform int uLightMask;\n"
"uniform float uSkyFill;\n"
"uniform vec3 uSkyAmbTint;\n"
"uniform float uShapeSpec;\n"
"uniform float uSkyRefl;\n"
"uniform float uShapeRim;\n"
"in vec3 vEyeIn;\n"
"in vec3 vNormalEye;\n"
"in vec2 vBaseUv;\n"
"in vec2 vHazeUv;\n"
"in vec4 vVertCol;\n"
"out vec4 fragColor;\n"
"vec3 vEye;\n";

static const char* SHAPE_MAIN_SRC =
"void main() {\n"
"    vEye = vEyeIn;\n"
"    vec2 uv = (gl_FragCoord.xy - uViewportOrigin) / uViewportSize;\n"
"    vec2 tc = vBaseUv;\n"
"    vec2 dx = dFdx(tc), dy = dFdy(tc);\n"
"    vec3 wx = dFdx(vEye), wy = dFdy(vEye);\n"
"    vec4 base = texture(uBase, tc);\n"
"    vec3 lightRgb = vVertCol.rgb;\n"
"    if (uLightMode == 1) {\n"
"        float n2 = dot(vNormalEye, vNormalEye);\n"
"        vec3 Np = (n2 > 1e-12) ? (vNormalEye * inversesqrt(n2)) : vec3(0.0, 0.0, 1.0);\n"
"        vec3 amb = vec3(0.0), diff = vec3(0.0);\n"
"        evalGlLights(vEyeIn, Np, uLightMask, amb, diff);\n"
"        if (uSkyFill > 0.001) {\n"
"            float h = 0.5 + 0.5 * clamp(dot(Np, uUpEye), -1.0, 1.0);\n"
"            float hemiAmp = min(0.22 * uSkyFill, 0.55);\n"
"            float hemi = mix(1.0 - hemiAmp, 1.0 + hemiAmp, h);\n"
"            vec3 bounceHue = vec3(1.12, 0.99, 0.80);\n"
"            bounceHue /= dot(bounceHue, vec3(0.299, 0.587, 0.114));\n"
"            vec3 fillTint = mix(vec3(1.0), mix(bounceHue, uSkyAmbTint, h), min(0.45 * uSkyFill, 1.0));\n"
"            float ftLum = dot(fillTint, vec3(0.299, 0.587, 0.114));\n"
"            if (ftLum > 1e-4) fillTint /= ftLum;\n"
"            amb *= hemi * fillTint;\n"
"        }\n"
"        lightRgb = clamp((amb + diff) * vVertCol.rgb, 0.0, 1.0);\n"
"        if (uShapeRim > 0.001) {\n"
"            float v2 = dot(vEyeIn, vEyeIn);\n"
"            vec3 V = (v2 > 1e-12) ? (-vEyeIn * inversesqrt(v2)) : vec3(0.0, 0.0, 1.0);\n"
"            float rim = pow(clamp(1.0 - max(dot(Np, V), 0.0), 0.0, 1.0), 3.0);\n"
"            float upFade = 0.35 + 0.65 * clamp(dot(Np, uUpEye) * 0.5 + 0.5, 0.0, 1.0);\n"
"            vec3 rimCol = mix(uSkyAmbTint, vec3(1.0), 0.35) * max(dot(amb + diff, vec3(0.299, 0.587, 0.114)), 0.15);\n"
"            lightRgb = clamp(lightRgb + rimCol * (rim * upFade * uShapeRim * 0.65), 0.0, 1.0);\n"
"        }\n"
"    }\n"
"    vec4 col = vec4(base.rgb * lightRgb, base.a * vVertCol.a);\n"
"    if (uLightMode == 1 && uShapeSpec > 0.001) {\n"
"        float bMax = max(base.r, max(base.g, base.b));\n"
"        float bMin = min(base.r, min(base.g, base.b));\n"
"        float bLum = dot(base.rgb, vec3(0.299, 0.587, 0.114));\n"
"        float matBright = max(bLum, bMax * 0.75);\n"
"        float mask = smoothstep(0.08, 0.26, matBright);\n"
"        if (mask > 0.001) {\n"
"            float n2 = dot(vNormalEye, vNormalEye);\n"
"            vec3 Np = (n2 > 1e-12) ? (vNormalEye * inversesqrt(n2)) : vec3(0.0, 0.0, 1.0);\n"
"            float v2 = dot(vEyeIn, vEyeIn);\n"
"            vec3 V = (v2 > 1e-12) ? (-vEyeIn * inversesqrt(v2)) : vec3(0.0, 0.0, 1.0);\n"
"            float sat = (bMax > 1e-4) ? ((bMax - bMin) / bMax) : 0.0;\n"
"            float metal = (1.0 - smoothstep(0.18, 0.50, sat)) * smoothstep(0.18, 0.48, bLum);\n"
"            float rough = mix(0.36, 0.30, metal);\n"
"            float a = rough * rough;\n"
"            float p = max(2.0 / max(a * a, 1e-4) - 2.0, 1.0);\n"
"            vec3 paintF0 = mix(vec3(0.085), base.rgb * 0.35 + vec3(0.055), sat);\n"
"            vec3 metalF0 = min(base.rgb * 0.58, vec3(0.36));\n"
"            vec3 F0 = mix(paintF0, metalF0, metal);\n"
"            vec3 amb = gl_LightModel.ambient.rgb;\n"
"            vec3 diff = vec3(0.0);\n"
"            vec3 specSum = vec3(0.0);\n"
"            for (int i = 0; i < 8; ++i) {\n"
"                if ((uLightMask & (1 << i)) == 0) continue;\n"
"                vec4 lp = gl_LightSource[i].position;\n"
"                amb += gl_LightSource[i].ambient.rgb;\n"
"                vec3 L; float att = 1.0;\n"
"                if (lp.w == 0.0) {\n"
"                    float l2 = dot(lp.xyz, lp.xyz);\n"
"                    L = (l2 > 1e-12) ? (lp.xyz * inversesqrt(l2)) : vec3(0.0, 0.0, 1.0);\n"
"                } else {\n"
"                    vec3 d = lp.xyz - vEyeIn;\n"
"                    float dist2 = dot(d, d);\n"
"                    float dist = sqrt(max(dist2, 1e-12));\n"
"                    L = d / dist;\n"
"                    float denom = gl_LightSource[i].constantAttenuation\n"
"                                + gl_LightSource[i].linearAttenuation * dist\n"
"                                + gl_LightSource[i].quadraticAttenuation * dist2;\n"
"                    att = (denom > 1e-6) ? (1.0 / denom) : 1.0;\n"
"                }\n"
"                float ndl = max(dot(Np, L), 0.0);\n"
"                diff += gl_LightSource[i].diffuse.rgb * (ndl * att);\n"
"                if (ndl <= 0.0) continue;\n"
"                vec3 hv = L + V;\n"
"                float h2 = dot(hv, hv);\n"
"                if (h2 <= 1e-12) continue;\n"
"                vec3 H = hv * inversesqrt(h2);\n"
"                float nh = max(dot(Np, H), 0.0);\n"
"                float vh = max(dot(V, H), 0.0);\n"
"                vec3 F = F0 + (1.0 - F0) * pow(1.0 - vh, 5.0);\n"
"                float lobe = ((p + 2.0) / 8.0) * pow(nh, p) * ndl;\n"
"                specSum += gl_LightSource[i].diffuse.rgb * (att * lobe) * F;\n"
"            }\n"
"            if (uSkyRefl > 0.001) {\n"
"                vec3 R = reflect(-V, Np);\n"
"                float nv = max(dot(Np, V), 0.0);\n"
"                vec3 Fv = F0 + (1.0 - F0) * pow(1.0 - nv, 5.0);\n"
"                vec3 skyTop = textureLod(uSkyTex, vec2(0.5, 0.84), 6.0).rgb;\n"
"                float upW = smoothstep(-0.1, 0.45, dot(R, uUpEye));\n"
"                float envLum = dot(amb + diff, vec3(0.299, 0.587, 0.114));\n"
"                float envLit = smoothstep(0.05, 0.40, envLum) * min(envLum * 1.25, 1.0);\n"
"                specSum += skyTop * Fv * mix(0.40, 0.65, metal) * upW * envLit * (0.20 * uSkyRefl);\n"
"            }\n"
"            vec3 totalSpec = specSum * uShapeSpec;\n"
"            totalSpec = totalSpec / (1.0 + totalSpec * 1.15);\n"
"            col.rgb = min(col.rgb + totalSpec * (mask * vVertCol.rgb), vec3(1.0));\n"
"        }\n"
"    }\n"
"    vec4 haze = uHasHaze > 0.5 ? texture(uHaze, vHazeUv) : vec4(0.0);\n"
"    float shade = 1.0;\n"
"    vec3 glint = vec3(0.0);\n"
"    if (uReliefStrength > 0.0 && uMaster[0].x > 0.5) {\n"
"        vec2 g = texture(uRelief, tc).rg * 2.0 - 1.0;\n"
"        float lmax = max(lightRgb.r, max(lightRgb.g, lightRgb.b));\n"
"        vec3 N, nb;\n"
"        bool faced = uSunOn > 0.5 && reliefNormal(g, wx, wy, dx, dy, N, nb);\n"
"        shade = clamp(faced ? sunShade(N, nb, lmax) : uSunOn > 0.5 ? 1.0 : 1.0 + uReliefStrength * 0.7071 * (g.x + g.y),\n"
"            0.5, 1.5);\n"
"        col.rgb *= shade;\n"
"        float code = mod(uMaster[0].y, 256.0);\n"
"        if (faced && code > 0.5 && uShine > 0.0) { glint = shine(code, base.rgb, lightRgb, lmax, N, nb); col.rgb += glint; }\n"
"    }\n"
"    float w = smoothstep(0.80, 0.99, haze.a) * uSkyWeight;\n"
"    if (w > 0.0) haze.rgb = mix(haze.rgb, textureLod(uSkyTex, uv, 1.7 * (1.0 - w)).rgb, w);\n"
"    fragColor = vec4(mix(col.rgb, haze.rgb, haze.a), col.a);\n"
"    if (uBldDebug > 2.5)\n"
"        fragColor.rgb = glint;\n"
"    else if (uBldDebug > 1.5)\n"
"        fragColor.rgb = vec3(0.5 * shade);\n"
"    else if (uBldDebug > 0.5)\n"
"        fragColor.rgb = mix(fragColor.rgb, uMaster[0].x > 0.5 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 1.0), 0.4);\n"
"}\n";

static GLuint gShapeProg = 0;
static GLint gLocShapeSkyWeight = -1, gLocShapeVpOrigin = -1, gLocShapeVpSize = -1, gLocShapeRelief = -1,
	gLocShapeDebug = -1, gLocShapeHasHaze = -1, gLocShapeSunEye = -1, gLocShapeUpEye = -1, gLocShapeSunOn = -1,
	gLocShapeSunReal = -1, gLocShapeShine = -1, gLocShapeMaster = -1,
	gLocShapeLightMode = -1, gLocShapeLightMask = -1, gLocShapeSkyFill = -1,
	gLocShapeSkyAmbTint = -1, gLocShapeSpec = -1, gLocShapeSkyRefl = -1, gLocShapeRim = -1;
static bool gShapeLight = true;    // TangerineTrees::SetShapeLight(0|1)
// Soft particles: fades translucent smoke, explosions, trails, and jet flames smoothly against opaque scene depth
// copied once per frame into TEX_ID_FX_DEPTH. Preserves blend modes so additive blasts never leave dark halos.
static const char* SOFT_FX_VERT_SRC =
"#version 330 compatibility\n"
"out vec2 vUv;\n"
"out vec4 vCol;\n"
"out float vEyeDist;\n"
"void main() {\n"
"    gl_Position = ftransform();\n"
"    vEyeDist = -(gl_ModelViewMatrix * gl_Vertex).z;\n"
"    vUv = gl_MultiTexCoord0.xy;\n"
"    vCol = gl_Color;\n"
"}\n";

static const char* SOFT_FX_FRAG_SRC =
"#version 330 compatibility\n"
"uniform sampler2D uBase;\n"
"uniform sampler2D uFxDepth;\n"
"uniform vec2 uVpOrigin;\n"
"uniform vec2 uVpSize;\n"
"uniform vec2 uProjZ;\n"
"uniform float uSoftDist;\n"
"uniform int uScaleRgb;\n"
"uniform float uAlphaRef;\n"
"uniform int uFogMode;\n"
"uniform vec3 uFogColor;\n"
"uniform vec3 uFogParams;\n"
"in vec2 vUv;\n"
"in vec4 vCol;\n"
"in float vEyeDist;\n"
"out vec4 fragColor;\n"
"void main() {\n"
"    vec4 col = texture(uBase, vUv) * vCol;\n"
"    if (uAlphaRef >= 0.0 && col.a <= uAlphaRef) discard;\n"
"    vec2 suv = (gl_FragCoord.xy - uVpOrigin) / uVpSize;\n"
"    float sd = texture(uFxDepth, suv).r;\n"
"    float fd = gl_FragCoord.z;\n"
"    float fade = 1.0;\n"
"    if (sd < 0.99999) {\n"
"        float denomS = (sd * 2.0 - 1.0) + uProjZ.x;\n"
"        float denomF = (fd * 2.0 - 1.0) + uProjZ.x;\n"
"        float dScene = (denomS >= -1e-6) ? 1e6 : (uProjZ.y / denomS);\n"
"        float dFrag = (denomF >= -1e-6) ? 1e6 : (uProjZ.y / denomF);\n"
"        fade = smoothstep(0.0, max(uSoftDist, 1e-4), dScene - dFrag);\n"
"    }\n"
"    if (uFogMode == 1) {\n"
"        float f = clamp((uFogParams.y - vEyeDist) / max(uFogParams.y - uFogParams.x, 1e-4), 0.0, 1.0);\n"
"        col.rgb = mix(uFogColor, col.rgb, f);\n"
"    } else if (uFogMode == 2) {\n"
"        float f = clamp(exp(-uFogParams.z * max(vEyeDist, 0.0)), 0.0, 1.0);\n"
"        col.rgb = mix(uFogColor, col.rgb, f);\n"
"    } else if (uFogMode == 3) {\n"
"        float e = uFogParams.z * max(vEyeDist, 0.0);\n"
"        float f = clamp(exp(-e * e), 0.0, 1.0);\n"
"        col.rgb = mix(uFogColor, col.rgb, f);\n"
"    }\n"
"    if (uScaleRgb != 0) col.rgb *= fade;\n"
"    col.a *= fade;\n"
"    fragColor = col;\n"
"}\n";

static GLuint gSoftFxProg = 0;
static GLint gLocSoftBase = -1, gLocSoftDepth = -1, gLocSoftVpOrigin = -1, gLocSoftVpSize = -1,
	gLocSoftProjZ = -1, gLocSoftDist = -1, gLocSoftScaleRgb = -1, gLocSoftAlphaRef = -1,
	gLocSoftFogMode = -1, gLocSoftFogColor = -1, gLocSoftFogParams = -1;
static GLsizei gFxDepthW = 0, gFxDepthH = 0;
static GLint gFxVp[4] = {};
static float gFxProj[16] = {};
static GLint gFxReadFbo = 0, gFxReadBuf = GL_BACK;
static bool gFxDepthValid = false, gFxDepthFailed = false;
static float gSoftParticles = 0.75f; // TangerineTrees::SetSoftParticles(0..3), fade distance in metres
static bool gInSoftFx = false;
static unsigned gSoftFxDraws = 0;

static float gShapeSkyFill = 1.0f; // TangerineTrees::SetShapeSkyFill(0..3)
static float gShapeSpec = 1.0f;    // TangerineTrees::SetShapeSpec(0..3)
static float gShapeRim = 0.0f;     // TangerineTrees::SetShapeRim(0..1), off by default
static GLuint gStructProg = 0;
static GLint gLocStructHazeDist = -1;
static GLint gLocStructVisDist = -1;
static GLint gLocStructHazeColor = -1;
static GLint gLocStructSkyWeight = -1;
static GLint gLocStructVpOrigin = -1;
static GLint gLocStructVpSize = -1;
static GLint gLocStructReliefStrength = -1;
static GLint gLocStructGlowStrength = -1;
static GLint gLocStructBldDebug = -1;
static GLint gLocStructAtSeed = -1, gLocStructMaster = -1;
static bool gAntiTile = true;      // TangerineTrees::SetAntiTile
static float gAtSeed = 0.0f;       // the building being drawn, 0..1020: copies vary apart
static float gMasterSent[2][8];    // uMaster as the structure and the shape program hold it (setBatchMaster)
// What the shape program holds besides (beginStructureFog). A player is a dozen batches that all want the same: sending
// it again for each took 3% of the frame. Four bytes each, so that memcmp sees no padding.
struct ShapeUniforms {
	int lightMode, lightMask;
	float skyWeight, relief, debug, hazed, vp[4], sun[3], up[3], sunOn, sunReal, shine, skyFill, skyTint[3], spec, skyRefl, rim;
};
static ShapeUniforms gShapeSent;
static bool gBatchRelief = false;  // the program bound now draws remasters' reliefs, from unit 7
static GLuint gReliefBound = 0;    // and the one bound there, 0 before the first
static int gBldDebug = 0;          // TangerineTrees::SetBuildingDebug: 1 swaps tinted, 2 the relief's light factor alone
static bool gBldNormals = true;    // TangerineTrees::SetBuildingNormals: relief lit by the map's sun, 0 from the top left
static GLint gLocStructSunEye = -1, gLocStructUpEye = -1, gLocStructSunOn = -1;
static GLint gLocStructSkySunMul = -1, gLocStructSkyAmbMul = -1;
static float gBldShine = 0.2f;     // TangerineTrees::SetBuildingShine: highlights and sky reflection from materials.csv
                                   // (0.2: the user's choice in game; 1 was a bit too strong)
static bool gBldLamps = true;      // TangerineTrees::SetBuildingLamps: indoor highlights from the lightmap's slope
static GLint gLocStructSunReal = -1, gLocStructShine = -1, gLocStructBloomOut = -1, gLocStructLamps = -1;
// Camera rotation (world to eye, GL column-major 3x3), read where the terrain is drawn: there the modelview is the
// camera's own matrix, while a building's draw adds the building's rotation. Older than 250 ms, it is not used.
static float gViewRot[9];
static LARGE_INTEGER gViewTick = {};
// The map's sun. Planet::load (0x4aa270) writes the shadow-casting planet's light direction, pointing away from the sun,
// to Planet::shadowDirection and sets Planet::shadows; the engine's player shadows read the same two
// (ShapeBase::onSimRenderQueryImage). Pointers so the tests can stand in for the engine.
#ifdef TANGERINE_TEST
static const float kTestNoSunDir[3] = {};
static const char kTestNoShadows = 0;
static const float* gPlanetShadowDir = kTestNoSunDir;
static const char* gPlanetShadows = &kTestNoShadows;
#else
static const float* gPlanetShadowDir = (const float*)0x6d24fc;
static const char* gPlanetShadows = (const char*)0x725038;
#endif
static float gBldRelief = 1.0f;    // TangerineTrees::SetBuildingRelief
static float gBldGlow = 1.0f;      // TangerineTrees::SetBuildingGlow
static float gBldDetailRange = 6.0f; // TangerineTrees::SetBuildingDetail: each interior detail level kept to k x its range
static bool gBldDetailPatched = false;

static HGLRC gLastContext = NULL;
static bool gGlReady = false;
static bool gGlFailed = false;
static std::string gGlVersionStr;
static std::string gGlRendererStr;
static int gCardMb = 0; // the graphics card's own memory; 0: not known

static GLuint gTerrainProg = 0;
static GLint gLocMatMap = -1;
static GLint gLocPhysLut = -1;
static GLint gLocTileArray = -1;
static GLint gLocLightMap = -1;
static GLint gLocNormalArray = -1;
static GLint gLocDetailArray = -1;
static GLint gLocSkyTex = -1;
static GLint gLocMode = -1;
static GLint gLocHasTileArray = -1;
static GLint gLocHasNormalArray = -1;
static GLint gLocHasDetailArray = -1;
static GLint gLocHasSkyTex = -1;
static GLint gLocTileSliceCount = -1;
static GLint gLocSquareSize = -1;
static GLint gLocAlpha = -1;
static GLint gLocShowGrid = -1;
static GLint gLocHazeColor = -1;
static GLint gLocStockSky = -1;
static GLint gLocDetailStrength = -1;
static GLint gLocNormalStrength = -1;
static GLint gLocLightingStrength = -1;
static GLint gLocSunDir = -1;
static GLint gLocViewportOrigin = -1;
static GLint gLocViewportSize = -1;
static const int kSkyTexW = 256;
static const int kSkyTexH = 128;
static const int kSkyPboMip = 3;   // 256x128 -> mip 3 is 32x16 (2048 bytes)
static const int kSkyPboW = 32;
static const int kSkyPboH = 16;

static GLint gLocSkyBlend = -1;
static GLint gLocSkyClamp = -1;
static GLint gLocAtmoFog = -1;
static GLint gLocHazeDist = -1;
static GLint gLocVisDist = -1;
static GLint gLocOcclusionStrength = -1;
static GLint gLocSkyAmbient = -1;
static GLint gLocFacetStrength = -1;
static GLint gLocEdgeStrength = -1;
static GLint gLocPolyGridStrength = -1;
static GLint gLocPicmip = -1;
static GLint gLocSaturation = -1;
static GLint gLocDynCount = -1, gLocDynPos = -1, gLocDynCol = -1, gLocDynBloom = -1;
static GLint gLocSkySunMul = -1, gLocSkyAmbMul = -1;
struct WetLocs { // of WET_SRC, in one program
	GLint wet, time, debug, map, cover, seen, seenDepth, seenMap, seenProj, seenVp, seenDist;
	void find(GLuint prog);
};
static WetLocs gWetTerrain = {}, gWetStruct = {};
static GLint gLocHillShadowTex = -1, gLocHasHillShadow = -1, gLocHillShadow = -1;
static GLint gLocShadowLift = -1;
static GLint gLocMist = -1;
static GLint gLocMapNormals = -1;
static GLint gLocHasMapNormals = -1;
static GLint gLocMistFade = -1;
static GLint gLocSceneTex = -1;

static GLuint gMatMapTex = 0;
static GLuint gPhysLutTex = 0;
static GLuint gTileArrayTex = 0;
static GLuint gLightMapTex = 0;
static GLuint gNormalArrayTex = 0;
static GLuint gDetailArrayTex = 0;
static GLuint gSkyTex = 0;
static GLuint gSkyFbo = 0;
static bool gHasTileArray = false;
static bool gHasNormalArray = false;
static bool gHasDetailArray = false;
static bool gHasSkyTex = false;
static int gTileArrayRes = 0;
static int gTileSliceCount = 0;
static int gOverrideCount = 0;
static int gNormalOverrideCount = 0;

static GLuint gVao = 0;
static GLuint gVbo = 0;
static GLuint gEbo = 0;
static bool gFxaa = true;             // FXAA over the 3D view, before the HUD draws over it
static GLuint gFxaaProg = 0;
static bool gFxaaFailed = false;      // shader failed on this context: stay stock
static GLint gFxaaTexW = 0, gFxaaTexH = 0; // TEX_ID_FXAA's allocated size
static GLint gLocFxaaTex = -1, gLocFxaaRcp = -1, gLocFxaaOrigin = -1;
static float gSharpen = 0.3f;          // contrast-adaptive sharpening after FXAA, 0..1 (0 = off)
static GLuint gSharpProg = 0;
static bool gSharpFailed = false;
static GLint gLocSharpTex = -1, gLocSharpRcp = -1, gLocSharpOrigin = -1, gLocSharpAmount = -1;
static GLuint gSmoothFbo = 0;
static GLsizei gSmoothW = 0, gSmoothH = 0;     // TEX_ID_SMOOTH's allocated size
static GLsizei gSkyDepthW = 0, gSkyDepthH = 0; // TEX_ID_AO_DEPTH's
static float gBloom = 1.0f;            // bloom from remastered buildings' glow cores, 0..4 (0 = off)
static bool gGlowSeen = false;         // something that marks its glow in the frame's alpha was drawn: without it, no bloom
static int gBloomDebug = 0;            // TangerineTrees::SetBloomDebug: 1 the glow marks alone, 2 the bloom alone
static GLuint gBloomProg = 0, gBloomFbo = 0;
static bool gBloomFailed = false;
static GLint gBloomW = 0, gBloomH = 0; // TEX_ID_BLOOM_A/B's allocated size (a quarter of the view)
static GLint gLocBloomTex = -1, gLocBloomMode = -1, gLocBloomDir = -1, gLocBloomSigma = -1, gLocBloomRcp = -1,
	gLocBloomOrigin = -1, gLocBloomAmount = -1;
static float gSunShafts = 0.25f;       // TangerineTrees::SetSunShafts(0..1), subtle low default
static GLuint gShaftsProg = 0, gShaftsFbo = 0;
static bool gShaftsFailed = false;
static GLint gLocShaftTex = -1, gLocShaftDepth = -1, gLocShaftMode = -1, gLocShaftProj = -1, gLocShaftProjOff = -1,
	gLocShaftVp = -1, gLocShaftOrigin = -1, gLocShaftWin = -1, gLocShaftSize = -1, gLocShaftDstRcp = -1,
	gLocShaftSkyDist = -1, gLocShaftSunUv = -1, gLocShaftAspect = -1, gLocShaftStepSpan = -1,
	gLocShaftColor = -1, gLocShaftAmount = -1;
static bool gShaftsLastRan = false;
static const char* gShaftsLastSkip = "off";
static float gShaftsLastUv[2] = { 0.0f, 0.0f };
static float gShaftsLastFwd = 0.0f;
static float gBounce = 0.0f;           // TangerineTrees::SetBounce(0..2): nearby lit surfaces tint each other (0 = off)
static int gBounceDebug = 0;           // TangerineTrees::SetBounceDebug: 1 the tint alone, on plain grey
static float gReflect = 0.0f;          // TangerineTrees::SetReflect(0..2): building metal reflects what is on screen (0 = off)
static int gReflectDebug = 0;          // TangerineTrees::SetReflectDebug: 1 the reflections alone, on black
static GLuint gBounceProg = 0, gBounceFbo = 0; // both the light bounce's and the reflections'
static bool gBounceFailed = false;
static GLint gBounceW = 0, gBounceH = 0;           // TEX_ID_BOUNCE_* allocated size (half the view's)
static GLint gBounceCleanW = 0, gBounceCleanH = 0; // TEX_ID_BOUNCE_CLEAN's
static bool gBounceView = false;       // gBounceProj and gBounceVp hold this view's
static bool gBounceClean = false;      // TEX_ID_BOUNCE_CLEAN holds this view's solid part
static float gBounceProj[16] = {};
struct BounceSeen { // for Info: where the view came from, and the images drawn before [0] and after [1] the clean copy
	const char* from = "none";
	unsigned solid[2] = {}, clear[2] = {};
	bool ran = false, reflected = false;
};
static BounceSeen gBounceNow, gBounceLast;
static GLint gBounceVp[4] = {};
static GLint gLocBounceTex = -1, gLocBounceDepth = -1, gLocBounceSrc = -1, gLocBounceAux = -1, gLocBounceMode = -1,
	gLocBounceProj = -1, gLocBounceProjOff = -1, gLocBounceVp = -1, gLocBounceWin = -1, gLocBounceOrigin = -1,
	gLocBounceFade = -1, gLocBounceDir = -1, gLocBounceStrength = -1, gLocBounceClean = -1, gLocBounceMask = -1,
	gLocBounceMetal = -1;
// Reflections share the light bounce's program, buffers and view (both off: none of it exists).
static bool reflectWanted() { return (gReflect > 0.0f || gReflectDebug) && gMode > 0 && !gBounceFailed; }
static float gAo = 0.0f;               // ambient occlusion strength, 0..2 (0 = off)
static float gAoRadius = 1.5f;         // how far occlusion reaches, metres
static float gSunShadow = 0.0f;        // screen-space sun shadows' strength, 0..1 (0 = off); needs the map's own sun
static float gAoBias = 0.5f;           // TangerineTrees::SetAoBias: sine of the smallest rise that occludes (30 degrees:
                                       // the terrain mesh folds less, so its triangles do not outline themselves)
static int gAoDebug = 0;               // TangerineTrees::SetAoDebug: 1 the occlusion alone (white: none), 2 the facing
static GLuint gAoProg = 0, gAoFbo = 0;
static bool gAoFailed = false;
static GLint gAoW = 0, gAoH = 0;       // TEX_ID_AO_* allocated size (the view's)
static GLint gLocAoTex = -1, gLocAoMode = -1, gLocAoProj = -1, gLocAoProjOff = -1, gLocAoVp = -1, gLocAoOrigin = -1, gLocAoWin = -1,
	gLocAoRadius = -1, gLocAoStrength = -1, gLocAoBias = -1, gLocAoSun = -1, gLocAoShadow = -1, gLocAoFade = -1, gLocAoDir = -1,
	gLocAoScene = -1, gLocAoSceneDepth = -1, gLocGroundColor = -1;
static bool gGroundColorValid = false;
static GLsizei gGroundColorW = 0, gGroundColorH = 0;
// Only shapes cast contact shadows by default: interior and terrain lightmaps and hill shadows already hold the sun
// shadows buildings and terrain cast, and a screen-space march sees only their silhouettes (outlines on the ground,
// thin lines behind ridges, sun shadows inside sealed rooms).
static int gContactMask = 2;           // TangerineTrees::SetContactMask, not saved: 2 shapes only, 1 terrain occludes
                                       // too, 0 terrain and buildings too (v0.7.0)
static bool gBldStencilOk = false;     // stencil texturing (GL 4.3), checked by ensureAo
static int gBldMaskFrame = 0;          // this frame: 0 nothing marked, 1 bit cleared and buildings marked, -1 no stencil
static GLint gBldStencilBits = -1;     // the view's stencil bits, read at the first mark (Info)
static GLsizei gBldMaskW = 0, gBldMaskH = 0;
static GLint gLocAoBldMask = -1, gLocAoBldMaskOn = -1;
// Shape shadows from a sun map: the whole of every shape in view is drawn from the sun, not just the pixels or the faces
// the camera sees. A second map holds the first building or terrain surface the sun meets. Only that surface can be in a
// shape's shadow, as nothing below it is in the sun: a flyer shades the roof, not the room, and the near side of a hill,
// not the valley behind it. Replaces the contact march while SetContactMask is 2.
static int gShapeShadow = 1;           // TangerineTrees::SetShapeShadow, not saved: 1 sun map, 0 contact march
static const GLsizei SUN_MAP_SIZE = 4096;
static const float SUN_MAP_R = 64.0f, SUN_MAP_SPAN = 600.0f; // metres: half its width, and its whole depth
static GLuint gSunFbo[2] = {};         // the shapes, and the buildings and terrain
static bool gSunFailed = false;        // in this GL context
static bool gSunNoHook = false;        // hookCullFaces could not be installed: the march stays
static float gSunMap[3][4] = {};       // eye space to the sun map's clip space, by rows
static float gViewPos[3] = {};         // the camera in the world, taken with gViewRot
static GLint gLocAoSunOn = -1, gLocAoSunDepth = -1, gLocAoSunBlock = -1, gLocAoSunMap = -1;
// The mesh the engine is choosing camera-facing triangles from (hookCullFaces); the flush that follows draws them.
struct SunMesh {
	int faces;               // 0: none pending
	const float* verts;      // 4 floats each, object space
	const int* corners;      // 3 vertex numbers per face
	int kept, first;         // corners the engine kept, and the first of them
	int held;                // a HeldPart: its first corner in gPartVbo, counted from 1; 0: it is not there
};
static SunMesh gSunMesh = {};
static bool gOwnDraw = false;          // castOwnBody is running: meshes are copied, nothing reaches the screen
// Body parts. For every part of every player, item and turret the engine picks the faces towards the camera and copies
// their corners in every frame, and the driver reads them all anew: a quarter of the frame in a crowd. A part's corners
// never change, so from its first draw on they stay on the graphics card. The engine is then given one triangle of it, by
// which we see that the part is still the one we know, and the card leaves out the faces turned away. Parts that reach
// into the haze go the engine's way: their corners carry the haze of the moment.
struct HeldPart {
	const int* corners;     // the engine's list of them, 3 a face
	int faces;              // 0: not seen yet
	int at;                 // its first byte in gPartVbo
	std::vector<char> copy; // the corners as they lie there: all positions (4 floats), normals (4), coordinates (2)
	float mid[3], radius;
	bool held, lit;
	int changes;            // times it was not the same any more; over 4: always the engine's way
	int turn;               // the face to compare next, another one each time
};
static bool gHoldParts = true;                           // TangerineTrees::SetHoldParts, for comparing
static std::unordered_map<const void*, HeldPart> gParts; // by the planes of its faces: a list for each animation frame
static const int PART_ROOM = 4 << 20, PART_CORNER = 40;  // bytes; 32 players use a tenth of it
static GLuint gPartVbo = 0;
static int gPartEnd = 0;               // bytes in use
static int gPartGeneration = 0;        // the engine's texture cache when it was emptied last: another one, another map
static int gPartView = 0;              // 1: this view may use it, -1: not, 0: not looked yet
static GLenum gPartSkip = 0;           // the side of a face the card leaves out in this view, 0: not looked yet
static const char* gPartSurface = NULL; // the engine's surface, from the last batch
static HeldPart* gPart = NULL;         // the part the next batch draws, the corners the engine was given of it, and where
static int gPartFirst = 0, gPartKept = 0; // the first of them lies
static float gPartSpot[3] = {};
static float gOwnGunOff = -1.0f;       // Info: largest difference from the engine's own placing of the weapon, -1 not yet seen
// What this view casts and what stops it, in object space with its matrices, drawn once by drawSunMaps.
struct SunBatch { float modelview[16], proj[16]; GLuint vbo; GLint first; GLsizei count; bool own; };
static std::vector<float> gCasterVerts;
static std::vector<SunBatch> gCasters, gBlockers;
struct BldMesh { const void *geometry, *points; int surfaces; float box[6]; GLuint vbo; GLsizei count; };
static std::vector<BldMesh> gBldMeshes; // buildings' triangles, one buffer per geometry
// Info: where the engine drew each building of this view (its InteriorShape), and the largest difference from noteBlocker's
// own placing in any matrix element, -1 not yet seen.
struct BldDrawn { const char* object; float modelview[16]; };
static std::vector<BldDrawn> gBldDrawn;
static float gBldOff = -1.0f;
static const char* gSunWorld = NULL;    // the SimTerrain this view drew: leads to the map's buildings (noteBuildings)
static GLuint gSunVao = 0, gCasterVbo = 0;
// The whole map's terrain at full detail, in blocks of 16x16 squares, and where this view drew it (seen).
struct SunTerrain { GLuint vbo, ebo; const void* block; int squareSize; uint64_t epoch; float modelview[16], proj[16]; bool seen; };
static SunTerrain gSunTerrain = {};
// Info: meshes that passed the engine's face step, those that became casters and their triangles, opaque batches that
// matched no mesh, batches of another view, buildings over the map and their triangles; in first person the player's own
// meshes, those that became casters, and the mounted items asked for; players whose eyes the camera is at, terrain blocks
// drawn, all buildings listed.
struct SunStats {
	unsigned meshes, casters, triangles, unmatched, otherProj, buildings, wallTriangles, ownMeshes, own, ownItems, hidden,
		terrainBlocks, listed;
};
static SunStats gSunStats = {}, gSunLast = {};
// Rain and snow (drawWeather). The engine's Snowfall object says whether, which and how much; the drops are ours.
static float gWeather = 0.5f;          // TangerineTrees::SetWeather(0..2): how much of it, 0 the engine's own drawing
static int gWeatherDebug = 0;          // TangerineTrees::SetWeatherDebug: 1 drops that a roof stops are drawn, in red
struct Weather {
	bool pending;                      // this view has weather: applyFxaa draws it once the solid things are complete
	bool rain;
	float amount, wind[2], haze[3];    // the map's: 0..1 of the most drops, m/s, the fog's colour
	float rot[9], pos[3], proj[16];    // the view's camera, laid out like gViewRot and gViewPos, and its projection
	GLint vp[4];
	GLfloat range[2];
	const char* object;                // the Snowfall object: leads to the map's buildings like gSunWorld
	double time, drift[4][3];          // seconds, and how far each layer of drops has moved
	float fall[3], velocity[3];        // of the drops and of the camera, m/s
	bool moved;                        // last holds the camera of `since` seconds ago
	float last[3], since, before[3];   // before: the camera of the view before
	float share;                       // how much of the camera's own motion the drops show
	// The cover map: how far the drops fall before they meet a roof or the ground, seen along their fall.
	float steady[3];                   // the drops' fall without the gusts, which the map looks along: a dry edge stays put
	bool cover, ground;                // it is drawn; with the terrain
	double coverTime;
	const char* coverObject;
	float coverPos[3], axis[3][3], origin[3];
	unsigned buildings;
	// Its sound (hearWeather), from a small copy of the cover map.
	bool hearAsked, hearKnown;         // gWxPbo will soon hold a copy; one has been read
	double hearTime, heardTime;
	struct { float axis[3][3], origin[3]; } hearing[2]; // of the copy asked for and of the one read
	// The view before, which puddles mirror: TEX_ID_FXAA and TEX_ID_AO_DEPTH hold it. seenVp and seenDist as in WET_SRC.
	bool seen;
	float seenRot[9], seenPos[3], seenProj[16], seenVp[4], seenDist[2];
	float roofed, muffled;             // 0..1: how much of the 3 m around the camera is under a roof; 0 all of it is heard .. 1 nothing
};
static Weather gWx = {};
static int gWxSeen = 0;                // frames for which weather counts as present after its last view
static bool gWxSwallow = false;        // the engine's own weather draw is running: nothing of it reaches the screen
static bool gWxFailed = false;         // in this GL context
static bool gHudHooked = false;        // applyFxaa runs in every view
static int gRoofRain = 0;              // the handle of the rain sound for under a roof (hookWeatherQuery)
static float gRoofIn = 0.0f;           // Weather::muffled, a little later
static GLuint gWxProg = 0, gWxFbo = 0, gWxVao = 0, gWxPbo = 0, gWxHearFbo = 0;
static const GLsizei WX_MAP_SIZE = 2048, WX_HEAR_SIZE = 128;
static const float WX_MAP_R = 64.0f, WX_MAP_SPAN = 600.0f; // metres: half its width, and its whole depth
static float gWet = 0.0f;              // how wet the ground is, up to 1; below 0: how much snow lies (moveWet)
static bool weatherWanted() { return gWeather > 0.0f && gMode > 0 && !gWxFailed && gWxSeen > 0; }
static float gAoProj[16] = {};          // the 3D view's projection, taken at the terrain pass
static GLint gAoVp[4] = {};             // and its viewport (window pixels)
static bool gAoProjValid = false;       // set by this frame's terrain pass when it is a perspective view
static bool gAoIndoor = false;          // taken at a building instead, for ambient occlusion alone (captureAoIndoor)
static GLsizei gGroundW = 0, gGroundH = 0;
static GLint gGroundFbo = 0, gLocGroundDepth = -1, gLocGroundLift = -1;
static float gGroundDrop = 0;
static float gToneCurve = 0.0f;        // S-shaped tone curve on brightness, 0..1 (0 = off)
static int gGrade = 0;                 // colour grade: 0 off, else 1 + index into gLutNames
static float gGradeStrength = 1.0f;    // how much of the grade is mixed in, 0..1
static std::vector<std::string> gLutNames;   // plugins\TangerineTrees\luts\*.png stems, sorted
static bool gLutScanned = false;
static std::vector<uint8_t> gLutRgba;  // the chosen grade's strip, gLutN * gLutN wide and gLutN high
static int gLutN = 0;
static bool gLutDirty = false;         // gLutRgba waits to be uploaded (commands do not call OpenGL)
static bool gLutTexValid = false;      // TEX_ID_LUT holds an upload in this context
static GLuint gGradeProg = 0;
static bool gGradeFailed = false;
static GLint gLocGradeTex = -1, gLocGradeLut = -1, gLocGradeRcp = -1, gLocGradeOrigin = -1, gLocGradeCurve = -1,
	gLocGradeAmount = -1, gLocGradeN = -1;
static GLuint gSceneFbo = 0;          // sky + haze bank: what far terrain and buildings dissolve into
static bool gSceneValid = false;      // TEX_ID_SCENE holds this frame's view
static float gMistDist = 0.0f;        // set by the last terrain pass: visibleDistance, or 0 = draw no haze bank
static float gMistFade[2] = { 0.0f, 0.0f }; // world heights, one pair per map
static uint64_t gMistEpoch = 0;       // gCacheEpoch gMistFade was computed for (0 = none)
static uint64_t gMapNormalsEpoch = 0; // gCacheEpoch the per-map normals texture was built for (0 = none)
static const void* gMapNormalsBlock = NULL;
static float gHillShadow = 0.3f; // TangerineTrees::SetHillShadow(0..1)
static uint64_t gHillShadowEpoch = 0;
static const void* gHillShadowBlock = NULL;
static int gHillShadowSq = 0;
static float gHillShadowSun[3] = { 0.0f, 0.0f, 0.0f };
static bool gHillShadowSunDirty = false;
static bool gHillShadowSunReal = false;
static bool gHillShadowFromSky = false;
static double gHillShadowBuildMs = 0.0;
enum { BackdropPending, BackdropDone, BackdropUsed };
static int gBackdrop = BackdropPending; // Pending at frame start, Done before the first building or terrain, Used after terrain
static size_t gVboCapacityVerts = 0;
static size_t gEboCapacityIndices = 0;

static const void* gLastBlock = NULL;
static const uint8_t* gLastMatMap = NULL;
static const void* gLastMatList = NULL;
static uint32_t gLastMatMapHash = 0;

// Zero-stall async decode + incremental GPU upload state (4 slices/frame -> < 2ms/frame!).
enum StreamStage { StreamIdle = 0, StreamWaitAsync = 1, StreamUploading = 2 };
struct StreamUploadState {
	StreamStage stage;
	int targetRes;
	int mipLevels;
	int denseCount;
	int sliceCount;
	int overrideLoaded;
	int normalLoaded;
	bool relief; // wantsTerrainRelief() when the load began
	int nextSlice;
	bool glAllocated;
	double maxBatchMs;
	std::vector<int> usedMats;
	std::vector<std::string> tilePaths;
	std::vector<std::string> nrmPaths;
	std::vector<std::vector<uint8_t>> stockTiles;
	std::vector<int> stockW;
	std::vector<int> stockH;
	std::vector<std::string> detPaths;
};
static StreamUploadState gStream = {};
static AsyncDecodeJob* gAsyncJob = NULL;
static bool gClearCacheWhenJobIdle = false;

static std::vector<DiagVert> gVerts;
static std::vector<uint16_t> gVertIds;
static std::vector<uint16_t> gIndices;
static std::vector<float> gSmoothNormals;
static MaterialRecord gMatRecords[256];
static int gMatListCount = 0;

struct FrameStats {
	int squareSize;
	int trsVertCount;
	int level0Squares;
	int level0DynSquares;
	int midSquares;
	int farSquares;
	int emittedTris;
	double lastRenderMs;
};
static FrameStats gStats = {};

static uint32_t quickHashMatMap(const uint8_t* data, size_t len) {
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < len; i += 64) {
		h ^= data[i];
		h *= 16777619u;
	}
	return h;
}

// src2..src4: further parts appended to src (shared GLSL), in order.
static GLuint compileShader(GLenum type, const char* src, const char* src2 = NULL, const char* src3 = NULL, const char* src4 = NULL) {
	GLuint sh = glfn.glCreateShader(type);
	if (!sh) return 0;
	const char* parts[4] = { src, src2, src3, src4 };
	const int count = src4 ? 4 : src3 ? 3 : src2 ? 2 : 1;
	glfn.glShaderSource(sh, count, parts, NULL);
	glfn.glCompileShader(sh);
	GLint ok = 0;
	glfn.glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[1024] = {};
		GLsizei n = 0;
		glfn.glGetShaderInfoLog(sh, sizeof(log) - 1, &n, log);
		warn("TangerineTrees: shader compile error: %s", log);
		glfn.glDeleteShader(sh);
		return 0;
	}
	return sh;
}

// vsrc NULL: fragment stage only, the vertices keep fixed-function processing (lighting).
static GLuint buildProgram(const char* vsrc, const char* fsrc, const char* fsrc2 = NULL, const char* fsrc3 = NULL, const char* fsrc4 = NULL) {
	GLuint vs = vsrc ? compileShader(GL_VERTEX_SHADER, vsrc) : 0;
	if (vsrc && !vs) return 0;
	GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsrc, fsrc2, fsrc3, fsrc4);
	if (!fs) {
		if (vs) glfn.glDeleteShader(vs);
		return 0;
	}
	GLuint prog = glfn.glCreateProgram();
	if (vs) glfn.glAttachShader(prog, vs);
	glfn.glAttachShader(prog, fs);
	glfn.glLinkProgram(prog);
	if (vs) glfn.glDeleteShader(vs);
	glfn.glDeleteShader(fs);
	GLint ok = 0;
	glfn.glGetProgramiv(prog, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[1024] = {};
		GLsizei n = 0;
		glfn.glGetProgramInfoLog(prog, sizeof(log) - 1, &n, log);
		warn("TangerineTrees: program link error: %s", log);
		glfn.glDeleteProgram(prog);
		return 0;
	}
	return prog;
}

static void dropBuildingSwaps(bool contextLost, bool keep = false);

static void resetGLHandlesForNewContext() {
	dropBuildingSwaps(true); // the old context's textures are gone with it
	gTerrainProg = 0;
	gStructProg = 0;
	gShapeProg = 0;
	gSoftFxProg = 0;
	gFxDepthW = gFxDepthH = 0;
	gFxReadFbo = 0;
	gFxReadBuf = GL_BACK;
	gFxDepthValid = false;
	gFxDepthFailed = false;
	gVbo = 0;
	gEbo = 0;
	gVao = 0;
	gVboCapacityVerts = 0;
	gEboCapacityIndices = 0;
	gMatMapTex = 0;
	gPhysLutTex = 0;
	gTileArrayTex = 0;
	gLightMapTex = 0;
	gNormalArrayTex = 0;
	gDetailArrayTex = 0;
	gSkyTex = 0;
	gSkyFbo = 0;
	gSceneFbo = 0;
	gSceneValid = false;
	gFxaaProg = 0;
	gFxaaFailed = false;
	gSharpProg = 0;
	gSharpFailed = false;
	gSmoothFbo = 0;
	gSmoothW = gSmoothH = 0;
	gBloomProg = gBloomFbo = 0;
	gBloomFailed = false;
	gBloomW = gBloomH = 0;
	gShaftsProg = gShaftsFbo = 0;
	gShaftsFailed = false;
	gShaftsLastRan = false;
	gShaftsLastSkip = "context reset";
	gAoProg = gAoFbo = 0;
	gAoFailed = false;
	gAoW = gAoH = 0;
	gAoProjValid = gAoIndoor = false;
	gBounceProg = gBounceFbo = 0;
	gBounceFailed = false;
	gBounceW = gBounceH = gBounceCleanW = gBounceCleanH = 0;
	gBounceView = gBounceClean = false;
	gGradeProg = 0;
	gGradeFailed = false;
	gLutDirty = (gLutN > 0 && !gLutRgba.empty());
	gLutTexValid = false;
	gSkyDepthW = gSkyDepthH = 0;
	gGroundW = gGroundH = 0;
	gGroundColorW = gGroundColorH = 0;
	gGroundColorValid = false;
	gGroundDrop = 0;
	gBldMaskW = gBldMaskH = 0;
	gBldMaskFrame = 0;
	gBldStencilOk = false;
	gSunFbo[0] = gSunFbo[1] = gSunVao = gCasterVbo = 0;
	gSunTerrain = {};
	gSunFailed = false;
	gWxProg = gWxFbo = gWxVao = gWxPbo = gWxHearFbo = 0;
	gWxFailed = false;
	gWx.cover = gWx.hearAsked = false;
	gBldMeshes.clear(); // their buffers are gone with the context
	gParts.clear();
	gPart = NULL;
	gPartVbo = 0;
	gPartView = 0;
	gPartSurface = NULL;
	gCasters.clear();
	gBlockers.clear();
	gCasterVerts.clear();
	gFxaaTexW = gFxaaTexH = 0;
	gMistDist = 0.0f;
	gMapNormalsEpoch = 0;
	gMapNormalsBlock = NULL;
	gHillShadowEpoch = 0;
	gHillShadowBlock = NULL;
	gHillShadowSq = 0;
	gHillShadowSunDirty = false;
	gHillShadowSunReal = false;
	gHillShadowFromSky = false;
	gSkyPbo[0] = gSkyPbo[1] = 0;
	gSkyPboPrimed[0] = gSkyPboPrimed[1] = false;
	gSkyPboIdx = 0;
	gHasSkyAvg = false;
	gSkyBlitValid = false;
	gSkyPboTimerInit = false;
	gLastSkyVp[0] = gLastSkyVp[1] = 0;
	gHasTileArray = false;
	gHasNormalArray = false;
	gHasDetailArray = false;
	gHasSkyTex = false;
	gTileArrayRes = 0;
	gTileSliceCount = 0;
	gOverrideCount = 0;
	gNormalOverrideCount = 0;
	gLastBlock = NULL;
	gLastMatMap = NULL;
	gLastMatList = NULL;
	gStream.stage = StreamIdle;
	gStream.glAllocated = false;
	gGlReady = false;
	gGlFailed = false;
}

#ifdef TANGERINE_TEST
static void releaseGLResources() {
	if (gGlReady) {
		if (gTerrainProg) glfn.glDeleteProgram(gTerrainProg);
		if (gStructProg) glfn.glDeleteProgram(gStructProg);
		if (gShapeProg) glfn.glDeleteProgram(gShapeProg);
		if (gSoftFxProg) glfn.glDeleteProgram(gSoftFxProg);
		if (gFxDepthW) glDeleteTextures(1, &TEX_ID_FX_DEPTH);
		if (gVbo) glfn.glDeleteBuffers(1, &gVbo);
		if (gEbo) glfn.glDeleteBuffers(1, &gEbo);
		if (gVao) glfn.glDeleteVertexArrays(1, &gVao);
		if (gMatMapTex) glDeleteTextures(1, &gMatMapTex);
		if (gPhysLutTex) glDeleteTextures(1, &gPhysLutTex);
		if (gTileArrayTex) glDeleteTextures(1, &gTileArrayTex);
		if (gLightMapTex) glDeleteTextures(1, &gLightMapTex);
		if (gNormalArrayTex) glDeleteTextures(1, &gNormalArrayTex);
		if (gDetailArrayTex) glDeleteTextures(1, &gDetailArrayTex);
		if (gSkyTex) glDeleteTextures(1, &gSkyTex);
		if (gSkyFbo && glfn.hasFboBlit) glfn.glDeleteFramebuffers(1, &gSkyFbo);
		if (gSceneFbo) {
			glfn.glDeleteFramebuffers(1, &gSceneFbo);
			glDeleteTextures(1, &TEX_ID_SCENE);
		}
		if (gMapNormalsEpoch) glDeleteTextures(1, &TEX_ID_MAPNORMALS);
		if (gHillShadowEpoch) glDeleteTextures(1, &TEX_ID_HILLSHADOW);
		if (gFxaaProg) glfn.glDeleteProgram(gFxaaProg);
		if (gSharpProg) glfn.glDeleteProgram(gSharpProg);
		if (gSmoothFbo) {
			glfn.glDeleteFramebuffers(1, &gSmoothFbo);
			glDeleteTextures(1, &TEX_ID_SMOOTH);
		}
		if (gBloomProg) glfn.glDeleteProgram(gBloomProg);
		if (gBloomFbo) glfn.glDeleteFramebuffers(1, &gBloomFbo);
		if (gShaftsProg) glfn.glDeleteProgram(gShaftsProg);
		if (gShaftsFbo) glfn.glDeleteFramebuffers(1, &gShaftsFbo);
		if (gAoProg) glfn.glDeleteProgram(gAoProg);
		if (gAoFbo) glfn.glDeleteFramebuffers(1, &gAoFbo);
		if (gBounceProg) glfn.glDeleteProgram(gBounceProg);
		if (gBounceFbo) glfn.glDeleteFramebuffers(1, &gBounceFbo);
		if (gBounceCleanW) {
			glDeleteTextures(1, &TEX_ID_BOUNCE_CLEAN);
			glDeleteTextures(1, &TEX_ID_BOUNCE_DEPTH);
		}
		if (gBounceW) {
			const GLuint ids[4] = { TEX_ID_BOUNCE_SRC, TEX_ID_BOUNCE_FACING, TEX_ID_BOUNCE_A, TEX_ID_BOUNCE_B };
			glDeleteTextures(4, ids);
		}
		if (gGroundW) glDeleteTextures(1, &TEX_ID_GROUND_DEPTH);
		if (gGroundColorW) glDeleteTextures(1, &TEX_ID_GROUND_COLOR);
		if (gBldMaskW) glDeleteTextures(1, &TEX_ID_BLD_MASK);
		if (gWxProg) glfn.glDeleteProgram(gWxProg);
		if (gWxVao) glfn.glDeleteVertexArrays(1, &gWxVao);
		if (gWxPbo) {
			glfn.glDeleteBuffers(1, &gWxPbo);
			glfn.glDeleteFramebuffers(1, &gWxHearFbo);
			glDeleteTextures(1, &TEX_ID_HEAR);
		}
		if (gWxFbo) {
			glfn.glDeleteFramebuffers(1, &gWxFbo);
			glDeleteTextures(1, &TEX_ID_COVER);
		}
		if (gSunFbo[0]) {
			glfn.glDeleteFramebuffers(2, gSunFbo);
			const GLuint ids[2] = { TEX_ID_SUN_MAP, TEX_ID_SUN_BLOCK };
			glDeleteTextures(2, ids);
			glfn.glDeleteVertexArrays(1, &gSunVao);
			glfn.glDeleteBuffers(1, &gCasterVbo);
		}
		if (gSunTerrain.vbo) glfn.glDeleteBuffers(2, &gSunTerrain.vbo); // and ebo, next to it
		for (const BldMesh& m : gBldMeshes) if (m.vbo) glfn.glDeleteBuffers(1, &m.vbo);
		if (gAoW) {
			const GLuint ids[3] = { TEX_ID_AO_DEPTH, TEX_ID_AO_A, TEX_ID_AO_B };
			glDeleteTextures(3, ids);
		} else if (gSkyDepthW) {
			glDeleteTextures(1, &TEX_ID_AO_DEPTH);
		}
		if (gGradeProg) glfn.glDeleteProgram(gGradeProg);
		if (gLutTexValid) glDeleteTextures(1, &TEX_ID_LUT);
		dropBuildingSwaps(false);
		if (gBloomW) {
			const GLuint ids[2] = { TEX_ID_BLOOM_A, TEX_ID_BLOOM_B };
			glDeleteTextures(2, ids);
		}
		if (gFxaaTexW) glDeleteTextures(1, &TEX_ID_FXAA);
		if (glfn.hasPbo && (gSkyPbo[0] || gSkyPbo[1])) glfn.glDeleteBuffers(2, gSkyPbo);
	}
	resetGLHandlesForNewContext();
	gLastContext = NULL;
}
#endif

// Self-contained RAII GL state guard for texture & mipmap uploads (prevents unpack/PBO/binding leaks, M08).
struct ScopedGlUploadState {
	GLint prevActive;
	GLint prevTex0, prevTex1, prevTex2Arr, prevTex3, prevTex4Arr, prevTex5Arr;
	GLint prevUnpackAlign, prevUnpackRowLen, prevUnpackSkipPix, prevUnpackSkipRows;
	GLint prevUnpackBuf;
	bool savedUnpackBuf;

	ScopedGlUploadState()
		: prevActive(GL_TEXTURE0), prevTex0(0), prevTex1(0), prevTex2Arr(0),
		  prevTex3(0), prevTex4Arr(0), prevTex5Arr(0),
		  prevUnpackAlign(4), prevUnpackRowLen(0), prevUnpackSkipPix(0), prevUnpackSkipRows(0),
		  prevUnpackBuf(0), savedUnpackBuf(false) {
		glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
		glfn.glActiveTexture(GL_TEXTURE0); glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex0);
		glfn.glActiveTexture(GL_TEXTURE1); glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex1);
		glfn.glActiveTexture(GL_TEXTURE2); glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &prevTex2Arr);
		glfn.glActiveTexture(GL_TEXTURE3); glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex3);
		glfn.glActiveTexture(GL_TEXTURE4); glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &prevTex4Arr);
		glfn.glActiveTexture(GL_TEXTURE5); glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &prevTex5Arr);
		glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevUnpackAlign);
		glGetIntegerv(GL_UNPACK_ROW_LENGTH, &prevUnpackRowLen);
		glGetIntegerv(GL_UNPACK_SKIP_PIXELS, &prevUnpackSkipPix);
		glGetIntegerv(GL_UNPACK_SKIP_ROWS, &prevUnpackSkipRows);
		if (glfn.hasPbo) {
			glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &prevUnpackBuf);
			if (prevUnpackBuf != 0) glfn.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
			savedUnpackBuf = true;
		}
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
		glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
	}

	~ScopedGlUploadState() {
		if (savedUnpackBuf && prevUnpackBuf != 0) {
			glfn.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, (GLuint)prevUnpackBuf);
		}
		glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpackAlign);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, prevUnpackRowLen);
		glPixelStorei(GL_UNPACK_SKIP_PIXELS, prevUnpackSkipPix);
		glPixelStorei(GL_UNPACK_SKIP_ROWS, prevUnpackSkipRows);
		glfn.glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_2D_ARRAY, (GLuint)prevTex5Arr);
		glfn.glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D_ARRAY, (GLuint)prevTex4Arr);
		glfn.glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex3);
		glfn.glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D_ARRAY, (GLuint)prevTex2Arr);
		glfn.glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex1);
		glfn.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex0);
		glfn.glActiveTexture((GLenum)prevActive);
	}
};

static bool isContextObjectsLost() {
	return (glfn.glIsProgram && !glfn.glIsProgram(gTerrainProg)) ||
		(glfn.glIsVertexArray && !glfn.glIsVertexArray(gVao));
}

static bool createViewTarget(GLuint texture, GLuint& fbo);

// Whether Windows and OpenGL name the same graphics card: NVIDIA's OpenGL adds "/PCIe/SSE2", an older one leaves out "NVIDIA".
static bool sameCard(const char* listed, const char* renderer) {
	const std::string card(renderer, strcspn(renderer, "/"));
	return !card.empty() && strstr(listed, card.c_str());
}

// The memory of the graphics card that OpenGL draws with, in MB; 0 if Windows does not list it. OpenGL has no way to ask that
// every maker has, and Windows' older 32-bit entry says 4 GB for any larger card.
static int cardMemory(const char* renderer) {
	ULONGLONG most = 0;
	for (int i = 0; i < 100; ++i) {
		char key[96], name[256];
		ULONGLONG bytes = 0;
		DWORD room = sizeof(name), size = sizeof(bytes);
		snprintf(key, sizeof(key), "SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}\\%04d", i);
		if (!RegGetValueA(HKEY_LOCAL_MACHINE, key, "DriverDesc", RRF_RT_REG_SZ, NULL, name, &room) && sameCard(name, renderer) &&
			!RegGetValueA(HKEY_LOCAL_MACHINE, key, "HardwareInformation.qwMemorySize", RRF_RT_QWORD, NULL, &bytes, &size))
			most = (std::max)(most, bytes);
	}
	return (int)(most >> 20);
}

static bool ensureGLReady() {
	HGLRC cur = wglGetCurrentContext();
	if (!cur) return false;

	// Detect both HGLRC changes AND reused HGLRC handles after Alt-Tab destruction (M10).
	bool ctxRecreated = (cur != gLastContext);
	if (!ctxRecreated && gGlReady && isContextObjectsLost()) {
		ctxRecreated = true;
	}
	if (ctxRecreated) {
		resetGLHandlesForNewContext();
		gLastContext = cur;
	}

	if (gGlReady) return true;
	// Never retry or flood console every frame on a context where GL 3.3 init failed (H05).
	if (gGlFailed) return false;

	if (!loadGLFuncs()) {
		gGlFailed = true;
		warn("TangerineTrees: OpenGL 3.3 extensions unavailable.");
		return false;
	}

	const char* ver = (const char*)glGetString(GL_VERSION);
	const char* ren = (const char*)glGetString(GL_RENDERER);
	gGlVersionStr = ver ? ver : "unknown";
	gGlRendererStr = ren ? ren : "unknown";
	gCardMb = cardMemory(gGlRendererStr.c_str());

	gTerrainProg = buildProgram(TERRAIN_VERT_SRC, TERRAIN_FRAG_SRC, WET_SRC, TERRAIN_MAIN_SRC);
	if (!gTerrainProg) {
		gGlFailed = true;
		return false;
	}

	gLocMatMap = glfn.glGetUniformLocation(gTerrainProg, "uMatMap");
	gLocPhysLut = glfn.glGetUniformLocation(gTerrainProg, "uPhysLut");
	gLocTileArray = glfn.glGetUniformLocation(gTerrainProg, "uTileArray");
	gLocLightMap = glfn.glGetUniformLocation(gTerrainProg, "uLightMap");
	gLocNormalArray = glfn.glGetUniformLocation(gTerrainProg, "uNormalArray");
	gLocDetailArray = glfn.glGetUniformLocation(gTerrainProg, "uDetailArray");
	gLocSkyTex = glfn.glGetUniformLocation(gTerrainProg, "uSkyTex");
	gLocMode = glfn.glGetUniformLocation(gTerrainProg, "uMode");
	gLocHasTileArray = glfn.glGetUniformLocation(gTerrainProg, "uHasTileArray");
	gLocHasNormalArray = glfn.glGetUniformLocation(gTerrainProg, "uHasNormalArray");
	gLocHasDetailArray = glfn.glGetUniformLocation(gTerrainProg, "uHasDetailArray");
	gLocHasSkyTex = glfn.glGetUniformLocation(gTerrainProg, "uHasSkyTex");
	gLocTileSliceCount = glfn.glGetUniformLocation(gTerrainProg, "uTileSliceCount");
	gLocSquareSize = glfn.glGetUniformLocation(gTerrainProg, "uSquareSize");
	gLocAlpha = glfn.glGetUniformLocation(gTerrainProg, "uAlpha");
	gLocShowGrid = glfn.glGetUniformLocation(gTerrainProg, "uShowGrid");
	gLocHazeColor = glfn.glGetUniformLocation(gTerrainProg, "uHazeColor");
	gLocStockSky = glfn.glGetUniformLocation(gTerrainProg, "uStockSky");
	gLocDetailStrength = glfn.glGetUniformLocation(gTerrainProg, "uDetailStrength");
	gLocNormalStrength = glfn.glGetUniformLocation(gTerrainProg, "uNormalStrength");
	gLocLightingStrength = glfn.glGetUniformLocation(gTerrainProg, "uLightingStrength");
	gLocSunDir = glfn.glGetUniformLocation(gTerrainProg, "uSunDir");
	gLocViewportOrigin = glfn.glGetUniformLocation(gTerrainProg, "uViewportOrigin");
	gLocViewportSize = glfn.glGetUniformLocation(gTerrainProg, "uViewportSize");
	gLocSkyBlend = glfn.glGetUniformLocation(gTerrainProg, "uSkyBlend");
	gLocSkyClamp = glfn.glGetUniformLocation(gTerrainProg, "uSkyClamp");
	gLocAtmoFog = glfn.glGetUniformLocation(gTerrainProg, "uAtmoFog");
	gLocHazeDist = glfn.glGetUniformLocation(gTerrainProg, "uHazeDist");
	gLocVisDist = glfn.glGetUniformLocation(gTerrainProg, "uVisDist");
	gLocOcclusionStrength = glfn.glGetUniformLocation(gTerrainProg, "uOcclusionStrength");
	gLocSkyAmbient = glfn.glGetUniformLocation(gTerrainProg, "uSkyAmbient");
	gLocFacetStrength = glfn.glGetUniformLocation(gTerrainProg, "uFacetStrength");
	gLocEdgeStrength = glfn.glGetUniformLocation(gTerrainProg, "uEdgeStrength");
	gLocPolyGridStrength = glfn.glGetUniformLocation(gTerrainProg, "uPolyGridStrength");
	gLocPicmip = glfn.glGetUniformLocation(gTerrainProg, "uPicmip");
	gLocSaturation = glfn.glGetUniformLocation(gTerrainProg, "uSaturation");
	gLocDynCount = glfn.glGetUniformLocation(gTerrainProg, "uDynCount");
	gLocDynPos = glfn.glGetUniformLocation(gTerrainProg, "uDynPos");
	gLocDynCol = glfn.glGetUniformLocation(gTerrainProg, "uDynCol");
	gLocDynBloom = glfn.glGetUniformLocation(gTerrainProg, "uDynBloom");
	gLocSkySunMul = glfn.glGetUniformLocation(gTerrainProg, "uSkySunMul");
	gLocSkyAmbMul = glfn.glGetUniformLocation(gTerrainProg, "uSkyAmbMul");
	gLocHillShadowTex = glfn.glGetUniformLocation(gTerrainProg, "uHillShadowTex");
	gLocHasHillShadow = glfn.glGetUniformLocation(gTerrainProg, "uHasHillShadow");
	gLocHillShadow = glfn.glGetUniformLocation(gTerrainProg, "uHillShadow");
	gWetTerrain.find(gTerrainProg);
	{
		GLint prevProg = 0;
		glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
		glfn.glUseProgram(gTerrainProg);
		if (gLocSkySunMul >= 0) glfn.glUniform3f(gLocSkySunMul, 1.0f, 1.0f, 1.0f);
		if (gLocSkyAmbMul >= 0) glfn.glUniform3f(gLocSkyAmbMul, 1.0f, 1.0f, 1.0f);
		if (gLocHasHillShadow >= 0) glfn.glUniform1i(gLocHasHillShadow, 0);
		if (gLocHillShadow >= 0) glfn.glUniform1f(gLocHillShadow, 0.0f);
		glfn.glUseProgram((GLuint)prevProg);
	}
	gLocShadowLift = glfn.glGetUniformLocation(gTerrainProg, "uShadowLift");
	gLocMist = glfn.glGetUniformLocation(gTerrainProg, "uMist");
	gLocMapNormals = glfn.glGetUniformLocation(gTerrainProg, "uMapNormals");
	gLocHasMapNormals = glfn.glGetUniformLocation(gTerrainProg, "uHasMapNormals");
	gLocMistFade = glfn.glGetUniformLocation(gTerrainProg, "uMistFade");
	gLocSceneTex = glfn.glGetUniformLocation(gTerrainProg, "uSceneTex");

	// Optional: if this fails to build, structures simply keep the stock fog path.
	gStructProg = buildProgram(STRUCT_VERT_SRC, STRUCT_FRAG_SRC, BLD_LIGHT_SRC, WET_SRC, STRUCT_MAIN_SRC);
	if (gStructProg) {
		gWetStruct.find(gStructProg);
		gLocStructHazeDist = glfn.glGetUniformLocation(gStructProg, "uHazeDist");
		gLocStructVisDist = glfn.glGetUniformLocation(gStructProg, "uVisDist");
		gLocStructHazeColor = glfn.glGetUniformLocation(gStructProg, "uHazeColor");
		gLocStructSkyWeight = glfn.glGetUniformLocation(gStructProg, "uSkyWeight");
		gLocStructVpOrigin = glfn.glGetUniformLocation(gStructProg, "uViewportOrigin");
		gLocStructVpSize = glfn.glGetUniformLocation(gStructProg, "uViewportSize");
		gLocStructReliefStrength = glfn.glGetUniformLocation(gStructProg, "uReliefStrength");
		gLocStructGlowStrength = glfn.glGetUniformLocation(gStructProg, "uGlowStrength");
		gLocStructBldDebug = glfn.glGetUniformLocation(gStructProg, "uBldDebug");
		gLocStructSunEye = glfn.glGetUniformLocation(gStructProg, "uSunEye");
		gLocStructUpEye = glfn.glGetUniformLocation(gStructProg, "uUpEye");
		gLocStructSunOn = glfn.glGetUniformLocation(gStructProg, "uSunOn");
		gLocStructMaster = glfn.glGetUniformLocation(gStructProg, "uMaster");
		gMasterSent[0][0] = -2.0f; // a new program holds none yet
		gLocStructSunReal = glfn.glGetUniformLocation(gStructProg, "uSunReal");
		gLocStructShine = glfn.glGetUniformLocation(gStructProg, "uShine");
		gLocStructBloomOut = glfn.glGetUniformLocation(gStructProg, "uBloomOut");
		gLocStructLamps = glfn.glGetUniformLocation(gStructProg, "uLamps");
		gLocStructSkySunMul = glfn.glGetUniformLocation(gStructProg, "uSkySunMul");
		gLocStructSkyAmbMul = glfn.glGetUniformLocation(gStructProg, "uSkyAmbMul");
		gLocStructAtSeed = glfn.glGetUniformLocation(gStructProg, "uAtSeed");
		GLint prevProg = 0;
		glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
		glfn.glUseProgram(gStructProg);
		glfn.glUniform1i(glfn.glGetUniformLocation(gStructProg, "uBase"), 0);
		glfn.glUniform1i(glfn.glGetUniformLocation(gStructProg, "uLight"), 1);
		glfn.glUniform1i(glfn.glGetUniformLocation(gStructProg, "uSkyTex"), 6);
		glfn.glUniform1i(glfn.glGetUniformLocation(gStructProg, "uRelief"), 7);
		if (gLocStructSkySunMul >= 0) glfn.glUniform3f(gLocStructSkySunMul, 1.0f, 1.0f, 1.0f);
		if (gLocStructSkyAmbMul >= 0) glfn.glUniform3f(gLocStructSkyAmbMul, 1.0f, 1.0f, 1.0f);
		glfn.glUseProgram((GLuint)prevProg);
	}
	{
		GLuint vs = compileShader(GL_VERTEX_SHADER, SHAPE_VERT_HEAD_SRC, SHAPE_LIGHT_SRC, SHAPE_VERT_MAIN_SRC);
		GLuint fs = vs ? compileShader(GL_FRAGMENT_SHADER, SHAPE_FRAG_SRC, BLD_LIGHT_SRC, SHAPE_LIGHT_SRC, SHAPE_MAIN_SRC) : 0;
		if (vs && fs) {
			gShapeProg = glfn.glCreateProgram();
			glfn.glAttachShader(gShapeProg, vs);
			glfn.glAttachShader(gShapeProg, fs);
			glfn.glLinkProgram(gShapeProg);
			GLint ok = 0;
			glfn.glGetProgramiv(gShapeProg, GL_LINK_STATUS, &ok);
			if (!ok) {
				char log[1024] = {};
				GLsizei n = 0;
				glfn.glGetProgramInfoLog(gShapeProg, sizeof(log) - 1, &n, log);
				warn("TangerineTrees: shape program link error: %s", log);
				glfn.glDeleteProgram(gShapeProg);
				gShapeProg = 0;
			}
		}
		if (vs) glfn.glDeleteShader(vs);
		if (fs) glfn.glDeleteShader(fs);
	}
	if (gShapeProg) {
		gLocShapeSkyWeight = glfn.glGetUniformLocation(gShapeProg, "uSkyWeight");
		gLocShapeVpOrigin = glfn.glGetUniformLocation(gShapeProg, "uViewportOrigin");
		gLocShapeVpSize = glfn.glGetUniformLocation(gShapeProg, "uViewportSize");
		gLocShapeRelief = glfn.glGetUniformLocation(gShapeProg, "uReliefStrength");
		gLocShapeDebug = glfn.glGetUniformLocation(gShapeProg, "uBldDebug");
		gLocShapeHasHaze = glfn.glGetUniformLocation(gShapeProg, "uHasHaze");
		gLocShapeSunEye = glfn.glGetUniformLocation(gShapeProg, "uSunEye");
		gLocShapeUpEye = glfn.glGetUniformLocation(gShapeProg, "uUpEye");
		gLocShapeSunOn = glfn.glGetUniformLocation(gShapeProg, "uSunOn");
		gLocShapeSunReal = glfn.glGetUniformLocation(gShapeProg, "uSunReal");
		gLocShapeShine = glfn.glGetUniformLocation(gShapeProg, "uShine");
		gLocShapeMaster = glfn.glGetUniformLocation(gShapeProg, "uMaster");
		gMasterSent[1][0] = -2.0f;
		gShapeSent.lightMode = -2;
		gLocShapeLightMode = glfn.glGetUniformLocation(gShapeProg, "uLightMode");
		gLocShapeLightMask = glfn.glGetUniformLocation(gShapeProg, "uLightMask");
		gLocShapeSkyFill = glfn.glGetUniformLocation(gShapeProg, "uSkyFill");
		gLocShapeSkyAmbTint = glfn.glGetUniformLocation(gShapeProg, "uSkyAmbTint");
		gLocShapeSpec = glfn.glGetUniformLocation(gShapeProg, "uShapeSpec");
		gLocShapeSkyRefl = glfn.glGetUniformLocation(gShapeProg, "uSkyRefl");
		gLocShapeRim = glfn.glGetUniformLocation(gShapeProg, "uShapeRim");
		GLint prevProg = 0;
		glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
		glfn.glUseProgram(gShapeProg);
		glfn.glUniform1i(glfn.glGetUniformLocation(gShapeProg, "uBase"), 0);
		glfn.glUniform1i(glfn.glGetUniformLocation(gShapeProg, "uHaze"), 1);
		glfn.glUniform1i(glfn.glGetUniformLocation(gShapeProg, "uSkyTex"), 6);
		glfn.glUniform1i(glfn.glGetUniformLocation(gShapeProg, "uRelief"), 7);
		if (gLocShapeLightMode >= 0) glfn.glUniform1i(gLocShapeLightMode, 0);
		if (gLocShapeLightMask >= 0) glfn.glUniform1i(gLocShapeLightMask, 0);
		if (gLocShapeSkyFill >= 0) glfn.glUniform1f(gLocShapeSkyFill, 0.0f);
		if (gLocShapeSkyAmbTint >= 0) glfn.glUniform3f(gLocShapeSkyAmbTint, 1.0f, 1.0f, 1.0f);
		if (gLocShapeSpec >= 0) glfn.glUniform1f(gLocShapeSpec, 0.0f);
		if (gLocShapeSkyRefl >= 0) glfn.glUniform1f(gLocShapeSkyRefl, 0.0f);
		if (gLocShapeRim >= 0) glfn.glUniform1f(gLocShapeRim, 0.0f);
		glfn.glUseProgram((GLuint)prevProg);
	}
	{
		GLuint vs = compileShader(GL_VERTEX_SHADER, SOFT_FX_VERT_SRC);
		GLuint fs = vs ? compileShader(GL_FRAGMENT_SHADER, SOFT_FX_FRAG_SRC) : 0;
		if (vs && fs) {
			gSoftFxProg = glfn.glCreateProgram();
			glfn.glAttachShader(gSoftFxProg, vs);
			glfn.glAttachShader(gSoftFxProg, fs);
			glfn.glLinkProgram(gSoftFxProg);
			GLint ok = 0;
			glfn.glGetProgramiv(gSoftFxProg, GL_LINK_STATUS, &ok);
			if (!ok) {
				char log[1024] = {};
				GLsizei n = 0;
				glfn.glGetProgramInfoLog(gSoftFxProg, sizeof(log) - 1, &n, log);
				warn("TangerineTrees: soft particle program link error: %s", log);
				glfn.glDeleteProgram(gSoftFxProg);
				gSoftFxProg = 0;
			}
		}
		if (vs) glfn.glDeleteShader(vs);
		if (fs) glfn.glDeleteShader(fs);
	}
	if (gSoftFxProg) {
		gLocSoftBase = glfn.glGetUniformLocation(gSoftFxProg, "uBase");
		gLocSoftDepth = glfn.glGetUniformLocation(gSoftFxProg, "uFxDepth");
		gLocSoftVpOrigin = glfn.glGetUniformLocation(gSoftFxProg, "uVpOrigin");
		gLocSoftVpSize = glfn.glGetUniformLocation(gSoftFxProg, "uVpSize");
		gLocSoftProjZ = glfn.glGetUniformLocation(gSoftFxProg, "uProjZ");
		gLocSoftDist = glfn.glGetUniformLocation(gSoftFxProg, "uSoftDist");
		gLocSoftScaleRgb = glfn.glGetUniformLocation(gSoftFxProg, "uScaleRgb");
		gLocSoftAlphaRef = glfn.glGetUniformLocation(gSoftFxProg, "uAlphaRef");
		gLocSoftFogMode = glfn.glGetUniformLocation(gSoftFxProg, "uFogMode");
		gLocSoftFogColor = glfn.glGetUniformLocation(gSoftFxProg, "uFogColor");
		gLocSoftFogParams = glfn.glGetUniformLocation(gSoftFxProg, "uFogParams");
		GLint prevProg = 0;
		glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
		glfn.glUseProgram(gSoftFxProg);
		if (gLocSoftBase >= 0) glfn.glUniform1i(gLocSoftBase, 0);
		if (gLocSoftDepth >= 0) glfn.glUniform1i(gLocSoftDepth, 6);
		glfn.glUseProgram((GLuint)prevProg);
	}

	gMatMapTex = TEX_ID_MATMAP;
	gPhysLutTex = TEX_ID_PHYSLUT;
	gTileArrayTex = TEX_ID_TILES;
	gLightMapTex = TEX_ID_LIGHT;
	gNormalArrayTex = TEX_ID_NORMALS;
	gDetailArrayTex = TEX_ID_DETAIL;
	if (glfn.hasFboBlit) {
		gSkyTex = createViewTarget(TEX_ID_SKY, gSkyFbo) ? TEX_ID_SKY : 0;
		if (gSkyTex && glfn.hasPbo) {
			GLint prevPackBuf = 0;
			glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &prevPackBuf);
			glfn.glGenBuffers(2, gSkyPbo);
			for (int i = 0; i < 2; ++i) {
				glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, gSkyPbo[i]);
				glfn.glBufferData(GL_PIXEL_PACK_BUFFER, 2 * kSkyPboW * kSkyPboH * 4, NULL, GL_STREAM_READ);
				gSkyPboPrimed[i] = false;
			}
			glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)prevPackBuf);
			gSkyPboIdx = 0;
		}
	}

	GLint prevVao = 0, prevBuf = 0;
	glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevBuf);

	glfn.glGenVertexArrays(1, &gVao);
	glfn.glGenBuffers(1, &gVbo);
	glfn.glGenBuffers(1, &gEbo);
	glfn.glBindVertexArray(gVao);
	glfn.glBindBuffer(GL_ARRAY_BUFFER, gVbo);
	glfn.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gEbo);
	glfn.glEnableVertexAttribArray(0);
	glfn.glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(DiagVert), (const void*)0);
	glfn.glEnableVertexAttribArray(1);
	glfn.glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, sizeof(DiagVert), (const void*)12);
	glfn.glEnableVertexAttribArray(2);
	glfn.glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(DiagVert), (const void*)16);
	glfn.glEnableVertexAttribArray(3);
	glfn.glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(DiagVert), (const void*)20);
	glfn.glEnableVertexAttribArray(4);
	glfn.glVertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, sizeof(DiagVert), (const void*)24);
	glfn.glEnableVertexAttribArray(5);
	glfn.glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, sizeof(DiagVert), (const void*)36);
	glEnableClientState(GL_VERTEX_ARRAY); // the same corners for layTerrainDepth, which runs no shader
	glVertexPointer(3, GL_FLOAT, sizeof(DiagVert), NULL);
	glfn.glBindVertexArray((GLuint)prevVao);
	glfn.glBindBuffer(GL_ARRAY_BUFFER, (GLuint)prevBuf);

	gGlReady = true;
	return true;
}

// Fast GPU-only downsample (~0.02 ms) of the live rendered sky (stock or MarmaladeSkies)
// taken immediately before stock terrain draws into the viewport backbuffer.
// Rate-limited to ~125 Hz (8 ms) blit/mipmap for crisp zero-lag sky-dissolve tracking during
// fast camera turns and ~10 Hz (100 ms) async PBO readback for distant building/tower fog sync.
// Compute the screen-space UV.y (0=bottom, 1=top) of a sky band just below the projected
// world horizon, adjusted downward with camera pitch so distant 300m structures/bridges
// match the below-horizon haze behind them instead of overhead clouds.
static float computeBelowHorizonSkyUvY(const char* cam, float fallbackCamFwdZ) {
	float cz = isfinite(fallbackCamFwdZ) ? fallbackCamFwdZ : 0.0f;
	if (cz < -1.0f) cz = -1.0f;
	else if (cz > 1.0f) cz = 1.0f;

	const float downPitch = (cz < 0.0f) ? -cz : 0.0f;
	float targetSinZ = -(0.105f + 0.55f * downPitch);
	if (targetSinZ < -0.45f) targetSinZ = -0.45f;
	const float targetCosZ = sqrtf((std::max)(1e-4f, 1.0f - targetSinZ * targetSinZ));

	float horizonUvY = 0.5f;
	float sampleUvY = 0.44f;
	bool usedCameraProj = false;

	if (cam && *(const int*)(cam + 0x04) == 0) {
		const float* m = (const float*)(cam + 0x74);
		const float fWsY = *(const float*)(cam + 0x15c);
		const float fWcX = *(const float*)(cam + 0x160);
		const float fWcY = *(const float*)(cam + 0x164);
		const float fNear = *(const float*)(cam + 0x1a8);
		if (isfinite(fWsY) && isfinite(fWcX) && isfinite(fWcY) && isfinite(fNear) &&
			isfinite(m[2]) && isfinite(m[5]) && isfinite(m[8]) &&
			fabsf(fWsY) > 1e-5f && fabsf(fNear) > 1e-5f) {
			const float camFwdZProj = fWcX * m[2] + fNear * m[5] + fWcY * m[8];
			const float camUpZProj = fWsY * m[8];
			if (fabsf(camUpZProj) > 1e-4f) {
				horizonUvY = 0.5f - 0.5f * (camFwdZProj / camUpZProj);
				const float sinP = (std::max)(-0.999f, (std::min)(0.999f, m[5]));
				const float cosP = sqrtf((std::max)(1e-4f, 1.0f - sinP * sinP));
				const float yCam = targetCosZ * cosP + targetSinZ * sinP;
				const float zCam = targetSinZ * cosP - targetCosZ * sinP;
				const float denom = fWsY * (m[8] / cosP);
				if (yCam > 1e-3f && fabsf(denom) > 1e-5f) {
					const float ndcY = (fNear * (zCam / yCam) - fWcY) / denom;
					sampleUvY = 0.5f + 0.5f * ndcY;
					usedCameraProj = true;
				}
			}
		}
	}

	if (!usedCameraProj) {
		const float sinP = (std::max)(-0.99f, (std::min)(0.99f, cz));
		const float cosP = sqrtf((std::max)(1e-4f, 1.0f - sinP * sinP));
		horizonUvY = 0.5f - 0.5f * (sinP / cosP);
		const float yCam = targetCosZ * cosP + targetSinZ * sinP;
		const float zCam = targetSinZ * cosP - targetCosZ * sinP;
		sampleUvY = (yCam > 1e-3f) ? (0.5f + 0.5f * (zCam / yCam)) : (horizonUvY - 0.08f);
	}

	const float minBelow = 0.75f / (float)kSkyPboH;
	const float maxBelow = 0.22f;
	if (sampleUvY > horizonUvY - minBelow) sampleUvY = horizonUvY - minBelow;
	if (sampleUvY < horizonUvY - maxBelow) sampleUvY = horizonUvY - maxBelow;

	const float halfRow = 0.5f / (float)kSkyPboH;
	if (sampleUvY < halfRow) sampleUvY = halfRow;
	if (sampleUvY > 1.0f - halfRow) sampleUvY = 1.0f - halfRow;
	return sampleUvY;
}

// Downsamples the viewport into a snapshot texture and leaves it bound on the active unit.
static void blitViewportTo(GLuint fbo, GLuint tex, const GLint vp[4]) {
	GLint prevReadFbo = 0, prevDrawFbo = 0;
	GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevReadFbo);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFbo);

	if (prevScissor) glDisable(GL_SCISSOR_TEST);
	// Read from the active draw framebuffer (where sky was just rendered), then restore both (M07).
	glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)prevDrawFbo);
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
	glfn.glBlitFramebuffer(vp[0], vp[1], vp[0] + vp[2], vp[1] + vp[3],
		0, 0, kSkyTexW, kSkyTexH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
	glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)prevReadFbo);
	if (prevScissor) glEnable(GL_SCISSOR_TEST);

	glBindTexture(GL_TEXTURE_2D, tex);
	glfn.glGenerateMipmap(GL_TEXTURE_2D);
}

static void captureSkySnapshot(float camFwdZ = 0.0f, const char* cam = NULL) {
	if (!glfn.hasFboBlit || !gSkyFbo || !gSkyTex) {
		gHasSkyTex = false;
		gSkyBlitValid = false;
		return;
	}

	GLint vp[4] = { 0, 0, 0, 0 };
	glGetIntegerv(GL_VIEWPORT, vp);
	if (vp[2] < 16 || vp[3] < 16) return;

	if (gSkySnapFreq.QuadPart == 0) QueryPerformanceFrequency(&gSkySnapFreq);
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	const bool vpChanged = (vp[2] != gLastSkyVp[0] || vp[3] != gLastSkyVp[1]);
	const double sinceBlitMs = (gSkyBlitValid && gSkySnapFreq.QuadPart > 0)
		? ((double)(now.QuadPart - gLastSkyBlitTick.QuadPart) * 1000.0 / (double)gSkySnapFreq.QuadPart)
		: 1e9;
	if (gSkyBlitValid && !vpChanged && sinceBlitMs < 8.0) {
		gHasSkyTex = true;
		return;
	}
	gLastSkyBlitTick = now;
	gLastSkyVp[0] = vp[2];
	gLastSkyVp[1] = vp[3];

	GLint prevActive = GL_TEXTURE0, prevTex6 = 0;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
	glfn.glActiveTexture(GL_TEXTURE6);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex6);

	blitViewportTo(gSkyFbo, gSkyTex, vp);

	// Read back the 32x16 mip (level 3 = 2048 bytes) via double-buffered async PBO at ~40 Hz (25 ms)
	// to sync Tribes' global world fog color (buildings/bases/towers) with the live horizon sky.
	const double sincePboMs = (gSkyPboTimerInit && gSkySnapFreq.QuadPart > 0)
		? ((double)(now.QuadPart - gLastSkyPboTick.QuadPart) * 1000.0 / (double)gSkySnapFreq.QuadPart)
		: 1e9;
	if ((gWorldHazeSync || gMist) && (!gHasSkyAvg || sincePboMs >= 25.0)) {
		gLastSkyPboTick = now;
		gSkyPboTimerInit = true;
		++gSkyAvgFrame;
		GLint prevPackAlign = 4, prevPackRowLen = 0, prevPackSkipPix = 0, prevPackSkipRows = 0;
		glGetIntegerv(GL_PACK_ALIGNMENT, &prevPackAlign);
		glGetIntegerv(GL_PACK_ROW_LENGTH, &prevPackRowLen);
		glGetIntegerv(GL_PACK_SKIP_PIXELS, &prevPackSkipPix);
		glGetIntegerv(GL_PACK_SKIP_ROWS, &prevPackSkipRows);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glPixelStorei(GL_PACK_ROW_LENGTH, 0);
		glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
		glPixelStorei(GL_PACK_SKIP_ROWS, 0);

		const int kMipBytes = kSkyPboW * kSkyPboH * 4;
		uint8_t mip5[2 * kMipBytes] = {}; // what stands behind distant objects, then the raw sky
		const auto readMips = [&](uint8_t* dst) {
			glGetTexImage(GL_TEXTURE_2D, kSkyPboMip, GL_RGBA, GL_UNSIGNED_BYTE, dst + kMipBytes);
			// With the haze bank on, distant objects stand in front of last frame's sky + bank.
			const bool bank = gMist && gMistDist > 0.0f && gSceneFbo;
			if (bank) glBindTexture(GL_TEXTURE_2D, TEX_ID_SCENE);
			glGetTexImage(GL_TEXTURE_2D, kSkyPboMip, GL_RGBA, GL_UNSIGNED_BYTE, dst);
			if (bank) glBindTexture(GL_TEXTURE_2D, gSkyTex);
		};
		bool haveSample = false;

		if (glfn.hasPbo && gSkyPbo[0] && gSkyPbo[1]) {
			GLint prevPackBuf = 0;
			glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &prevPackBuf);
			if (!gHasSkyAvg) {
				// First frame only: sync read so frame 1 immediately gets the right sky haze
				glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
				readMips(mip5);
				haveSample = true;
			} else {
				const int readIdx = gSkyPboIdx ^ 1;
				if (gSkyPboPrimed[readIdx]) {
					glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, gSkyPbo[readIdx]);
					const void* mapped = glfn.glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY);
					if (mapped) {
						memcpy(mip5, mapped, sizeof(mip5));
						haveSample = true;
						glfn.glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
					}
				}
			}
			// Queue async readback into current PBO (returns immediately, zero pipeline flush)
			glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, gSkyPbo[gSkyPboIdx]);
			readMips((uint8_t*)0); // offsets into the PBO
			gSkyPboPrimed[gSkyPboIdx] = true;
			gSkyPboIdx ^= 1;
			glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)prevPackBuf);
		} else {
			readMips(mip5);
			haveSample = true;
		}

		glPixelStorei(GL_PACK_ALIGNMENT, prevPackAlign);
		glPixelStorei(GL_PACK_ROW_LENGTH, prevPackRowLen);
		glPixelStorei(GL_PACK_SKIP_PIXELS, prevPackSkipPix);
		glPixelStorei(GL_PACK_SKIP_ROWS, prevPackSkipRows);

		if (haveSample) {
			// Sample just below the projected world horizon (adjusted downward with camera pitch) across
			// the central 50% horizontal span so distant structures match the sky/haze directly behind them.
			const float sampleUvY = computeBelowHorizonSkyUvY(cam, camFwdZ);
			const float sy = sampleUvY * (float)kSkyPboH - 0.5f;
			int y0 = (int)floorf(sy);
			float fy = sy - (float)y0;
			if (y0 < 0) { y0 = 0; fy = 0.0f; }
			if (y0 >= kSkyPboH - 1) { y0 = kSkyPboH - 1; fy = 0.0f; }
			const int y1 = (y0 + 1 < kSkyPboH) ? (y0 + 1) : y0;

			// Is the raw sky there the map's own haze colour? A quarter of the row is enough, as objects inside a base
			// can hide some of it. Clamped to the bottom row, the horizon is off screen: keep the last answer.
			if (sampleUvY > 0.5f / (float)kSkyPboH) {
				int same = 0;
				for (int x = 0; x < kSkyPboW; ++x) {
					const uint8_t* c = mip5 + kMipBytes + (y0 * kSkyPboW + x) * 4;
					const float skyRgb[3] = { c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f };
					same += fabsf(skyRgb[0] - gFrameStockHaze[0]) < 0.025f && fabsf(skyRgb[1] - gFrameStockHaze[1]) < 0.025f &&
						fabsf(skyRgb[2] - gFrameStockHaze[2]) < 0.025f;
				}
				const float target = (same >= kSkyPboW / 4) ? 1.0f : 0.0f;
				gStockSky = gHasSkyAvg ? gStockSky + (target - gStockSky) * 0.2f : target;
			}

			const int xStart = kSkyPboW / 4;
			const int xEnd = kSkyPboW - xStart;
			float r0 = 0.0f, g0 = 0.0f, b0 = 0.0f;
			float r1 = 0.0f, g1 = 0.0f, b1 = 0.0f;
			for (int x = xStart; x < xEnd; ++x) {
				const int i0 = (y0 * kSkyPboW + x) * 4;
				const int i1 = (y1 * kSkyPboW + x) * 4;
				r0 += mip5[i0 + 0] * (1.0f / 255.0f);
				g0 += mip5[i0 + 1] * (1.0f / 255.0f);
				b0 += mip5[i0 + 2] * (1.0f / 255.0f);
				r1 += mip5[i1 + 0] * (1.0f / 255.0f);
				g1 += mip5[i1 + 1] * (1.0f / 255.0f);
				b1 += mip5[i1 + 2] * (1.0f / 255.0f);
			}
			const float invSpan = 1.0f / (float)(xEnd - xStart);
			const float w0 = 1.0f - fy;
			const float r = (r0 * w0 + r1 * fy) * invSpan;
			const float g = (g0 * w0 + g1 * fy) * invSpan;
			const float b = (b0 * w0 + b1 * fy) * invSpan;

			// Keep full horizon chroma and true dark-sky black level (matching terrain far dissolve skyExact).
			const float sr = (std::max)(0.0f, (std::min)(1.0f, r));
			const float sg = (std::max)(0.0f, (std::min)(1.0f, g));
			const float sb = (std::max)(0.0f, (std::min)(1.0f, b));
			if (!gHasSkyAvg) {
				gSkyHorizAvg[0] = sr;
				gSkyHorizAvg[1] = sg;
				gSkyHorizAvg[2] = sb;
				gHasSkyAvg = true;
			} else {
				const float smooth = 0.55f;
				gSkyHorizAvg[0] += (sr - gSkyHorizAvg[0]) * smooth;
				gSkyHorizAvg[1] += (sg - gSkyHorizAvg[1]) * smooth;
				gSkyHorizAvg[2] += (sb - gSkyHorizAvg[2]) * smooth;
			}
		}
	}

	glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex6);
	glfn.glActiveTexture((GLenum)prevActive);
	gSkyBlitValid = true;
	gHasSkyTex = true;
}

static void applyAnisoToTileArray() {
	if (glfn.maxAniso > 1.0f) {
		float clamped = (std::max)(1.0f, (std::min)(glfn.maxAniso, gAniso));
		float auxAniso = (std::min)(clamped, 4.0f);
		if (gHasTileArray && gTileArrayTex) {
			glfn.glActiveTexture(GL_TEXTURE2);
			glBindTexture(GL_TEXTURE_2D_ARRAY, gTileArrayTex);
			glTexParameterf(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_ANISOTROPY_EXT, clamped);
		}
		if (gHasNormalArray && gNormalArrayTex) {
			glfn.glActiveTexture(GL_TEXTURE4);
			glBindTexture(GL_TEXTURE_2D_ARRAY, gNormalArrayTex);
			glTexParameterf(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_ANISOTROPY_EXT, auxAniso);
		}
		if (gHasDetailArray && gDetailArrayTex) {
			glfn.glActiveTexture(GL_TEXTURE5);
			glBindTexture(GL_TEXTURE_2D_ARRAY, gDetailArrayTex);
			glTexParameterf(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_ANISOTROPY_EXT, auxAniso);
		}
	}
	gAnisoDirty = false;
}

static bool pollAsyncDecodeJob() {
	if (!gAsyncJob) return true;
	if (InterlockedCompareExchange(&gAsyncJob->done, 0, 0) == 0) return false;
	const bool cancelled = (InterlockedCompareExchange(&gAsyncJob->cancel, 0, 0) != 0);
	if (!cancelled) {
		for (size_t i = 0; i < gAsyncJob->reqs.size(); ++i) {
			if (gAsyncJob->okFlags[i]) {
				putCachedImage(gAsyncJob->reqs[i].path, std::move(gAsyncJob->results[i]));
			}
		}
		evictImageCacheIfNeeded();
	}
	if (gAsyncJob->thread) CloseHandle(gAsyncJob->thread);
	delete gAsyncJob;
	gAsyncJob = NULL;
	if (gClearCacheWhenJobIdle) {
		gClearCacheWhenJobIdle = false;
		clearImageCache();
		gForceReupload = true;
	}
	return true;
}

// Upload up to maxSlicesPerStep dense slices to GL (keeps per-frame upload < 2ms on Alt-Tab & first load!).
// Caller must hold ScopedGlUploadState.
static void stepIncrementalGpuUpload(int maxSlicesPerStep) {
	if (gStream.stage != StreamUploading || gStream.denseCount <= 0) return;

	LARGE_INTEGER tb0, tb1, tbFreq;
	QueryPerformanceFrequency(&tbFreq);
	QueryPerformanceCounter(&tb0);

	const int targetRes = gStream.targetRes;
	const int mipLevels = gStream.mipLevels;
	const int denseCount = gStream.denseCount;

	if (!gStream.glAllocated) {
		// Reserve compact dense 2D array storage (albedo + normals) and upload tiny 4-slice detail array
		glfn.glActiveTexture(GL_TEXTURE2);
		glBindTexture(GL_TEXTURE_2D_ARRAY, gTileArrayTex);
		for (int lvl = 0; lvl < mipLevels; ++lvl) {
			const int lw = (std::max)(1, targetRes >> lvl);
			glfn.glTexImage3D(GL_TEXTURE_2D_ARRAY, lvl, GL_RGBA8, lw, lw, denseCount,
				0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		}
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, mipLevels - 1);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

		if (gStream.normalLoaded > 0) {
			glfn.glActiveTexture(GL_TEXTURE4);
			glBindTexture(GL_TEXTURE_2D_ARRAY, gNormalArrayTex);
			glfn.glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, targetRes, targetRes, denseCount,
				0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
			glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
			glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		} else {
			glDeleteTextures(1, &gNormalArrayTex); // the last map's; the next bind makes the name anew
		}

		// Unit 5: 6-slice world-space seamless micro-detail array (grass, sand, path, concrete, snow, ice)
		gHasDetailArray = false;
		static const int kDetailSlices = 6;
		const CachedImage* detImgs[kDetailSlices] = {};
		int detRes = 0, detFound = 0;
		for (int s = 0; s < kDetailSlices; ++s) {
			if (s < (int)gStream.detPaths.size() && !gStream.detPaths[(size_t)s].empty()) {
				auto it = gImageCache.find(gStream.detPaths[(size_t)s]);
				if (it != gImageCache.end() && it->second.w == it->second.h && it->second.w >= 64) {
					detImgs[s] = &it->second;
					if (it->second.w > detRes) detRes = it->second.w;
					detFound++;
				}
			}
		}
		if (detFound > 0 && detRes >= 64 && detRes <= 1024) {
			glfn.glActiveTexture(GL_TEXTURE5);
			glBindTexture(GL_TEXTURE_2D_ARRAY, gDetailArrayTex);
			glfn.glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, detRes, detRes, kDetailSlices,
				0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
			std::vector<uint8_t> detBuf((size_t)detRes * (size_t)detRes * 4);
			std::vector<uint8_t> neutralDet((size_t)detRes * (size_t)detRes * 4, 128);
			for (int s = 0; s < kDetailSlices; ++s) {
				const CachedImage* dimg = detImgs[s];
				const std::shared_ptr<const uint8_t> px = dimg ? openBank(dimg->bank) : nullptr;
				if (px) {
					if (dimg->w == detRes && dimg->h == detRes) {
						glfn.glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, s, detRes, detRes, 1,
							GL_RGBA, GL_UNSIGNED_BYTE, px.get());
					} else {
						resizeRgbaBilinear(px.get(), dimg->w, dimg->h, detBuf.data(), detRes, detRes);
						glfn.glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, s, detRes, detRes, 1,
							GL_RGBA, GL_UNSIGNED_BYTE, detBuf.data());
					}
				} else {
					glfn.glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, s, detRes, detRes, 1,
						GL_RGBA, GL_UNSIGNED_BYTE, neutralDet.data());
				}
			}
			glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
			glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
			glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
			glfn.glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
			gHasDetailArray = true;
		}
		gStream.glAllocated = true;
	}

	const int endSlice = (std::min)(denseCount, gStream.nextSlice + maxSlicesPerStep);
	std::vector<uint8_t> sliceBuf;
	std::vector<uint8_t> neutralNrm;
	std::vector<std::vector<uint8_t>> scratchMips;

	glfn.glActiveTexture(GL_TEXTURE2);
	glBindTexture(GL_TEXTURE_2D_ARRAY, gTileArrayTex);
	for (int d = gStream.nextSlice; d < endSlice; ++d) {
		std::shared_ptr<const uint8_t> chain; // the levels one after the other, or scratchMips
		const std::string& tpath = gStream.tilePaths[(size_t)d];
		if (!tpath.empty()) {
			auto it = gImageCache.find(tpath);
			if (it != gImageCache.end() && it->second.mipRes == targetRes) chain = openBank(it->second.bank);
		}
		if (!chain) {
			if (!gStream.stockTiles[(size_t)d].empty() && gStream.stockW[(size_t)d] > 0) {
				if (gStream.stockW[(size_t)d] == targetRes && gStream.stockH[(size_t)d] == targetRes) {
					buildLinearSrgbMipChain(gStream.stockTiles[(size_t)d].data(), targetRes, scratchMips);
				} else {
					sliceBuf.resize((size_t)targetRes * (size_t)targetRes * 4);
					resizeRgbaBilinear(gStream.stockTiles[(size_t)d].data(), gStream.stockW[(size_t)d], gStream.stockH[(size_t)d],
						sliceBuf.data(), targetRes, targetRes);
					buildLinearSrgbMipChain(sliceBuf.data(), targetRes, scratchMips);
				}
			} else {
				sliceBuf.assign((size_t)targetRes * (size_t)targetRes * 4, 128);
				buildLinearSrgbMipChain(sliceBuf.data(), targetRes, scratchMips);
			}
		}
		size_t at = 0;
		for (int lvl = 0; lvl < mipLevels; ++lvl) {
			const int lw = (std::max)(1, targetRes >> lvl);
			glfn.glTexSubImage3D(GL_TEXTURE_2D_ARRAY, lvl, 0, 0, d, lw, lw, 1,
				GL_RGBA, GL_UNSIGNED_BYTE, chain ? chain.get() + at : scratchMips[(size_t)lvl].data());
			at += (size_t)lw * lw * 4;
		}
	}

	if (gStream.normalLoaded > 0) {
		glfn.glActiveTexture(GL_TEXTURE4);
		glBindTexture(GL_TEXTURE_2D_ARRAY, gNormalArrayTex);
		for (int d = gStream.nextSlice; d < endSlice; ++d) {
			const std::string& npath = gStream.nrmPaths[(size_t)d];
			const CachedImage* nimg = NULL;
			std::shared_ptr<const uint8_t> px;
			if (!npath.empty()) {
				auto it = gImageCache.find(npath);
				if (it != gImageCache.end() && it->second.w > 0) { nimg = &it->second; px = openBank(nimg->bank); }
			}
			if (px) {
				if (nimg->w == targetRes && nimg->h == targetRes) {
					glfn.glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, d, targetRes, targetRes, 1,
						GL_RGBA, GL_UNSIGNED_BYTE, px.get());
				} else {
					sliceBuf.resize((size_t)targetRes * (size_t)targetRes * 4);
					resizeRgbaBilinear(px.get(), nimg->w, nimg->h, sliceBuf.data(), targetRes, targetRes);
					glfn.glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, d, targetRes, targetRes, 1,
						GL_RGBA, GL_UNSIGNED_BYTE, sliceBuf.data());
				}
			} else {
				if (neutralNrm.empty()) {
					neutralNrm.resize((size_t)targetRes * (size_t)targetRes * 4);
					for (size_t p = 0; p < (size_t)targetRes * (size_t)targetRes; ++p) {
						neutralNrm[p * 4 + 0] = 128;
						neutralNrm[p * 4 + 1] = 128;
						neutralNrm[p * 4 + 2] = 220;
						neutralNrm[p * 4 + 3] = 240;
					}
				}
				glfn.glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, d, targetRes, targetRes, 1,
					GL_RGBA, GL_UNSIGNED_BYTE, neutralNrm.data());
			}
		}
	}

	gStream.nextSlice = endSlice;

	QueryPerformanceCounter(&tb1);
	double batchMs = (tbFreq.QuadPart > 0)
		? ((double)(tb1.QuadPart - tb0.QuadPart) * 1000.0 / (double)tbFreq.QuadPart)
		: 0.0;
	if (batchMs > gStream.maxBatchMs) gStream.maxBatchMs = batchMs;

	if (gStream.nextSlice >= denseCount) {
		if (gStream.normalLoaded > 0) {
			glfn.glActiveTexture(GL_TEXTURE4);
			glBindTexture(GL_TEXTURE_2D_ARRAY, gNormalArrayTex);
			glfn.glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
			gHasNormalArray = true;
		}
		gHasTileArray = true;
		gTileArrayRes = targetRes;
		gTileSliceCount = denseCount;
		gOverrideCount = gStream.overrideLoaded;
		gNormalOverrideCount = gStream.normalLoaded;
		gStream.stage = StreamIdle;
		std::vector<std::vector<uint8_t>>().swap(gStream.stockTiles); // a reload copies them from the engine again
		applyAnisoToTileArray();

		char msg[160];
		snprintf(msg, sizeof(msg), "ready %d/%d dense slices (%dx%d, %d ov, %d nrm) - peak batch %.1fms",
			denseCount, gStream.sliceCount, targetRes, targetRes,
			gStream.overrideLoaded, gStream.normalLoaded, gStream.maxBatchMs);
		print("TangerineTrees: %s", msg);
	}
}

// The terrain's relief pictures take as much graphics memory as its colours (150 MB): loaded only while a setting draws them.
static bool wantsTerrainRelief() { return gNormalStrength > 0.001f || gLightingStrength > 0.001f; }

static void syncMaterialTextures(const void* block, const uint8_t* matMap, const void* matList,
	const std::string* overrideDirArg = NULL) {
	if (!block || !matMap || !matList || !gGlReady) return;
	const uint32_t hash = quickHashMatMap(matMap, 256 * 256 * 2);
	const bool relief = wantsTerrainRelief();

	// Fast path: same map & block - advance any in-progress async decode or incremental GPU upload!
	if (!gForceReupload && block == gLastBlock && matMap == gLastMatMap &&
		matList == gLastMatList && hash == gLastMatMapHash && (gStream.relief || !relief)) {
		if (gStream.stage == StreamWaitAsync) {
			if (!pollAsyncDecodeJob()) return;
			if (gForceReupload) {
				// Reload was requested while worker was running; fall through to restart cleanly
			} else {
				gStream.stage = StreamUploading;
				gStream.nextSlice = 0;
				gStream.glAllocated = false;
			}
		}
		if (gStream.stage == StreamUploading) {
			ScopedGlUploadState glGuard;
#ifdef TANGERINE_TEST
			stepIncrementalGpuUpload(256);
#else
			stepIncrementalGpuUpload(4);
#endif
			return;
		}
		if (gAnisoDirty) {
			ScopedGlUploadState glGuard;
			applyAnisoToTileArray();
		}
		return;
	}

	// If a prior background worker is still running for an obsolete map/reload, signal cancel and wait non-blockingly.
	if (gAsyncJob) {
		InterlockedExchange(&gAsyncJob->cancel, 1);
		if (!pollAsyncDecodeJob()) return;
	}

	gForceReupload = false;
	gLastBlock = block;
	gLastMatMap = matMap;
	gLastMatList = matList;
	gLastMatMapHash = hash;
	gCacheEpoch++;

	ensureSrgbLut();

	// Count squares per material index
	uint32_t counts[256] = {};
	for (int i = 0; i < 256 * 256; ++i) {
		const uint8_t flags = matMap[i * 2];
		const uint8_t idx = matMap[i * 2 + 1];
		if ((flags & 0x38) == 0) counts[idx]++;
	}

	const int baseIdx = *(const int*)((const char*)matList + 0x08);
	const char* matArray = *(const char* const*)((const char*)matList + 0x20);
	const int matCount = *(const int*)((const char*)matList + 0x28);
	const bool validMatList = (matArray != NULL && baseIdx >= 0 && matCount > 0 && matCount <= 4096);
	gMatListCount = validMatList ? matCount : 0;

	// Scan optional override PNGs from plugins\TangerineTrees\textures\*.png
	std::map<std::string, std::string> overridesByStem;
	std::string ovDir = overrideDirArg ? *overrideDirArg : getTextureOverrideDir();
	scanOverrideTextures(ovDir, overridesByStem);

	uint8_t lutRgba[256 * 4];
	memset(lutRgba, 0, sizeof(lutRgba));
	memset(gMatRecords, 0, sizeof(gMatRecords));

	const int sliceCount = validMatList ? (std::min)(matCount, 256) : 0;
	uint8_t sliceRemap[256] = {};
	std::vector<int> usedMats;
	usedMats.reserve(64);
	for (int i = 0; i < sliceCount; ++i) {
		if (counts[i] > 0) {
			sliceRemap[i] = (uint8_t)usedMats.size();
			usedMats.push_back(i);
		}
	}
	const int denseCount = (int)usedMats.size();

	// Prepare streaming metadata (< 0.5ms on main thread — ZERO PNG decoding here!)
	gStream = StreamUploadState();
	gStream.stage = StreamIdle;
	gStream.sliceCount = sliceCount;
	gStream.denseCount = denseCount;
	gStream.relief = relief;
	gStream.usedMats = usedMats;
	gStream.tilePaths.resize((size_t)denseCount);
	gStream.nrmPaths.resize((size_t)denseCount);
	gStream.stockTiles.resize((size_t)denseCount);
	gStream.stockW.assign((size_t)denseCount, 0);
	gStream.stockH.assign((size_t)denseCount, 0);
	gStream.detPaths.resize(6);

	int targetRes = 128;
	int overrideLoaded = 0;
	int normalLoaded = 0;

	for (int i = 0; i < 256; ++i) {
		MaterialRecord& rec = gMatRecords[i];
		rec.index = (uint8_t)i;
		rec.squareCount = counts[i];
		rec.fType = 0;
		rec.elasticity = 1.0f;
		rec.friction = 1.0f;
		rec.tileClass = 2;
		rec.hasOverride = 0;

		if (matArray && i < sliceCount) {
			const char* m = matArray + (size_t)(baseIdx + i) * 0x48;
			memcpy(rec.mapFile, m + 0x18, 32);
			rec.mapFile[32] = '\0';
			const int fType = *(const int*)(m + 0x38);
			const float elast = *(const float*)(m + 0x3c);
			const float frict = *(const float*)(m + 0x40);
			const int useDef = *(const int*)(m + 0x44);

			rec.fType = (uint8_t)((fType >= 0 && fType < 256) ? fType : 0);
			rec.tileClass = classifyTileName(rec.mapFile);
			if (useDef != 0 && fType >= 0 && fType < 16) {
#ifdef TANGERINE_TEST
				fallbackDefaultMatProps(fType, rec.friction, rec.elasticity);
#else
				float df = DEFAULT_MAT_PROPS[fType * 2];
				float de = DEFAULT_MAT_PROPS[fType * 2 + 1];
				if (df > 0.0f && de > 0.0f) {
					rec.friction = df;
					rec.elasticity = de;
				} else {
					fallbackDefaultMatProps(fType, rec.friction, rec.elasticity);
				}
#endif
			} else {
				rec.elasticity = elast;
				rec.friction = frict;
			}

			if (rec.squareCount > 0) {
				const int d = (int)sliceRemap[i];
				std::string stem = lowerStemOf(rec.mapFile);
				auto it = overridesByStem.find(stem);
				bool hasOv = false;
				if (it != overridesByStem.end()) {
					int pw = 0, ph = 0;
					auto cit = gImageCache.find(it->second);
					if (cit != gImageCache.end() && cit->second.w == cit->second.h && cit->second.w >= 4) {
						pw = cit->second.w; ph = cit->second.h;
					} else {
						probePngDimensions(it->second, pw, ph);
					}
					if (pw >= 4 && pw == ph) {
						gStream.tilePaths[(size_t)d] = it->second;
						rec.hasOverride = 1;
						overrideLoaded++;
						if (pw > targetRes) targetRes = pw;
						hasOv = true;
					}
				}
				if (!hasOv) {
					const char* resObj = *(const char* const*)(m + 0x00);
					const char* gfxBmp = resObj ? *(const char* const*)(resObj + 0x14) : NULL;
					int sw = 0, sh = 0;
					if (extractGfxBitmapRgba(gfxBmp, gStream.stockTiles[(size_t)d], sw, sh)) {
						gStream.stockW[(size_t)d] = sw;
						gStream.stockH[(size_t)d] = sh;
						if (sw > targetRes && sw <= 1024) targetRes = sw;
					}
				}
				auto itNrm = overridesByStem.find(stem + "_nrm");
				if (relief && itNrm != overridesByStem.end()) {
					int nw = 0, nh = 0;
					auto cit = gImageCache.find(itNrm->second);
					if (cit != gImageCache.end() && cit->second.w == cit->second.h && cit->second.w >= 4) {
						nw = cit->second.w; nh = cit->second.h;
					} else {
						probePngDimensions(itNrm->second, nw, nh);
					}
					if (nw >= 4 && nw == nh) {
						gStream.nrmPaths[(size_t)d] = itNrm->second;
						normalLoaded++;
					}
				}
			}
		}

		const float eNorm = (std::max)(0.0f, (std::min)(1.0f, rec.elasticity / 2.0f));
		const float fNorm = (std::max)(0.0f, (std::min)(1.0f, rec.friction / 2.5f));
		lutRgba[i * 4 + 0] = rec.fType;
		lutRgba[i * 4 + 1] = (uint8_t)(eNorm * 255.0f + 0.5f);
		lutRgba[i * 4 + 2] = (uint8_t)(fNorm * 255.0f + 0.5f);
		lutRgba[i * 4 + 3] = rec.tileClass;
	}

	if (targetRes > 1024) targetRes = 1024;
	if (targetRes < 128) targetRes = 128;
	gStream.targetRes = targetRes;
	gStream.mipLevels = calcMipLevels(targetRes);
	gStream.overrideLoaded = overrideLoaded;
	gStream.normalLoaded = normalLoaded;

	// Scan detail textures (grass, sand, path, concrete, snow, ice)
	{
		static const char* kDetNames[6] = {
			"detail_grass", "detail_sand", "detail_path", "detail_concrete",
			"detail_snow", "detail_ice"
		};
		std::map<std::string, std::string> detByStem;
		scanOverrideTextures(getDetailTextureDir(), detByStem);
		for (int s = 0; s < 6; ++s) {
			auto it = detByStem.find(kDetNames[s]);
			if (it != detByStem.end()) gStream.detPaths[(size_t)s] = it->second;
		}
	}

	// Upload tiny map-level lookup textures immediately (< 0.5ms -> diagnostic Modes 1..4 work right away!)
	ScopedGlUploadState glGuard;

	std::vector<uint8_t> matMapRgb(256 * 256 * 3);
	for (int i = 0; i < 256 * 256; ++i) {
		const uint8_t flags = matMap[i * 2];
		const uint8_t idx = matMap[i * 2 + 1];
		matMapRgb[i * 3 + 0] = flags;
		matMapRgb[i * 3 + 1] = idx;
		matMapRgb[i * 3 + 2] = sliceRemap[idx];
	}
	glfn.glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, gMatMapTex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 256, 256, 0, GL_RGB, GL_UNSIGNED_BYTE, matMapRgb.data());

	glfn.glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, gPhysLutTex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, lutRgba);

	const char* lmBmp = *(const char* const*)((const char*)block + 0x0c);
	std::vector<uint8_t> lmRgb;
	int lmW = 0, lmH = 0;
	glfn.glActiveTexture(GL_TEXTURE3);
	glBindTexture(GL_TEXTURE_2D, gLightMapTex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	if (extractLightmapRgb(lmBmp, lmRgb, lmW, lmH)) {
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, lmW, lmH, 0, GL_RGB, GL_UNSIGNED_BYTE, lmRgb.data());
	} else {
		uint8_t white[3] = { 255, 255, 255 };
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 1, 1, 0, GL_RGB, GL_UNSIGNED_BYTE, white);
	}

	gHasTileArray = false;
	gHasNormalArray = false;
	gHasDetailArray = false;
	gTileArrayRes = 0;
	gTileSliceCount = 0;
	gOverrideCount = overrideLoaded;
	gNormalOverrideCount = normalLoaded;

	if (denseCount <= 0) return;

	// Build list of PNGs missing from RAM cache (to decode + linear-mipmap off-thread!)
	std::vector<AsyncDecodeJob::Req> missing;
	for (int d = 0; d < denseCount; ++d) {
		if (!gStream.tilePaths[(size_t)d].empty() &&
			!isImageCachedAndFresh(gStream.tilePaths[(size_t)d], true, targetRes)) {
			missing.push_back({ gStream.tilePaths[(size_t)d], true });
		}
		if (!gStream.nrmPaths[(size_t)d].empty() &&
			!isImageCachedAndFresh(gStream.nrmPaths[(size_t)d], false, targetRes)) {
			missing.push_back({ gStream.nrmPaths[(size_t)d], false });
		}
	}
	for (size_t s = 0; s < gStream.detPaths.size(); ++s) {
		if (!gStream.detPaths[s].empty() &&
			!isImageCachedAndFresh(gStream.detPaths[s], false, 0)) {
			missing.push_back({ gStream.detPaths[s], false });
		}
	}

	if (!missing.empty()) {
		AsyncDecodeJob* job = new AsyncDecodeJob();
		job->targetRes = targetRes;
		job->reqs = std::move(missing);
		job->cancel = 0;
		job->done = 0;
		job->thread = NULL;
#ifdef TANGERINE_TEST
		asyncDecodeWorker(job);
		gAsyncJob = job;
		pollAsyncDecodeJob();
		gStream.stage = StreamUploading;
		stepIncrementalGpuUpload(256);
#else
		gAsyncJob = job;
		job->thread = startLoader(asyncDecodeWorker, job);
		if (!job->thread) {
			// Fallback if thread creation fails
			asyncDecodeWorker(job);
			pollAsyncDecodeJob();
			gStream.stage = StreamUploading;
			stepIncrementalGpuUpload(4);
		} else {
			gStream.stage = StreamWaitAsync;
		}
#endif
	} else {
		// 100% RAM cache hit (e.g., Alt-Tab context recreate!): stream incrementally at 4 slices/frame!
		gStream.stage = StreamUploading;
#ifdef TANGERINE_TEST
		stepIncrementalGpuUpload(256);
#else
		stepIncrementalGpuUpload(4);
#endif
	}
}

static void writeMaterialsDump() {
	char path[MAX_PATH] = {};
	if (gDllModule && GetModuleFileNameA(gDllModule, path, MAX_PATH) > 0) {
		char* slash = strrchr(path, '\\');
		if (slash) strcpy_s(slash + 1, sizeof(path) - (size_t)(slash + 1 - path), "TangerineTrees_materials.txt");
	} else {
		strcpy_s(path, sizeof(path), "TangerineTrees_materials.txt");
	}

	std::vector<MaterialRecord> used;
	for (int i = 0; i < 256; ++i) {
		if (gMatRecords[i].squareCount > 0) used.push_back(gMatRecords[i]);
	}
	std::sort(used.begin(), used.end(), [](const MaterialRecord& a, const MaterialRecord& b) {
		return a.squareCount > b.squareCount;
	});

	FILE* fp = NULL;
	fopen_s(&fp, path, "w");
	if (fp) {
		fprintf(fp, "# TangerineTrees %s live material dump (DML entries=%d, used=%zu, overrides=%d, array=%dx%d)\n",
			VERSION, gMatListCount, used.size(), gOverrideCount, gTileArrayRes, gTileArrayRes);
		fprintf(fp, "%-4s %-7s %-16s %-13s %-5s %-6s %-6s %-10s %-8s\n",
			"Idx", "Squares", "MapFile", "PhysicalType", "fType", "Elast", "Frict", "Class", "Override");
	}

	char hdr[192];
	snprintf(hdr, sizeof(hdr), "TangerineTrees: %zu used materials (of %d in DML, %d overrides, array %dx%d). Writing %s",
		used.size(), gMatListCount, gOverrideCount, gTileArrayRes, gTileArrayRes, path);
	print("%s", hdr);

	const char* classNames[3] = { "Base", "Transition", "Path/Spec" };
	int printed = 0;
	for (const auto& r : used) {
		const char* cname = classNames[r.tileClass < 3 ? r.tileClass : 2];
		if (fp) {
			fprintf(fp, "%-4u %-7u %-16s %-13s %-5u %-6.2f %-6.2f %-10s %-8s\n",
				r.index, r.squareCount, r.mapFile, materialTypeName(r.fType),
				r.fType, r.elasticity, r.friction, cname, r.hasOverride ? "PNG" : "stock");
		}
		if (printed < 12) {
			char line[160];
			snprintf(line, sizeof(line), "  [%3u] %5u sq | %-14s | %-11s (e=%.2f f=%.2f) %s%s",
				r.index, r.squareCount, r.mapFile, materialTypeName(r.fType),
				r.elasticity, r.friction, cname, r.hasOverride ? " [PNG]" : "");
			print("%s", line);
			printed++;
		}
	}
	if (fp) fclose(fp);
}

// ---------------------------------------------------------------------------------------
// Haze bank (SetMist): plain haze at the map's visibleDistance, drawn between sky and terrain. Far terrain
// dissolves into exactly this, so hills emerge from haze instead of fading in over open sky. It is the same
// height in every direction (one pair of heights per map), so it never shows terrain shape.

static bool createViewTarget(GLuint texture, GLuint& fbo) {
	// A failed generation must never turn into an attachment on the default framebuffer.
	glfn.glGenFramebuffers(1, &fbo);
	if (!fbo) return false;
	GLint prevDrawFbo = 0, prevActive = GL_TEXTURE0;
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFbo);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
	glfn.glActiveTexture(GL_TEXTURE6);
	GLint prevTex6 = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex6);
	glBindTexture(GL_TEXTURE_2D, texture);
	{
		ScopedGlUploadState glGuard;
		glfn.glActiveTexture(GL_TEXTURE6);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSkyTexW, kSkyTexH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	}
	glfn.glActiveTexture(GL_TEXTURE6);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
	glfn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
	const bool ok = glfn.glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
	glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex6);
	glfn.glActiveTexture((GLenum)prevActive);
	if (!ok) {
		glfn.glDeleteFramebuffers(1, &fbo);
		glDeleteTextures(1, &texture);
		fbo = 0;
	}
	return ok;
}

static bool ensureSceneTarget() {
	return gSceneFbo || (glfn.hasFboBlit && createViewTarget(TEX_ID_SCENE, gSceneFbo));
}

// Terrain pass: remember what the next drawMist needs. visDist 0 = nothing to draw.
static void prepareMist(const void* block, float terrainZ, float visDist) {
	gMistDist = visDist;
	if (visDist <= 0.0f || gMistEpoch == gCacheEpoch) return;
	// The engine expands every grid size to 257x257 heights here (createFileFromGridFile).
	std::vector<float> h((const float*)((const char*)block + 0x18), (const float*)((const char*)block + 0x18) + 257 * 257);
	for (float& v : h) if (!isfinite(v)) v = 0.0f;
	// Solid up to the map's median ground height, gone a little above its highest hill.
	std::nth_element(h.begin(), h.begin() + h.size() / 2, h.end());
	gMistFade[0] = h[h.size() / 2] + terrainZ;
	gMistFade[1] = *std::max_element(h.begin() + h.size() / 2, h.end()) + terrainZ + 0.1f * visDist;
	gMistEpoch = gCacheEpoch;
}

// Runs before the frame's first building or terrain, with the world view matrix on GL_MODELVIEW. The sky writes
// real depth, a sphere at about 0.93 x visibleDistance, and some objects inside a base are already drawn, so the
// bank is a sphere just in front of the sky with an ordinary depth test. gTerrainProg still holds the last
// terrain pass's uniforms.
static void drawMist() {
	if (!gMist || gMistDist <= 0.0f || !ensureSceneTarget()) return;

	GLint prevProgram = 0, prevVao = 0, prevSampler = 0;
	glGetIntegerv(GL_CURRENT_PROGRAM, &prevProgram);
	glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
	glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_POLYGON_BIT | GL_TEXTURE_BIT | GL_CURRENT_BIT);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);
	glDepthMask(GL_FALSE);
	glDisable(GL_CULL_FACE);
	glDisable(GL_STENCIL_TEST);
	glEnable(GL_BLEND);
	if (glfn.hasSeparateBlendEq) glfn.glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
	if (glfn.hasSeparateBlend)
		glfn.glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	else
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDisable(GL_ALPHA_TEST);
	glDisable(GL_COLOR_LOGIC_OP);
	glDisable(GL_POLYGON_STIPPLE);
	glDisable(GL_POLYGON_OFFSET_FILL);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
	glfn.glActiveTexture(GL_TEXTURE6);
	if (glfn.hasSamplers) {
		glGetIntegerv(GL_SAMPLER_BINDING, &prevSampler);
		if (prevSampler) glfn.glBindSampler(6, 0);
	}
	glBindTexture(GL_TEXTURE_2D, gSkyTex);
	glfn.glUseProgram(gTerrainProg);
	glfn.glBindVertexArray(0);

	float m[16];
	glGetFloatv(GL_MODELVIEW_MATRIX, m); // rigid, so the camera's world position is -R^T * t
	const float camX = -(m[0] * m[12] + m[1] * m[13] + m[2] * m[14]);
	const float camY = -(m[4] * m[12] + m[5] * m[13] + m[6] * m[14]);
	const float camZ = -(m[8] * m[12] + m[9] * m[13] + m[10] * m[14]);
	const float r = 0.85f * gMistDist;
	const float from = -1.5707963f, to = atan2f(gMistFade[1] - camZ, gMistDist); // straight down to fully faded

	glfn.glUniform1i(gLocMist, 1);
	glfn.glUniform2f(gLocMistFade, gMistFade[0] - camZ, gMistFade[1] - camZ);
	glfn.glUniform1i(gLocSceneTex, 6);
	// Sines and cosines once, not four per vertex: they were half the bank's CPU time.
	static float cosA[48], sinA[48];
	if (sinA[12] == 0.0f)
		for (int i = 0; i < 48; ++i) {
			const float a = 6.2831853f * (float)i / 48.0f;
			cosA[i] = cosf(a);
			sinA[i] = sinf(a);
		}
	float cosE[13], sinE[13];
	for (int k = 0; k <= 12; ++k) {
		const float e = from + (to - from) * (float)k / 12.0f;
		cosE[k] = cosf(e);
		sinE[k] = sinf(e);
	}
	for (int j = 0; j < 12; ++j) {
		glBegin(GL_QUAD_STRIP);
		for (int i = 0; i <= 48; ++i)
			for (int k = j; k <= j + 1; ++k)
				glVertex3f(camX + cosA[i % 48] * cosE[k] * r, camY + sinA[i % 48] * cosE[k] * r, camZ + sinE[k] * r);
		glEnd();
	}
	glfn.glUniform1i(gLocMist, 0);

	GLint vp[4] = { 0, 0, 0, 0 };
	glGetIntegerv(GL_VIEWPORT, vp);
	blitViewportTo(gSceneFbo, TEX_ID_SCENE, vp);
	gSceneValid = true;

	glfn.glUseProgram((GLuint)prevProgram);
	glfn.glBindVertexArray((GLuint)prevVao);
	if (prevSampler) glfn.glBindSampler(6, (GLuint)prevSampler);
	glPopAttrib();
}

// Samples the sky and draws the haze bank over it. Must run before the frame's first building or terrain.
static void drawBackdrop(const char* camera) {
	float camFwdZ = *(const float*)(camera + 0x74 + 5 * sizeof(float));
	if (!isfinite(camFwdZ)) camFwdZ = 0.0f;
	captureSkySnapshot((std::max)(-1.0f, (std::min)(1.0f, camFwdZ)), camera);
	if (gSkyBlend > 0.001f && gHasSkyTex && gHasTileArray) drawMist(); // before the ground's tiles: the last map's bank
}

// ---------------------------------------------------------------------------------------
// FXAA: smooths polygon edges of the finished 3D view, before the HUD is drawn over it. The view is copied to
// TEX_ID_FXAA and drawn back through a luma edge filter (after Lottes' FXAA 3.11 quality algorithm): pixels whose
// neighbourhood has no contrast are copied unchanged; along an edge, each pixel is shifted across it by how far it
// lies from the edge's ends, so a stair-step becomes a gradient. Alpha in the frame is left as it was.

static const char* kFxaaVS =
"#version 330 compatibility\n"
"void main() { gl_Position = gl_Vertex; }\n";

static const char* kFxaaFS =
"#version 330 compatibility\n"
"uniform sampler2D uTex;\n"
"uniform vec2 uRcp;\n"    // 1 / copied size
"uniform vec2 uOrigin;\n" // window position of the copy's first pixel
"out vec4 fragColor;\n" // with the pixel's own alpha, for the texture that sharpening reads: the glow marks stay
"float luma(vec2 uv) { return dot(texture(uTex, uv).rgb, vec3(0.299, 0.587, 0.114)); }\n"
"float lumaAt(vec2 uv, int x, int y) { return luma(uv + vec2(x, y) * uRcp); }\n"
"void main() {\n"
"    vec2 uv = (gl_FragCoord.xy - uOrigin) * uRcp;\n"
"    vec4 own = texture(uTex, uv);\n"
"    float lM = dot(own.rgb, vec3(0.299, 0.587, 0.114));\n"
"    float lN = lumaAt(uv, 0, 1), lS = lumaAt(uv, 0, -1), lE = lumaAt(uv, 1, 0), lW = lumaAt(uv, -1, 0);\n"
"    float lMax = max(lM, max(max(lN, lS), max(lE, lW)));\n"
"    float lMin = min(lM, min(min(lN, lS), min(lE, lW)));\n"
"    float range = lMax - lMin;\n"
"    if (range < max(0.0312, lMax * 0.125)) { fragColor = own; return; }\n"
"    float lNW = lumaAt(uv, -1, 1), lNE = lumaAt(uv, 1, 1), lSW = lumaAt(uv, -1, -1), lSE = lumaAt(uv, 1, -1);\n"
     // Sub-pixel: a lone bright or dark pixel is blended toward its neighbourhood.
"    float lAvg = (2.0 * (lN + lS + lE + lW) + lNW + lNE + lSW + lSE) / 12.0;\n"
"    float sub = smoothstep(0.0, 1.0, clamp(abs(lAvg - lM) / range, 0.0, 1.0));\n"
"    sub = sub * sub * 0.75;\n"
     // A horizontal edge changes down the columns: second differences of the W, centre and E columns.
"    float edgeH = abs(lNW + lSW - 2.0 * lW) + 2.0 * abs(lN + lS - 2.0 * lM) + abs(lNE + lSE - 2.0 * lE);\n"
"    float edgeV = abs(lNW + lNE - 2.0 * lN) + 2.0 * abs(lW + lE - 2.0 * lM) + abs(lSW + lSE - 2.0 * lS);\n"
"    bool horz = edgeH >= edgeV;\n"
"    float l1 = horz ? lS : lW, l2 = horz ? lN : lE;\n"
"    float g1 = abs(l1 - lM), g2 = abs(l2 - lM);\n"
"    float stepLen = horz ? uRcp.y : uRcp.x;\n"
"    float lLocal, grad;\n"
"    if (g1 >= g2) { stepLen = -stepLen; lLocal = 0.5 * (l1 + lM); grad = g1; }\n"
"    else { lLocal = 0.5 * (l2 + lM); grad = g2; }\n"
"    vec2 cuv = uv + (horz ? vec2(0.0, stepLen) : vec2(stepLen, 0.0)) * 0.5;\n"
"    vec2 off = horz ? vec2(uRcp.x, 0.0) : vec2(0.0, uRcp.y);\n"
"    float gScaled = grad * 0.25;\n"
"    vec2 uv1 = cuv - off, uv2 = cuv + off;\n"
"    float e1 = luma(uv1) - lLocal, e2 = luma(uv2) - lLocal;\n"
"    bool d1 = abs(e1) >= gScaled, d2 = abs(e2) >= gScaled;\n"
"    const float Q[10] = float[](1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 4.0, 8.0);\n"
"    for (int i = 0; i < 10 && !(d1 && d2); ++i) {\n"
"        if (!d1) { uv1 -= off * Q[i]; e1 = luma(uv1) - lLocal; d1 = abs(e1) >= gScaled; }\n"
"        if (!d2) { uv2 += off * Q[i]; e2 = luma(uv2) - lLocal; d2 = abs(e2) >= gScaled; }\n"
"    }\n"
"    float dist1 = horz ? uv.x - uv1.x : uv.y - uv1.y;\n"
"    float dist2 = horz ? uv2.x - uv.x : uv2.y - uv.y;\n"
"    bool closer1 = dist1 < dist2;\n"
"    float px = 0.5 - min(dist1, dist2) / (dist1 + dist2);\n"
"    bool correct = ((closer1 ? e1 : e2) < 0.0) != (lM < lLocal);\n"
"    float o = max(correct ? px : 0.0, sub);\n"
"    fragColor = vec4(texture(uTex, uv + (horz ? vec2(0.0, stepLen) : vec2(stepLen, 0.0)) * o).rgb, own.a);\n"
"}\n";

// Sharpening after FXAA (or alone): the contrast-adaptive kernel of AMD FidelityFX CAS (MIT licence,
// GPUOpen-Effects/FidelityFX-CAS, ffx_cas.h, the non-scaling path). Each channel's negative cross weight shrinks as the
// 3x3 neighbourhood nears black or white, so flat areas stay exact and strong edges (FXAA's, a glow's) gain no halo.
static const char* kSharpFS =
"#version 330 compatibility\n"
"uniform sampler2D uTex;\n"
"uniform vec2 uRcp;\n"
"uniform vec2 uOrigin;\n"
"uniform float uSharp;\n" // 0..1
"out vec4 fragColor;\n"
"vec3 at(vec2 uv, int x, int y) { return texture(uTex, uv + vec2(x, y) * uRcp).rgb; }\n"
"void main() {\n"
"    vec2 uv = (gl_FragCoord.xy - uOrigin) * uRcp;\n"
"    vec3 a = at(uv, -1, 1), b = at(uv, 0, 1), c = at(uv, 1, 1);\n"
"    vec3 d = at(uv, -1, 0), e = at(uv, 0, 0), f = at(uv, 1, 0);\n"
"    vec3 g = at(uv, -1, -1), h = at(uv, 0, -1), i = at(uv, 1, -1);\n"
"    vec3 mn = min(min(min(d, e), min(f, b)), h), mx = max(max(max(d, e), max(f, b)), h);\n"
"    mn += min(mn, min(min(a, c), min(g, i)));\n"
"    mx += max(mx, max(max(a, c), max(g, i)));\n"
"    vec3 amp = sqrt(clamp(min(mn, 2.0 - mx) / max(mx, vec3(1e-5)), 0.0, 1.0));\n"
"    vec3 w = amp * (-1.0 / mix(8.0, 5.0, uSharp));\n"
"    fragColor = vec4(clamp((e + w * (b + d + f + h)) / (1.0 + 4.0 * w), 0.0, 1.0), 1.0);\n"
"}\n";

// Fills the window rectangle x, y, w, h, but not its sky, which edge smoothing and sharpening leave alone: it has no
// geometry edges, and a sky plugin's drifting cloud edges flickered under them. The depth test does it, without a copy
// of the depth: a net of points, each dist metres from the eye of this frame's view (gAoProj, gAoVp), passes only where
// something nearer was drawn. The engine's sky writes depth as a sphere about 0.93 x visibleDistance away (drawMist).
static void fillAllButSky(GLint x, GLint y, GLsizei w, GLsizei h, float dist) {
	const float* m = gAoProj;
	const int N = 8;
	auto point = [&](int i, int j) {
		const float u = (float)i / N, v = (float)j / N;
		const float rx = (((float)x + u * w - gAoVp[0]) / gAoVp[2] * 2.0f - 1.0f + m[8]) / m[0];
		const float ry = (((float)y + v * h - gAoVp[1]) / gAoVp[3] * 2.0f - 1.0f + m[9]) / m[5];
		const float z = m[14] * sqrtf(rx * rx + ry * ry + 1.0f) / dist - m[10];
		glVertex3f(u * 2.0f - 1.0f, v * 2.0f - 1.0f, (std::max)(-1.0f, (std::min)(1.0f, z)));
	};
	glDepthRange(0.0, 1.0);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_GREATER);
	for (int j = 0; j < N; ++j) {
		glBegin(GL_TRIANGLE_STRIP);
		for (int i = 0; i <= N; ++i) { point(i, j); point(i, j + 1); }
		glEnd();
	}
	glDisable(GL_DEPTH_TEST);
}

static bool ensureSharpen() {
	if (gSharpProg) return true;
	if (gSharpFailed) return false;
	gSharpProg = buildProgram(kFxaaVS, kSharpFS);
	if (!gSharpProg) {
		gSharpFailed = true;
		warn("TangerineTrees: sharpening unavailable on this driver.");
		return false;
	}
	gLocSharpTex = glfn.glGetUniformLocation(gSharpProg, "uTex");
	gLocSharpRcp = glfn.glGetUniformLocation(gSharpProg, "uRcp");
	gLocSharpOrigin = glfn.glGetUniformLocation(gSharpProg, "uOrigin");
	gLocSharpAmount = glfn.glGetUniformLocation(gSharpProg, "uSharp");
	return true;
}

// Bloom: the remastered buildings' glow cores (marked in the frame's alpha by the building shader, below 0.7) spill
// light over whatever is around them on screen. Mode 0 shrinks the marked colour to a quarter of the view (an exact 4x4
// box of texels, so a light moving by a pixel brightens its neighbours smoothly), mode 1 blurs it (a Gaussian along
// uDir, run across and then down; sigma a fixed share of the view's height), mode 2 adds it to the frame. Without an alpha channel the
// frame reads alpha 1 everywhere: nothing is marked and nothing changes.
static const char* kBloomFS =
"#version 330 compatibility\n"
"uniform sampler2D uTex;\n"
"uniform int uMode;\n"
"uniform vec2 uDir;\n"     // blur direction in texels
"uniform float uSigma;\n"  // blur sigma in texels
"uniform vec2 uRcp;\n"     // composite: 1 / view size
"uniform vec2 uOrigin;\n"  // composite: window position of the view's first pixel
"uniform float uAmount;\n"
"out vec4 fragColor;\n"
"void main() {\n"
"    ivec2 p = ivec2(gl_FragCoord.xy);\n"
"    if (uMode == 0) {\n"
"        ivec2 size = textureSize(uTex, 0);\n"
"        vec3 sum = vec3(0.0);\n"
"        for (int y = 0; y < 4; ++y)\n"
"            for (int x = 0; x < 4; ++x) {\n"
"                vec4 t = texelFetch(uTex, min(p * 4 + ivec2(x, y), size - 1), 0);\n"
"                sum += t.rgb * clamp(1.0 - t.a / 0.7, 0.0, 1.0);\n"
"            }\n"
"        fragColor = vec4(sum / 16.0, 1.0);\n"
"    } else if (uMode == 1) {\n"
"        ivec2 size = textureSize(uTex, 0);\n"
"        int r = int(ceil(uSigma * 3.0));\n"
"        vec3 sum = vec3(0.0);\n"
"        float wsum = 0.0;\n"
"        for (int i = -r; i <= r; ++i) {\n"
"            float w = exp(-0.5 * float(i * i) / (uSigma * uSigma));\n"
"            sum += w * texelFetch(uTex, clamp(p + ivec2(uDir) * i, ivec2(0), size - 1), 0).rgb;\n"
"            wsum += w;\n"
"        }\n"
"        fragColor = vec4(sum / wsum, 1.0);\n"
"    } else if (uMode == 2) {\n"
"        fragColor = vec4(texture(uTex, (gl_FragCoord.xy - uOrigin) * uRcp).rgb * uAmount, 1.0);\n"
"    } else {\n" // debug: the mark's weight, from the view's copy
"        fragColor = vec4(vec3(clamp(1.0 - texelFetch(uTex, ivec2(gl_FragCoord.xy - uOrigin), 0).a / 0.7, 0.0, 1.0)), 1.0);\n"
"    }\n"
"}\n";

static bool ensureBloom() {
	if (gBloomFailed) return false;
	if (gBloomProg) return true;
	gBloomProg = buildProgram(kFxaaVS, kBloomFS);
	if (gBloomProg) glfn.glGenFramebuffers(1, &gBloomFbo);
	if (!gBloomProg || !gBloomFbo) {
		gBloomFailed = true;
		warn("TangerineTrees: bloom unavailable on this driver.");
		return false;
	}
	gLocBloomTex = glfn.glGetUniformLocation(gBloomProg, "uTex");
	gLocBloomMode = glfn.glGetUniformLocation(gBloomProg, "uMode");
	gLocBloomDir = glfn.glGetUniformLocation(gBloomProg, "uDir");
	gLocBloomSigma = glfn.glGetUniformLocation(gBloomProg, "uSigma");
	gLocBloomRcp = glfn.glGetUniformLocation(gBloomProg, "uRcp");
	gLocBloomOrigin = glfn.glGetUniformLocation(gBloomProg, "uOrigin");
	gLocBloomAmount = glfn.glGetUniformLocation(gBloomProg, "uAmount");
	return true;
}

// Screen-space sun shafts (crepuscular rays): gated on sunReal, forward dot > 0, and sky occlusion from TEX_ID_AO_DEPTH.
// Mode 0 builds a quarter-res 4-tap sky mask modulated softly by live sky luminance and viewport border fade.
// Mode 1 runs a 12-tap jittered radial gather toward uSunUv; mode 2 runs a 12-tap smooth gather with an aspect-corrected
// Mie lobe (144 effective taps total). Mode 3 composites additively at full res with a close-surface fade (protecting
// nearby walls and viewmodels) and a luminance-preserving soft shoulder so hues hold and shafts cannot flashbang.
static const char* kSunShaftsFS =
"#version 330 compatibility\n"
"uniform sampler2D uTex;\n"
"uniform sampler2D uDepth;\n"
"uniform int uMode;\n"
"uniform vec4 uProj;\n"
"uniform vec2 uProjOff;\n"
"uniform vec4 uVp;\n"
"uniform vec2 uOrigin;\n"
"uniform vec2 uWin;\n"
"uniform vec2 uSize;\n"
"uniform vec2 uDstRcp;\n"
"uniform float uSkyDist;\n"
"uniform vec2 uSunUv;\n"
"uniform float uAspect;\n"
"uniform float uStepSpan;\n"
"uniform vec3 uColor;\n"
"uniform float uAmount;\n"
"out vec4 fragColor;\n"
"uint shaftHash(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }\n"
"float linDist(vec2 uv, float d) {\n"
"    vec2 winPx = uWin + uv * uSize;\n"
"    vec2 ndc = (winPx - uVp.xy) / uVp.zw * 2.0 - 1.0;\n"
"    float z = uProj.w / (d * 2.0 - 1.0 + uProj.z);\n"
"    return z * length(vec3((ndc + uProjOff) / uProj.xy, 1.0));\n"
"}\n"
"float skyAt(ivec2 ip) {\n"
"    ivec2 dSize = textureSize(uDepth, 0);\n"
"    ip = clamp(ip, ivec2(0), dSize - 1);\n"
"    float d = texelFetch(uDepth, ip, 0).r;\n"
"    if (d >= 1.0) return 1.0;\n"
"    vec2 uv = (vec2(ip) + 0.5) / vec2(dSize);\n"
"    return linDist(uv, d) >= uSkyDist ? 1.0 : 0.0;\n"
"}\n"
// How open the sun's direction is: 0 when something within a few metres (a roof, a doorway's lintel) covers the
// sun's place on screen, or the screen edge toward a sun above it. Hills and bases further out still cut rays (M4).
"float sunOpen() {\n"
"    ivec2 dSize = textureSize(uDepth, 0);\n"
"    vec2 c = clamp(uSunUv, vec2(0.0), vec2(1.0));\n"
// Bright clouds away from a black sun position can still feed the radial sum. At the sun the first
// radial pass has zero travel, so it gives the local sky mask. Exclude silhouettes and faded borders.
"    vec2 border = min(c, 1.0 - c);\n"
"    float interior = smoothstep(0.04, 0.08, min(border.x, border.y));\n"
"    float source = smoothstep(0.0, 0.05, texture(uTex, c).r);\n"
"    float light = mix(1.0, source, interior * skyAt(ivec2(c * vec2(dSize))));\n"
"    float open = 0.0;\n"
"    for (int j = -1; j <= 1; ++j)\n"
"        for (int i = -1; i <= 1; ++i) {\n"
"            vec2 suv = clamp(c + vec2(float(i) / uAspect, float(j)) * 0.02, vec2(0.0), vec2(1.0));\n"
"            ivec2 ip = clamp(ivec2(suv * vec2(dSize)), ivec2(0), dSize - 1);\n"
"            float d = texelFetch(uDepth, ip, 0).r;\n"
"            open += d >= 1.0 ? 1.0 : smoothstep(4.0, 10.0, linDist((vec2(ip) + 0.5) / vec2(dSize), d));\n"
"        }\n"
"    return light * open / 9.0;\n"
"}\n"
"void main() {\n"
"    if (uMode == 0) {\n"
"        vec2 uv = gl_FragCoord.xy * uDstRcp;\n"
"        ivec2 c = ivec2(floor(uv * uSize));\n"
"        float mask = 0.25 * (skyAt(c + ivec2(-1, -1)) + skyAt(c + ivec2(1, -1)) +\n"
"            skyAt(c + ivec2(-1, 1)) + skyAt(c + ivec2(1, 1)));\n"
"        float skyLum = dot(texture(uTex, clamp(uv, vec2(0.0), vec2(1.0))).rgb, vec3(0.299, 0.587, 0.114));\n"
"        float lumMod = smoothstep(0.02, 0.65, skyLum); // a black sky gives no rays (M4)\n"
"        float edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));\n"
"        float edgeFade = smoothstep(0.0, 0.04, edge);\n"
"        fragColor = vec4(vec3(mask * lumMod * edgeFade), 1.0);\n"
"    } else if (uMode == 1 || uMode == 2) {\n"
"        vec2 uv = gl_FragCoord.xy * uDstRcp;\n"
"        vec2 toSun = uSunUv - uv;\n"
"        float dist = length(toSun);\n"
"        vec2 dir = dist > 1e-4 ? toSun / dist : vec2(0.0);\n"
"        float rayLen = min(dist, uStepSpan);\n"
"        float jitter = 0.5;\n"
"        if (uMode == 1) {\n"
"            uint h = shaftHash(uint(gl_FragCoord.x) * 1973u + uint(gl_FragCoord.y) * 9277u);\n"
"            jitter = float(h & 1023u) / 1024.0;\n"
"        }\n"
"        const int N = 12;\n"
"        float sum = 0.0, wsum = 0.0, w = 1.0;\n"
"        for (int i = 0; i < N; ++i) {\n"
"            float t = (float(i) + jitter) / float(N);\n"
"            vec2 suv = uv + dir * (rayLen * t);\n"
"            if (suv.x >= 0.0 && suv.x <= 1.0 && suv.y >= 0.0 && suv.y <= 1.0) {\n"
"                sum += texture(uTex, suv).r * w;\n"
"                wsum += w;\n"
"            }\n"
"            w *= 0.90;\n"
"        }\n"
"        float ray = wsum > 0.0 ? sum / max(wsum, 2.5) : 0.0;\n"
"        if (uMode == 2) {\n"
"            vec2 dAsp = (uv - uSunUv) * vec2(uAspect, 1.0);\n"
"            float r2 = dot(dAsp, dAsp);\n"
"            float mie = exp(-r2 * 3.2) + 0.18 * exp(-r2 * 0.65);\n"
"            ray *= mie * sunOpen();\n"
"        }\n"
"        fragColor = vec4(vec3(ray), 1.0);\n"
"    } else {\n"
"        vec2 px = gl_FragCoord.xy - uOrigin;\n"
"        vec2 uv = px / uSize;\n"
"        ivec2 dSize = textureSize(uDepth, 0);\n"
"        float d = texelFetch(uDepth, clamp(ivec2(px), ivec2(0), dSize - 1), 0).r;\n"
"        float nearFade = 1.0;\n"
"        if (d < 1.0) {\n"
"            float dist = linDist(uv, d);\n"
"            if (dist < uSkyDist) nearFade = smoothstep(2.0, 10.0, dist);\n"
"        }\n"
"        float ray = texture(uTex, clamp(px / uSize, vec2(0.0), vec2(1.0))).r;\n"
"        vec3 add = uColor * (ray * uAmount * nearFade);\n"
"        float lum = dot(add, vec3(0.299, 0.587, 0.114));\n"
"        const float kCap = 0.30;\n"
"        if (lum > 1e-5) {\n"
"            add *= (lum * kCap / (lum + kCap)) / lum;\n"
"            uint h = shaftHash(uint(gl_FragCoord.x) * 1973u + uint(gl_FragCoord.y) * 9277u);\n"
"            float dither = (float(h & 255u) / 255.0 - 0.5) / 255.0;\n"
"            add = max(add + dither, vec3(0.0));\n"
"        }\n"
"        fragColor = vec4(add, 0.0);\n"
"    }\n"
"}\n";

static bool ensureSunShafts() {
	if (gShaftsFailed) return false;
	if (gShaftsProg) return true;
	gShaftsProg = glfn.glUniform4fv ? buildProgram(kFxaaVS, kSunShaftsFS) : 0;
	if (gShaftsProg) glfn.glGenFramebuffers(1, &gShaftsFbo);
	if (!gShaftsProg || !gShaftsFbo) {
		gShaftsFailed = true;
		warn("TangerineTrees: sun shafts unavailable on this driver.");
		return false;
	}
	gLocShaftTex = glfn.glGetUniformLocation(gShaftsProg, "uTex");
	gLocShaftDepth = glfn.glGetUniformLocation(gShaftsProg, "uDepth");
	gLocShaftMode = glfn.glGetUniformLocation(gShaftsProg, "uMode");
	gLocShaftProj = glfn.glGetUniformLocation(gShaftsProg, "uProj");
	gLocShaftProjOff = glfn.glGetUniformLocation(gShaftsProg, "uProjOff");
	gLocShaftVp = glfn.glGetUniformLocation(gShaftsProg, "uVp");
	gLocShaftOrigin = glfn.glGetUniformLocation(gShaftsProg, "uOrigin");
	gLocShaftWin = glfn.glGetUniformLocation(gShaftsProg, "uWin");
	gLocShaftSize = glfn.glGetUniformLocation(gShaftsProg, "uSize");
	gLocShaftDstRcp = glfn.glGetUniformLocation(gShaftsProg, "uDstRcp");
	gLocShaftSkyDist = glfn.glGetUniformLocation(gShaftsProg, "uSkyDist");
	gLocShaftSunUv = glfn.glGetUniformLocation(gShaftsProg, "uSunUv");
	gLocShaftAspect = glfn.glGetUniformLocation(gShaftsProg, "uAspect");
	gLocShaftStepSpan = glfn.glGetUniformLocation(gShaftsProg, "uStepSpan");
	gLocShaftColor = glfn.glGetUniformLocation(gShaftsProg, "uColor");
	gLocShaftAmount = glfn.glGetUniformLocation(gShaftsProg, "uAmount");
	return true;
}

static bool ensureQuarterTargets(GLint bw, GLint bh, GLuint fbo, GLint prevDrawFbo) {
	if (gBloomW != bw || gBloomH != bh) {
		for (GLuint id : { TEX_ID_BLOOM_A, TEX_ID_BLOOM_B }) {
			{
				ScopedGlUploadState glGuard;
				glfn.glActiveTexture(GL_TEXTURE7);
				glBindTexture(GL_TEXTURE_2D, id);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, bw, bh, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
			}
			glfn.glActiveTexture(GL_TEXTURE7);
			glBindTexture(GL_TEXTURE_2D, id);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
		}
		gBloomW = 0;
		gBloomH = 0;
	}
	bool ok = true;
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
	for (GLuint id : { TEX_ID_BLOOM_A, TEX_ID_BLOOM_B }) {
		glfn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, id, 0);
		if (glfn.glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) ok = false;
	}
	glfn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, TEX_ID_BLOOM_A, 0);
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
	if (!ok) { gBloomW = gBloomH = 0; return false; }
	if (gBloomW != bw || gBloomH != bh) { gBloomW = bw; gBloomH = bh; }
	return true;
}

static float clampUnit(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

static void computeSunShaftColor(float out[3]) {
	const float warmWhite[3] = { 1.0f, 0.96f, 0.90f };
	const float* haze = gHasFrameStockHaze ? gFrameStockHaze : warmWhite;
	float base[3];
	for (int i = 0; i < 3; ++i)
		base[i] = 0.65f * clampUnit(haze[i]) + 0.35f * warmWhite[i];
	float sunRgb[3];
	if (gSkyLightActive) {
		const float w = clampUnit(gSkyLightWeight);
		for (int i = 0; i < 3; ++i)
			sunRgb[i] = base[i] + (clampUnit(gSkyLightSunColor[i]) - base[i]) * w;
	} else {
		memcpy(sunRgb, base, sizeof(sunRgb));
	}
	const float* horiz = gHasSkyAvg ? gSkyHorizAvg : haze;
	for (int i = 0; i < 3; ++i)
		out[i] = 0.75f * sunRgb[i] + 0.25f * clampUnit(horiz[i]);
	const float lum = 0.299f * out[0] + 0.587f * out[1] + 0.114f * out[2];
	if (lum > 0.85f) {
		const float s = 0.85f / lum;
		for (int i = 0; i < 3; ++i) out[i] *= s;
	}
}

static bool ensureFxaa() {
	if (gFxaaProg) return true;
	if (gFxaaFailed) return false;
	gFxaaProg = buildProgram(kFxaaVS, kFxaaFS);
	if (!gFxaaProg) {
		gFxaaFailed = true;
		warn("TangerineTrees: FXAA unavailable on this driver.");
		return false;
	}
	gLocFxaaTex = glfn.glGetUniformLocation(gFxaaProg, "uTex");
	gLocFxaaRcp = glfn.glGetUniformLocation(gFxaaProg, "uRcp");
	gLocFxaaOrigin = glfn.glGetUniformLocation(gFxaaProg, "uOrigin");
	return true;
}

// Makes TEX_ID_SMOOTH, the size of the view, the draw target: what edge smoothing draws for sharpening to read.
static bool bindSmoothTarget(GLsizei w, GLsizei h) {
	if (!gSmoothFbo) glfn.glGenFramebuffers(1, &gSmoothFbo);
	if (gSmoothW != w || gSmoothH != h) {
		{
			ScopedGlUploadState glGuard;
			glfn.glActiveTexture(GL_TEXTURE7);
			glBindTexture(GL_TEXTURE_2D, TEX_ID_SMOOTH);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
		}
		gSmoothW = w;
		gSmoothH = h;
	}
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gSmoothFbo);
	glfn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, TEX_ID_SMOOTH, 0);
	return glfn.glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

// Ambient occlusion, horizon based (HBAO): each pixel's position and facing are rebuilt from the depth buffer and the
// 3D view's projection, and nearby surfaces that rise above its tangent plane within uRadius metres darken it.
// Mode 0 works it out from the depth copy into r, with the distance (over uFade.y) in g and b for the blur; mode 1 blurs
// it along uDir, not across a jump in distance; mode 2 is the result, multiplied into the view (or shown alone).
// Debug view 2: mode 3 writes the rebuilt facing (view space, 0.5 + 0.5 * normal) and mode 4 shows it.
static const char* kAoFS =
"#version 330 compatibility\n"
"uniform sampler2D uTex;\n"
"uniform int uMode;\n"
"uniform vec4 uProj;\n"    // projection [0], [5], [10], [14]
"uniform vec2 uProjOff;\n" // projection [8], [9]
"uniform vec4 uVp;\n"      // the 3D viewport, window pixels
"uniform vec2 uOrigin;\n"  // subtracted from gl_FragCoord to give the texel
"uniform vec2 uWin;\n"     // window position of the copy's first pixel
"uniform float uRadius;\n"
"uniform float uStrength;\n"
"uniform float uBias;\n"   // sine of the smallest rise that occludes: the terrain mesh's shallow folds do not
"uniform vec2 uFade;\n"    // occlusion fades out over this distance range (the haze)
"uniform vec2 uDir;\n"
"uniform vec3 uSun;\n"     // toward the sun, view space
"uniform float uShadow;\n" // sun shadows' strength, 0 = none
"uniform sampler2D uGroundDepth;\n"
"uniform vec3 uGroundLift;\n"
"uniform sampler2D uScene;\n"      // mode 5: this frame's colour copy, stock shadows already in it
"uniform sampler2D uSceneDepth;\n" // mode 5: the shared depth copy
"uniform sampler2D uGroundColor;\n" // same receiver before the stock shadow
"uniform usampler2D uBldMask;\n"    // the view's stencil: 0x80 marks a building pixel
"uniform int uBldMaskOn;\n"
"uniform int uSunOn;\n"          // 0 march, 1 the sun map holds this view's shapes, 2 no shape drawn: no shadow
"uniform sampler2D uSunDepth;\n" // the shapes nearest the sun
"uniform sampler2D uSunBlock;\n" // the first building or terrain surface the sun meets
"uniform vec4 uSunMap[3];\n"     // eye space to their clip space
"out vec4 fragColor;\n"
"ivec2 size;\n"
"float depthAt(ivec2 p) { return texelFetch(uTex, clamp(p, ivec2(0), size - 1), 0).r; }\n"
"vec3 viewPos(ivec2 p, float d) {\n"
"    vec2 ndc = (vec2(p) + uWin + 0.5 - uVp.xy) / uVp.zw * 2.0 - 1.0;\n"
"    float dist = uProj.w / (d * 2.0 - 1.0 + uProj.z);\n"
"    return vec3((ndc + uProjOff) * dist / uProj.xy, -dist);\n"
"}\n"
"vec3 posAt(ivec2 p) { return viewPos(p, depthAt(p)); }\n"
"vec3 axisDiff(ivec2 p, vec3 P, float dist, ivec2 step, out bool ok) {\n"
"    ivec2 qa = p + step, qb = p - step;\n"
"    bool va = all(greaterThanEqual(qa, ivec2(0))) && all(lessThan(qa, size));\n"
"    bool vb = all(greaterThanEqual(qb, ivec2(0))) && all(lessThan(qb, size));\n"
"    float da = va ? depthAt(qa) : 1.0;\n"
"    float db = vb ? depthAt(qb) : 1.0;\n"
"    va = va && da < 1.0;\n"
"    vb = vb && db < 1.0;\n"
"    if (!va && !vb) { ok = false; return vec3(0.0); }\n"
"    vec3 A = va ? viewPos(qa, da) : P;\n"
"    vec3 B = vb ? viewPos(qb, db) : P;\n"
"    float za = va ? abs(A.z - P.z) : 1e30;\n"
"    float zb = vb ? abs(B.z - P.z) : 1e30;\n"
"    bool useA = za <= zb;\n"
"    float best = useA ? za : zb;\n"
"    if (best > max(uRadius * 2.0, dist * 0.5)) { ok = false; return vec3(0.0); }\n"
"    ok = true;\n"
"    return useA ? A - P : P - B;\n"
"}\n"
"uint hash(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }\n"
"float decode(vec2 gb) { return (gb.x * 255.0 + gb.y) / 256.0 * uFade.y; }\n"
"void main() {\n"
"    size = textureSize(uTex, 0);\n"
"    ivec2 p = ivec2(gl_FragCoord.xy - uOrigin);\n"
"    if (uMode == 0 || uMode == 3) {\n"
"        float d = depthAt(p);\n"
"        if (d >= 1.0) { fragColor = vec4(1.0); return; }\n"
"        vec3 P = viewPos(p, d);\n"
"        float dist = -P.z;\n"
"        float x = clamp(dist / uFade.y, 0.0, 1.0) * 255.0;\n"
"        vec2 enc = vec2(floor(x) / 255.0, fract(x));\n"
"        float rPx = min(uRadius * uProj.x * uVp.z * 0.5 / dist, 64.0);\n"
"        if (rPx < 1.0 || dist >= uFade.y) { fragColor = vec4(1.0, enc, 1.0); return; }\n"
"        bool okX = false, okY = false;\n"
"        vec3 dx = axisDiff(p, P, dist, ivec2(1, 0), okX);\n"
"        vec3 dy = axisDiff(p, P, dist, ivec2(0, 1), okY);\n"
"        vec3 c = cross(dx, dy);\n"
"        float cc = dot(c, c);\n"
"        if (!okX || !okY || !(cc > 1e-24)) {\n" // the pixel's area on the surface, squared: 1e-12 is a wall 0.6 m away at 1080p
"            fragColor = uMode == 3 ? vec4(0.5, 0.5, 1.0, 1.0) : vec4(1.0, enc, 1.0);\n"
"            return;\n"
"        }\n"
"        vec3 N = c * inversesqrt(cc);\n"
"        if (dot(N, P) > 0.0) N = -N;\n"
"        if (uMode == 3) { fragColor = vec4(N * 0.5 + 0.5, 1.0); return; }\n"
"        uint h = hash(uint(p.x) * 1973u + uint(p.y) * 9277u);\n"
"        float turn = float(h & 1023u) / 1024.0, jitter = float((h >> 10) & 1023u) / 1024.0;\n"
"        const int DIRS = 8, STEPS = 4;\n"
"        float stepPx = rPx / float(STEPS), r2 = uRadius * uRadius, occ = 0.0;\n"
"        for (int i = 0; i < (uStrength > 0.0 ? DIRS : 0); ++i) {\n"
"            float a = (float(i) + turn) * 6.2831853 / float(DIRS);\n"
"            vec2 dir = vec2(cos(a), sin(a));\n"
"            float horizon = 0.0;\n"
"            for (int s = 0; s < STEPS; ++s) {\n"
"                ivec2 q = p + ivec2(round(dir * (1.0 + (float(s) + jitter) * stepPx)));\n"
"                if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, size))) break;\n"
"                float dq = depthAt(q);\n"
"                if (dq >= 1.0) continue;\n"
"                vec3 V = viewPos(q, dq) - P;\n"
"                float vv = dot(V, V);\n"
"                horizon = max(horizon, clamp(dot(N, V) * inversesqrt(vv + 1e-6) - uBias, 0.0, 1.0) / max(1.0 - uBias, 1e-4) * clamp(1.0 - vv / r2, 0.0, 1.0));\n"
"            }\n"
"            occ += horizon;\n"
"        }\n"
"        float ao = clamp(1.0 - occ / float(DIRS) * uStrength, 0.0, 1.0);\n"
"        if (!(ao >= 0.0 && ao <= 1.0)) ao = 1.0;\n"
"        float contact = 1.0;\n" // sun-shadow factor kept apart from AO: mode 5 weighs it against the stock shadow
"        float nearby = 1.0 - smoothstep(60.0, 120.0, dist);\n" // contact shadows: farther, thin objects shade themselves and the sky's depth is a surface
"        if (uShadow > 0.0 && nearby > 0.0 && dot(N, uSun) > 0.05) {\n" // a sun-facing surface: march 5 m toward the sun
"            vec3 Q0 = P + N * (0.02 + dist * 0.002);\n"
// The stock bitmap sits on the original terrain. Intersect this pixel's view ray with
// the lifted tangent plane. Leave later draws (players, floors) alone.
"            float lift = dot(N, uGroundLift);\n"
"            float incidence = dot(N, -P);\n"
"            if (lift > 0.0 && d == texelFetch(uGroundDepth, p, 0).r) {\n"
// At grazing angles an angular cutoff jumps back to the dropped plane. Fade out
// before extrapolating beyond the 5 m contact range or halfway to the eye.
"                float fraction = lift / max(incidence, lift);\n"
"                float limit = min(0.5, 5.0 / length(P));\n"
"                nearby *= 1.0 - smoothstep(0.8 * limit, limit, fraction);\n"
"                Q0 -= P * min(fraction, limit);\n"
"            }\n"
"            const float stride = 5.0 / 16.0;\n"
"            float bias = 0.03 + dist * 0.003;\n"
"            if (uSunOn == 1) {\n"
"                vec3 c = vec3(dot(uSunMap[0], vec4(Q0, 1.0)), dot(uSunMap[1], vec4(Q0, 1.0)), dot(uSunMap[2], vec4(Q0, 1.0)));\n"
"                float edge = max(max(abs(c.x), abs(c.y)), abs(c.z));\n"
"                if (edge < 1.0) {\n"
"                    vec2 t = (c.xy * 0.5 + 0.5) * vec2(textureSize(uSunDepth, 0)) - 0.5, f = fract(t);\n"
// Buildings and terrain are not among the shapes, so they need no bias. A shape is: only parts well clear of it shade it.
"                    bool ground = uBldMaskOn != 0 && (texelFetch(uBldMask, p, 0).r & 0x80u) != 0u;\n"
// The weapon in first person is inside its owner's shadow: only what is farther up than the owner reaches shades it.
"                    float clear = ground ? 0.0 : uBldMaskOn != 0 && dist < 2.0 ? 3.0 : 0.6;\n"
"                    float slope = dot(N, uSun), shade = 0.0;\n"
// How far this surface may lie below its own depth in the second map: more where the sun grazes it. A real floor in
// between is metres away.
"                    float slack = 0.15 + min(0.1 * sqrt(1.0 - min(slope * slope, 1.0)) / slope, 1.0);\n"
// 4x4 texels with cubic B-spline weights: the player's own shadow is 2 m from the eye, where blending 2x2 shows 3 cm steps.
"                    vec2 g = 1.0 - f;\n"
"                    vec2 w0 = g * g * g / 6.0, w1 = (3.0 * f * f * f - 6.0 * f * f + 4.0) / 6.0, w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3;\n"
"                    vec4 wx = vec4(w0.x, w1.x, w2.x, w3.x), wy = vec4(w0.y, w1.y, w2.y, w3.y);\n"
"                    for (int i = 0; i < 16; ++i) {\n"
"                        ivec2 o = ivec2(i & 3, i >> 2), q = ivec2(floor(t)) + o - 1;\n"
"                        float gap = (c.z * 0.5 + 0.5 - texelFetch(uSunDepth, q, 0).r) * 600.0;\n" // metres (SUN_MAP_SPAN)
"                        float below = (c.z * 0.5 + 0.5 - texelFetch(uSunBlock, q, 0).r) * 600.0;\n"
"                        if (gap > clear && below < slack) shade += wx[o.x] * wy[o.y];\n"
"                    }\n"
"                    contact = 1.0 - uShadow * nearby * shade * (1.0 - smoothstep(0.9, 1.0, edge));\n"
"                }\n"
"            }\n"
"            for (int s = 1; s <= 16 && nearby > 0.0 && uSunOn == 0; ++s) {\n"
"                vec3 Q = Q0 + uSun * ((float(s) - jitter) * stride);\n"
"                if (Q.z > -0.05) break;\n"
"                vec2 ndc = vec2(uProj.x * Q.x + uProjOff.x * Q.z, uProj.y * Q.y + uProjOff.y * Q.z) / -Q.z;\n"
"                ivec2 q = ivec2((ndc * 0.5 + 0.5) * uVp.zw + uVp.xy - uWin);\n"
"                if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, size))) break;\n"
"                float dq = depthAt(q);\n"
"                if (dq >= 1.0) continue;\n"
"                float there = uProj.w / (dq * 2.0 - 1.0 + uProj.z);\n"
// With the mask on, nothing closer than 2 m casts: that is the first-person weapon, whose owner is not drawn.
// ponytail: a player that close loses its contact shadow too; mark the weapon's own batches if that shows.
"                if (uBldMaskOn != 0 && there < 2.0) continue;\n"
"                float front = -Q.z - there;\n" // how far the scene there is in front of the ray
// Allow one march interval past the bias. A thicker depth slab projects detached silhouettes onto the
// ground, a thinner one leaves out the far side of a body.
"                if (front > bias && front < bias + stride) {\n"
"                    if (uBldMaskOn != 0 && (texelFetch(uBldMask, q, 0).r & 0x80u) != 0u) continue;\n" // a building: its shadow is baked
"                    contact = 1.0 - uShadow * nearby; break;\n"
"                }\n"
"            }\n"
"        }\n"
"        float fade = smoothstep(uFade.x, uFade.y, dist);\n"
"        fragColor = vec4(mix(ao, 1.0, fade), enc, mix(contact, 1.0, fade));\n"
"    } else if (uMode == 1) {\n"
"        vec4 c = texelFetch(uTex, p, 0);\n"
"        float z = decode(c.gb), sum = c.r, sumA = c.a, wsum = 1.0;\n"
"        for (int k = -4; k <= 4; ++k) {\n"
"            if (k == 0) continue;\n"
"            vec4 t = texelFetch(uTex, clamp(p + ivec2(uDir) * k, ivec2(0), size - 1), 0);\n"
"            float w = exp(-float(k * k) / 18.0) * clamp(1.0 - abs(decode(t.gb) - z) / max(z, 0.01) * 20.0, 0.0, 1.0);\n"
"            sum += t.r * w;\n"
"            sumA += t.a * w;\n"
"            wsum += w;\n"
"        }\n"
"        fragColor = vec4(sum / wsum, c.gb, sumA / wsum);\n"
"    } else if (uMode == 4) {\n"
"        fragColor = vec4(texelFetch(uTex, p, 0).rgb, 1.0);\n"
"    } else if (uMode == 5) {\n" // stock-aware combine: contact darkening yields where the frame is already shadowed
"        ivec2 p = ivec2(gl_FragCoord.xy - uOrigin);\n"
"        ivec2 sz = textureSize(uTex, 0);\n"
"        p = clamp(p, ivec2(0), sz - 1);\n"
"        vec4 ao = texelFetch(uTex, p, 0);\n"
"        float k = ao.a;\n"
"        float m = ao.r * k;\n"
"        if (k < 1.0 && texelFetch(uSceneDepth, p, 0).r == texelFetch(uGroundDepth, p, 0).r) {\n"
"            const vec3 weights = vec3(0.2126, 0.7152, 0.0722);\n"
"            float ref = dot(texelFetch(uGroundColor, p, 0).rgb, weights);\n"
"            float lum = dot(texelFetch(uScene, p, 0).rgb, weights);\n"
"            if (lum < ref && lum > 0.0) m = ao.r * min(1.0, k * ref / lum);\n"
"        }\n"
"        fragColor = vec4(vec3(m), 1.0);\n"
"    } else {\n"
"        vec4 t = texelFetch(uTex, p, 0);\n"
"        fragColor = vec4(vec3(t.r * t.a), 1.0);\n"
"    }\n"
"}\n";

// Ambient occlusion rebuilds positions from the depth buffer with the 3D view's own projection, taken while the view is
// drawn (a perspective one: the commander map's is orthographic).
static void captureAoView() {
	gGroundDrop = 0;
	glGetFloatv(GL_PROJECTION_MATRIX, gAoProj);
	glGetIntegerv(GL_VIEWPORT, gAoVp);
	gAoProjValid = gAoProj[11] == -1.0f && gAoProj[15] == 0.0f && gAoProj[0] > 0.0f && gAoVp[2] > 0 && gAoVp[3] > 0;
}

// Deep inside a base no terrain is drawn, and occlusion would switch off until a doorway shows some. So a building drawn
// before any terrain gives the projection too, for occlusion only: sun shadows, sun shafts and fillAllButSky still wait
// for terrain, whose own capture then takes over.
static void captureAoIndoor() {
	if (gAoProjValid || gAoIndoor || !(gAo > 0.0f || gAoDebug)) return;
	captureAoView();
	gAoIndoor = gAoProjValid;
	gAoProjValid = false;
}

// Where the camera is and looks, from the world view matrix that is current when terrain or a building is about to be
// drawn. Deep inside a base only buildings are, and without this the walls' sun relief and the sky's light on players
// would go stale and switch off there.
static void captureCamera() {
	float m[16];
	glGetFloatv(GL_MODELVIEW_MATRIX, m);
	for (int c = 0; c < 3; ++c)
		for (int i = 0; i < 3; ++i) gViewRot[c * 3 + i] = m[c * 4 + i];
	for (int c = 0; c < 3; ++c) gViewPos[c] = -(m[c * 4] * m[12] + m[c * 4 + 1] * m[13] + m[c * 4 + 2] * m[14]);
	if (gSkySnapFreq.QuadPart == 0) QueryPerformanceFrequency(&gSkySnapFreq); // a map can start where no terrain is drawn
	QueryPerformanceCounter(&gViewTick);
}

// While contact shadows or reflections are on, a building (and terrain, with SetContactMask(2)) sets stencil bit 0x80 where it passes
// depth and a shape (or terrain, with 1) drawn later clears it, so the bit marks the pixels that cast no contact. The
// first mark of each frame clears the bit. Other stencil bits and all state are kept; with fewer than 8 stencil bits
// nothing is marked.
static bool gBldStencilScope = false; // inside a BldStencil: that draw has already chosen whether to mark or clear
static bool gBldMarkScope = false;    // and it marks: a building, or terrain
// The stencil state from before a view's first mark, put back after each scope. glPopAttrib does that too, but took a
// tenth of the frame with 32 players in view (AMD), so it is left for a state that differs between front and back faces.
// ponytail: read once a view, as the engine never switches the stencil test on; one set between two objects is lost.
static GLint gStencilWas[7]; // function, reference, value mask, the three operations, write mask
static bool gStencilWasOn = false, gStencilOneSided = false;

static void noteStencil() {
	static const GLenum front[7] = { GL_STENCIL_FUNC, GL_STENCIL_REF, GL_STENCIL_VALUE_MASK, GL_STENCIL_FAIL,
		GL_STENCIL_PASS_DEPTH_FAIL, GL_STENCIL_PASS_DEPTH_PASS, GL_STENCIL_WRITEMASK };
	static const GLenum back[7] = { 0x8800, 0x8CA3, 0x8CA4, 0x8801, 0x8802, 0x8803, 0x8CA5 }; // GL_STENCIL_BACK_FUNC ...
	gStencilWasOn = glIsEnabled(GL_STENCIL_TEST) != 0;
	gStencilOneSided = false;
	for (int i = 0; i < 7; ++i) {
		GLint other = 0;
		glGetIntegerv(front[i], &gStencilWas[i]);
		glGetIntegerv(back[i], &other);
		gStencilOneSided = gStencilOneSided || other != gStencilWas[i];
	}
}

struct BldStencil {
	const bool outer = gBldStencilScope, outerMark = gBldMarkScope;
	bool on = false, pushed = false;
	explicit BldStencil(bool mark, bool view = true) {
		gBldStencilScope = true;
		gBldMarkScope = mark;
		const bool contacts = gContactMask && gMode > 0 && gSunShadow > 0.0f && *gPlanetShadows;
		if (!view || !gBldStencilOk || !(contacts || reflectWanted()) ||
			gBldMaskFrame < 0 || (!gBldMaskFrame && !mark)) // nothing marked yet: nothing to clear
			return;
		if (!gBldMaskFrame) {
			GLint bits = 0;
			glGetIntegerv(GL_STENCIL_BITS, &bits);
			gBldStencilBits = bits;
			gBldMaskFrame = bits >= 8 ? 1 : -1;
			if (gBldMaskFrame < 0) return;
			noteStencil();
			glPushAttrib(GL_STENCIL_BUFFER_BIT | GL_SCISSOR_BIT);
			glDisable(GL_SCISSOR_TEST);
			glStencilMask(0x80);
			glClearStencil(0);
			glClear(GL_STENCIL_BUFFER_BIT);
			glPopAttrib();
		}
		pushed = outer || gStencilOneSided;
		if (pushed) glPushAttrib(GL_STENCIL_BUFFER_BIT);
		glEnable(GL_STENCIL_TEST);
		glStencilFunc(GL_ALWAYS, mark ? 0x80 : 0, 0x80);
		glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
		glStencilMask(0x80);
		on = true;
	}
	~BldStencil() {
		if (pushed) glPopAttrib();
		else if (on) {
			glStencilFunc((GLenum)gStencilWas[0], gStencilWas[1], (GLuint)gStencilWas[2]);
			glStencilOp((GLenum)gStencilWas[3], (GLenum)gStencilWas[4], (GLenum)gStencilWas[5]);
			glStencilMask((GLuint)gStencilWas[6]);
			if (!gStencilWasOn) glDisable(GL_STENCIL_TEST);
		}
		gBldStencilScope = outer;
		gBldMarkScope = outerMark;
	}
	BldStencil(const BldStencil&) = delete;
	BldStencil& operator=(const BldStencil&) = delete;
};

// A batch drawn outside the building, terrain and ShapeBase hooks, such as a mounted weapon, clears the mark where it
// owns the depth, so it still casts contact shadows. Effects without depth writes leave the mark.
static bool looseBatchClearsMask() {
	if (gBldStencilScope || gBldMaskFrame <= 0) return false;
	GLboolean depthWrite = GL_FALSE;
	glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrite);
	return depthWrite && glIsEnabled(GL_DEPTH_TEST);
}

static bool sunMapWanted() {
	return gShapeShadow && !gSunFailed && !gSunNoHook && gContactMask == 2 && gMode > 0 && gSunShadow > 0.0f && *gPlanetShadows && gGlReady;
}

// The current matrices, and whether this is a perspective draw that writes depth (not the engine's own shadow bitmap).
static bool sunBatch(SunBatch& batch) {
	GLboolean depthWrite = GL_FALSE;
	glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrite);
	if (!depthWrite || !glIsEnabled(GL_DEPTH_TEST)) return false;
	glGetFloatv(GL_PROJECTION_MATRIX, batch.proj);
	if (batch.proj[11] != -1.0f || batch.proj[15] != 0.0f) return false;
	glGetFloatv(GL_MODELVIEW_MATRIX, batch.modelview);
	return true;
}

// Copies from memory the engine owns, false where it cannot be read. For what is read at every mesh and object: asking
// Windows first (isReadableMemoryRange) takes about 4 us, a seventh of the frame with 32 players in view; this costs
// nothing while it succeeds.
static bool readEngine(void* to, const void* from, size_t len) {
	__try {
		memcpy(to, from, len);
		return true;
	} __except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// A mesh as loose triangles, 3 floats a corner. False where a pointer or a vertex number cannot be right.
static bool copyCorners(const SunMesh& mesh, size_t corners, float* out) {
	__try {
		for (size_t i = 0; i < corners; ++i, out += 3) {
			if ((unsigned)mesh.corners[i] > 1u << 20) return false;
			memcpy(out, mesh.verts + 4 * mesh.corners[i], 3 * sizeof(float));
		}
		return true;
	} __except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// A shape batch is about to be drawn: keep all faces of its mesh, those turned away from the camera too. verts is the
// flush's own array {count, cap, -, -, data}; the mesh is this batch's only when it starts with the corners the engine
// kept, still in object space.
// ponytail: a mesh with no face towards the camera is never flushed and casts nothing; closed models always have one.
static void noteCaster(const int* verts) {
	const SunMesh mesh = gSunMesh;
	gSunMesh.faces = 0;
	SunBatch batch = {};
	if (!sunMapWanted() || gBldMarkScope || !verts || verts[0] <= 0 || !sunBatch(batch)) return;
	float drawn[3], first[3];
	if (mesh.faces <= 0 || mesh.first < 0 || verts[0] != mesh.kept ||
		!readEngine(drawn, (const void*)(intptr_t)verts[4], sizeof(drawn)) ||
		!readEngine(first, mesh.verts + 4 * mesh.first, sizeof(first)) || memcmp(drawn, first, sizeof(first)) != 0) {
		++gSunStats.unmatched;
		return;
	}
	const size_t at = gCasterVerts.size(), corners = (size_t)mesh.faces * 3;
	if (mesh.held) { // the graphics card has all its corners
		batch.vbo = gPartVbo;
		batch.first = mesh.held - 1;
	} else {
		if (corners > 65536 * 3 || at > 9 * 400000) return; // far past any real view
		gCasterVerts.resize(at + corners * 3);
		if (!copyCorners(mesh, corners, &gCasterVerts[at])) {
			gCasterVerts.resize(at);
			return;
		}
		batch.first = (GLint)(at / 3);
	}
	batch.count = (GLsizei)corners;
	batch.own = gOwnDraw;
	gCasters.push_back(batch);
	gSunStats.own += gOwnDraw;
	++gSunStats.casters;
	gSunStats.triangles += (unsigned)mesh.faces;
}

// In first person the eye is inside the player, where a mesh may have no face turned towards it and would never be
// flushed. A point in front of the first face keeps at least that one, and noteCaster takes the whole mesh from there.
// planes: 4 floats a face, the normal first.
static void eyeBeforeFirstFace(const float* verts, const int* corners, const float* planes, float eye[3]) {
	for (int i = 0; i < 3; ++i) eye[i] = verts[4 * corners[0] + i] + planes[i];
}

// out = item * body as the engine's matrices: flags, a 3x3 rotation by rows for row vectors, a translation.
static void mountOnBody(const float item[13], const float body[13], float out[13]) {
	const uint32_t flags = *(const uint32_t*)item | *(const uint32_t*)body;
	memcpy(out, &flags, sizeof(flags));
	for (int r = 0; r < 4; ++r)
		for (int c = 0; c < 3; ++c) {
			const float* row = item + 1 + 3 * r;
			out[1 + 3 * r + c] = row[0] * body[1 + c] + row[1] * body[4 + c] + row[2] * body[7 + c] + (r == 3 ? body[10 + c] : 0.0f);
		}
}

// Every surface of an ITRGeometry as triangles, from the layout ITRGeometry::read (0x004f23d0) fills and
// renderSurfacesOGLSP (0x004f8840) draws: surfaces of 0x14 bytes, each a fan of vertices naming points.
static bool buildingTriangles(const char* g, std::vector<float>& out) {
	out.clear();
	if (!isReadableMemoryRange(g, 0xd4)) return false;
	const int surfaces = *(const int*)(g + 0x08), vertices = *(const int*)(g + 0x6c), points = *(const int*)(g + 0x80);
	const char* const surface = *(const char* const*)(g + 0x18);
	const uint16_t* const vertex = *(const uint16_t* const*)(g + 0x7c);
	const float* const point = *(const float* const*)(g + 0x90);
	if (surfaces <= 0 || surfaces > 65536 || vertices <= 0 || vertices > 1 << 20 || points <= 0 || points > 65536 ||
		!isReadableMemoryRange(surface, (size_t)surfaces * 0x14) || !isReadableMemoryRange(vertex, (size_t)vertices * 4) ||
		!isReadableMemoryRange(point, (size_t)points * 12))
		return false;
	for (int i = 0; i < surfaces; ++i) {
		const char* s = surface + i * 0x14;
		const int first = *(const int*)(s + 8), count = *(const uint8_t*)(s + 0x10);
		if ((s[0] & 1) || count < 3 || first < 0 || first > vertices - count) continue; // bit 0: a link, not a wall
		for (int k = 2; k < count; ++k)
			for (int c : { 0, k - 1, k }) {
				const int p = vertex[(first + c) * 2];
				if (p >= points) return false;
				out.insert(out.end(), point + p * 3, point + p * 3 + 3);
			}
	}
	return !out.empty();
}

// Row k of the map's matrix times a modelview: how far each object axis moves a point in the map. Returns where the
// object's origin lies.
static float sunMapRow(const float modelview[16], int k, float row[3]) {
	float at = gSunMap[k][3];
	for (int i = 0; i < 3; ++i) {
		row[i] = 0;
		for (int c = 0; c < 3; ++c) row[i] += gSunMap[k][c] * modelview[i * 4 + c];
		at += gSunMap[k][i] * modelview[12 + i];
	}
	return at;
}

// A building of the map (InteriorShape), on screen or not: its triangles end the shadows that fall on them. Its matrix at
// +0xa0: flags, a 3x3 rotation by rows for row vectors, the translation.
static void noteBlocker(const char* object, const char* geometry) {
	SunBatch batch = {};
	float world[12];
	char g[0xd4];
	if (!readEngine(world, object + 0xa4, sizeof(world)) || !readEngine(g, geometry, sizeof(g))) return;
	const float* const box = (const float*)(g + 0xbc); // least corner, greatest corner
	for (int i = 0; i < 4; ++i)
		for (int k = 0; k < 3; ++k)
			for (int c = 0; c < 3; ++c)
				batch.modelview[i * 4 + k] += gViewRot[c * 3 + k] * (world[i * 3 + c] - (i == 3 ? gViewPos[c] : 0.0f));
	batch.modelview[15] = 1.0f;
	for (const BldDrawn& d : gBldDrawn)
		if (d.object == object)
			for (int i = 0; i < 16; ++i) gBldOff = (std::max)(gBldOff, fabsf(d.modelview[i] - batch.modelview[i]));
	for (int k = 0; k < 3; ++k) { // beside the map, or below all of it: cannot stand between the sun and what it covers
		float row[3], reach = 0, mid = sunMapRow(batch.modelview, k, row);
		for (int i = 0; i < 3; ++i) {
			mid += row[i] * 0.5f * (box[i] + box[3 + i]);
			reach += fabsf(row[i]) * 0.5f * (box[3 + i] - box[i]);
		}
		if (!(mid - reach <= 1.0f && (k == 2 || mid + reach >= -1.0f))) return;
	}
	const void* const points = *(const void* const*)(g + 0x90);
	const int surfaces = *(const int*)(g + 0x08);
	const BldMesh* mesh = NULL;
	for (const BldMesh& m : gBldMeshes) // the engine reuses memory: the same address must also hold the same building
		if (m.geometry == geometry && m.points == points && m.surfaces == surfaces &&
			memcmp(m.box, box, sizeof(m.box)) == 0) { mesh = &m; break; }
	if (!mesh) {
		if (gBldMeshes.size() >= 512) { // several maps' worth: start again
			for (const BldMesh& m : gBldMeshes) if (m.vbo) glfn.glDeleteBuffers(1, &m.vbo);
			gBldMeshes.clear();
			gBlockers.clear();
		}
		BldMesh made = { geometry, points, surfaces, {}, 0, 0 };
		memcpy(made.box, box, sizeof(made.box));
		std::vector<float> tris;
		if (buildingTriangles(geometry, tris)) {
			GLint prevBuf = 0;
			glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevBuf);
			glfn.glGenBuffers(1, &made.vbo);
			glfn.glBindBuffer(GL_ARRAY_BUFFER, made.vbo);
			glfn.glBufferData(GL_ARRAY_BUFFER, tris.size() * sizeof(float), tris.data(), GL_STATIC_DRAW);
			glfn.glBindBuffer(GL_ARRAY_BUFFER, (GLuint)prevBuf);
			made.count = (GLsizei)(tris.size() / 3);
		}
		gBldMeshes.push_back(made);
		mesh = &gBldMeshes.back();
	}
	if (!mesh->vbo) return;
	batch.vbo = mesh->vbo;
	batch.count = mesh->count;
	gBlockers.push_back(batch);
	++gSunStats.buildings;
	gSunStats.wallTriangles += (unsigned)mesh->count / 3;
}

// Every building of the map, from the engine's own list, as those off screen stand in the sun's way too. Only reads.
// SimTerrain +0x4c: the client's SimManager (its own +0x4c is itself, 0x0051eb20), whose +0xc4 is a table of 4096 chains
// of all its objects (SimIdDictionary::insert, 0x005257f0; next at +0x0c). An InteriorShape has bit 4 at +0x50 and its
// render image at +0x270 (0x00498f00). The image is drawn with the matrix at +0xa0 (0x00497d50) and the ITRInstance at
// +0x2c4, whose +0xb0 is the geometry of its present detail level (_setDetailLevel, 0x004f3240), there from when the
// building is made.
// ponytail: a building off screen keeps the detail level it was last drawn with.
static void noteBuildings() {
	const char *manager, *self, *instance, *geometry;
	static const char* chains[4096];
	if (!readEngine(&manager, gSunWorld + 0x4c, sizeof(manager)) || !readEngine(&self, manager + 0x4c, sizeof(self)) ||
		self != manager || !readEngine(chains, manager + 0xc4, sizeof(chains)))
		return;
	int left = 1 << 17; // objects to look at, should a chain ever loop
	for (const char* o : chains)
		for (char head[0x54]; o && --left > 0; o = *(const char* const*)(head + 0x0c)) {
			uintptr_t image;
			if (!readEngine(head, o, sizeof(head))) break;
			if (!(*(const uint32_t*)(head + 0x50) & 4) || !readEngine(&image, o + 0x270, sizeof(image)) ||
				(uintptr_t)INTERIOR_RENDER_SLOT - image >= 0x40 || // that class's vtable
				!readEngine(&instance, o + 0x2c4, sizeof(instance)) || !readEngine(&geometry, instance + 0xb0, sizeof(geometry)))
				continue;
			++gSunStats.listed;
			noteBlocker(o, geometry);
		}
}

// The terrain pass is about to draw: remember where, and once per map (epoch) the ground itself. h: 257x257 heights by
// rows. squares: 2 bytes each, flags first, where any of 0x38 is a hole (GridBlock::getPolys, 0x0056d7f0, skips those).
static void noteTerrain(const void* block, const float* h, const uint8_t* squares, int squareSize, uint64_t epoch) {
	SunTerrain& t = gSunTerrain;
	if (!sunMapWanted() && !weatherWanted()) return;
	glGetFloatv(GL_MODELVIEW_MATRIX, t.modelview);
	glGetFloatv(GL_PROJECTION_MATRIX, t.proj);
	t.seen = true;
	if (t.vbo && t.block == block && t.squareSize == squareSize && t.epoch == epoch) return;
	t.block = block;
	t.squareSize = squareSize;
	t.epoch = epoch;
	std::vector<float> verts;
	verts.reserve(257 * 257 * 3);
	for (int y = 0; y < 257; ++y)
		for (int x = 0; x < 257; ++x) {
			const float z = h[y * 257 + x];
			verts.insert(verts.end(), { (float)(x * squareSize), (float)(y * squareSize), isfinite(z) ? z : 0.0f });
		}
	std::vector<uint32_t> ids;
	ids.reserve(256 * 256 * 6);
	for (int tile = 0; tile < 256; ++tile)
		for (int i = 0; i < 256; ++i) {
			const int x = (tile & 15) * 16 + (i & 15), y = (tile >> 4) * 16 + (i >> 4);
			const uint32_t a = y * 257 + x, b = a + 1, c = a + 258, d = a + 257; // corners anticlockwise
			if (squares[(y * 256 + x) * 2] & 0x38) ids.insert(ids.end(), 6, a); // no area: every block keeps its size
			else if ((x + y) & 1) ids.insert(ids.end(), { a, b, d, b, c, d });
			else ids.insert(ids.end(), { a, b, c, a, c, d }); // kEvenSquaresMain
		}
	GLint buffer = 0;
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
	if (!t.vbo) {
		glfn.glGenBuffers(1, &t.vbo);
		glfn.glGenBuffers(1, &t.ebo);
	}
	// Both through GL_ARRAY_BUFFER: the element binding belongs to whichever vertex array the engine has bound.
	glfn.glBindBuffer(GL_ARRAY_BUFFER, t.vbo);
	glfn.glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STATIC_DRAW);
	glfn.glBindBuffer(GL_ARRAY_BUFFER, t.ebo);
	glfn.glBufferData(GL_ARRAY_BUFFER, ids.size() * sizeof(uint32_t), ids.data(), GL_STATIC_DRAW);
	glfn.glBindBuffer(GL_ARRAY_BUFFER, (GLuint)buffer);
}

static void endSunView() {
	gSunTerrain.seen = false;
	gSunWorld = NULL;
	gBldDrawn.clear();
	gCasterVerts.clear();
	gCasters.clear();
	gBlockers.clear();
	gSunMesh.faces = 0;
	gSunStats = {};
}

// The map covers a ball of SUN_MAP_R ahead of the camera, seen along the sun's rays. It moves in whole texels, so edges
// stay still while the camera moves.
static bool aimSunMap() {
	const float* d = gPlanetShadowDir;
	const float* r = gViewRot;
	const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	if (!isfinite(len) || len < 0.5f || len > 2.0f) return false;
	const float w[3] = { -d[0] / len, -d[1] / len, -d[2] / len }; // toward the sun
	float a[3] = { -w[1], w[0], 0.0f }, b[3];                     // world axes across the rays
	const float al = sqrtf(a[0] * a[0] + a[1] * a[1]);
	if (al < 0.01f) { a[0] = 1.0f; a[1] = 0.0f; }
	else { a[0] /= al; a[1] /= al; }
	b[0] = w[1] * a[2] - w[2] * a[1]; b[1] = w[2] * a[0] - w[0] * a[2]; b[2] = w[0] * a[1] - w[1] * a[0];
	const float* axes[3] = { a, b, w };
	for (int k = 0; k < 3; ++k) {
		const float s = k == 2 ? -2.0f / SUN_MAP_SPAN : 1.0f / SUN_MAP_R; // depth grows away from the sun
		for (int i = 0; i < 3; ++i) gSunMap[k][i] = s * (r[i] * axes[k][0] + r[3 + i] * axes[k][1] + r[6 + i] * axes[k][2]);
		// The ball's centre is at eye (0, 0, -0.8 R).
		const float ahead = 0.8f * SUN_MAP_R * (r[2] * axes[k][0] + r[5] * axes[k][1] + r[8] * axes[k][2]);
		const float texel = 2.0f * SUN_MAP_R / SUN_MAP_SIZE;
		const float eye = axes[k][0] * gViewPos[0] + axes[k][1] * gViewPos[1] + axes[k][2] * gViewPos[2];
		gSunMap[k][3] = s * (k == 2 ? ahead : eye - floorf((eye - ahead) / texel) * texel);
	}
	return true;
}

// The blocks of terrain that can stand between the sun and the map's square, out to 900 m from its middle. For the sun
// 0.3 m lower, so that floors level with the ground, or just under it, keep their shadows.
// ponytail: always full detail. The engine coarsens ground only past 500 m at 1920x1080, far outside the map; if that
// ground came closer it could lie under this one and lose its shadows. Then draw the view's own terrain instead.
static void drawSunTerrain(float lift = -0.3f) {
	const SunTerrain& t = gSunTerrain;
	if (!t.seen || !t.vbo || memcmp(t.proj, gAoProj, sizeof(t.proj)) != 0) return;
	// The map's box in terrain coordinates: the rows of map * modelview are at right angles, so each inverts by itself.
	float mid[2] = {}, reach[2] = {};
	for (int k = 0; k < 3; ++k) {
		float row[3];
		const float at = sunMapRow(t.modelview, k, row), n = row[0] * row[0] + row[1] * row[1] + row[2] * row[2];
		for (int i = 0; i < 2; ++i) {
			mid[i] += row[i] / n * ((k == 2 ? -1.0f : 0.0f) - at);
			reach[i] += fabsf(row[i]) / n * (k == 2 ? 2.0f : 1.0f);
		}
	}
	const float size = 16.0f * t.squareSize;
	int from[2], to[2];
	for (int i = 0; i < 2; ++i) {
		if (!(fabsf(mid[i]) < 1e6f && reach[i] < 4096.0f)) return;
		from[i] = (int)floorf((mid[i] - reach[i]) / size);
		to[i] = (int)floorf((mid[i] + reach[i]) / size);
	}
	if ((to[0] - from[0] + 1) * (to[1] - from[1] + 1) > 4096) return; // squares of 1 or 2 m: no such map is known
	glfn.glBindBuffer(GL_ARRAY_BUFFER, t.vbo);
	glVertexPointer(3, GL_FLOAT, 0, NULL);
	glfn.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, t.ebo); // of gSunVao
	for (int y = from[1]; y <= to[1]; ++y)
		for (int x = from[0]; x <= to[0]; ++x) { // the terrain repeats every 16 blocks
			glLoadMatrixf(t.modelview);
			glTranslatef((x - (x & 15)) * size, (y - (y & 15)) * size, lift);
			glDrawElements(GL_TRIANGLES, 256 * 6, GL_UNSIGNED_INT, (const void*)(((y & 15) * 16 + (x & 15)) * 256 * 6 * sizeof(uint32_t)));
			++gSunStats.terrainBlocks;
		}
}

static bool ensureSunMaps() {
	if (gSunFbo[0]) return true;
	GLint prevFbo[2] = {};
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, prevFbo);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, prevFbo + 1);
	while (glGetError() != GL_NO_ERROR) {}
	{
		ScopedGlUploadState glGuard;
		glfn.glActiveTexture(GL_TEXTURE0); // the guard puts its binding back
		for (GLuint id : { TEX_ID_SUN_MAP, TEX_ID_SUN_BLOCK }) {
			glBindTexture(GL_TEXTURE_2D, id);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT16, SUN_MAP_SIZE, SUN_MAP_SIZE, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, NULL);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
		}
	}
	gSunFailed = glGetError() != GL_NO_ERROR; // out of memory
	glfn.glGenFramebuffers(2, gSunFbo);
	for (int i = 0; i < 2; ++i) {
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, gSunFbo[i]);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00 /* GL_DEPTH_ATTACHMENT */, GL_TEXTURE_2D,
			i ? TEX_ID_SUN_BLOCK : TEX_ID_SUN_MAP, 0);
		glDrawBuffer(GL_NONE);
		glReadBuffer(GL_NONE);
		if (glfn.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) gSunFailed = true;
	}
	glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)prevFbo[0]);
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevFbo[1]);
	glfn.glGenVertexArrays(1, &gSunVao);
	glfn.glGenBuffers(1, &gCasterVbo);
	if (gSunFailed) warn("TangerineTrees: shape sun shadows unavailable on this driver.");
	return !gSunFailed;
}

static void drawSunBatches(const std::vector<SunBatch>& batches) {
	GLuint bound = 0;
	for (const SunBatch& b : batches) {
		const GLuint vbo = b.vbo ? b.vbo : gCasterVbo;
		if (vbo != bound) {
			glfn.glBindBuffer(GL_ARRAY_BUFFER, vbo);
			glVertexPointer(3, GL_FLOAT, vbo == gPartVbo ? 16 : 0, NULL); // held parts have 4 floats a corner
			bound = vbo;
		}
		glLoadMatrixf(b.modelview);
		glDrawArrays(GL_TRIANGLES, b.first, b.count);
	}
}

// Draws the view's shapes, then its buildings and the terrain, from the sun. Runs once, when the view is complete: shapes in
// front of a building come before the terrain pass that tells where the camera looks. False: nothing casts in this view.
static bool drawSunMaps() {
	const size_t before = gCasters.size();
	gCasters.erase(std::remove_if(gCasters.begin(), gCasters.end(), [](const SunBatch& b) { // the commander map, a model in a menu
		return memcmp(b.proj, gAoProj, sizeof(b.proj)) != 0; }), gCasters.end());
	gSunStats.otherProj += (unsigned)(before - gCasters.size());
	if (gCasters.empty() || !aimSunMap() || !ensureSunMaps()) return false;
	gBlockers.clear();
	noteBuildings();
	GLint readFbo = 0, drawFbo = 0, program = 0, vao = 0, buffer = 0, active = GL_TEXTURE0, tex = 0, sampler = 0;
	float projection[16];
	GLfloat clear = 1.0f;
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
	glGetIntegerv(GL_CURRENT_PROGRAM, &program);
	glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
	glfn.glActiveTexture(GL_TEXTURE0);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
	if (glfn.hasSamplers) {
		glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
		if (sampler) glfn.glBindSampler(0, 0);
	}
	glGetFloatv(GL_DEPTH_CLEAR_VALUE, &clear);
	glPushAttrib(GL_ENABLE_BIT | GL_VIEWPORT_BIT | GL_SCISSOR_BIT | GL_DEPTH_BUFFER_BIT | GL_TRANSFORM_BIT | GL_POLYGON_BIT);
	glMatrixMode(GL_PROJECTION);
	glGetFloatv(GL_PROJECTION_MATRIX, projection);
	float m[16] = {};
	for (int k = 0; k < 3; ++k)
		for (int i = 0; i < 4; ++i) m[i * 4 + k] = gSunMap[k][i];
	m[15] = 1.0f;
	glLoadMatrixf(m);
	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glLoadIdentity();
	// The camera is at a player's eyes but the body could not be drawn: nothing closer than 2 m casts, or the weapon alone
	// would. From outside the player (chase camera, vehicle) everything does.
	if (gSunStats.hidden && std::none_of(gCasters.begin(), gCasters.end(), [](const SunBatch& b) { return b.own; })) {
		static const GLdouble pastHeld[4] = { 0.0, 0.0, -1.0, -2.0 };
		glClipPlane(GL_CLIP_PLANE0, pastHeld);
		glEnable(GL_CLIP_PLANE0);
	}
	glDisable(GL_CULL_FACE);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_STENCIL_TEST);
	glDisable(GL_ALPHA_TEST);
	glDisable(GL_LIGHTING);
	glDisable(GL_POLYGON_OFFSET_FILL);
	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);
	glDepthMask(GL_TRUE);
	glDepthRange(0.0, 1.0);
	glClearDepth(1.0);
	glViewport(0, 0, SUN_MAP_SIZE, SUN_MAP_SIZE);
	glfn.glBindVertexArray(gSunVao);
	glEnableClientState(GL_VERTEX_ARRAY);
	glfn.glUseProgram(0);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, gSunFbo[0]);
	glClear(GL_DEPTH_BUFFER_BIT);
	glfn.glBindBuffer(GL_ARRAY_BUFFER, gCasterVbo);
	glfn.glBufferData(GL_ARRAY_BUFFER, gCasterVerts.size() * sizeof(float), gCasterVerts.data(), GL_STREAM_DRAW);
	drawSunBatches(gCasters);
	glDisable(GL_CLIP_PLANE0);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, gSunFbo[1]);
	glClear(GL_DEPTH_BUFFER_BIT);
	glEnable(GL_DEPTH_CLAMP); // what stands farther up the sun's rays than the map reaches still blocks them
	drawSunBatches(gBlockers);
	drawSunTerrain();
	glDisable(GL_DEPTH_CLAMP);
	glClearDepth(clear);
	glPopMatrix();
	glMatrixMode(GL_PROJECTION);
	glLoadMatrixf(projection);
	glPopAttrib();
	glfn.glBindVertexArray((GLuint)vao);
	glfn.glBindBuffer(GL_ARRAY_BUFFER, (GLuint)buffer);
	glfn.glUseProgram((GLuint)program);
	glBindTexture(GL_TEXTURE_2D, (GLuint)tex);
	if (sampler) glfn.glBindSampler(0, (GLuint)sampler);
	glfn.glActiveTexture((GLenum)active);
	glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)readFbo);
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)drawFbo);
	return true;
}

// ---- Rain and snow ----
// Every drop's place is worked out from its number and the time alone, in a cube that moves with the camera: four cubes,
// dense near the camera and sparse far off. A drop is drawn from where it is to where it was a moment ago as the camera
// saw it, so rain leans into the view when the player moves fast. The cover map ends each one at the first roof or ground
// under the sky; splashes stand where the map says the rain lands. No buffers: six vertices a drop, from gl_VertexID.
struct WxLayer { float box; int rain, snow; float speed; };
static const WxLayer WX_LAYERS[4] = { { 14.0f, 1500, 1500, 1.0f }, { 34.0f, 6000, 6000, 0.92f }, { 70.0f, 12000, 12000, 1.07f },
	{ 116.0f, 16000, 16000, 1.0f } };
static const float WX_SPLASH_BOX = 36.0f, WX_SPLASH_LIFE = 0.24f; // metres, seconds
static const int WX_SPLASHES = 4000;

static const char* kWeatherVS =
"#version 330 compatibility\n"
"uniform int uKind;\n"         // 0 snow, 1 rain, 2 splashes
"uniform int uSeed;\n"
"uniform float uBox;\n"        // the cube's side, metres
"uniform vec4 uShift;\n"       // how far the cube's contents have moved in it, in cubes: the fraction, and z's whole part
"uniform vec3 uStretch;\n"     // the way a drop moves past the camera while a frame is taken, metres
"uniform vec3 uFall;\n"        // the way they fall, length 1
"uniform vec4 uView[3];\n"     // world to eye space, around the camera, by rows
"uniform vec4 uProj;\n"        // projection [0], [5], [10], [14]
"uniform vec2 uProjOff;\n"     // projection [8], [9]
"uniform vec4 uMap[3];\n"      // around the camera to the cover map's clip space, by rows
"uniform vec2 uMapSize;\n"     // metres: half its depth, one texel
"uniform float uPixel;\n"      // half a pixel, at a distance of 1 m
"uniform float uTime;\n"
"uniform vec3 uGust;\n"        // sheets of rain: a wave over the ground, and its phase at the camera
"uniform vec2 uHaze;\n"        // where the fog begins and where it hides everything
"uniform sampler2D uCover;\n"
"out vec3 vMap;\n"
"out vec3 vAt;\n"              // across, along from the head, and the length, all in half widths; splashes: the picture's x, y
"flat out vec3 vDrop;\n"       // opacity, a random number, a splash's age or a flake's brightness
"vec3 rnd(uvec3 v) {\n"        // pcg3d
"    v = v * 1664525u + 1013904223u;\n"
"    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;\n"
"    v ^= v >> 16u;\n"
"    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;\n"
"    return vec3(v >> 8u) / 16777216.0;\n"
"}\n"
"vec3 map(vec3 p) { return vec3(dot(uMap[0], vec4(p, 1.0)), dot(uMap[1], vec4(p, 1.0)), dot(uMap[2], vec4(p, 1.0))); }\n"
"vec3 eye(vec3 p) { return vec3(dot(uView[0].xyz, p), dot(uView[1].xyz, p), dot(uView[2].xyz, p)); }\n"
"float land(vec2 at) { return textureLod(uCover, at * 0.5 + 0.5, 0.0).r * 2.0 - 1.0; }\n"
"void main() {\n"
"    uint id = uint(gl_VertexID / 6);\n"
"    int c = gl_VertexID % 6;\n"
"    vec2 corner = vec2(c == 1 || c == 2 || c == 4 ? 1.0 : -1.0, c == 2 || c == 4 || c == 5 ? 1.0 : 0.0);\n"
"    vMap = vAt = vDrop = vec3(0.0);\n"
"    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);\n" // outside the view, for the returns below
"    vec3 h = rnd(uvec3(id, uint(uSeed), 1u));\n"
"    float turn = h.z + uShift.z;\n"            // a drop that comes back at the top falls somewhere else
"    vec3 g = rnd(uvec3(id, uint(uSeed), uint(int(floor(turn) + uShift.w) + 65536)));\n"
"    vec3 p = (fract(vec3(g.xy + uShift.xy, turn)) - 0.5) * uBox;\n"
"    float edge = 0.5 * uBox;\n"
"    vec3 at;\n"
"    if (uKind == 2) {\n"
"        float age = fract(turn);\n"
"        p.z = 0.0;\n"
"        vec3 m = map(p);\n"
"        float s = land(m.xy), texel = uMapSize.y;\n"
"        vec2 step = vec2(2.0 / float(textureSize(uCover, 0).x), 0.0);\n"
"        float slope = max(abs(land(m.xy + step.xy) - s), abs(land(m.xy + step.yx) - s)) * uMapSize.x;\n"
"        if (s >= 1.0 || slope > texel) return;\n" // nothing there, or a wall or an edge
"        p += uFall * (s - m.z) * uMapSize.x;\n"
"        float d = length(p), size = mix(0.05, 0.11, g.z);\n"
"        at = eye(p);\n"
"        if (at.z > -0.4) return;\n"
"        vec2 to = vec2(corner.x, corner.y * 2.4 - 1.0);\n"
"        at.xy += to * size;\n"
"        at *= 1.0 - (0.03 + size) / d;\n"       // clear of the ground it stands on
"        vAt = vec3(to, abs(p.z) / d);\n"
"        vDrop = vec3((1.0 - smoothstep(0.5, 1.0, d / edge)) * min(1.0, size / (uPixel * d * 3.0)), h.x, age);\n"
"    } else {\n"
"        if (uKind == 0) p += 0.22 * sin(uTime * (0.7 + 1.3 * g.xyz) + 6.283 * h) * vec3(1.0, 1.0, 0.4);\n"
"        float d = length(p);\n"
"        vec3 head = eye(p), tail = eye(p - uStretch), along = head - tail;\n"
"        if (max(head.z, tail.z) > -0.12) return;\n"
"        float radius = uKind == 1 ? mix(0.0035, 0.006, h.x) : mix(0.02, 0.055, h.x * h.x);\n"
"        float w = max(radius, uPixel * -head.z * 1.3);\n"
"        float len = length(along);\n"
"        along = len > 1e-4 ? along / len : vec3(0.0, 1.0, 0.0);\n"
"        vec3 side = cross(along, head / d);\n"
"        float sl = length(side);\n"
"        side = sl > 0.02 ? side / sl : normalize(cross(vec3(0.0, 1.0, 0.0), head));\n"
"        vec3 over = sl > 0.02 ? along : cross(side, head / d);\n" // seen end on: a round dot
"        at = mix(head, tail, corner.y) + side * corner.x * w + over * (0.5 - corner.y) * 2.0 * w;\n"
"        vMap = map(mix(p, p - uStretch, corner.y));\n"
"        vAt = vec3(corner.x, corner.y * (len / w + 2.0) - 1.0, len / w);\n"
"        float near = uKind == 1 ? smoothstep(0.5, 1.8, d) : smoothstep(0.25, 0.8, d);\n"
"        float a = near * (1.0 - smoothstep(0.7, 1.0, d / edge)) * pow(radius / w, uKind == 1 ? 0.55 : 0.4);\n"
"        a *= 0.72 + 0.28 * sin(dot(p.xy, uGust.xy) + uGust.z);\n"
"        a *= 1.0 - smoothstep(uHaze.x, uHaze.y, d);\n"
"        vDrop = vec3(a, h.y, mix(0.7, 1.06, h.z) - 0.12 * smoothstep(0.0, 0.6, p.z / d));\n" // darker against the sky
"    }\n"
"    if (vDrop.x < 0.004) return;\n"
"    gl_Position = vec4(uProj.x * at.x + uProjOff.x * at.z, uProj.y * at.y + uProjOff.y * at.z, uProj.z * at.z + uProj.w, -at.z);\n"
"}\n";

static const char* kWeatherFS =
"#version 330 compatibility\n"
"uniform int uKind;\n"
"uniform int uDebug;\n"
"uniform vec4 uColor;\n"
"uniform vec3 uRange;\n"       // snow and rain: how far past the cover still counts as above it, in the map's depth
"uniform sampler2D uCover;\n"
"in vec3 vMap;\n"
"in vec3 vAt;\n"
"flat in vec3 vDrop;\n"
"out vec4 fragColor;\n"
"void main() {\n"
"    float a;\n"
"    vec3 color = uColor.rgb;\n"
"    if (uKind == 2) {\n"
"        float age = vDrop.z, k = 0.0;\n"
"        float slant = max(vAt.z, 0.12), up = sqrt(1.0 - vAt.z * vAt.z);\n"
"        float ring = length(vec2(vAt.x, vAt.y / slant)) - 0.15 - 0.7 * age;\n" // on the ground, seen at its slant
"        k = 0.35 * (1.0 - smoothstep(0.0, 0.2, abs(ring)));\n"
"        for (int i = 0; i < 6; ++i) {\n"        // drops thrown up and out
"            float n = fract(vDrop.y * float(7 + 5 * i) + 0.37 * float(i)), turn = 1.047 * float(i) + 6.283 * vDrop.y;\n"
"            float out_ = age * (0.4 + 0.5 * n), high = 4.0 * age * (1.0 - age) * (0.4 + 0.8 * n);\n"
"            vec2 to = vec2(cos(turn) * out_, sin(turn) * out_ * vAt.z + high * up);\n"
"            k += 0.9 * (1.0 - smoothstep(0.03, 0.15, length(vAt.xy - to)));\n"
"        }\n"
"        a = min(k, 1.0) * (1.0 - age);\n"
"    } else {\n"
"        float along = clamp(vAt.y, 0.0, vAt.z), d = length(vec2(vAt.x, vAt.y - along));\n"
"        if (uKind == 1) a = (1.0 - smoothstep(0.25, 1.0, d)) * mix(1.0, 0.25, vAt.z > 0.0 ? along / vAt.z : 0.0);\n"
"        else {\n"                               // a soft flake, not quite round
"            color = min(color * vDrop.z, vec3(1.0));\n"
"            float turn = atan(vAt.x, vAt.y - along) * 3.0 + vDrop.y * 6.283;\n"
"            a = 1.0 - smoothstep(0.3, 0.88 + 0.12 * cos(turn), d);\n"
"            a /= 1.0 + 0.35 * vAt.z;\n"          // the same light, spread along its way
"        }\n"
"        float cover = texture(uCover, vMap.xy * 0.5 + 0.5).r * 2.0 - 1.0;\n"
"        if (vMap.z > cover + uRange.x) {\n"
"            if (uDebug == 0) discard;\n"
"            color = vec3(1.0, 0.0, 0.0);\n"
"            a = min(1.0, a * 4.0);\n"
"        }\n"
"    }\n"
"    fragColor = vec4(color, a * vDrop.x * uColor.a);\n"
"}\n";

enum { WX_KIND, WX_SEED, WX_BOX, WX_SHIFT, WX_STRETCH, WX_FALL, WX_VIEW, WX_PROJ, WX_PROJ_OFF, WX_MAP, WX_MAP_METRES, WX_PIXEL,
	WX_TIME, WX_GUST, WX_HAZE, WX_COVER, WX_DEBUG, WX_COLOR, WX_RANGE, WX_UNIFORMS };
static GLint gLocWx[WX_UNIFORMS] = {};

static bool ensureWeather() {
	if (gWxFailed) return false;
	if (gWxProg) return true;
	while (glGetError() != GL_NO_ERROR) {}
	gWxProg = glfn.glUniform4fv ? buildProgram(kWeatherVS, kWeatherFS) : 0;
	GLenum made = 0;
	if (gWxProg) {
		static const char* const names[WX_UNIFORMS] = { "uKind", "uSeed", "uBox", "uShift", "uStretch", "uFall", "uView", "uProj",
			"uProjOff", "uMap", "uMapSize", "uPixel", "uTime", "uGust", "uHaze", "uCover", "uDebug", "uColor", "uRange" };
		for (int i = 0; i < WX_UNIFORMS; ++i) gLocWx[i] = glfn.glGetUniformLocation(gWxProg, names[i]);
		{
			ScopedGlUploadState glGuard;
			glfn.glActiveTexture(GL_TEXTURE0); // the guard puts its binding back
			glBindTexture(GL_TEXTURE_2D, TEX_ID_COVER);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, WX_MAP_SIZE, WX_MAP_SIZE, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
		}
		GLint prevFbo[2] = {};
		glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, prevFbo);
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, prevFbo + 1);
		glfn.glGenFramebuffers(1, &gWxFbo);
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, gWxFbo);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00 /* GL_DEPTH_ATTACHMENT */, GL_TEXTURE_2D, TEX_ID_COVER, 0);
		glDrawBuffer(GL_NONE);
		glReadBuffer(GL_NONE);
		made = glfn.glCheckFramebufferStatus(GL_FRAMEBUFFER);
		glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)prevFbo[0]);
		glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevFbo[1]);
		glfn.glGenVertexArrays(1, &gWxVao);
	}
	if (made != GL_FRAMEBUFFER_COMPLETE || glGetError() != GL_NO_ERROR) {
		gWxFailed = true;
		warn("TangerineTrees: rain and snow draw stock on this driver.");
	}
	return !gWxFailed;
}

// The time since the last view with weather: the wind, how far the drops have moved, and how fast the camera is.
static void moveWeather(float seconds) {
	Weather& w = gWx;
	const float dt = (std::max)(0.0f, (std::min)(seconds, 0.1f)); // after a pause it goes on where it was
	w.time += dt;
	// The engine's own speeds are 150 (rain) and 35 (snow). ponytail: fixed; a setting if a map ever needs another.
	const float gust = w.rain ? 2.5f : 1.2f, most = w.rain ? 14.0f : 8.0f;
	w.fall[0] = w.wind[0] + gust * (float)(sin(0.31 * w.time) + 0.6 * sin(0.83 * w.time + 1.0));
	w.fall[1] = w.wind[1] + gust * (float)(sin(0.27 * w.time + 2.0) + 0.6 * sin(0.71 * w.time));
	const float blow = sqrtf(w.fall[0] * w.fall[0] + w.fall[1] * w.fall[1]);
	if (blow > most) for (int i = 0; i < 2; ++i) w.fall[i] *= most / blow;
	w.fall[2] = w.rain ? -28.0f : -3.5f;
	const float calm = sqrtf(w.wind[0] * w.wind[0] + w.wind[1] * w.wind[1]);
	for (int i = 0; i < 2; ++i) w.steady[i] = w.wind[i] * (calm > most ? most / calm : 1.0f);
	w.steady[2] = w.fall[2];
	// Players ski at 40 to 60 m/s, where true rain would fly level at them: the drops go along with most of the camera's
	// way, so rain leans 20 degrees at 60 m/s and 4 at a run. The streaks (drawWeather) take the same share.
	w.share = w.rain ? 0.17f : 0.08f;
	for (int i = 0; i < 3; ++i) {
		const double along = w.moved ? (1.0 - w.share) * (w.pos[i] - w.before[i]) : 0.0;
		for (int l = 0; l < 4; ++l) w.drift[l][i] += (double)w.fall[i] * WX_LAYERS[l].speed * dt + along;
		w.before[i] = w.pos[i];
	}
	w.since += seconds;
	if (w.moved && w.since < 0.1f) return; // over several frames: the engine may move the camera in steps
	float speed[3] = {}, fast = 0;
	for (int i = 0; i < 3 && w.moved; ++i) {
		speed[i] = (w.pos[i] - w.last[i]) / w.since;
		fast += speed[i] * speed[i];
	}
	const bool jumped = !(fast < 150.0f * 150.0f); // a respawn or another camera
	for (int i = 0; i < 3; ++i) w.velocity[i] = jumped ? 0.0f : 0.5f * (w.velocity[i] + speed[i]);
	memcpy(w.last, w.pos, sizeof(w.last));
	w.since = 0;
	w.moved = true;
}

// Copies the middle half of the cover map as it is so far: 0 the buildings, 1 all. 2 draws the walls at the camera's
// height beside them, seen the same way, and asks for all three.
static void copyCover(int part) {
	Weather& w = gWx;
	const int N = WX_HEAR_SIZE, M = WX_MAP_SIZE;
	if (!gWxPbo) {
		ScopedGlUploadState glGuard;
		glfn.glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, TEX_ID_HEAR);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, N, 3 * N, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
		glfn.glGenFramebuffers(1, &gWxHearFbo);
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, gWxHearFbo);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00 /* GL_DEPTH_ATTACHMENT */, GL_TEXTURE_2D, TEX_ID_HEAR, 0);
		glDrawBuffer(GL_NONE);
		glReadBuffer(GL_NONE);
		GLint pack = 0;
		glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
		glfn.glGenBuffers(1, &gWxPbo);
		glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, gWxPbo);
		glfn.glBufferData(GL_PIXEL_PACK_BUFFER, 3 * N * N * sizeof(float), NULL, GL_STREAM_READ);
		glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)pack);
	}
	glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, gWxFbo);
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gWxHearFbo);
	if (part < 2) glfn.glBlitFramebuffer(M / 4, M / 4, 3 * M / 4, 3 * M / 4, 0, part * N, N, (part + 1) * N, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
	if (part == 2) {
		glPushAttrib(GL_ENABLE_BIT | GL_VIEWPORT_BIT | GL_SCISSOR_BIT | GL_TRANSFORM_BIT);
		glViewport(0, 2 * N, N, N);
		glScissor(0, 2 * N, N, N);
		glEnable(GL_SCISSOR_TEST);
		glClear(GL_DEPTH_BUFFER_BIT);
		glMatrixMode(GL_PROJECTION); // the caller's, twice as close
		float whole[16], m[16];
		glGetFloatv(GL_PROJECTION_MATRIX, whole);
		for (int i = 0; i < 16; ++i) m[i] = whole[i] * (i % 4 < 2 ? 2.0f : 1.0f);
		glMatrixMode(GL_MODELVIEW);
		glLoadIdentity();
		for (int i = 0; i < 2; ++i) { // 0.3 m up and down
			const double way = i ? -1.0 : 1.0, plane[4] = { way * w.rot[6], way * w.rot[7], way * w.rot[8], 0.3 };
			glClipPlane(GL_CLIP_PLANE0 + i, plane);
			glEnable(GL_CLIP_PLANE0 + i);
		}
		glDisable(GL_CULL_FACE);
		for (int c = 0; c < 2; ++c) { // from above an upright wall has no width: leaning, 2 m along x or y for each up, it has a metre
			float lean[16];
			memcpy(lean, m, sizeof(lean));
			for (int i = 0; i < 3; ++i)
				for (int j = 0; j < 3; ++j)
					for (int k = 0; k < 4; ++k) lean[i * 4 + k] += 2.0f * m[j * 4 + k] * w.rot[c * 3 + j] * w.rot[6 + i];
			glMatrixMode(GL_PROJECTION);
			glLoadMatrixf(lean);
			glMatrixMode(GL_MODELVIEW);
			drawSunBatches(gBlockers);
		}
		glMatrixMode(GL_PROJECTION);
		glLoadMatrixf(whole);
		glPopAttrib();
		GLint pack = 0;
		glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
		glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, gWxPbo);
		glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
		glPixelStorei(GL_PACK_ALIGNMENT, 4);
		glPixelStorei(GL_PACK_ROW_LENGTH, 0);
		glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
		glPixelStorei(GL_PACK_SKIP_ROWS, 0);
		glPixelStorei(GL_PACK_SWAP_BYTES, GL_FALSE);
		glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, gWxHearFbo);
		glReadPixels(0, 0, N, 3 * N, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
		glPopClientAttrib();
		glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)pack);
		memcpy(w.hearing[0].axis, w.axis, sizeof(w.axis));
		memcpy(w.hearing[0].origin, w.origin, sizeof(w.origin));
		w.hearAsked = true;
		w.hearTime = w.time;
	}
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, gWxFbo);
}

// Draws the cover map again when the camera has moved on, and four times a second as buildings change their detail. It
// looks along the drops' fall without its gusts, so a drop and all above it share one texel, or nearly. Uses the sun
// map's matrix and building list, which this view no longer needs. False: nothing is known about roofs yet.
static bool drawCover() {
	Weather& w = gWx;
	float moved = 0;
	for (int i = 0; i < 3; ++i) moved += (w.pos[i] - w.coverPos[i]) * (w.pos[i] - w.coverPos[i]);
	const bool ground = gSunTerrain.seen && gSunTerrain.vbo;
	if (w.cover && w.coverObject == w.object) {
		if (moved < 4.0f * 4.0f && fabs(w.time - w.coverTime) < 0.25) return true;
		if (w.ground && !ground && moved < 20.0f * 20.0f) return true; // no terrain in view: keep the one that has it
	}
	const float len = sqrtf(w.steady[0] * w.steady[0] + w.steady[1] * w.steady[1] + w.steady[2] * w.steady[2]);
	float* const a = w.axis[0], * const b = w.axis[1], * const d = w.axis[2];
	for (int i = 0; i < 3; ++i) d[i] = w.steady[i] / len;
	const float al = sqrtf(1.0f - d[0] * d[0]);
	for (int i = 0; i < 3; ++i) a[i] = ((i == 0 ? 1.0f : 0.0f) - d[0] * d[i]) / al;
	b[0] = d[1] * a[2] - d[2] * a[1]; b[1] = d[2] * a[0] - d[0] * a[2]; b[2] = d[0] * a[1] - d[1] * a[0];
	memcpy(gViewRot, w.rot, sizeof(gViewRot)); // the terrain pass's, unless it did not run
	memcpy(gViewPos, w.pos, sizeof(gViewPos));
	const float* r = gViewRot;
	for (int k = 0; k < 3; ++k) {
		const float s = k == 2 ? 2.0f / WX_MAP_SPAN : 1.0f / WX_MAP_R, texel = 2.0f * WX_MAP_R / WX_MAP_SIZE;
		const float at = w.axis[k][0] * w.pos[0] + w.axis[k][1] * w.pos[1] + w.axis[k][2] * w.pos[2];
		w.origin[k] = k == 2 ? at : floorf(at / texel) * texel;
		for (int i = 0; i < 3; ++i) gSunMap[k][i] = s * (r[i] * w.axis[k][0] + r[3 + i] * w.axis[k][1] + r[6 + i] * w.axis[k][2]);
		gSunMap[k][3] = s * (at - w.origin[k]);
	}
	const SunStats stats = gSunStats;
	gBlockers.clear();
	gSunStats.buildings = 0;
	if (w.object) gSunWorld = w.object;
	noteBuildings();
	w.buildings = gSunStats.buildings;

	GLint readFbo = 0, drawFbo = 0, buffer = 0;
	float projection[16];
	GLfloat clear = 1.0f;
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
	glGetFloatv(GL_DEPTH_CLEAR_VALUE, &clear);
	glPushAttrib(GL_ENABLE_BIT | GL_VIEWPORT_BIT | GL_DEPTH_BUFFER_BIT | GL_TRANSFORM_BIT);
	glMatrixMode(GL_PROJECTION);
	glGetFloatv(GL_PROJECTION_MATRIX, projection);
	float m[16] = {};
	for (int k = 0; k < 3; ++k)
		for (int i = 0; i < 4; ++i) m[i * 4 + k] = gSunMap[k][i];
	m[15] = 1.0f;
	glLoadMatrixf(m);
	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glDisable(GL_LIGHTING);
	glEnable(GL_DEPTH_TEST);
	glEnable(GL_DEPTH_CLAMP); // what stands higher than the map reaches still stops the drops
	glDepthFunc(GL_LEQUAL);
	glDepthMask(GL_TRUE);
	glDepthRange(0.0, 1.0);
	glClearDepth(1.0);
	glViewport(0, 0, WX_MAP_SIZE, WX_MAP_SIZE);
	glfn.glUseProgram(0);
	glfn.glBindVertexArray(gWxVao);
	glEnableClientState(GL_VERTEX_ARRAY);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, gWxFbo);
	glClear(GL_DEPTH_BUFFER_BIT);
	const bool hear = glfn.hasPbo && !w.hearAsked;
	drawSunBatches(gBlockers);
	if (hear) copyCover(0);
	drawSunTerrain(0.0f);
	if (hear) { copyCover(1); copyCover(2); }
	glDisableClientState(GL_VERTEX_ARRAY); // the drops have no vertex data
	glClearDepth(clear);
	glPopMatrix();
	glMatrixMode(GL_PROJECTION);
	glLoadMatrixf(projection);
	glPopAttrib();
	glfn.glBindBuffer(GL_ARRAY_BUFFER, (GLuint)buffer);
	glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)readFbo);
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)drawFbo);
	gSunStats = stats;
	w.cover = true;
	w.ground = ground;
	w.coverTime = w.time;
	w.coverObject = w.object;
	memcpy(w.coverPos, w.pos, sizeof(w.coverPos));
	return true;
}

// How much of the weather is heard at the camera: every spot where it falls past the ear's height counts, less with the
// square of its distance and through each wall on the straight way there. So a step inside a doorway is nearly as loud as
// outside, and a closed room or a hall further in is quiet.
static void hearWeather() {
	Weather& w = gWx;
	const int N = WX_HEAR_SIZE;
	static float map[3][WX_HEAR_SIZE * WX_HEAR_SIZE]; // buildings only, all, walls at the ear's height
	if (w.hearAsked && w.time - w.hearTime > 0.05) { // by now it is done, so nothing waits for the graphics card
		GLint pack = 0;
		glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
		glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, gWxPbo);
		if (const void* data = glfn.glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY)) {
			memcpy(map, data, sizeof(map));
			glfn.glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
			w.hearing[1] = w.hearing[0];
			w.hearKnown = true;
		}
		glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)pack);
		w.hearAsked = false;
	}
	if (!w.hearKnown || w.time - w.heardTime < 0.05) return;
	w.heardTime = w.time;
	const float (&axis)[3][3] = w.hearing[1].axis;
	float ear[3], all = 0, open = 0, hill = 0, near2 = 0, under = 0;
	for (int k = 0; k < 3; ++k)
		ear[k] = axis[k][0] * w.pos[0] + axis[k][1] * w.pos[1] + axis[k][2] * w.pos[2] - w.hearing[1].origin[k];
	const int ways = 128;
	const float cell = WX_MAP_R / N, step = 0.5f * cell, reach = 24.0f; // the map holds 32 m each way
	for (int i = 0; i < ways; ++i) {
		const float x = cosf(6.2831853f * i / ways), y = sinf(6.2831853f * i / ways);
		float through = 1.0f;
		bool inWall = false;
		for (float r = step; r < reach; r += step) {
			const int u = (int)floorf((ear[0] + r * (x * axis[0][0] + y * axis[0][1])) / cell) + N / 2;
			const int v = (int)floorf((ear[1] + r * (x * axis[1][0] + y * axis[1][1])) / cell) + N / 2;
			if (u < 0 || v < 0 || u >= N || v >= N) break;
			const float height = 0.5f + (ear[2] + r * (x * axis[2][0] + y * axis[2][1]) - 0.3f) / WX_MAP_SPAN;
			const int at = v * N + u;
			const bool roof = map[0][at] < height, covered = map[1][at] < height, wall = map[2][at] < 1.0f;
			if (wall && !inWall) through *= 0.5f;
			inWall = wall;
			const float weight = r / (r * r + 3.0f);
			all += weight;
			if (!covered) open += weight * through;
			else if (!roof) hill += weight * through; // higher ground: open to someone in a valley, closed to one in a cellar
			if (r < 1.5f) { near2 += r; if (covered) under += r; }
		}
	}
	w.roofed = near2 > 0.0f ? under / near2 : 0.0f;
	if (all > 0.0f) w.muffled = 1.0f - clampUnit(2.0f * (open + (1.0f - w.roofed) * hill) / all); // half of it all is full: beside a wall
}

// Over the finished view, with its depth. Called by applyFxaa: unit 7 active with no sampler, tests and blending off, no
// depth writes, colour only; it leaves unit 7 with the cover map, the program and the vertex array changed.
static void drawWeather() {
	Weather& w = gWx;
	if (!drawCover()) return;
	hearWeather();
	glBindTexture(GL_TEXTURE_2D, TEX_ID_COVER);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);
	glDepthRange(w.range[0], w.range[1]);
	glEnable(GL_BLEND);
	if (glfn.hasSeparateBlendEq) glfn.glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glViewport(w.vp[0], w.vp[1], w.vp[2], w.vp[3]);
	glfn.glBindVertexArray(gWxVao);
	glfn.glUseProgram(gWxProg);
	const GLint* u = gLocWx;
	const float* r = w.rot;
	float view[12] = {}, map[12] = {};
	for (int k = 0; k < 3; ++k) {
		const float s = k == 2 ? 2.0f / WX_MAP_SPAN : 1.0f / WX_MAP_R;
		for (int c = 0; c < 3; ++c) {
			view[k * 4 + c] = r[c * 3 + k];
			map[k * 4 + c] = s * w.axis[k][c];
			map[k * 4 + 3] += s * w.axis[k][c] * w.pos[c];
		}
		map[k * 4 + 3] -= s * w.origin[k];
	}
	const float proj[4] = { w.proj[0], w.proj[5], w.proj[10], w.proj[14] };
	glfn.glUniform4fv(u[WX_VIEW], 3, view);
	glfn.glUniform4fv(u[WX_MAP], 3, map);
	glfn.glUniform4fv(u[WX_PROJ], 1, proj);
	glfn.glUniform2f(u[WX_PROJ_OFF], w.proj[8], w.proj[9]);
	glfn.glUniform2f(u[WX_MAP_METRES], 0.5f * WX_MAP_SPAN, 2.0f * WX_MAP_R / WX_MAP_SIZE);
	glfn.glUniform3f(u[WX_FALL], w.axis[2][0], w.axis[2][1], w.axis[2][2]);
	glfn.glUniform1f(u[WX_PIXEL], 1.0f / (w.proj[5] * (float)w.vp[3]));
	glfn.glUniform1f(u[WX_TIME], (float)fmod(w.time, 3600.0));
	glfn.glUniform1i(u[WX_COVER], 7);
	glfn.glUniform1i(u[WX_DEBUG], gWeatherDebug);
	glfn.glUniform3f(u[WX_RANGE], 0.05f * 2.0f / WX_MAP_SPAN, 0.0f, 0.0f);
	const float vis = gLastTrsVisDist > 1.0f ? gLastTrsVisDist : 1e6f;
	glfn.glUniform2f(u[WX_HAZE], gLastTrsVisDist > 1.0f ? gLastTrsHazeDist : 0.5e6f, vis);
	const double wave = 6.2832 / 45.0;
	glfn.glUniform3f(u[WX_GUST], (float)wave, (float)(0.6 * wave),
		(float)fmod(wave * w.pos[0] + 0.6 * wave * w.pos[1] - 1.7 * w.time, 6.283185307));
	// The drops pass on the light of the sky around them; the fog's colour is that, map by map.
	const float grey = 0.299f * w.haze[0] + 0.587f * w.haze[1] + 0.114f * w.haze[2];
	const float tint = w.rain ? 0.5f : 0.9f;
	float color[4] = { 0, 0, 0, w.rain ? 0.42f : 0.95f };
	for (int i = 0; i < 3; ++i)
		color[i] = clampUnit((w.rain ? 1.12f : 1.25f) * (tint * w.haze[i] + (1.0f - tint) * grey) + (w.rain ? 0.07f : 0.1f));
	glfn.glUniform4fv(u[WX_COLOR], 1, color);
	// Past the camera while a frame is taken: longer than a real camera's for rain, or it would be a row of dots.
	const float shutter = w.rain ? 1.0f / 40.0f : 1.0f / 250.0f, longest = w.rain ? 2.5f : 0.7f;
	float stretch[3], len = 0;
	for (int i = 0; i < 3; ++i) {
		stretch[i] = (w.fall[i] - w.share * w.velocity[i]) * shutter;
		len += stretch[i] * stretch[i];
	}
	len = sqrtf(len);
	const float k = len > longest ? longest / len : 1.0f;
	glfn.glUniform3f(u[WX_STRETCH], stretch[0] * k, stretch[1] * k, stretch[2] * k);
	glfn.glUniform1i(u[WX_KIND], w.rain ? 1 : 0);
	auto shift = [&](double x, double y, double z) {
		const float at[4] = { (float)(x - floor(x)), (float)(y - floor(y)), (float)(z - floor(z)), (float)fmod(floor(z), 60000.0) };
		glfn.glUniform4fv(u[WX_SHIFT], 1, at);
	};
	const float amount = clampUnit(w.amount) * gWeather;
	for (int l = 0; l < 4; ++l) {
		const WxLayer& layer = WX_LAYERS[l];
		const double* at = w.drift[l];
		glfn.glUniform1i(u[WX_SEED], l);
		glfn.glUniform1f(u[WX_BOX], layer.box);
		shift((at[0] - w.pos[0]) / layer.box, (at[1] - w.pos[1]) / layer.box, (at[2] - w.pos[2]) / layer.box);
		glDrawArrays(GL_TRIANGLES, 0, 6 * (GLsizei)((float)(w.rain ? layer.rain : layer.snow) * amount));
	}
	if (w.rain) {
		glfn.glUniform1i(u[WX_KIND], 2);
		glfn.glUniform1i(u[WX_SEED], 9);
		glfn.glUniform1f(u[WX_BOX], WX_SPLASH_BOX);
		shift(-w.pos[0] / WX_SPLASH_BOX, -w.pos[1] / WX_SPLASH_BOX, w.time / WX_SPLASH_LIFE);
		glDrawArrays(GL_TRIANGLES, 0, 6 * (GLsizei)((float)WX_SPLASHES * amount));
	}
	glDisable(GL_BLEND);
	glDisable(GL_DEPTH_TEST);
}

#ifdef TT_GROUND_BENCH
// Only in GroundBench.dll. Both labels refresh until tickBench takes its first timestamp.
static bool holdGroundColor, groundContactSeen, groundCopied, groundLocked;
static float groundMatrix[16], groundReference[16], groundProjection[16];
#endif

static void captureGroundDepth(float drop) {
	gGroundDrop = 0;
	gGroundColorValid = false;
	if (!gGlReady || !gAoProjValid || drop <= 0 || gSunShadow <= 0 || !*gPlanetShadows) return;
	GLint read, active, tex;
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &gGroundFbo);
	if (read != gGroundFbo) return;
	GLint depthBits = 0;
	glGetIntegerv(GL_DEPTH_BITS, &depthBits);
	if (!depthBits) return;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
	glfn.glActiveTexture(GL_TEXTURE6);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
	glBindTexture(GL_TEXTURE_2D, TEX_ID_GROUND_DEPTH);
	const GLsizei w = gAoVp[2], h = gAoVp[3];
	if (w != gGroundW || h != gGroundH) {
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, gAoVp[0], gAoVp[1], w, h, 0);
		glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &gGroundW);
		glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &gGroundH);
	} else {
		glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, gAoVp[0], gAoVp[1], w, h);
	}
	// A failed subimage copy leaves the old view's pixels and dimensions intact.
	if (glGetError() == GL_NO_ERROR && w == gGroundW && h == gGroundH) gGroundDrop = drop;
	if (gGroundDrop > 0 && !gAoDebug) {
		GLint src, dst;
		glGetIntegerv(GL_READ_BUFFER, &src);
		glGetIntegerv(GL_DRAW_BUFFER, &dst);
		if (src == dst && src != GL_NONE) {
			glBindTexture(GL_TEXTURE_2D, TEX_ID_GROUND_COLOR);
			if (w != gGroundColorW || h != gGroundColorH) {
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
				glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, gAoVp[0], gAoVp[1], w, h, 0);
				glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &gGroundColorW);
				glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &gGroundColorH);
			} else {
#ifdef TT_GROUND_BENCH
				groundCopied = !holdGroundColor;
				if (!holdGroundColor)
#endif
				glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, gAoVp[0], gAoVp[1], w, h);
			}
			gGroundColorValid = glGetError() == GL_NO_ERROR && w == gGroundColorW && h == gGroundColorH;
		}
	}
	glBindTexture(GL_TEXTURE_2D, (GLuint)tex);
	glfn.glActiveTexture((GLenum)active);
}

static bool stencilTextures() { // GL 4.3
	int major = 0, minor = 0;
	return sscanf(gGlVersionStr.c_str(), "%d.%d", &major, &minor) == 2 && (major > 4 || (major == 4 && minor >= 3));
}

static bool ensureAo() {
	if (gAoFailed) return false;
	if (gAoProg) return true;
	gAoProg = glfn.glUniform4fv ? buildProgram(kFxaaVS, kAoFS) : 0;
	if (gAoProg) glfn.glGenFramebuffers(1, &gAoFbo);
	if (!gAoProg || !gAoFbo) {
		gAoFailed = true;
		warn("TangerineTrees: ambient occlusion unavailable on this driver.");
		return false;
	}
	gLocAoTex = glfn.glGetUniformLocation(gAoProg, "uTex");
	gLocAoMode = glfn.glGetUniformLocation(gAoProg, "uMode");
	gLocAoProj = glfn.glGetUniformLocation(gAoProg, "uProj");
	gLocAoProjOff = glfn.glGetUniformLocation(gAoProg, "uProjOff");
	gLocAoVp = glfn.glGetUniformLocation(gAoProg, "uVp");
	gLocAoOrigin = glfn.glGetUniformLocation(gAoProg, "uOrigin");
	gLocAoWin = glfn.glGetUniformLocation(gAoProg, "uWin");
	gLocAoRadius = glfn.glGetUniformLocation(gAoProg, "uRadius");
	gLocAoStrength = glfn.glGetUniformLocation(gAoProg, "uStrength");
	gLocAoBias = glfn.glGetUniformLocation(gAoProg, "uBias");
	gLocAoSun = glfn.glGetUniformLocation(gAoProg, "uSun");
	gLocAoShadow = glfn.glGetUniformLocation(gAoProg, "uShadow");
	gLocGroundDepth = glfn.glGetUniformLocation(gAoProg, "uGroundDepth");
	gLocGroundLift = glfn.glGetUniformLocation(gAoProg, "uGroundLift");
	gLocAoFade = glfn.glGetUniformLocation(gAoProg, "uFade");
	gLocAoDir = glfn.glGetUniformLocation(gAoProg, "uDir");
	gLocAoScene = glfn.glGetUniformLocation(gAoProg, "uScene");
	gLocAoSceneDepth = glfn.glGetUniformLocation(gAoProg, "uSceneDepth");
	gLocGroundColor = glfn.glGetUniformLocation(gAoProg, "uGroundColor");
	gLocAoBldMask = glfn.glGetUniformLocation(gAoProg, "uBldMask");
	gLocAoBldMaskOn = glfn.glGetUniformLocation(gAoProg, "uBldMaskOn");
	gLocAoSunOn = glfn.glGetUniformLocation(gAoProg, "uSunOn");
	gLocAoSunDepth = glfn.glGetUniformLocation(gAoProg, "uSunDepth");
	gLocAoSunBlock = glfn.glGetUniformLocation(gAoProg, "uSunBlock");
	gLocAoSunMap = glfn.glGetUniformLocation(gAoProg, "uSunMap");
	gBldStencilOk = gLocAoBldMask >= 0 && gLocAoBldMaskOn >= 0 && stencilTextures();
	return true;
}

// Light bounce: nearby lit surfaces tint each other. One frame, no history, at half size.
// Mode 0: the view's colour and distance (rgb, a), each 2x2 taken from its nearest pixel; a = 0 is sky or lost in haze.
// Mode 1: its facing, rebuilt from the depth copy as ambient occlusion does. Mode 2: the light arriving from what is
// within REACH metres: 24 samples, every 16th of one even 384-point spiral, which the 4x4 pixels fixed to the screen
// share out. Mode 3 averages exactly one such pattern along uDir, not across a jump in distance, then again four times
// as wide, so the pattern is gone and nothing needs earlier frames. (Sixteen turned copies of one short spiral left rings
// between them, which printed a thin leg on the ground many times over.)
// Mode 4 tints the view. The view is finished colour with its light baked in, so a tint keeps each pixel's brightness:
// no light is added twice, and a dark place, or a player in it, gets no brighter. Mode 5 shows the tint on plain grey.
// A sample counts only where both surfaces face each other: a player or weapon in front of a wall shows the camera
// its near side, which the wall behind it does not see, so there is no halo around it.
//
// Reflections (uMetal), on building pixels whose texture materials.csv lists as metal (alpha 235 to 250, see the building
// shader). Mode 1 also keeps how smooth each pixel is, 0 where it is not metal or something see-through covers it. Mode 6
// follows the mirrored ray through mode 0's distances and gives what mixing in the surface it meets changes, so mode 3 can
// smooth that (it is what makes the metal look brushed) while the texture's own detail stays sharp. A ray that leaves the
// screen, goes behind something or turns back to the camera fades to no change. Mode 7 adds it to the view, never above
// 1.4 times the pixel's own brightness, so dark places stay dark; mode 8 shows it alone.
// Glass (alpha 251, from name_glass.png) reflects as glass does: untinted, 4% head on and more at a glancing angle, on top
// of its own colour. It is near black, so neither metal's tint nor its 1.4 fits; a dark room still gives it nothing to add.
static const char* kBounceFS =
"#version 330 compatibility\n"
"uniform sampler2D uTex;\n"   // 0, 4, 5: the view; 1: mode 0's result, as 2 and 3 through uSrc
"uniform sampler2D uDepth;\n"
"uniform sampler2D uSrc;\n"   // mode 0's result, or the light so far
"uniform sampler2D uAux;\n"   // 2, 6: facing; others: the view before the first see-through draw
"uniform sampler2D uClean;\n" // the depth that goes with it
"uniform usampler2D uMask;\n" // the view's stencil: 0x80 marks a building pixel
"uniform int uMetal;\n"       // 1: reflections are on and uMask is there
"uniform int uMode;\n"
"uniform vec4 uProj;\n"       // projection [0], [5], [10], [14]
"uniform vec2 uProjOff;\n"    // projection [8], [9]
"uniform vec4 uVp;\n"         // the 3D viewport, window pixels
"uniform vec2 uWin;\n"        // window position of the copy's first pixel
"uniform vec2 uOrigin;\n"     // subtracted from gl_FragCoord to give the texel
"uniform vec2 uFade;\n"       // the bounce fades out over this distance range (the haze)
"uniform vec2 uDir;\n"
"uniform float uStrength;\n"
"out vec4 fragColor;\n"
"const float REACH = 3.0;\n"
"const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);\n"
"ivec2 full;\n"
"float distOf(float d) { return uProj.w / (d * 2.0 - 1.0 + uProj.z); }\n"
"vec3 posAt(vec2 px, float dist) {\n" // px: full-size pixels of the copy
"    vec2 ndc = (px + uWin - uVp.xy) / uVp.zw * 2.0 - 1.0;\n"
"    return vec3((ndc + uProjOff) * dist / uProj.xy, -dist);\n"
"}\n"
"float depthAt(ivec2 p) { return texelFetch(uDepth, clamp(p, ivec2(0), full - 1), 0).r; }\n"
// The surface's own colour: the clean copy, unless something solid was drawn over it since (a gun, a sorted player).
"vec4 solidAt(ivec2 p) {\n"
"    return abs(texelFetch(uClean, p, 0).r - depthAt(p)) < 1e-6 ? texelFetch(uAux, p, 0) : texelFetch(uTex, p, 0);\n"
"}\n"
         // Smoke, force fields and beams drawn over the surface since: their colour is not the surface's.
"float bare(ivec2 p) {\n"
"    vec3 over = abs(texelFetch(uTex, p, 0).rgb - solidAt(p).rgb);\n"
"    return 1.0 - smoothstep(0.02, 0.2, max(over.r, max(over.g, over.b)));\n"
"}\n"
"float smoothness(ivec2 p) {\n" // of metal, 2 for glass, 0 elsewhere
"    float code = floor(solidAt(p).a * 255.0 + 0.5) - 235.0;\n"
"    if (code == 16.0) return (texelFetch(uMask, p, 0).r & 128u) == 0u ? 0.0 : 2.0;\n"
"    return code < 0.0 || code > 15.0 || (texelFetch(uMask, p, 0).r & 128u) == 0u ? 0.0 : 1.0 - code / 15.0;\n"
"}\n"
         // What a colour is multiplied by to take on the hue `by`: up to that hue, not past it. Gold lit by gold stays gold.
"vec3 tint(vec3 by, vec3 own) {\n"
"    vec3 to = by * (dot(own, LUMA) + 0.002) / (own + 0.002);\n"
"    return clamp(by, min(vec3(1.0), to), max(vec3(1.0), to));\n"
"}\n"
"vec2 pxAt(vec3 P) { return ((P.xy / -P.z * uProj.xy - uProjOff) * 0.5 + 0.5) * uVp.zw + uVp.xy - uWin; }\n" // posAt's way back
"vec4 smoothed(ivec2 p, float dist) {\n" // uSrc at full size, not across a jump in distance; a: 0 when there is none
"    ivec2 size = textureSize(uSrc, 0);\n"
"    vec2 at = (vec2(p) + 0.5) * 0.5 - 0.5, f = fract(at);\n"
"    vec4 sum = vec4(0.0);\n"
"    for (int i = 0; i < 4; ++i) {\n"
"        ivec2 o = ivec2(i & 1, i >> 1);\n"
"        vec4 s = texelFetch(uSrc, clamp(ivec2(floor(at)) + o, ivec2(0), size - 1), 0);\n"
"        vec2 b = mix(1.0 - f, f, vec2(o));\n"
"        sum += vec4(s.rgb, 1.0) * b.x * b.y * clamp(2.0 - abs(s.a - dist) / dist * 20.0, 0.0, 1.0);\n"
"    }\n"
"    return sum.a < 1e-3 ? vec4(0.0) : vec4(sum.rgb / sum.a, 1.0);\n"
"}\n"
"ivec2 nearest(ivec2 h) {\n"
"    ivec2 best = h * 2;\n"
"    float d = depthAt(best);\n"
"    for (int i = 1; i < 4; ++i) {\n"
"        ivec2 q = h * 2 + ivec2(i & 1, i >> 1);\n"
"        float e = depthAt(q);\n"
"        if (e < d) { d = e; best = q; }\n"
"    }\n"
"    return min(best, full - 1);\n"
"}\n"
"vec3 slope(ivec2 p, vec3 P, ivec2 s) {\n" // the side with the smaller step in distance
"    vec3 A = posAt(vec2(p + s) + 0.5, distOf(depthAt(p + s))) - P, B = P - posAt(vec2(p - s) + 0.5, distOf(depthAt(p - s)));\n"
"    if (any(greaterThanEqual(p + s, full))) return B;\n"
"    if (any(lessThan(p - s, ivec2(0)))) return A;\n"
"    return abs(A.z) <= abs(B.z) ? A : B;\n"
"}\n"
"void main() {\n"
"    full = textureSize(uDepth, 0);\n"
"    ivec2 p = ivec2(gl_FragCoord.xy - uOrigin);\n"
"    if (uMode == 0) {\n"
"        ivec2 q = nearest(p);\n"
"        float d = depthAt(q), dist = distOf(d);\n"
"        if (d >= 1.0 || dist >= uFade.y) { fragColor = vec4(0.0); return; }\n"
"        fragColor = vec4(solidAt(q).rgb, dist);\n"
"    } else if (uMode == 1) {\n"
"        ivec2 q = nearest(p);\n"
"        vec3 P = posAt(vec2(q) + 0.5, distOf(depthAt(q)));\n"
"        vec3 c = cross(slope(q, P, ivec2(1, 0)), slope(q, P, ivec2(0, 1)));\n"
"        float cc = dot(c, c);\n"
"        vec3 N = cc > 1e-24 ? c * inversesqrt(cc) : vec3(0.0, 0.0, 1.0);\n"
"        float s = uMetal != 0 ? smoothness(q) : 0.0;\n"
"        fragColor = vec4((dot(N, P) > 0.0 ? -N : N) * 0.5 + 0.5, s > 1.0 ? 1.0 + bare(q) : s * bare(q));\n" // above 1: glass
"    } else if (uMode == 6) {\n"
"        ivec2 size = textureSize(uSrc, 0);\n"
"        vec4 c = texelFetch(uSrc, p, 0), n = texelFetch(uAux, p, 0);\n"
"        fragColor = vec4(0.0, 0.0, 0.0, c.a);\n"
"        if (c.a <= 0.0 || n.a <= 0.0) return;\n"
"        vec3 P = posAt(vec2(p) * 2.0 + 1.0, c.a), V = normalize(P), N = normalize(n.xyz * 2.0 - 1.0), R = reflect(V, N);\n"
"        float away = 1.0 - smoothstep(0.3, 0.8, R.z);\n" // a ray back to the camera would need what is behind it
"        if (away <= 0.0) return;\n"
"        P += N * 0.004 * c.a;\n"
"        float reach = min(30.0, R.z > 0.0 ? (-P.z - 0.15) / R.z : 30.0);\n" // metres
"        if (reach <= 0.0) return;\n"
"        vec3 E = P + R * reach;\n"
"        vec2 a = pxAt(P) * 0.5, d = pxAt(E) * 0.5 - a;\n"
"        vec2 room = (mix(vec2(0.0), vec2(size), greaterThan(d, vec2(0.0))) - a) / mix(d, vec2(1e-6), lessThan(abs(d), vec2(1e-6)));\n"
"        float end = clamp(min(abs(room.x), abs(room.y)), 0.0, 1.0);\n" // where it leaves the screen
"        float za = -1.0 / P.z, zb = -1.0 / E.z;\n" // 1 / distance runs evenly along the screen
"        int count = int(min(length(d) * end + 1.0, 48.0));\n"
"        float was = 0.0, before = -P.z, last = 0.0;\n"
"        for (int i = 1; i <= count; ++i) {\n"
"            float s = end * pow(float(i) / float(count), 1.5), dist = 1.0 / mix(za, zb, s);\n" // short steps first
"            float there = texelFetch(uSrc, clamp(ivec2(a + d * s), ivec2(0), size - 1), 0).a, next = there;\n"
             // The surface in front ended within this step (a wall's top): look at its last pixel, or its edge would be ragged.
"            if (last > before && (there <= 0.0 || abs(there - last) > 0.4 + 0.02 * last)) {\n"
"                float lo = was, hi = s, t = last;\n"
"                for (int k = 0; k < 5; ++k) {\n"
"                    float m = 0.5 * (lo + hi), e = texelFetch(uSrc, clamp(ivec2(a + d * m), ivec2(0), size - 1), 0).a;\n"
"                    if (e > 0.0 && abs(e - last) <= 0.4 + 0.02 * last) { lo = m; t = e; } else hi = m;\n"
"                }\n"
"                float at = 1.0 / mix(za, zb, lo);\n"
"                if (at > t) { s = lo; dist = at; there = t; }\n"
"            }\n"
"            last = next;\n"
"            float thick = 0.4 + 0.02 * there;\n"
"            if (there > 0.0 && max(dist, before) > there && min(dist, before) < there + thick) {\n"
"                float lo = was, hi = s;\n"
"                for (int k = 0; k < 5; ++k) {\n"
"                    float m = 0.5 * (lo + hi), t = texelFetch(uSrc, clamp(ivec2(a + d * m), ivec2(0), size - 1), 0).a;\n"
"                    if (t > 0.0 && 1.0 / mix(za, zb, m) > t) hi = m; else lo = m;\n"
"                }\n"
"                ivec2 q = clamp(ivec2(a + d * hi), ivec2(0), size - 1);\n"
"                vec4 hit = texelFetch(uSrc, q, 0);\n"
"                float gap = abs(1.0 / mix(za, zb, hi) - hit.a);\n"
"                float faces = -dot(normalize(texelFetch(uAux, q, 0).xyz * 2.0 - 1.0), R);\n" // its lit side, not its back
"                if (hit.a > 0.0 && gap < thick && faces > 0.05) {\n"
"                    vec2 edge = min(vec2(q), vec2(size - q));\n"
"                    float w = away * smoothstep(0.05, 0.25, faces) * (1.0 - smoothstep(0.5 * thick, thick, gap));\n"
"                    w *= smoothstep(0.0, 0.15 * float(size.y), min(edge.x, edge.y));\n" // leaving the screen fades out, not off
"                    w *= 1.0 - smoothstep(0.5, 1.0, length(posAt(vec2(q) * 2.0 + 1.0, hit.a) - P) / reach);\n"
"                    float graze = 1.0 - clamp(-dot(N, V), 0.0, 1.0);\n"
"                    if (n.a >= 1.0) {\n" // glass (exactly 1 behind smoke, metal stays below): light adds up as light, so in the squares of the picture's values
"                        float f = (0.04 + 0.96 * pow(graze, 5.0)) * min(w * (n.a - 1.0) * uStrength, 1.0);\n"
"                        fragColor.rgb = sqrt(c.rgb * c.rgb * (1.0 - f) + hit.rgb * hit.rgb * f) - c.rgb;\n"
"                        return;\n"
"                    }\n"
"                    w *= n.a * mix(0.6, 1.0, pow(graze, 3.0));\n"
"                    float own = max(dot(c.rgb, LUMA), 1e-4);\n"
"                    vec3 hue = tint(c.rgb / own, hit.rgb) * own / max(max(c.r, max(c.g, c.b)), 0.02);\n" // metal colours what it reflects
"                    fragColor.rgb = (hit.rgb * hue - c.rgb) * min(w * uStrength, 0.9);\n"
"                    return;\n"
"                }\n"
"            }\n"
"            was = s;\n"
"            before = dist;\n"
"        }\n"
"    } else if (uMode >= 7) {\n"
"        p = clamp(p, ivec2(0), full - 1);\n"
"        vec3 view = texelFetch(uTex, p, 0).rgb;\n"
"        fragColor = vec4(uMode == 8 ? vec3(0.0) : view, 1.0);\n"
"        float d = depthAt(p), dist = distOf(d);\n"
"        float s = smoothness(p);\n"
"        if (d >= 1.0 || dist >= uFade.y || s <= 0.0) return;\n"
"        vec3 more = smoothed(p, dist).rgb * (1.0 - smoothstep(uFade.x, uFade.y, dist));\n"
"        vec3 o = max(view + more, vec3(0.0));\n"
"        if (s < 1.5) o *= min(1.0, 1.4 * dot(view, LUMA) / max(dot(o, LUMA), 1e-5));\n"
"        fragColor.rgb = uMode == 8 ? abs(o - view) * 2.0 : o;\n"
"    } else if (uMode == 2) {\n"
"        ivec2 size = textureSize(uSrc, 0);\n"
"        float dist = texelFetch(uSrc, p, 0).a;\n"
"        fragColor = vec4(0.0, 0.0, 0.0, dist);\n"
"        if (dist <= 0.0) return;\n"
"        float focal = uProj.x * uVp.z * 0.25;\n" // half-size pixels per metre at 1 m
"        float r = min(REACH * focal / dist, float(size.y) * 0.25);\n"
"        if (r < 2.0) return;\n"
"        vec3 P = posAt(vec2(p) * 2.0 + 1.0, dist);\n"
"        vec3 N = normalize(texelFetch(uAux, p, 0).xyz * 2.0 - 1.0);\n"
"        ivec2 cell = p & 3;\n"
"        int order = (((cell.x ^ cell.y) & 1) << 3) | ((cell.y & 1) << 2) | (((cell.x ^ cell.y) & 2)) | ((cell.y & 2) >> 1);\n" // Bayer 4x4
"        const int COUNT = 24;\n"
"        vec3 sum = vec3(0.0);\n"
"        for (int i = 0; i < COUNT; ++i) {\n"
"            float k = float(i * 16 + order);\n"
"            float t = (k + 0.5) / float(COUNT * 16), a = fract(k * 0.61803399) * 6.2831853;\n"
"            vec2 at = vec2(p) + 0.5 + vec2(cos(a), sin(a)) * (1.0 + t * r);\n"
"            vec2 edge = min(at, vec2(size) - at);\n"
"            if (min(edge.x, edge.y) <= 0.0) continue;\n"
"            ivec2 q = ivec2(at);\n"
"            vec4 s = texelFetch(uSrc, q, 0);\n"
"            if (s.a <= 0.0) continue;\n"
"            vec3 Q = posAt(vec2(q) * 2.0 + 1.0, s.a), V = Q - P;\n"
"            float vv = dot(V, V);\n"
"            if (vv >= REACH * REACH || vv < 1e-6) continue;\n"
"            vec3 L = V * inversesqrt(vv), M = normalize(texelFetch(uAux, q, 0).xyz * 2.0 - 1.0);\n"
"            float here = clamp(dot(N, L) - 0.1, 0.0, 1.0), there = clamp(-dot(M, L) - 0.1, 0.0, 1.0);\n" // 0.1: a flat floor sees itself
             // The surface this sample stands for: its share of the spiral's area on screen, laid on its own slope.
"            float area = 6.2831853 * t * r * r / float(COUNT) * s.a * s.a / (focal * focal * max(dot(M, normalize(-Q)), 0.1));\n"
"            float w = min(here * there * area / (3.1415927 * vv), 0.25) * (1.0 - vv / (REACH * REACH));\n"
"            w *= smoothstep(0.0, 0.08 * float(size.y), min(edge.x, edge.y));\n" // leaving the screen fades out, not off
"            sum += s.rgb * w;\n"
"        }\n"
"        fragColor.rgb = min(sum, vec3(1.0));\n"
"    } else if (uMode == 3) {\n"
"        vec4 c = texelFetch(uSrc, p, 0);\n"
"        ivec2 size = textureSize(uSrc, 0);\n"
"        vec3 sum = c.rgb;\n"
"        float all = 1.0;\n"
"        for (int k = -2; k <= 2; ++k) {\n" // 1/2 1 1 1 1/2: each of the pattern's four columns once
"            if (k == 0) continue;\n"
"            vec4 t = texelFetch(uSrc, clamp(p + ivec2(uDir) * k, ivec2(0), size - 1), 0);\n"
"            float w = (abs(k) == 2 ? 0.5 : 1.0) * clamp(2.0 - abs(t.a - c.a) / max(c.a, 0.01) * 20.0, 0.0, 1.0);\n"
"            sum += t.rgb * w;\n"
"            all += w;\n"
"        }\n"
"        fragColor = vec4(sum / all, c.a);\n"
"    } else {\n"
"        p = clamp(p, ivec2(0), full - 1);\n"
"        vec3 view = texelFetch(uTex, p, 0).rgb;\n"
"        vec3 c = uMode == 5 ? vec3(0.5) : view;\n"
"        fragColor = vec4(c, 1.0);\n"
"        float d = depthAt(p), dist = distOf(d);\n"
"        if (d >= 1.0 || dist >= uFade.y) return;\n"
"        vec3 light = smoothed(p, dist).rgb;\n"
"        float from = dot(light, LUMA), own = dot(view, LUMA);\n"
"        if (from < 1e-4) return;\n"
         // How much of this pixel's light the bounce is, for a surface that returns 0.4 of it. Near black the picture's
         // 8 bits hold no reliable hue: 0.04. ponytail: 12 is a look, not physics (4 hardly showed in game); tune it here.
         // What only a little light reaches, such as the ground by a player's legs, is raised less than a corner of a room.
"        float part = from / (from + own * 2.5 + 0.04);\n"
"        float share = min(12.0 * uStrength * part * smoothstep(0.0, 0.05, part), 0.8);\n"
"        share *= (1.0 - smoothstep(uFade.x, uFade.y, dist)) * bare(p);\n"
"        vec3 o = c * mix(vec3(1.0), tint(light / from, view), share);\n"
"        float was = dot(c, LUMA);\n"
"        o *= was / max(dot(o, LUMA), 1e-5);\n"
"        float top = max(o.r, max(o.g, o.b));\n"
"        if (top > 1.0) o = mix(vec3(was), o, (1.0 - was) / (top - was));\n" // past white: less colour, the same brightness
"        fragColor.rgb = o;\n"
"    }\n"
"}\n";

static bool bounceWanted() { return (gBounce > 0.0f || gBounceDebug) && gMode > 0 && !gBounceFailed; }

static bool ensureBounce() {
	if (gBounceFailed) return false;
	if (gBounceProg) return true;
	gBounceProg = glfn.glUniform4fv ? buildProgram(kFxaaVS, kBounceFS) : 0;
	if (gBounceProg) glfn.glGenFramebuffers(1, &gBounceFbo);
	if (!gBounceProg || !gBounceFbo) {
		gBounceFailed = true;
		warn("TangerineTrees: light bounce unavailable on this driver.");
		return false;
	}
	gLocBounceTex = glfn.glGetUniformLocation(gBounceProg, "uTex");
	gLocBounceDepth = glfn.glGetUniformLocation(gBounceProg, "uDepth");
	gLocBounceSrc = glfn.glGetUniformLocation(gBounceProg, "uSrc");
	gLocBounceAux = glfn.glGetUniformLocation(gBounceProg, "uAux");
	gLocBounceMode = glfn.glGetUniformLocation(gBounceProg, "uMode");
	gLocBounceProj = glfn.glGetUniformLocation(gBounceProg, "uProj");
	gLocBounceProjOff = glfn.glGetUniformLocation(gBounceProg, "uProjOff");
	gLocBounceVp = glfn.glGetUniformLocation(gBounceProg, "uVp");
	gLocBounceWin = glfn.glGetUniformLocation(gBounceProg, "uWin");
	gLocBounceOrigin = glfn.glGetUniformLocation(gBounceProg, "uOrigin");
	gLocBounceFade = glfn.glGetUniformLocation(gBounceProg, "uFade");
	gLocBounceDir = glfn.glGetUniformLocation(gBounceProg, "uDir");
	gLocBounceStrength = glfn.glGetUniformLocation(gBounceProg, "uStrength");
	gLocBounceClean = glfn.glGetUniformLocation(gBounceProg, "uClean");
	gLocBounceMask = glfn.glGetUniformLocation(gBounceProg, "uMask");
	gLocBounceMetal = glfn.glGetUniformLocation(gBounceProg, "uMetal");
	gBldStencilOk = gBldStencilOk || stencilTextures(); // with ambient occlusion off nothing else has looked
	return true;
}

// The 3D view's projection for the light bounce, taken at terrain and at buildings: a sealed room draws no terrain.
// Kept apart from captureAoView's, which also switches ambient occlusion, sun shafts and fillAllButSky.
static void captureBounceView(const char* from) {
	if (!bounceWanted() && !reflectWanted()) return;
	float m[16];
	glGetFloatv(GL_PROJECTION_MATRIX, m);
	if (m[11] != -1.0f || m[15] != 0.0f || !(m[0] > 0.0f)) return;
	memcpy(gBounceProj, m, sizeof(m));
	glGetIntegerv(GL_VIEWPORT, gBounceVp);
	gBounceView = gBounceVp[2] > 0 && gBounceVp[3] > 0;
	gBounceNow.from = from;
}

// The engine draws every solid image of a view first, then the see-through ones (kind 1 at +4) sorted by distance
// (SimContainerRenderContext::unlock, 0x00523c20). Those are in the colour but not in the depth, so the view is copied
// just before the first: smoke, force fields and beams then neither give light nor take it. The depth goes with it, to
// tell where something solid was still drawn later.
static void noteSeeThrough(const char* image) {
	if (!gBounceView || !image) return;
	const bool clear = *(const int*)(image + 4) == 1;
	++(clear ? gBounceNow.clear : gBounceNow.solid)[gBounceClean];
	if (!clear || gBounceClean || !gGlReady || wglGetCurrentContext() != gLastContext) return;
	GPU_MARK(NULL);
	GLint readFbo = 0, drawFbo = 0, src = 0, dst = 0, active = 0, tex = 0;
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
	glGetIntegerv(GL_READ_BUFFER, &src);
	glGetIntegerv(GL_DRAW_BUFFER, &dst);
	if (readFbo != drawFbo || src != dst || src == GL_NONE) return;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
	glfn.glActiveTexture(GL_TEXTURE7);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
	while (glGetError() != GL_NO_ERROR) {}
	const GLint* vp = gBounceVp;
	const bool sized = gBounceCleanW == vp[2] && gBounceCleanH == vp[3];
	for (GLuint id : { TEX_ID_BOUNCE_CLEAN, TEX_ID_BOUNCE_DEPTH }) {
		glBindTexture(GL_TEXTURE_2D, id);
		if (sized) {
			glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vp[0], vp[1], vp[2], vp[3]);
			continue;
		}
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glCopyTexImage2D(GL_TEXTURE_2D, 0, id == TEX_ID_BOUNCE_CLEAN ? GL_RGBA8 : GL_DEPTH_COMPONENT24, vp[0], vp[1], vp[2], vp[3], 0);
	}
	gBounceCleanW = vp[2];
	gBounceCleanH = vp[3];
	gBounceClean = glGetError() == GL_NO_ERROR;
	if (!gBounceClean) gBounceCleanW = gBounceCleanH = 0;
	glBindTexture(GL_TEXTURE_2D, (GLuint)tex);
	glfn.glActiveTexture((GLenum)active);
	GPU_MARK("copy before the see-through images");
}

// TEX_ID_BOUNCE_SRC, _A, _B (colour or light, and distance) and _FACING at half the view's size.
static bool ensureBounceTargets(GLint bw, GLint bh, GLint prevDrawFbo) {
	if (gBounceW == bw && gBounceH == bh) return true;
	bool ok = true;
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gBounceFbo);
	for (GLuint id : { TEX_ID_BOUNCE_SRC, TEX_ID_BOUNCE_FACING, TEX_ID_BOUNCE_A, TEX_ID_BOUNCE_B }) {
		{
			ScopedGlUploadState glGuard;
			glfn.glActiveTexture(GL_TEXTURE7);
			glBindTexture(GL_TEXTURE_2D, id);
			// Facing too: in 8 bits a level floor's flips between two steps half a degree apart, and mirrored edges wobble.
			glTexImage2D(GL_TEXTURE_2D, 0, 0x881A /* GL_RGBA16F */, bw, bh, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		}
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D, id);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
		glfn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, id, 0);
		ok = ok && glfn.glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	}
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
	gBounceW = ok ? bw : 0;
	gBounceH = ok ? bh : 0;
	return ok;
}

// Colour grading, last of the screen passes: an S-shaped tone curve on brightness (colour kept), then a look-up table in
// the common strip layout (ReShade's: N*N by N, x = blue * N + red, y = green, row 0 the darkest green) mixed in by
// uAmount. Unit 7 is the view's copy, unit 6 the table.
static const char* kGradeFS =
"#version 330 compatibility\n"
"uniform sampler2D uTex;\n"
"uniform sampler2D uLut;\n"
"uniform vec2 uRcp;\n"
"uniform vec2 uOrigin;\n"
"uniform float uCurve;\n"
"uniform float uAmount;\n"
"uniform float uN;\n"     // table size, 0 = no table
"out vec4 fragColor;\n"
"vec3 lut(vec3 c) {\n"
"    float b = c.b * (uN - 1.0), b0 = floor(b);\n"
"    vec2 size = vec2(uN * uN, uN), at = c.rg * (uN - 1.0) + 0.5;\n"
"    vec3 lo = texture(uLut, (at + vec2(b0 * uN, 0.0)) / size).rgb;\n"
"    vec3 hi = texture(uLut, (at + vec2(min(b0 + 1.0, uN - 1.0) * uN, 0.0)) / size).rgb;\n"
"    return mix(lo, hi, b - b0);\n"
"}\n"
"void main() {\n"
"    vec3 c = texture(uTex, (gl_FragCoord.xy - uOrigin) * uRcp).rgb;\n"
"    if (uCurve > 0.0) {\n"
"        float l = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
"        float s = mix(l, l * l * (3.0 - 2.0 * l), uCurve);\n"
"        c = clamp(c * (s / max(l, 1e-4)), 0.0, 1.0);\n"
"    }\n"
"    if (uN > 0.0) c = mix(c, lut(c), uAmount);\n"
"    fragColor = vec4(c, 1.0);\n"
"}\n";

static bool ensureGrade() {
	if (gGradeFailed) return false;
	if (gGradeProg) return true;
	gGradeProg = buildProgram(kFxaaVS, kGradeFS);
	if (!gGradeProg) {
		gGradeFailed = true;
		warn("TangerineTrees: colour grading unavailable on this driver.");
		return false;
	}
	gLocGradeTex = glfn.glGetUniformLocation(gGradeProg, "uTex");
	gLocGradeLut = glfn.glGetUniformLocation(gGradeProg, "uLut");
	gLocGradeRcp = glfn.glGetUniformLocation(gGradeProg, "uRcp");
	gLocGradeOrigin = glfn.glGetUniformLocation(gGradeProg, "uOrigin");
	gLocGradeCurve = glfn.glGetUniformLocation(gGradeProg, "uCurve");
	gLocGradeAmount = glfn.glGetUniformLocation(gGradeProg, "uAmount");
	gLocGradeN = glfn.glGetUniformLocation(gGradeProg, "uN");
	return true;
}

static bool gradeActive() { return gToneCurve > 0.0f || (gGrade > 0 && gLutN > 0 && gGradeStrength > 0.0f); }

static void pickEffectiveSunDir(float out[3], bool& sunReal);

// Filters the window rectangle x, y, w, h (GL window coordinates, origin bottom left) of the current draw buffer:
// light bounce (gBounce > 0) first, then ambient occlusion (gAo > 0), then FXAA (gFxaa), then sharpening (gSharpen > 0)
// of FXAA's result, then sun shafts (gSunShafts > 0, gated on sunReal and forward view), then bloom (gBloom > 0) added over it, then the colour grade.
// Restores every state it touches.
static void applyFxaa(GLint x, GLint y, GLsizei w, GLsizei h) {
	CPU_MARK("screen effects");
	// Depth is copied from the draw target. A color-only target would leave the
	// previous view's depth in the shared texture even at identical dimensions.
	const bool captured = gAoProjValid, indoor = gAoIndoor && !captured;
	GLint depthBits = 0;
	if (captured || indoor || gBounceView || gWx.pending) glGetIntegerv(GL_DEPTH_BITS, &depthBits);
	const bool view = captured && depthBits > 0;
	const bool nearby = gBounceView && depthBits > 0 && (bounceWanted() || reflectWanted()) && ensureBounce();
	const bool reflect = nearby && reflectWanted() && gBldMaskFrame > 0; // no building in view: no metal
	const bool bounce = nearby && bounceWanted() && !(gReflectDebug && !gBounceDebug);
	const bool alone = nearby && (gBounceDebug || gReflectDebug); // a debug view: nothing else is drawn over it
	const bool ao = !alone && (gAo > 0.0f || gAoDebug ? view || (indoor && depthBits > 0) : gSunShadow > 0.0f && view) &&
		ensureAo();
	gAoProjValid = gAoIndoor = false; // the next frame's terrain pass or first building sets it again
	const bool bounceClean = gBounceClean && x == gBounceVp[0] && y == gBounceVp[1] && w == gBounceVp[2] && h == gBounceVp[3];
	gBounceView = gBounceClean = false; // the next view's first building or terrain takes them again
	gBounceNow.ran = bounce && w >= 16 && h >= 16;
	gBounceNow.reflected = reflect && w >= 16 && h >= 16;
	gBounceLast = gBounceNow;
	gBounceNow = BounceSeen();
	const bool bldMask = gBldMaskFrame > 0;
	gBldMaskFrame = 0; // the next frame's first building clears and marks again
	struct SunViewEnd { // the next view collects its own, whatever returns below; Info keeps this one's counts
		~SunViewEnd() { gSunLast = gSunStats; endSunView(); }
	} sunViewEnd;
	const bool fxaa = !alone && gFxaa && ensureFxaa(), sharpen = !alone && gSharpen > 0.0f && ensureSharpen();
	// Where the sky begins for FXAA, sharpening and sun shafts: past 0.85 x visibleDistance, inside the engine's sky
	// sphere, lies only terrain already lost in the haze; with no distance known, only cleared depth is sky.
	const float visSkyDist = gLastTrsVisDist > 1.0f ? 0.85f * gLastTrsVisDist : 1e30f;
	// Evaluate sun shaft eligibility upfront so facing-away / sunless / off-screen views run zero extra passes.
	bool shafts = false;
	float shaftSunUv[2] = { 0.0f, 0.0f }, shaftAmount = 0.0f;
	gShaftsLastRan = false;
	if (gSunShafts <= 0.0f || alone) {
		gShaftsLastSkip = "off";
	} else if (!view) {
		gShaftsLastSkip = captured ? "no depth" : "no view/indoors";
	} else if (!(gLastTrsVisDist > 1.0f)) {
		gShaftsLastSkip = "no vis range";
	} else if (!gViewTick.QuadPart) {
		gShaftsLastSkip = "no camera rot";
	} else if (!glfn.glUniform4fv) {
		gShaftsLastSkip = "unavailable";
	} else {
		float sunWorld[3];
		bool sunReal = false;
		pickEffectiveSunDir(sunWorld, sunReal);
		if (!sunReal) {
			gShaftsLastSkip = "no map sun";
		} else {
			const float* r = gViewRot;
			const float sx = r[0] * sunWorld[0] + r[3] * sunWorld[1] + r[6] * sunWorld[2];
			const float sy = r[1] * sunWorld[0] + r[4] * sunWorld[1] + r[7] * sunWorld[2];
			const float sz = r[2] * sunWorld[0] + r[5] * sunWorld[1] + r[8] * sunWorld[2];
			const float fwd = -sz;
			gShaftsLastFwd = fwd;
			if (!isfinite(fwd) || fwd <= 0.15f) {
				gShaftsLastSkip = "facing away";
			} else {
				const float* m = gAoProj;
				const float ndcX = (m[0] * sx + m[8] * sz) / fwd;
				const float ndcY = (m[5] * sy + m[9] * sz) / fwd;
				const float offEdge = (std::max)(fabsf(ndcX), fabsf(ndcY));
				shaftSunUv[0] = ((ndcX * 0.5f + 0.5f) * (float)gAoVp[2] + (float)gAoVp[0] - (float)x) / (float)w;
				shaftSunUv[1] = ((ndcY * 0.5f + 0.5f) * (float)gAoVp[3] + (float)gAoVp[1] - (float)y) / (float)h;
				gShaftsLastUv[0] = shaftSunUv[0];
				gShaftsLastUv[1] = shaftSunUv[1];
				if (!isfinite(offEdge) || offEdge >= 2.3f) {
					gShaftsLastSkip = "off-screen";
				} else {
					auto smooth01 = [](float e0, float e1, float v) -> float {
						float t = clampUnit((v - e0) / (e1 - e0));
						return t * t * (3.0f - 2.0f * t);
					};
					shaftAmount = 0.55f * gSunShafts * smooth01(0.15f, 0.72f, fwd) * (1.0f - smooth01(1.1f, 2.3f, offEdge));
					if (shaftAmount <= 1e-4f) {
						gShaftsLastSkip = "faded";
					} else if (w < 16 || h < 16) {
						gShaftsLastSkip = "small view";
					} else if (!ensureSunShafts()) {
						gShaftsLastSkip = "unavailable";
					} else {
						shafts = true;
					}
				}
			}
		}
	}
	// The graphics driver finishes a program at its first draw: a hitch of 70 ms when the sun first came into view. So the
	// first view of all, behind the loading screen, draws the shafts with nothing in them.
	if (!shafts && !gShaftsProg && view && !alone && gSunShafts > 0.0f && w >= 16 && h >= 16) shafts = ensureSunShafts();
	const bool bloom = !alone && gBloom > 0.0f && (gGlowSeen || gBloomDebug) && ensureBloom();
	gGlowSeen = false; // the next view's own
	const bool grade = !alone && gradeActive() && ensureGrade();
	const bool weather = gWx.pending && !alone && ensureWeather();
	gWx.pending = gWx.seen = false;
	if (w < 16 || h < 16 || !(bounce || reflect || ao || fxaa || sharpen || shafts || bloom || grade || weather)) return;
	GLint prevProgram = 0, prevVao = 0, prevActive = GL_TEXTURE0, prevTex = 0, prevSampler = 0;
	GLint prevReadFbo = 0, prevDrawFbo = 0, prevReadBuf = GL_BACK, prevDrawBuf = GL_BACK;
	glGetIntegerv(GL_CURRENT_PROGRAM, &prevProgram);
	glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevReadFbo);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFbo);
	glGetIntegerv(GL_READ_BUFFER, &prevReadBuf);
	glGetIntegerv(GL_DRAW_BUFFER, &prevDrawBuf);
	glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_POLYGON_BIT | GL_TEXTURE_BIT |
		GL_CURRENT_BIT | GL_VIEWPORT_BIT | GL_SCISSOR_BIT | GL_STENCIL_BUFFER_BIT);
	GLint prevSampler6 = 0; // the units' bindings come back with glPopAttrib (GL_TEXTURE_BIT); samplers do not
	const float drop = ao && gGroundFbo == prevDrawFbo && x == gAoVp[0] && y == gAoVp[1] &&
		w == gGroundW && h == gGroundH ? gGroundDrop : 0.0f;
	// The contact combine reads depth and pre-AO colour even with all later passes off.
	const bool contact = drop > 0 && gGroundColorValid && !gAoDebug && gSunShadow > 0.0f && *gPlanetShadows;
	GLint prevSampler5 = 0;
	if ((contact || shafts) && glfn.hasSamplers) {
		glfn.glActiveTexture(GL_TEXTURE5);
		glGetIntegerv(GL_SAMPLER_BINDING, &prevSampler5);
		if (prevSampler5) glfn.glBindSampler(5, 0);
	}
	if (grade || drop > 0 || contact) {
		glfn.glActiveTexture(GL_TEXTURE6);
		if (drop > 0) glBindTexture(GL_TEXTURE_2D, TEX_ID_GROUND_DEPTH);
		if (glfn.hasSamplers) {
			glGetIntegerv(GL_SAMPLER_BINDING, &prevSampler6);
			if (prevSampler6) glfn.glBindSampler(6, 0);
		}
	}
	glfn.glActiveTexture(GL_TEXTURE7);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
	if (glfn.hasSamplers) {
		glGetIntegerv(GL_SAMPLER_BINDING, &prevSampler);
		if (prevSampler) glfn.glBindSampler(7, 0);
	}

	GPU_MARK(NULL);
	// Copy the view from the buffer being drawn.
	GLint prevDrawReadBuf = prevReadBuf;
	glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)prevDrawFbo);
	if (prevDrawFbo != prevReadFbo) glGetIntegerv(GL_READ_BUFFER, &prevDrawReadBuf);
	glReadBuffer((GLenum)prevDrawBuf);
	glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA);
	if (gFxaaTexW != w || gFxaaTexH != h) {
		ScopedGlUploadState glGuard;
		glfn.glActiveTexture(GL_TEXTURE7);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		gFxaaTexW = w;
		gFxaaTexH = h;
	}
	glfn.glActiveTexture(GL_TEXTURE7);
	glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);

	// Draw it back filtered: no depth, blend or test of any kind; colour only, alpha kept.
	glDisable(GL_DEPTH_TEST);
	glDepthMask(GL_FALSE);
	glDisable(GL_BLEND);
	glDisable(GL_ALPHA_TEST);
	glDisable(GL_STENCIL_TEST);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_COLOR_LOGIC_OP);
	glDisable(GL_POLYGON_STIPPLE);
	glDisable(GL_POLYGON_OFFSET_FILL);
	glDisable(GL_FOG);
	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
	glViewport(x, y, w, h);
	glfn.glBindVertexArray(0);
	auto fullScreen = []() {
		glBegin(GL_QUADS);
		glVertex2f(-1.0f, -1.0f);
		glVertex2f(1.0f, -1.0f);
		glVertex2f(1.0f, 1.0f);
		glVertex2f(-1.0f, 1.0f);
		glEnd();
	};
	bool copied = false; // TEX_ID_FXAA holds the view (its alpha, the bloom mark, is never changed by these passes)
	bool depthCopied = false; // TEX_ID_AO_DEPTH holds this frame's depth buffer
	// TEX_ID_AO_DEPTH, shared by AO and the sun shafts, on the active unit, sized to the view: gSkyDepthW/H is its one
	// size, independent of the AO colour targets'. Reallocating it drops any copy taken this frame.
	auto bindSharedDepth = [&](GLenum unit) {
		glfn.glActiveTexture(unit);
		glBindTexture(GL_TEXTURE_2D, TEX_ID_AO_DEPTH);
		if (gSkyDepthW == w && gSkyDepthH == h) return;
		{
			ScopedGlUploadState glGuard;
			glfn.glActiveTexture(unit);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, w, h, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
		}
		glfn.glActiveTexture(unit);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
		gSkyDepthW = w;
		gSkyDepthH = h;
		depthCopied = false;
	};
	// This view's stencil in TEX_ID_BLD_MASK, on unit 2 (left active); copied once a view.
	bool maskCopied = false;
	auto bindBldMask = [&]() {
		glfn.glActiveTexture(GL_TEXTURE2);
		glBindTexture(GL_TEXTURE_2D, TEX_ID_BLD_MASK);
		if (maskCopied) return true;
		if (gBldMaskW != w || gBldMaskH != h) {
			{
				ScopedGlUploadState glGuard;
				glfn.glActiveTexture(GL_TEXTURE2);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, w, h, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, NULL);
			}
			glfn.glActiveTexture(GL_TEXTURE2);
			glBindTexture(GL_TEXTURE_2D, TEX_ID_BLD_MASK);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
			glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_STENCIL_INDEX);
			gBldMaskW = w;
			gBldMaskH = h;
		}
		glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
		return maskCopied = glGetError() == GL_NO_ERROR;
	};
	// Occlusion and the light bounce work on already-fogged colour, so fade them as haze begins rather than across the
	// whole visible range, and cap them like contact shadows (60..120 m): farther away a 1.5 m radius only catches
	// coarse terrain creases and skybox seams.
	const float visFar = gLastTrsVisDist > 1.0f ? gLastTrsVisDist : 120.0f;
	const float hazeStart = gLastTrsHazeDist > 0.0f && gLastTrsHazeDist < visFar ? gLastTrsHazeDist : visFar * 0.5f;
	const float fadeFar = (std::max)(1.0f, (std::min)((std::min)(visFar, hazeStart * 1.1f), 120.0f));
	const float fadeNear = (std::min)(hazeStart * 0.5f, fadeFar * 0.5f);
	// Light bounce first: it keeps every pixel's brightness, so ambient occlusion and the stock shadow test read the same.
	// Reflections second, from the same half-size copy of the view.
	if ((bounce || reflect) && !ensureBounceTargets((w + 1) / 2, (h + 1) / 2, prevDrawFbo)) {
		gBounceFailed = true;
		warn("TangerineTrees: light bounce and reflections unavailable on this driver (render target).");
	} else if (bounce || reflect) {
		GLint samplers[5] = {};
		for (int i = 0; i < 5; ++i) { // 7 is already free
			glfn.glActiveTexture(GL_TEXTURE2 + i);
			if (glfn.hasSamplers) {
				glGetIntegerv(GL_SAMPLER_BINDING, &samplers[i]);
				if (samplers[i]) glfn.glBindSampler(2 + i, 0);
			}
		}
		const bool metal = reflect && bindBldMask();
		bindSharedDepth(GL_TEXTURE5);
		glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
		depthCopied = true;
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA);
		glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
		const float* m = gBounceProj;
		const float proj[4] = { m[0], m[5], m[10], m[14] };
		const float vp[4] = { (float)gBounceVp[0], (float)gBounceVp[1], (float)gBounceVp[2], (float)gBounceVp[3] };
		glfn.glUseProgram(gBounceProg);
		glfn.glUniform1i(gLocBounceTex, 7);
		glfn.glUniform1i(gLocBounceDepth, 5);
		glfn.glUniform1i(gLocBounceSrc, 6);
		glfn.glUniform1i(gLocBounceAux, 4);
		glfn.glUniform1i(gLocBounceClean, 3);
		glfn.glUniform1i(gLocBounceMask, 2);
		glfn.glUniform1i(gLocBounceMetal, metal ? 1 : 0);
		glfn.glActiveTexture(GL_TEXTURE3);
		glBindTexture(GL_TEXTURE_2D, bounceClean ? TEX_ID_BOUNCE_DEPTH : TEX_ID_AO_DEPTH);
		glfn.glUniform4fv(gLocBounceProj, 1, proj);
		glfn.glUniform2f(gLocBounceProjOff, m[8], m[9]);
		glfn.glUniform4fv(gLocBounceVp, 1, vp);
		glfn.glUniform2f(gLocBounceWin, (float)x, (float)y);
		glfn.glUniform2f(gLocBounceFade, fadeNear, fadeFar);
		auto pass = [&](GLuint src, GLuint aux, int mode, float dx, float dy) {
			glfn.glActiveTexture(GL_TEXTURE4);
			glBindTexture(GL_TEXTURE_2D, aux);
			glfn.glActiveTexture(GL_TEXTURE6);
			glBindTexture(GL_TEXTURE_2D, src);
			glfn.glUniform1i(gLocBounceMode, mode);
			glfn.glUniform2f(gLocBounceDir, dx, dy);
			fullScreen();
		};
		auto into = [&](GLuint dst) {
			glfn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst, 0);
		};
		const GLuint solid = bounceClean ? TEX_ID_BOUNCE_CLEAN : TEX_ID_FXAA;
		auto halfSize = [&]() {
			glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gBounceFbo);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			glViewport(0, 0, gBounceW, gBounceH);
			glfn.glUniform2f(gLocBounceOrigin, 0.0f, 0.0f);
		};
		// Mode `find` into TEX_ID_BOUNCE_A, smoothed twice (the second time `wide` as wide), then `show` over the view.
		auto effect = [&](int find, float wide, int show, float strength) {
			glfn.glUniform1f(gLocBounceStrength, strength > 0.0f ? strength : 1.0f);
			into(TEX_ID_BOUNCE_A);
			pass(TEX_ID_BOUNCE_SRC, TEX_ID_BOUNCE_FACING, find, 0.0f, 0.0f);
			for (float step : { 1.0f, wide }) {
				into(TEX_ID_BOUNCE_B);
				pass(TEX_ID_BOUNCE_A, 0, 3, step, 0.0f);
				into(TEX_ID_BOUNCE_A);
				pass(TEX_ID_BOUNCE_B, 0, 3, 0.0f, step);
			}
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
			glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
			glViewport(x, y, w, h);
			glfn.glUniform2f(gLocBounceOrigin, (float)x, (float)y);
			pass(TEX_ID_BOUNCE_A, solid, show, 0.0f, 0.0f);
		};
		halfSize();
		into(TEX_ID_BOUNCE_SRC);
		pass(0, solid, 0, 0.0f, 0.0f);
		into(TEX_ID_BOUNCE_FACING);
		pass(0, solid, 1, 0.0f, 0.0f);
		if (bounce) effect(2, 4.0f, gBounceDebug ? 5 : 4, gBounce);
		GPU_MARK("light bounce, with what reflections share");
		if (metal && !gBounceDebug) {
			if (bounce) { // the view with its tint
				glfn.glActiveTexture(GL_TEXTURE7);
				glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
				halfSize();
			}
			effect(6, 2.0f, gReflectDebug ? 8 : 7, gReflect);
			GPU_MARK("reflections");
		}
		// Bring back what the passes left: half-size drawing if no effect ran, the samplers, the units.
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
		glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
		glViewport(x, y, w, h);
		for (int i = 0; i < 5; ++i) if (samplers[i]) glfn.glBindSampler(2 + i, (GLuint)samplers[i]);
		if (drop > 0) { // ambient occlusion's, on unit 6
			glfn.glActiveTexture(GL_TEXTURE6);
			glBindTexture(GL_TEXTURE_2D, TEX_ID_GROUND_DEPTH);
		}
		glfn.glActiveTexture(GL_TEXTURE7);
	}
	if (ao) {
		bool ok = true;
		if (gAoW != w || gAoH != h) {
			{
				ScopedGlUploadState glGuard;
				glfn.glActiveTexture(GL_TEXTURE7);
				for (GLuint id : { TEX_ID_AO_A, TEX_ID_AO_B }) {
					glBindTexture(GL_TEXTURE_2D, id);
					glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
				}
			}
			glfn.glActiveTexture(GL_TEXTURE7);
			for (GLuint id : { TEX_ID_AO_A, TEX_ID_AO_B }) {
				glBindTexture(GL_TEXTURE_2D, id);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
			}
			gAoW = w;
			gAoH = h;
			glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gAoFbo);
			glfn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, TEX_ID_AO_A, 0);
			ok = glfn.glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
			glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
			if (!ok) {
				gAoFailed = true;
				warn("TangerineTrees: ambient occlusion unavailable on this driver (render target).");
			}
		}
		if (ok) {
			bindSharedDepth(GL_TEXTURE7);
			if (!depthCopied) glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
			depthCopied = true;
			const float* m = gAoProj;
			const float proj[4] = { m[0], m[5], m[10], m[14] }, vp[4] = { (float)gAoVp[0], (float)gAoVp[1],
				(float)gAoVp[2], (float)gAoVp[3] };
			glfn.glUseProgram(gAoProg);
			glfn.glUniform1i(gLocAoTex, 7);
			glfn.glUniform4fv(gLocAoProj, 1, proj);
			glfn.glUniform2f(gLocAoProjOff, m[8], m[9]);
			glfn.glUniform4fv(gLocAoVp, 1, vp);
			glfn.glUniform2f(gLocAoWin, (float)x, (float)y);
			glfn.glUniform1f(gLocAoRadius, gAoRadius);
			glfn.glUniform1f(gLocAoStrength, gAoDebug && gAo <= 0.0f && gSunShadow <= 0.0f ? 1.0f : gAo);
			glfn.glUniform2f(gLocAoFade, fadeNear, fadeFar);
			glfn.glUniform1f(gLocAoBias, gAoBias);
			// Sun shadows only with the map's own sun (Planet::shadowDirection points away from it), in the camera's
			// space (gViewRot, taken at this frame's terrain pass).
			float sunEye[3] = {}, shadow = 0.0f;
			if (gSunShadow > 0.0f && *gPlanetShadows && view) {
				const float* d = gPlanetShadowDir;
				const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
				if (isfinite(len) && len > 0.5f && len < 2.0f) {
					const float* r = gViewRot;
					for (int i = 0; i < 3; ++i) sunEye[i] = -(r[i] * d[0] + r[3 + i] * d[1] + r[6 + i] * d[2]) / len;
					shadow = gSunShadow;
				}
			}
			glfn.glUniform3f(gLocAoSun, sunEye[0], sunEye[1], sunEye[2]);
			glfn.glUniform1f(gLocAoShadow, shadow);
			glfn.glUniform1i(gLocGroundDepth, drop > 0 ? 6 : 7);
			glfn.glUniform3f(gLocGroundLift, drop * gViewRot[6], drop * gViewRot[7], drop * gViewRot[8]);
			// Building pixels for the contact march (BldStencil), on unit 2: no other sampler of this program uses it.
			GLint maskSampler = 0;
			bool maskOn = false;
			if (bldMask && gContactMask && shadow > 0.0f && gAoDebug != 2) { // the reflections mark buildings too
				glfn.glActiveTexture(GL_TEXTURE2);
				if (glfn.hasSamplers) {
					glGetIntegerv(GL_SAMPLER_BINDING, &maskSampler);
					if (maskSampler) glfn.glBindSampler(2, 0);
				}
				maskOn = bindBldMask();
				glfn.glActiveTexture(GL_TEXTURE7);
			}
			glfn.glUniform1i(gLocAoBldMask, 2);
			glfn.glUniform1i(gLocAoBldMaskOn, maskOn ? 1 : 0);
			// Without the mask ground and shapes look alike: march (0). 2: no shape in this view.
			const int sunOn = !maskOn || !sunMapWanted() ? 0 : drawSunMaps() ? 1 : gSunFailed ? 0 : 2;
			GPU_MARK("sun maps");
			GLint sunSampler[2] = {};
			glfn.glUniform1i(gLocAoSunOn, sunOn);
			glfn.glUniform1i(gLocAoSunDepth, 0);
			glfn.glUniform1i(gLocAoSunBlock, 1);
			if (sunOn == 1) {
				glfn.glUniform4fv(gLocAoSunMap, 3, gSunMap[0]);
				for (int i = 0; i < 2; ++i) {
					glfn.glActiveTexture(GL_TEXTURE0 + i);
					if (glfn.hasSamplers) {
						glGetIntegerv(GL_SAMPLER_BINDING, &sunSampler[i]);
						if (sunSampler[i]) glfn.glBindSampler(i, 0);
					}
					glBindTexture(GL_TEXTURE_2D, i ? TEX_ID_SUN_BLOCK : TEX_ID_SUN_MAP);
				}
				glfn.glActiveTexture(GL_TEXTURE7);
			}
			glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gAoFbo);
			auto pass = [&](GLuint src, GLuint dst, int mode, float dx, float dy) {
				glfn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst, 0);
				glBindTexture(GL_TEXTURE_2D, src);
				glfn.glUniform1i(gLocAoMode, mode);
				glfn.glUniform2f(gLocAoDir, dx, dy);
				fullScreen();
			};
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			glViewport(0, 0, w, h);
			glfn.glUniform2f(gLocAoOrigin, 0.0f, 0.0f);
			if (gAoDebug == 2) {
				pass(TEX_ID_AO_DEPTH, TEX_ID_AO_A, 3, 0.0f, 0.0f);
			} else {
				pass(TEX_ID_AO_DEPTH, TEX_ID_AO_A, 0, 0.0f, 0.0f);
				GPU_MARK("occlusion and contact shadows");
				pass(TEX_ID_AO_A, TEX_ID_AO_B, 1, 1.0f, 0.0f);
				pass(TEX_ID_AO_B, TEX_ID_AO_A, 1, 0.0f, 1.0f);
				GPU_MARK("occlusion blur");
			}
			if (maskSampler) glfn.glBindSampler(2, (GLuint)maskSampler);
			for (int i = 0; i < 2; ++i) if (sunSampler[i]) glfn.glBindSampler(i, (GLuint)sunSampler[i]);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
			// Multiplied into the view, colour only (the debug view shows it alone).
			glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
			glViewport(x, y, w, h);
			glfn.glUniform2f(gLocAoOrigin, (float)x, (float)y);
			glBindTexture(GL_TEXTURE_2D, TEX_ID_AO_A);
			glfn.glUniform1i(gLocAoMode, gAoDebug == 2 ? 4 : 2);
			GLint groundSamplers[2] = {};
			if (contact && shadow > 0.0f) {
#ifdef TT_GROUND_BENCH
				groundContactSeen = true;
#endif
				// Compare the same terrain pixel before and after the stock shadow. A nearby brighter
				// material says nothing about shadowing here, even if it has the same depth.
				for (int i = 0; i < 2; ++i) {
					glfn.glActiveTexture(GL_TEXTURE3 + i);
					if (glfn.hasSamplers) {
						glGetIntegerv(GL_SAMPLER_BINDING, &groundSamplers[i]);
						if (groundSamplers[i]) glfn.glBindSampler(3 + i, 0);
					}
					glBindTexture(GL_TEXTURE_2D, i ? TEX_ID_GROUND_COLOR : TEX_ID_GROUND_DEPTH);
				}
				glfn.glUniform1i(gLocGroundDepth, 3);
				glfn.glUniform1i(gLocGroundColor, 4);
				// TEX_ID_FXAA is re-copied below by FXAA/sharpen/shafts/bloom/grade, so the pre-AO copy is safe.
				glfn.glActiveTexture(GL_TEXTURE6);
				glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA);
				glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
				bindSharedDepth(GL_TEXTURE5);
				glfn.glActiveTexture(GL_TEXTURE7);
				glBindTexture(GL_TEXTURE_2D, TEX_ID_AO_A);
				glfn.glUniform1i(gLocAoMode, 5);
				glfn.glUniform1i(gLocAoScene, 6);
				glfn.glUniform1i(gLocAoSceneDepth, 5);
			}
			if (!gAoDebug) {
				glEnable(GL_BLEND);
				if (glfn.hasSeparateBlendEq) glfn.glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
				glBlendFunc(GL_ZERO, GL_SRC_COLOR);
			}
			fullScreen();
			GPU_MARK("occlusion mix");
			for (int i = 0; i < 2; ++i)
				if (groundSamplers[i]) glfn.glBindSampler(3 + i, (GLuint)groundSamplers[i]);
			glDisable(GL_BLEND);
		}
	}
	if (weather) { // after ambient occlusion, which would darken the drops like the wall behind them
		if (gWet > 0.0f && depthBits > 0) { // the next view's puddles mirror this one
			Weather& s = gWx;
			bindSharedDepth(GL_TEXTURE7);
			if (!depthCopied) glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
			depthCopied = true;
			glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA);
			glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
			memcpy(s.seenRot, s.rot, sizeof(s.rot));
			memcpy(s.seenPos, s.pos, sizeof(s.pos));
			memcpy(s.seenProj, s.proj, sizeof(s.proj));
			const float vp[4] = { (float)s.vp[2] / w, (float)s.vp[3] / h, (float)(s.vp[0] - x) / w, (float)(s.vp[1] - y) / h };
			memcpy(s.seenVp, vp, sizeof(vp));
			const float span = s.range[1] - s.range[0];
			s.seenDist[0] = 2.0f / (span * s.proj[14]);
			s.seenDist[1] = (s.proj[10] - 1.0f - 2.0f * s.range[0] / span) / s.proj[14];
			s.seen = isfinite(s.seenDist[0]) && isfinite(s.seenDist[1]);
		}
		glfn.glActiveTexture(GL_TEXTURE7);
		drawWeather();
		glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA);
		glfn.glBindVertexArray(0);
		glViewport(x, y, w, h);
	}
	GPU_MARK("weather");
	if (shafts) { // the view's depth on unit 5
		bindSharedDepth(GL_TEXTURE5);
		if (!depthCopied) {
			glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
			depthCopied = true;
		}
		glfn.glActiveTexture(GL_TEXTURE7);
	}
	// Ambient occlusion leaves its scratch texture on unit 7: the copy below must land in TEX_ID_FXAA, which sun shafts
	// and bloom read as this frame's view and glow marks, unless `seen` is the smoothed one.
	GLuint seen = TEX_ID_FXAA;
	if (fxaa || sharpen) {
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA);
		glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
		copied = true;
	}
	auto fillView = [&]() {
		if (view) fillAllButSky(x, y, w, h, visSkyDist);
		else fullScreen();
	};
	if (fxaa) {
		// With sharpening to follow, into a texture that it reads: one copy of the screen does for both.
		const bool between = sharpen && bindSmoothTarget(w, h);
		glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA); // a new target's allocation leaves that one on the unit
		if (between) {
			glViewport(0, 0, w, h);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		} else {
			glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
		}
		glfn.glUseProgram(gFxaaProg);
		glfn.glUniform1i(gLocFxaaTex, 7);
		glfn.glUniform2f(gLocFxaaRcp, 1.0f / (float)w, 1.0f / (float)h);
		glfn.glUniform2f(gLocFxaaOrigin, between ? 0.0f : (float)x, between ? 0.0f : (float)y);
		if (between) {
			fullScreen();
			glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
			glViewport(x, y, w, h);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
			seen = TEX_ID_SMOOTH;
			glBindTexture(GL_TEXTURE_2D, seen);
		} else {
			fillView();
			if (sharpen) glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
		}
	}
	GPU_MARK("edge smoothing");
	if (sharpen) {
		glfn.glUseProgram(gSharpProg);
		glfn.glUniform1i(gLocSharpTex, 7);
		glfn.glUniform2f(gLocSharpRcp, 1.0f / (float)w, 1.0f / (float)h);
		glfn.glUniform2f(gLocSharpOrigin, (float)x, (float)y);
		glfn.glUniform1f(gLocSharpAmount, (std::min)(gSharpen, 1.0f));
		fillView();
	}
	GPU_MARK("sharpening");
	if (shafts) {
		const GLint bw = (w + 3) / 4, bh = (h + 3) / 4;
		if (!ensureQuarterTargets(bw, bh, gShaftsFbo, prevDrawFbo)) {
			gShaftsFailed = true;
			gShaftsLastSkip = "render target";
			warn("TangerineTrees: sun shafts unavailable on this driver (render target).");
		} else {
			if (!copied) {
				glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA);
				glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
				copied = true;
			}
			const float* m = gAoProj;
			const float proj[4] = { m[0], m[5], m[10], m[14] };
			const float vp[4] = { (float)gAoVp[0], (float)gAoVp[1], (float)gAoVp[2], (float)gAoVp[3] };
			float shaftCol[3];
			computeSunShaftColor(shaftCol);
			glfn.glUseProgram(gShaftsProg);
			glfn.glUniform1i(gLocShaftTex, 7);
			glfn.glUniform1i(gLocShaftDepth, 5);
			glfn.glUniform4fv(gLocShaftProj, 1, proj);
			glfn.glUniform2f(gLocShaftProjOff, m[8], m[9]);
			glfn.glUniform4fv(gLocShaftVp, 1, vp);
			glfn.glUniform2f(gLocShaftWin, (float)x, (float)y);
			glfn.glUniform2f(gLocShaftSize, (float)w, (float)h);
			glfn.glUniform2f(gLocShaftDstRcp, 1.0f / (float)bw, 1.0f / (float)bh);
			glfn.glUniform1f(gLocShaftSkyDist, visSkyDist);
			glfn.glUniform2f(gLocShaftSunUv, shaftSunUv[0], shaftSunUv[1]);
			glfn.glUniform1f(gLocShaftAspect, (float)w / (float)h);
			glfn.glUniform3f(gLocShaftColor, shaftCol[0], shaftCol[1], shaftCol[2]);
			glfn.glUniform1f(gLocShaftAmount, shaftAmount);
			glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gShaftsFbo);
			glViewport(0, 0, bw, bh);
			glDisable(GL_BLEND);
			auto step = [&](GLuint src, GLuint dst, int mode, float span) {
				glfn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst, 0);
				glBindTexture(GL_TEXTURE_2D, src);
				glfn.glUniform1i(gLocShaftMode, mode);
				glfn.glUniform1f(gLocShaftStepSpan, span);
				fullScreen();
			};
			step(seen, TEX_ID_BLOOM_A, 0, 0.0f);
			step(TEX_ID_BLOOM_A, TEX_ID_BLOOM_B, 1, 0.20f);
			step(TEX_ID_BLOOM_B, TEX_ID_BLOOM_A, 2, 0.48f);
			// Added over the view, colour only (alpha / bloom marks untouched).
			glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
			glViewport(x, y, w, h);
			glBindTexture(GL_TEXTURE_2D, TEX_ID_BLOOM_A);
			glfn.glUniform1i(gLocShaftMode, 3);
			glfn.glUniform2f(gLocShaftOrigin, (float)x, (float)y);
			glEnable(GL_BLEND);
			if (glfn.hasSeparateBlendEq) glfn.glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
			glBlendFunc(GL_ONE, GL_ONE);
			fullScreen();
			glDisable(GL_BLEND);
			gShaftsLastRan = true;
			gShaftsLastSkip = "";
		}
	}
	if (prevSampler5) glfn.glBindSampler(5, (GLuint)prevSampler5);
	GPU_MARK("sun shafts");
	if (bloom) {
		if (!copied) {
			glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA);
			glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
			copied = true;
		}
		const GLint bw = (w + 3) / 4, bh = (h + 3) / 4;
		bool ok = ensureQuarterTargets(bw, bh, gBloomFbo, prevDrawFbo);
		if (!ok) {
			gBloomFailed = true;
			warn("TangerineTrees: bloom unavailable on this driver (render target).");
		}
		if (ok) {
			glfn.glUseProgram(gBloomProg);
			glfn.glUniform1i(gLocBloomTex, 7);
			glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gBloomFbo);
			glViewport(0, 0, bw, bh);
			// The view's glow, shrunk: seen -> A; blurred across: A -> B; and down: B -> A.
			auto step = [&](GLuint src, GLuint dst, int mode, float dx, float dy) {
				glfn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst, 0);
				glBindTexture(GL_TEXTURE_2D, src);
				glfn.glUniform1i(gLocBloomMode, mode);
				glfn.glUniform2f(gLocBloomDir, dx, dy);
				fullScreen();
			};
			glfn.glUniform1f(gLocBloomSigma, (std::max)(1.0f, bh * 0.015f)); // 16 px at 1080
			step(seen, TEX_ID_BLOOM_A, 0, 0.0f, 0.0f);
			step(TEX_ID_BLOOM_A, TEX_ID_BLOOM_B, 1, 1.0f, 0.0f);
			step(TEX_ID_BLOOM_B, TEX_ID_BLOOM_A, 1, 0.0f, 1.0f);
			// Added over the view, colour only.
			glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
			glViewport(x, y, w, h);
			glBindTexture(GL_TEXTURE_2D, TEX_ID_BLOOM_A);
			glfn.glUniform1i(gLocBloomMode, 2);
			glfn.glUniform2f(gLocBloomRcp, 1.0f / (float)w, 1.0f / (float)h);
			glfn.glUniform2f(gLocBloomOrigin, (float)x, (float)y);
			glfn.glUniform1f(gLocBloomAmount, gBloomDebug == 2 ? 1.0f : gBloom);
			if (gBloomDebug == 1) { // the marks alone, white on black
				glBindTexture(GL_TEXTURE_2D, seen);
				glfn.glUniform1i(gLocBloomMode, 3);
			} else if (gBloomDebug != 2) { // 2: the bloom alone, in place of the view
				glEnable(GL_BLEND);
				if (glfn.hasSeparateBlendEq) glfn.glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
				glBlendFunc(GL_ONE, GL_ONE);
			}
			fullScreen();
		}
	}
	GPU_MARK("bloom");
	if (grade) {
		glDisable(GL_BLEND);
		glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
		glViewport(x, y, w, h);
		glfn.glActiveTexture(GL_TEXTURE6);
		glBindTexture(GL_TEXTURE_2D, TEX_ID_LUT);
		if (gLutDirty) {
			{
				ScopedGlUploadState glGuard;
				glfn.glActiveTexture(GL_TEXTURE6);
				glBindTexture(GL_TEXTURE_2D, TEX_ID_LUT);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, gLutN * gLutN, gLutN, 0, GL_RGBA, GL_UNSIGNED_BYTE, gLutRgba.data());
			}
			glfn.glActiveTexture(GL_TEXTURE6);
			glBindTexture(GL_TEXTURE_2D, TEX_ID_LUT);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
			gLutDirty = false;
			gLutTexValid = true;
		}
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA);
		glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
		glfn.glUseProgram(gGradeProg);
		glfn.glUniform1i(gLocGradeTex, 7);
		glfn.glUniform1i(gLocGradeLut, 6);
		glfn.glUniform2f(gLocGradeRcp, 1.0f / (float)w, 1.0f / (float)h);
		glfn.glUniform2f(gLocGradeOrigin, (float)x, (float)y);
		glfn.glUniform1f(gLocGradeCurve, gToneCurve);
		glfn.glUniform1f(gLocGradeAmount, gGradeStrength);
		glfn.glUniform1f(gLocGradeN, gGrade > 0 && gLutN > 0 ? (float)gLutN : 0.0f);
		fullScreen();
		glfn.glActiveTexture(GL_TEXTURE7);
	}
	GPU_MARK("grading");
	if (prevSampler6) glfn.glBindSampler(6, (GLuint)prevSampler6);

	glfn.glUseProgram((GLuint)prevProgram);
	glfn.glBindVertexArray((GLuint)prevVao);
	glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
	if (prevSampler) glfn.glBindSampler(7, (GLuint)prevSampler);
	if (prevDrawFbo != prevReadFbo) {
		glReadBuffer((GLenum)prevDrawReadBuf);
		glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)prevReadFbo);
		glReadBuffer((GLenum)prevReadBuf);
	} else {
		glReadBuffer((GLenum)prevReadBuf);
	}
	glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDrawFbo);
	glPopAttrib();
	glfn.glActiveTexture((GLenum)prevActive);
}

// Heights are stored row by row (y major), and full-detail squares with x + y even take the (x,y)-(x+1,y+1) diagonal.
static const bool kHeightsYMajor = true;
static const bool kEvenSquaresMain = true;

// Builds the per-map normals texture once per map (gCacheEpoch), on unit 0 inside the upload guard.
static void uploadMapNormals(const void* block, int squareSize) {
	gMapNormalsEpoch = gCacheEpoch;
	gMapNormalsBlock = block;
	const float* src = (const float*)((const char*)block + 0x18);
	std::vector<float> h(src, src + 257 * 257);
	for (float& v : h) if (!isfinite(v)) v = 0.0f;
	std::vector<float> tex;
	buildMapNormals(h.data(), (float)squareSize, kHeightsYMajor, kEvenSquaresMain, tex);
	ScopedGlUploadState guard;
	glfn.glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, TEX_ID_MAPNORMALS);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, 256, 256, 0, GL_RGBA, GL_FLOAT, tex.data());
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}

// Computes and uploads the 512x512 R8 hill-shadow texture once per map or sun direction change.
static void uploadHillShadows(const void* block, int squareSize, const float sunDir[3], bool sunReal) {
	LARGE_INTEGER t0, t1, freq;
	QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&t0);
	const float* src = (const float*)((const char*)block + 0x18);
	std::vector<float> h(src, src + 257 * 257);
	for (float& v : h) if (!isfinite(v)) v = 0.0f;
	std::vector<uint8_t> tex;
	buildHillShadows(h.data(), (float)squareSize, kHeightsYMajor, sunDir, tex);
	ScopedGlUploadState guard;
	glfn.glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, TEX_ID_HILLSHADOW);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, kHillShadowSize, kHillShadowSize, 0, GL_RED, GL_UNSIGNED_BYTE, tex.data());
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	gHillShadowEpoch = gCacheEpoch;
	gHillShadowBlock = block;
	gHillShadowSq = squareSize;
	memcpy(gHillShadowSun, sunDir, sizeof(gHillShadowSun));
	gHillShadowSunDirty = false;
	gHillShadowSunReal = sunReal;
	gHillShadowFromSky = !sunReal && !gCustomSunDirSet && gSkySunValid;
	QueryPerformanceCounter(&t1);
	gHillShadowBuildMs = freq.QuadPart > 0 ? (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart : 0.0;
}

// Terrain drop (TangerineTrees::SetTerrainDrop): where the ground rises a little through a building's floor, the line
// where they cross flickers as the view moves. At the Raindance bridge's south end (expbridge, deck at local z 0.5) the
// full-detail ground pokes up to 14 cm through the deck over about 37 m² of shallow slope. 1.40's terrain heights shift by
// a centimetre or two as the camera moves or turns (level of detail and its blending), which sweeps that crossing line
// back and forth across the patch; 1.50 draws fixed full-detail terrain, so its line stays put. Remaster mode lowers the
// world by this many metres while the engine draws its terrain and the terrain pass colours it, so the floor wins
// wherever the ground overlaps it by less than that; a polygon offset of 8 depth steps covers the depth buffer's own
// steps, which grow with distance squared and pass several centimetres seen from far away (4 still let a 14.5 cm ridge
// through at 15 cm, seen from 80 m up 150 m away). The default clears the bridge's 14 cm; anything on the ground is
// drawn that much above the visible ground, and far away the ground yields to what is buried about 8 steps under it.
static const float kTerrainDropDefault = 0.15f;
static float gTerrainDrop = kTerrainDropDefault;
static const float kTerrainDropUnits = 8.0f;
static float gTerrainUnitsNow = 0.0f; // depth steps the engine's terrain was pushed back this frame

struct TerrainDrop {
	bool on = false;
	GLint mode = GL_MODELVIEW;
	GLfloat mv[16] = {};
	GLboolean offsetWas = GL_FALSE;
	GLfloat factor = 0.0f, units = 0.0f;
	explicit TerrainDrop(bool wanted) {
		on = wanted && gTerrainDrop > 0.0f;
		gTerrainUnitsNow = on ? kTerrainDropUnits : 0.0f;
		if (!on) return;
		glGetIntegerv(GL_MATRIX_MODE, &mode);
		glMatrixMode(GL_MODELVIEW);
		glGetFloatv(GL_MODELVIEW_MATRIX, mv);
		glTranslatef(0.0f, 0.0f, -gTerrainDrop); // world z is up; post-multiplied, so in world space
		glMatrixMode((GLenum)mode);
		offsetWas = glIsEnabled(GL_POLYGON_OFFSET_FILL);
		glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &factor);
		glGetFloatv(GL_POLYGON_OFFSET_UNITS, &units);
		glEnable(GL_POLYGON_OFFSET_FILL);
		glPolygonOffset(0.0f, kTerrainDropUnits);
	}
	~TerrainDrop() {
		gTerrainUnitsNow = 0.0f;
		if (!on) return;
		glMatrixMode(GL_MODELVIEW);
		glLoadMatrixf(mv);
		glMatrixMode((GLenum)mode);
		if (!offsetWas) glDisable(GL_POLYGON_OFFSET_FILL);
		glPolygonOffset(factor, units);
	}
	TerrainDrop(const TerrainDrop&) = delete;
	TerrainDrop& operator=(const TerrainDrop&) = delete;
};

static float fxBloomStrength(const char* name, size_t n); // bloom per effect, below
static void noteSeenEffect(const char* name, size_t n);
static bool hillShadowNeedsRebuild(const void* block, int squareSize, const float sunDir[3], bool sunReal) {
	if (gHillShadowEpoch != gCacheEpoch || gHillShadowBlock != block || gHillShadowSq != squareSize || gHillShadowSunDirty)
		return true;
	if (gHillShadowSunReal != sunReal) return true;
	// Rebuild on a change of source, not on continuous animation of the sky.
	if (!sunReal && gHillShadowFromSky != (!gCustomSunDirSet && gSkySunValid)) return true;
	if (sunReal) {
		const float dot = gHillShadowSun[0] * sunDir[0] + gHillShadowSun[1] * sunDir[1] + gHillShadowSun[2] * sunDir[2];
		if (dot < 0.999f) return true; // ~2.5 deg change in real map sun
	}
	return false;
}

static void computeChannelMul(const float sky[3], const float mapRef[3], float weight, float out[3]) {
	const float mapLum = 0.299f * mapRef[0] + 0.587f * mapRef[1] + 0.114f * mapRef[2];
	const float skyLum = 0.299f * sky[0] + 0.587f * sky[1] + 0.114f * sky[2];
	if (mapLum <= 1e-4f || weight <= 1e-4f) {
		out[0] = out[1] = out[2] = 1.0f;
		return;
	}
	// Never brighten past the map's own luminance (keeps dark maps fair if a player picks a bright sky),
	// and never dim below 80% of it (keeps night skies fair on bright maps).
	const float minLum = mapLum * 0.80f;
	const float targetLum = skyLum > mapLum ? mapLum : (skyLum < minLum ? minLum : skyLum);
	const float targetRawLum = targetLum / mapLum;
	float raw[3];
	if (skyLum <= 1e-4f) {
		raw[0] = raw[1] = raw[2] = targetRawLum;
	} else {
		const float scale = targetLum / skyLum;
		for (int i = 0; i < 3; ++i) {
			// Partially divide out the map's own colour tint (e.g. Temple of Doom red sun) so matching
			// skies don't double-tint while tiny channels never blow up.
			const float denom = mapLum * 0.35f + mapRef[i] * 0.65f;
			raw[i] = denom > 1e-4f ? (sky[i] * scale) / denom : targetRawLum;
			if (raw[i] < 0.0f) raw[i] = 0.0f;
		}
		const float rawLum = 0.299f * raw[0] + 0.587f * raw[1] + 0.114f * raw[2];
		if (rawLum > 1e-4f) {
			const float lumScale = targetRawLum / rawLum;
			for (int i = 0; i < 3; ++i) raw[i] *= lumScale;
		} else {
			raw[0] = raw[1] = raw[2] = targetRawLum;
		}
		float maxRaw = 0.0f;
		for (int i = 0; i < 3; ++i) if (raw[i] > maxRaw) maxRaw = raw[i];
		if (maxRaw > 1.25f && maxRaw > targetRawLum + 1e-5f) {
			const float alpha = (1.25f - targetRawLum) / (maxRaw - targetRawLum);
			for (int i = 0; i < 3; ++i) raw[i] = targetRawLum + (raw[i] - targetRawLum) * alpha;
		}
	}
	const float w = weight < 0.0f ? 0.0f : (weight > 1.0f ? 1.0f : weight);
	for (int i = 0; i < 3; ++i) out[i] = 1.0f + (raw[i] - 1.0f) * w;
}

static void applySkyLightingInfo(const SkyLightingInfo& info, bool present) {
	gSkySunValid = false;
	if (!present || !info.active || info.weight <= 1e-4f) {
		gSkyLightActive = false;
		gSkyLightWeight = 0.0f;
		gSkyLightSunColor[0] = gSkyLightSunColor[1] = gSkyLightSunColor[2] = 0.70f;
		gSkyLightSunMul[0] = gSkyLightSunMul[1] = gSkyLightSunMul[2] = 1.0f;
		gSkyLightAmbMul[0] = gSkyLightAmbMul[1] = gSkyLightAmbMul[2] = 1.0f;
		return;
	}
	const float defSun[3] = { 0.70f, 0.70f, 0.70f };
	const float defAmb[3] = { 0.25f, 0.25f, 0.25f };
	const float* mapSun = info.hasMapLight ? info.mapSunColor : defSun;
	const float* mapAmb = info.hasMapLight ? info.mapAmbientColor : defAmb;
	for (int i = 0; i < 3; ++i) gSkyLightSunColor[i] = clampUnit(info.sunColor[i]);
	computeChannelMul(info.sunColor, mapSun, info.weight, gSkyLightSunMul);
	computeChannelMul(info.ambientColor, mapAmb, info.weight, gSkyLightAmbMul);
	const float dLenSq = info.sunDir[0] * info.sunDir[0] + info.sunDir[1] * info.sunDir[1] + info.sunDir[2] * info.sunDir[2];
	if (isfinite(dLenSq) && dLenSq > 1e-6f) {
		const float inv = 1.0f / sqrtf(dLenSq);
		gSkyLightSunDir[0] = info.sunDir[0] * inv;
		gSkyLightSunDir[1] = info.sunDir[1] * inv;
		gSkyLightSunDir[2] = info.sunDir[2] * inv;
		gSkySunValid = true;
	}
	gSkyLightWeight = info.weight;
	gSkyLightActive = true;
}

static void refreshSkyLighting() {
	const ULONGLONG nowMs = GetTickCount64();
	SkyLightingInfo info = {};
	info.size = sizeof(info);
	// Hold the provider through the call. A reload can reuse the same base address.
	HMODULE ms = NULL;
	if (nowMs >= gNextMsProbeMs) {
		if (GetModuleHandleExA(0, "MarmaladeSkies.dll", &ms)) {
			const auto getLighting = (GetMsLightingFn)GetProcAddress(ms, "MarmaladeSkies_GetLighting");
			if (getLighting) {
				applySkyLightingInfo(info, getLighting(&info) != 0);
				FreeLibrary(ms);
				QueryPerformanceCounter(&gSkyLightTick);
				return;
			}
			FreeLibrary(ms);
		}
		gNextMsProbeMs = nowMs + 2000;
	}
	applySkyLightingInfo(info, false);
}

// Sun direction for micro-relief and facets: explicit SetSunDir wins, else the map's Planet sun
// (matching baked lightmaps and shadows), else the sky's sun direction, else the baked fallback.
static void pickEffectiveSunDir(float out[3], bool& sunReal) {
	sunReal = false;
	if (gCustomSunDirSet) {
		memcpy(out, gSunDir, sizeof(gSunDir));
		return;
	}
	if (*gPlanetShadows) {
		const float* d = gPlanetShadowDir;
		const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		if (isfinite(len) && len > 0.5f && len < 2.0f) {
			out[0] = -d[0] / len; out[1] = -d[1] / len; out[2] = -d[2] / len;
			sunReal = true;
			return;
		}
	}
	memcpy(out, gSkySunValid ? gSkyLightSunDir : kFallbackSunDir, sizeof(kFallbackSunDir));
}

void WetLocs::find(GLuint prog) {
	GLint* const at[] = { &wet, &time, &debug, &map, &cover, &seen, &seenDepth, &seenMap, &seenProj, &seenVp, &seenDist };
	static const char* const names[] = { "uWet", "uWetTime", "uWetDebug", "uWetMap", "uCover", "uSeen", "uSeenDepth", "uSeenMap",
		"uSeenProj", "uSeenVp", "uSeenDist" };
	for (int i = 0; i < 11; ++i) *at[i] = glfn.glGetUniformLocation(prog, names[i]);
}

// At the terrain, at buildings, as some maps show no terrain, and at the end of every view. Ground and roofs take 4 s to get
// wet, white or dry; on a new map they are so at once.
static void moveWet() {
	static LARGE_INTEGER freq = {}, last = {}, fresh = {};
	static uint64_t epoch = 0;
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
	// The map known is the old one's: the weather draws it anew. Without terrain only a second without a view tells.
	if (epoch != gCacheEpoch || now.QuadPart - last.QuadPart > freq.QuadPart) {
		epoch = gCacheEpoch;
		fresh = now;
		gWx.cover = gWx.seen = false;
	}
	const float to = gMode == 5 && gWx.cover && weatherWanted() ? (gWx.rain ? 1.0f : -1.0f) : 0.0f;
	const float step = (float)((double)(now.QuadPart - last.QuadPart) / (double)freq.QuadPart / 4.0);
	last = now;
	if (now.QuadPart - fresh.QuadPart < 3 * freq.QuadPart) gWet = to;
	else gWet += (std::max)(-step, (std::min)(step, to - gWet));
}

// Rain and snow on the ground and on buildings, but not under a roof: the bound program (WET_SRC) reads the cover map and
// the picture of the view before, seen from this view's camera r, pos (laid out like gViewRot and gViewPos).
struct WetGround {
	GLint tex[3], sampler[3];
	const WetLocs* on = NULL;
	void begin(const WetLocs& l, const float* r, const float* pos) {
		on = NULL;
		if (gWet == 0.0f || !gWx.cover || !glfn.glUniform4fv || l.wet < 0 || l.map < 0) return;
		on = &l;
		float map[3][4], seen[3][4];
		for (int k = 0; k < 3; ++k) { // like gSunMap in drawCover
			const float* const a = gWx.axis[k], * const b = gWx.seenRot;
			const float s = k == 2 ? 2.0f / WX_MAP_SPAN : 1.0f / WX_MAP_R;
			for (int i = 0; i < 3; ++i) {
				map[k][i] = s * (r[i] * a[0] + r[3 + i] * a[1] + r[6 + i] * a[2]);
				seen[k][i] = r[i] * b[k] + r[3 + i] * b[3 + k] + r[6 + i] * b[6 + k];
			}
			map[k][3] = s * (a[0] * pos[0] + a[1] * pos[1] + a[2] * pos[2] - gWx.origin[k]);
			seen[k][3] = 0.0f;
			for (int c = 0; c < 3; ++c) seen[k][3] += b[c * 3 + k] * (pos[c] - gWx.seenPos[c]);
		}
		LARGE_INTEGER now, freq;
		QueryPerformanceCounter(&now);
		QueryPerformanceFrequency(&freq);
		const float* const p = gWx.seenProj;
		const float proj[4] = { p[0], p[5], p[8], p[9] };
		glfn.glUniform1f(l.wet, gWet);
		glfn.glUniform1f(l.time, (float)((double)(now.QuadPart % freq.QuadPart) / (double)freq.QuadPart));
		glfn.glUniform1i(l.debug, gWeatherDebug);
		glfn.glUniform4fv(l.map, 3, map[0]);
		glfn.glUniform4fv(l.seenMap, 3, seen[0]);
		glfn.glUniform4fv(l.seenProj, 1, proj);
		glfn.glUniform4fv(l.seenVp, 1, gWx.seenVp);
		glfn.glUniform2f(l.seenDist, gWx.seen ? gWx.seenDist[0] : 0.0f, gWx.seenDist[1]);
		const GLint names[3] = { l.cover, l.seen, l.seenDepth };
		const GLuint ids[3] = { TEX_ID_COVER, gWx.seen ? TEX_ID_FXAA : 0, gWx.seen ? TEX_ID_AO_DEPTH : 0 };
		for (int i = 0; i < 3; ++i) {
			glfn.glUniform1i(names[i], 10 + i);
			glfn.glActiveTexture(GL_TEXTURE0 + 10 + i);
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex[i]);
			glBindTexture(GL_TEXTURE_2D, ids[i]);
			sampler[i] = 0;
			if (glfn.hasSamplers) { glGetIntegerv(GL_SAMPLER_BINDING, &sampler[i]); if (sampler[i]) glfn.glBindSampler(10 + i, 0); }
		}
	}
	void end() {
		if (!on) return;
		for (int i = 0; i < 3; ++i) {
			glfn.glActiveTexture(GL_TEXTURE0 + 10 + i);
			glBindTexture(GL_TEXTURE_2D, (GLuint)tex[i]);
			if (sampler[i]) glfn.glBindSampler(10 + i, (GLuint)sampler[i]);
		}
		glfn.glUniform1f(on->wet, 0.0f);
		on = NULL;
	}
};
// The camera while buildings draw: the engine's own, since the camera's building is drawn before gViewRot is taken.
static float gBldRot[9] = {}, gBldPos[3] = {};

static bool gTerrainCovered = false; // the terrain pass has painted over the engine's terrain (HiddenTerrain)
static bool gDropTerrain = false;    // the engine's terrain routine is running, and nothing of it reaches the screen
static bool gTerrainUnseen = false;  // it picked this view's squares, but did not draw them
// The lengths of the engine's two lists of near squares, by material and lit by a light, in its TerrainRenderState, and
// what they were while the lists are hidden from it.
static const int NEAR_SQUARES[2] = { 0x5860, 0x5874 };
static int gNearSquares[2] = { 0, 0 };

// For each draw of the engine's terrain that is dropped. By the first one it has picked all squares (0x00578700) and is
// about to copy the near ones, for more draws.
static void dropTerrainDraw() {
	if (gTerrainUnseen) return;
	gTerrainUnseen = true;
	for (int i = 0; i < 2; ++i) {
		int& count = *(int*)((char*)*TERRAIN_RENDER_STATE_PTR + NEAR_SQUARES[i]);
		gNearSquares[i] = count;
		count = 0;
	}
}

// What the engine's terrain would have left behind: its depth, by the plain pipeline it draws with, so that every value is
// the same, and its stencil mark. The terrain's own shader then runs once a pixel, not for ground behind other ground.
static void layTerrainDepth(GLsizei corners, bool indexed, bool stencil) {
	glfn.glUseProgram(0);
	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
	glDepthMask(GL_TRUE);
	glPolygonOffset(0.0f, gTerrainUnitsNow);
	if (stencil) glEnable(GL_STENCIL_TEST);
	if (indexed) glDrawElements(GL_TRIANGLES, corners, GL_UNSIGNED_SHORT, NULL);
	else glDrawArrays(GL_TRIANGLES, 0, corners);
	glDisable(GL_STENCIL_TEST);
	glPolygonOffset(0.0f, gTerrainUnitsNow - 1.0f);
	glDepthMask(GL_FALSE);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glfn.glUseProgram(gTerrainProg);
}

static void renderTerrainPass(void* renderImage, char* surface) {
	if (!ensureGLReady()) return;

	const char* trs = (const char*)(*TERRAIN_RENDER_STATE_PTR);
	if (!trs) return;

	const void* block = *(const void* const*)(trs + 0x58b0);
	const int squareSize = *(const int*)(trs + 0x58b4);
	const TerrainEdge* edges = *(const TerrainEdge* const*)(trs + 0x4020);
	const float* verts = *(const float* const*)(trs + 0x4044);
	// +0x58c0 = orthographic camera: the engine skips the haze pass, so the array is stale there.
	const float* hazeVals = trs[0x58c0] ? nullptr : *(const float* const*)(trs + 0x4058);
	const int vertCount = *(const int*)(trs + 0x5940);
	const int edgeCount = *(const int*)(trs + 0x5944);

	if (!block || squareSize <= 0 || squareSize > 1024 || !edges || !verts ||
		vertCount <= 0 || vertCount > 262144 || edgeCount <= 0 || edgeCount > 524288) return;

	const uint8_t* matMap = *(const uint8_t* const*)((const char*)block + 0x00);
	const void* matList = *(const void* const*)((const char*)block + 0x04);
	if (!matMap || !matList) return;

	// Sync map lookup & incrementally stream Mode 5 textures inside ScopedGlUploadState.
	// While Mode 5 textures are decoding off-thread or streaming, return immediately before
	// mesh extraction so stock terrain renders at full FPS with zero wasted work!
	syncMaterialTextures(block, matMap, matList);
	if (gDumpRequested) {
		gDumpRequested = false;
		writeMaterialsDump();
	}
	if (gMode == 5 && !gHasTileArray) return;

	LARGE_INTEGER t0, t1, freq;
	QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&t0);
	GPU_MARK(NULL);

	// Collect exact stock geometry across all 3 LOD tiers from TerrainRenderState.
	// Fast indexed path for Mode 5 when triangle edge lines are off:
	// uploads only unique vertices (~6x smaller VBO + 6x fewer vertex shader invocations).
	const bool useIndexed = (gMode == 5 && gEdgeStrength <= 0.001f && vertCount <= 65535 && gEbo != 0);
	const bool needSmoothNormals = (gMode == 5 &&
		(gNormalStrength > 0.001f || gLightingStrength > 0.001f || gOcclusionStrength > 0.001f || gFacetStrength > 0.001f));
	// The indexed path reads normals from the per-map texture instead of rebuilding them each frame.
	if (useIndexed && (gMapNormalsEpoch != gCacheEpoch || gMapNormalsBlock != block)) uploadMapNormals(block, squareSize);
	const bool mapNormals = useIndexed && needSmoothNormals && gMapNormalsEpoch != 0; // else flat, as before
	float effSunNow[3];
	bool effSunReal = false;
	pickEffectiveSunDir(effSunNow, effSunReal);
	const bool wantHillShadow = (gMode == 5 && gHillShadow > 0.001f);
	if (wantHillShadow && hillShadowNeedsRebuild(block, squareSize, effSunNow, effSunReal))
		uploadHillShadows(block, squareSize, effSunNow, effSunReal);
	const bool hillShadowOn = wantHillShadow && gHillShadowEpoch != 0;

	gVerts.clear();
	gVertIds.clear();
	gIndices.clear();

	int l0Count = 0;
	const int bucketCount = *(const int*)(trs + 0x5860);
	const void* const* buckets = *(const void* const* const*)(trs + 0x5870);
	const int l0DynCount = *(const int*)(trs + 0x5874);
	const uint16_t* const* l0DynList = *(const uint16_t* const* const*)(trs + 0x5884);
	const int midCount = *(const int*)(trs + 0x589c);
	const uint16_t* const* midList = *(const uint16_t* const* const*)(trs + 0x58ac);
	const int farCount = *(const int*)(trs + 0x5888);
	const uint16_t* const* farList = *(const uint16_t* const* const*)(trs + 0x5898);

	if (useIndexed) {
		gIndices.reserve(24576);
		if (buckets && bucketCount > 0 && bucketCount <= 256) {
			for (int b = 0; b < bucketCount; ++b) {
				const char* bucket = (const char*)buckets[b];
				if (!bucket) continue;
				const int sqN = *(const int*)(bucket + 0x04);
				const uint16_t* const* sqList = *(const uint16_t* const* const*)(bucket + 0x14);
				if (!sqList || sqN <= 0 || sqN > 65536) continue;
				emitLevel0ListIdx(sqList, sqN, edges, edgeCount, vertCount, gIndices);
				l0Count += sqN;
			}
		}
		if (l0DynList && l0DynCount > 0 && l0DynCount <= 65536)
			emitLevel0ListIdx(l0DynList, l0DynCount, edges, edgeCount, vertCount, gIndices);
		if (midList && midCount > 0 && midCount <= 65536) {
			for (int s = 0; s < midCount; ++s) {
				emitSubdividedSquareIdx(midList[s], edges, edgeCount, vertCount, gIndices);
			}
		}
		if (farList && farCount > 0 && farCount <= 65536) {
			for (int s = 0; s < farCount; ++s) {
				emitSubdividedSquareIdx(farList[s], edges, edgeCount, vertCount, gIndices);
			}
		}
		if (!gIndices.empty()) {
			gVerts.resize((size_t)vertCount);
			for (int v = 0; v < vertCount; ++v) {
				const float* p = verts + (size_t)v * 4;
				DiagVert& dv = gVerts[(size_t)v];
				dv.x = p[0]; dv.y = p[1]; dv.z = p[2];
				dv.haze = hazeVals ? hazeVals[v] : 1.0f;
				dv.tier = 0.0f;
				dv.sqLevel = 0.0f;
				dv.nx = 0.0f; dv.ny = 0.0f; dv.nz = 1.0f;
				dv.occ = 1.0f;
			}
			if (needSmoothNormals && !mapNormals) {
				computeSmoothNormalsIndexed(gVerts, gIndices, vertCount, (float)squareSize, gSmoothNormals);
			}
		}
	} else {
		gVerts.reserve(24576);
		gVertIds.reserve(24576);
		if (buckets && bucketCount > 0 && bucketCount <= 256) {
			for (int b = 0; b < bucketCount; ++b) {
				const char* bucket = (const char*)buckets[b];
				if (!bucket) continue;
				const int sqN = *(const int*)(bucket + 0x04);
				const uint16_t* const* sqList = *(const uint16_t* const* const*)(bucket + 0x14);
				if (!sqList || sqN <= 0 || sqN > 65536) continue;
				for (int s = 0; s < sqN; ++s) {
					emitLevel0Square(sqList[s], edges, edgeCount, verts, hazeVals, vertCount, 0.0f, gVerts, &gVertIds);
					l0Count++;
				}
			}
		}
		if (l0DynList && l0DynCount > 0 && l0DynCount <= 65536) {
			for (int s = 0; s < l0DynCount; ++s) {
				emitLevel0Square(l0DynList[s], edges, edgeCount, verts, hazeVals, vertCount, 0.0f, gVerts, &gVertIds);
			}
		}
		if (midList && midCount > 0 && midCount <= 65536) {
			for (int s = 0; s < midCount; ++s) {
				emitSubdividedSquare(midList[s], edges, edgeCount, verts, hazeVals, vertCount, 1.0f, gVerts, &gVertIds);
			}
		}
		if (farList && farCount > 0 && farCount <= 65536) {
			for (int s = 0; s < farCount; ++s) {
				emitSubdividedSquare(farList[s], edges, edgeCount, verts, hazeVals, vertCount, 2.0f, gVerts, &gVertIds);
			}
		}
		if (needSmoothNormals) {
			computeSmoothNormals(gVerts, gVertIds, vertCount, (float)squareSize, gSmoothNormals);
		}
	}

	gStats.squareSize = squareSize;
	gStats.trsVertCount = vertCount;
	gStats.level0Squares = l0Count;
	gStats.level0DynSquares = l0DynCount;
	gStats.midSquares = midCount;
	gStats.farSquares = farCount;
	gStats.emittedTris = useIndexed ? (int)(gIndices.size() / 3) : (int)(gVerts.size() / 3);

	if (useIndexed ? gIndices.empty() : gVerts.empty()) return;

	// Save OpenGL state explicitly (hardened against M05/M06/M09/L04 state leaks).
	GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
	GLboolean prevDepthMask = GL_TRUE;
	glGetBooleanv(GL_DEPTH_WRITEMASK, &prevDepthMask);
	GLint prevDepthFunc = GL_LESS;
	glGetIntegerv(GL_DEPTH_FUNC, &prevDepthFunc);
	GLboolean prevCull = glIsEnabled(GL_CULL_FACE);
	GLboolean prevStencil = glIsEnabled(GL_STENCIL_TEST);
	GLboolean prevColorMask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };
	glGetBooleanv(GL_COLOR_WRITEMASK, prevColorMask);
	GLboolean prevLogicOp = glIsEnabled(GL_COLOR_LOGIC_OP);
	GLboolean prevPolyStipple = glIsEnabled(GL_POLYGON_STIPPLE);
	GLboolean prevBlend = glIsEnabled(GL_BLEND);
	GLint prevBlendSrcRgb = GL_SRC_ALPHA, prevBlendDstRgb = GL_ONE_MINUS_SRC_ALPHA;
	GLint prevBlendSrcAlpha = GL_SRC_ALPHA, prevBlendDstAlpha = GL_ONE_MINUS_SRC_ALPHA;
	if (glfn.hasSeparateBlend) {
		glGetIntegerv(GL_BLEND_SRC_RGB, &prevBlendSrcRgb);
		glGetIntegerv(GL_BLEND_DST_RGB, &prevBlendDstRgb);
		glGetIntegerv(GL_BLEND_SRC_ALPHA, &prevBlendSrcAlpha);
		glGetIntegerv(GL_BLEND_DST_ALPHA, &prevBlendDstAlpha);
	} else {
		glGetIntegerv(GL_BLEND_SRC, &prevBlendSrcRgb);
		glGetIntegerv(GL_BLEND_DST, &prevBlendDstRgb);
	}
	GLint prevBlendEqRgb = GL_FUNC_ADD, prevBlendEqAlpha = GL_FUNC_ADD;
	if (glfn.hasSeparateBlendEq) {
		glGetIntegerv(GL_BLEND_EQUATION_RGB, &prevBlendEqRgb);
		glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &prevBlendEqAlpha);
	}
	GLboolean prevAlphaTest = glIsEnabled(GL_ALPHA_TEST);
	GLboolean prevFog = glIsEnabled(GL_FOG);
	GLboolean prevLighting = glIsEnabled(GL_LIGHTING);
	GLboolean prevPolyOffset = glIsEnabled(GL_POLYGON_OFFSET_FILL);
	GLfloat prevOffsetFactor = 0.0f, prevOffsetUnits = 0.0f;
	glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &prevOffsetFactor);
	glGetFloatv(GL_POLYGON_OFFSET_UNITS, &prevOffsetUnits);
	GLint prevPolyMode[2] = { GL_FILL, GL_FILL };
	glGetIntegerv(GL_POLYGON_MODE, prevPolyMode);
	GLint prevMatrixMode = GL_MODELVIEW;
	glGetIntegerv(GL_MATRIX_MODE, &prevMatrixMode);
	GLint prevProgram = 0;
	glGetIntegerv(GL_CURRENT_PROGRAM, &prevProgram);
	GLint prevActiveTex = GL_TEXTURE0;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActiveTex);
	GLint prevTex0 = 0, prevTex1 = 0, prevTex2Arr = 0, prevTex3 = 0, prevTex4Arr = 0, prevTex5Arr = 0, prevTex6 = 0;
	GLint prevSamplers[7] = { 0, 0, 0, 0, 0, 0, 0 };
	glfn.glActiveTexture(GL_TEXTURE0);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex0);
	if (glfn.hasSamplers) { glGetIntegerv(GL_SAMPLER_BINDING, &prevSamplers[0]); if (prevSamplers[0]) glfn.glBindSampler(0, 0); }
	glfn.glActiveTexture(GL_TEXTURE1);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex1);
	if (glfn.hasSamplers) { glGetIntegerv(GL_SAMPLER_BINDING, &prevSamplers[1]); if (prevSamplers[1]) glfn.glBindSampler(1, 0); }
	glfn.glActiveTexture(GL_TEXTURE2);
	glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &prevTex2Arr);
	if (glfn.hasSamplers) { glGetIntegerv(GL_SAMPLER_BINDING, &prevSamplers[2]); if (prevSamplers[2]) glfn.glBindSampler(2, 0); }
	glfn.glActiveTexture(GL_TEXTURE3);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex3);
	if (glfn.hasSamplers) { glGetIntegerv(GL_SAMPLER_BINDING, &prevSamplers[3]); if (prevSamplers[3]) glfn.glBindSampler(3, 0); }
	glfn.glActiveTexture(GL_TEXTURE4);
	glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &prevTex4Arr);
	if (glfn.hasSamplers) { glGetIntegerv(GL_SAMPLER_BINDING, &prevSamplers[4]); if (prevSamplers[4]) glfn.glBindSampler(4, 0); }
	glfn.glActiveTexture(GL_TEXTURE5);
	glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &prevTex5Arr);
	if (glfn.hasSamplers) { glGetIntegerv(GL_SAMPLER_BINDING, &prevSamplers[5]); if (prevSamplers[5]) glfn.glBindSampler(5, 0); }
	glfn.glActiveTexture(GL_TEXTURE6);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex6);
	if (glfn.hasSamplers) { glGetIntegerv(GL_SAMPLER_BINDING, &prevSamplers[6]); if (prevSamplers[6]) glfn.glBindSampler(6, 0); }
	GLint prevVao = 0, prevArrayBuf = 0;
	glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevArrayBuf);

	const float* tm = (const float*)((const char*)renderImage + 0xc4 + 4);
	const float glMat[16] = {
		tm[0], tm[1], tm[2], 0.0f,
		tm[3], tm[4], tm[5], 0.0f,
		tm[6], tm[7], tm[8], 0.0f,
		tm[9], tm[10], tm[11], 1.0f
	};

	float hazeRgb[3] = { 0.5f, 0.5f, 0.5f };
	if (gHasFrameStockHaze) {
		memcpy(hazeRgb, gFrameStockHaze, sizeof(hazeRgb));
	} else if (surface) {
		memcpy(hazeRgb, surface + 0x30, sizeof(hazeRgb));
	}

	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glMultMatrixf(glMat);
	noteTerrain(block, (const float*)((const char*)block + 0x18), matMap, squareSize, gCacheEpoch);

	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);
	glDepthMask(GL_FALSE);
	glEnable(GL_POLYGON_OFFSET_FILL);
	// Constant bias only: a slope factor pulls steep far slopes forward over the near crest's outline. One step in
	// front of the engine's terrain depth, wherever the terrain drop pushed it.
	glPolygonOffset(0.0f, gTerrainUnitsNow - 1.0f);
	glDisable(GL_CULL_FACE);
	glDisable(GL_STENCIL_TEST);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glDisable(GL_COLOR_LOGIC_OP);
	glDisable(GL_POLYGON_STIPPLE);
	glDisable(GL_ALPHA_TEST);
	glDisable(GL_FOG);
	glDisable(GL_LIGHTING);
	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

	if (gMode != 5 && gAlpha < 0.999f) {
		glEnable(GL_BLEND);
		if (glfn.hasSeparateBlendEq) glfn.glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
		if (glfn.hasSeparateBlend)
			glfn.glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
		else
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		glDisable(GL_BLEND);
	}

	glfn.glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, gMatMapTex);
	glfn.glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, gPhysLutTex);
	glfn.glActiveTexture(GL_TEXTURE2);
	glBindTexture(GL_TEXTURE_2D_ARRAY, gTileArrayTex);
	glfn.glActiveTexture(GL_TEXTURE3);
	glBindTexture(GL_TEXTURE_2D, gLightMapTex);
	glfn.glActiveTexture(GL_TEXTURE4);
	glBindTexture(GL_TEXTURE_2D_ARRAY, gNormalArrayTex);
	glfn.glActiveTexture(GL_TEXTURE5);
	glBindTexture(GL_TEXTURE_2D_ARRAY, gDetailArrayTex);
	glfn.glActiveTexture(GL_TEXTURE6);
	glBindTexture(GL_TEXTURE_2D, gSkyTex);

	GLint vp[4] = { 0, 0, 800, 600 };
	glGetIntegerv(GL_VIEWPORT, vp);

	glfn.glUseProgram(gTerrainProg);
	if (gLocMatMap >= 0) glfn.glUniform1i(gLocMatMap, 0);
	if (gLocPhysLut >= 0) glfn.glUniform1i(gLocPhysLut, 1);
	if (gLocTileArray >= 0) glfn.glUniform1i(gLocTileArray, 2);
	if (gLocLightMap >= 0) glfn.glUniform1i(gLocLightMap, 3);
	if (gLocNormalArray >= 0) glfn.glUniform1i(gLocNormalArray, 4);
	if (gLocDetailArray >= 0) glfn.glUniform1i(gLocDetailArray, 5);
	if (gLocSkyTex >= 0) glfn.glUniform1i(gLocSkyTex, 6);
	if (gLocMode >= 0) glfn.glUniform1i(gLocMode, gMode);
	if (gLocHasTileArray >= 0) glfn.glUniform1i(gLocHasTileArray, gHasTileArray ? 1 : 0);
	if (gLocHasNormalArray >= 0) glfn.glUniform1i(gLocHasNormalArray, gHasNormalArray ? 1 : 0);
	if (gLocHasDetailArray >= 0) glfn.glUniform1i(gLocHasDetailArray, gHasDetailArray ? 1 : 0);
	if (gLocHasSkyTex >= 0) glfn.glUniform1i(gLocHasSkyTex, gHasSkyTex ? 1 : 0);
	if (gLocTileSliceCount >= 0) glfn.glUniform1i(gLocTileSliceCount, gTileSliceCount);
	if (gLocSquareSize >= 0) glfn.glUniform1f(gLocSquareSize, (float)squareSize);
	if (gLocAlpha >= 0) glfn.glUniform1f(gLocAlpha, gAlpha);
	if (gLocShowGrid >= 0) glfn.glUniform1i(gLocShowGrid, gShowGrid ? 1 : 0);
	if (gLocHazeColor >= 0) glfn.glUniform3f(gLocHazeColor, hazeRgb[0], hazeRgb[1], hazeRgb[2]);
	if (gLocStockSky >= 0) glfn.glUniform1f(gLocStockSky, gStockSky);
	if (gLocDetailStrength >= 0) glfn.glUniform1f(gLocDetailStrength, gDetailStrength);
	if (gLocNormalStrength >= 0) glfn.glUniform1f(gLocNormalStrength, gNormalStrength);
	if (gLocLightingStrength >= 0) glfn.glUniform1f(gLocLightingStrength, gLightingStrength);
	if (gLocSunDir >= 0) glfn.glUniform3f(gLocSunDir, effSunNow[0], effSunNow[1], effSunNow[2]);
	if (gLocSkySunMul >= 0) glfn.glUniform3f(gLocSkySunMul, gSkyLightSunMul[0], gSkyLightSunMul[1], gSkyLightSunMul[2]);
	if (gLocSkyAmbMul >= 0) glfn.glUniform3f(gLocSkyAmbMul, gSkyLightAmbMul[0], gSkyLightAmbMul[1], gSkyLightAmbMul[2]);
	if (gLocViewportOrigin >= 0) glfn.glUniform2f(gLocViewportOrigin, (float)vp[0], (float)vp[1]);
	if (gLocViewportSize >= 0) glfn.glUniform2f(gLocViewportSize, (float)vp[2], (float)vp[3]);
	// Read Tribes 1.40 live [hazeDistance, visibleDistance] from TerrainRenderState
	// (+0x59e0=visibleDist, +0x59e4=hazeDist, +0x59e8=1/(visibleDist-hazeDist)) with self-verification.
	float trsVisDist = 0.0f, trsHazeDist = 0.0f;
	{
		const float vd = *(const float*)(trs + 0x59e0);
		const float hd = *(const float*)(trs + 0x59e4);
		const float invSpan = *(const float*)(trs + 0x59e8);
		if (isfinite(vd) && isfinite(hd) && isfinite(invSpan) &&
			vd > 20.0f && vd < 100000.0f && hd >= 0.0f && vd > hd + 1.0f &&
			fabsf(invSpan * (vd - hd) - 1.0f) < 0.02f) {
			trsVisDist = vd;
			trsHazeDist = hd;
		}
	}

	gLastTrsHazeDist = trsHazeDist;
	gLastTrsVisDist = trsVisDist;
	if (gLocSkyBlend >= 0) glfn.glUniform1f(gLocSkyBlend, gSkyBlend);
	if (gLocSkyClamp >= 0) glfn.glUniform1i(gLocSkyClamp, gSkyClamp ? 1 : 0);
	if (gLocAtmoFog >= 0) glfn.glUniform1f(gLocAtmoFog, gAtmoFog);
	if (gLocHazeDist >= 0) glfn.glUniform1f(gLocHazeDist, trsHazeDist);
	if (gLocVisDist >= 0) glfn.glUniform1f(gLocVisDist, trsVisDist);
	if (gLocOcclusionStrength >= 0) glfn.glUniform1f(gLocOcclusionStrength, gOcclusionStrength);
	if (gLocSkyAmbient >= 0) glfn.glUniform1f(gLocSkyAmbient, gSkyAmbient);
	if (gLocFacetStrength >= 0) glfn.glUniform1f(gLocFacetStrength, gFacetStrength);
	if (gLocEdgeStrength >= 0) glfn.glUniform1f(gLocEdgeStrength, gEdgeStrength);
	if (gLocPolyGridStrength >= 0) glfn.glUniform1f(gLocPolyGridStrength, gPolyGridStrength);
	if (gLocPicmip >= 0) glfn.glUniform1f(gLocPicmip, gPicmip);
	if (gLocSaturation >= 0) glfn.glUniform1f(gLocSaturation, gSaturation);
	if (gLocShadowLift >= 0) glfn.glUniform1f(gLocShadowLift, gShadowLift);
	{ // the point lights the engine's terrain render just gathered (0x00576d80): count at +0x592c, at most 31
		int n = *(const int*)(trs + 0x592c);
		n = glfn.glUniform4fv && n > 0 ? (std::min)(n, 31) : 0;
		float pos[31 * 4], col[31 * 4];
		for (int i = 0; i < n; ++i) {
			const float* l = TERRAIN_LIGHTS + i * 9; // x, y, z, radius, radius^2, r, g, b, camera distance^2
			pos[i * 4] = l[0]; pos[i * 4 + 1] = l[1]; pos[i * 4 + 2] = l[2]; pos[i * 4 + 3] = (std::max)(l[4], 1e-6f);
			col[i * 4] = l[5]; col[i * 4 + 1] = l[6]; col[i * 4 + 2] = l[7]; col[i * 4 + 3] = 0.0f;
		}
		if (gLocDynCount >= 0) glfn.glUniform1i(gLocDynCount, n);
		if (n > 0 && gLocDynPos >= 0) glfn.glUniform4fv(gLocDynPos, n, pos);
		if (n > 0 && gLocDynCol >= 0) glfn.glUniform4fv(gLocDynCol, n, col);
		// Their light on the ground blooms like an effect: bloom.csv row "lights", listed once one is seen.
		const float k = n > 0 && gMode == 5 && gBloom > 0.0f ? fxBloomStrength("lights", 6) : 0.0f;
		if (k > 0.0f) {
			noteSeenEffect("lights", 6);
			gGlowSeen = true;
		}
		if (gLocDynBloom >= 0) glfn.glUniform1f(gLocDynBloom, k);
	}

	// Far terrain dissolves into what is behind it: the haze bank snapshot when there is one, else the sky.
	GLint prevTex7 = 0, prevSampler7 = 0;
	if (gSceneValid) {
		glfn.glActiveTexture(GL_TEXTURE7);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex7);
		glBindTexture(GL_TEXTURE_2D, TEX_ID_SCENE);
		if (glfn.hasSamplers) { glGetIntegerv(GL_SAMPLER_BINDING, &prevSampler7); if (prevSampler7) glfn.glBindSampler(7, 0); }
	}
	glfn.glUniform1i(gLocSceneTex, gSceneValid ? 7 : 6);
	GLint prevTex8 = 0, prevSampler8 = 0;
	if (mapNormals) {
		glfn.glActiveTexture(GL_TEXTURE8);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex8);
		glBindTexture(GL_TEXTURE_2D, TEX_ID_MAPNORMALS);
		if (glfn.hasSamplers) { glGetIntegerv(GL_SAMPLER_BINDING, &prevSampler8); if (prevSampler8) glfn.glBindSampler(8, 0); }
	}
	if (gLocMapNormals >= 0) glfn.glUniform1i(gLocMapNormals, 8);
	if (gLocHasMapNormals >= 0) glfn.glUniform1i(gLocHasMapNormals, mapNormals ? 1 : 0);
	GLint prevTex9 = 0, prevSampler9 = 0;
	if (hillShadowOn) {
		glfn.glActiveTexture(GL_TEXTURE9);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex9);
		glBindTexture(GL_TEXTURE_2D, TEX_ID_HILLSHADOW);
		if (glfn.hasSamplers) { glGetIntegerv(GL_SAMPLER_BINDING, &prevSampler9); if (prevSampler9) glfn.glBindSampler(9, 0); }
	}
	if (gLocHillShadowTex >= 0) glfn.glUniform1i(gLocHillShadowTex, 9);
	if (gLocHasHillShadow >= 0) glfn.glUniform1i(gLocHasHillShadow, hillShadowOn ? 1 : 0);
	if (gLocHillShadow >= 0) glfn.glUniform1f(gLocHillShadow, hillShadowOn ? gHillShadow : 0.0f);
	moveWet();
	WetGround wet;
	wet.begin(gWetTerrain, gViewRot, gViewPos);

	glfn.glBindVertexArray(gVao);
	glfn.glBindBuffer(GL_ARRAY_BUFFER, gVbo);
	const size_t needed = gVerts.size();
	if (needed > gVboCapacityVerts) {
		gVboCapacityVerts = (std::max)(needed, gVboCapacityVerts * 2 + 4096);
	}
	glfn.glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(gVboCapacityVerts * sizeof(DiagVert)), NULL, GL_STREAM_DRAW);
	glfn.glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)(needed * sizeof(DiagVert)), gVerts.data());
	if (useIndexed) {
		glfn.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gEbo);
		const size_t neededIdx = gIndices.size();
		if (neededIdx > gEboCapacityIndices) {
			gEboCapacityIndices = (std::max)(neededIdx, gEboCapacityIndices * 2 + 8192);
		}
		glfn.glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(gEboCapacityIndices * sizeof(uint16_t)), NULL, GL_STREAM_DRAW);
		glfn.glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, 0, (GLsizeiptr)(neededIdx * sizeof(uint16_t)), gIndices.data());
	}
	const GLsizei corners = (GLsizei)(useIndexed ? gIndices.size() : needed);
	if (gTerrainUnseen) {
		if (prevCull) glEnable(GL_CULL_FACE);
		layTerrainDepth(corners, useIndexed, prevStencil != 0);
		glDisable(GL_CULL_FACE);
		GPU_MARK("terrain depth");
	}
	if (useIndexed) glDrawElements(GL_TRIANGLES, corners, GL_UNSIGNED_SHORT, NULL);
	else glDrawArrays(GL_TRIANGLES, 0, corners);

	if (gSceneValid) {
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex7);
		if (prevSampler7) glfn.glBindSampler(7, (GLuint)prevSampler7);
	}
	if (mapNormals) {
		glfn.glActiveTexture(GL_TEXTURE8);
		glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex8);
		if (prevSampler8) glfn.glBindSampler(8, (GLuint)prevSampler8);
		if (gLocHasMapNormals >= 0) glfn.glUniform1i(gLocHasMapNormals, 0); // drawMist reuses the program
	}
	if (hillShadowOn) {
		glfn.glActiveTexture(GL_TEXTURE9);
		glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex9);
		if (prevSampler9) glfn.glBindSampler(9, (GLuint)prevSampler9);
		if (gLocHasHillShadow >= 0) glfn.glUniform1i(gLocHasHillShadow, 0);
	}
	wet.end();
	prepareMist(block, tm[11], (gMode == 5 && gHasSkyTex) ? trsVisDist : 0.0f);

	glPopMatrix();

	// Restore OpenGL state cleanly.
	glfn.glBindVertexArray((GLuint)prevVao);
	glfn.glBindBuffer(GL_ARRAY_BUFFER, (GLuint)prevArrayBuf);
	glfn.glUseProgram((GLuint)prevProgram);
	glfn.glActiveTexture(GL_TEXTURE6);
	glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex6);
	glfn.glActiveTexture(GL_TEXTURE5);
	glBindTexture(GL_TEXTURE_2D_ARRAY, (GLuint)prevTex5Arr);
	glfn.glActiveTexture(GL_TEXTURE4);
	glBindTexture(GL_TEXTURE_2D_ARRAY, (GLuint)prevTex4Arr);
	glfn.glActiveTexture(GL_TEXTURE3);
	glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex3);
	glfn.glActiveTexture(GL_TEXTURE2);
	glBindTexture(GL_TEXTURE_2D_ARRAY, (GLuint)prevTex2Arr);
	glfn.glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex1);
	glfn.glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex0);
	if (glfn.hasSamplers) {
		for (int u = 0; u < 7; ++u) {
			if (prevSamplers[u]) glfn.glBindSampler((GLuint)u, (GLuint)prevSamplers[u]);
		}
	}
	glfn.glActiveTexture((GLenum)prevActiveTex);
	glMatrixMode((GLenum)prevMatrixMode);
	glPolygonMode(GL_FRONT, (GLenum)prevPolyMode[0]);
	glPolygonMode(GL_BACK, (GLenum)prevPolyMode[1]);
	if (prevPolyOffset) glEnable(GL_POLYGON_OFFSET_FILL); else glDisable(GL_POLYGON_OFFSET_FILL);
	glPolygonOffset(prevOffsetFactor, prevOffsetUnits);
	if (prevDepthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
	glDepthFunc((GLenum)prevDepthFunc);
	glDepthMask(prevDepthMask);
	if (prevCull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
	if (prevStencil) glEnable(GL_STENCIL_TEST); else glDisable(GL_STENCIL_TEST);
	glColorMask(prevColorMask[0], prevColorMask[1], prevColorMask[2], prevColorMask[3]);
	if (prevLogicOp) glEnable(GL_COLOR_LOGIC_OP); else glDisable(GL_COLOR_LOGIC_OP);
	if (prevPolyStipple) glEnable(GL_POLYGON_STIPPLE); else glDisable(GL_POLYGON_STIPPLE);
	if (prevBlend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
	if (glfn.hasSeparateBlend)
		glfn.glBlendFuncSeparate((GLenum)prevBlendSrcRgb, (GLenum)prevBlendDstRgb,
			(GLenum)prevBlendSrcAlpha, (GLenum)prevBlendDstAlpha);
	else
		glBlendFunc((GLenum)prevBlendSrcRgb, (GLenum)prevBlendDstRgb);
	if (glfn.hasSeparateBlendEq)
		glfn.glBlendEquationSeparate((GLenum)prevBlendEqRgb, (GLenum)prevBlendEqAlpha);
	if (prevAlphaTest) glEnable(GL_ALPHA_TEST); else glDisable(GL_ALPHA_TEST);
	if (prevFog) glEnable(GL_FOG); else glDisable(GL_FOG);
	if (prevLighting) glEnable(GL_LIGHTING); else glDisable(GL_LIGHTING);

	GPU_MARK("terrain");
	gTerrainCovered = gMode == 5;
	QueryPerformanceCounter(&t1);
	gStats.lastRenderMs = (freq.QuadPart > 0)
		? ((double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart)
		: 0.0;
}

// ---------------------------------------------------------------------------------------
// Structure fog: binds gStructProg around one stock interior draw. Only the program and unit 6 are held
// across that draw. The engine caches its active unit, so each half restores the unit it found.
struct StructFogState { GLint program, tex6, sampler6, tex7, sampler7; bool relief; WetGround wet; };

// The engine's camera matrix at +0x70: flags, then its right, forward and up in the world, then its place. Laid out like
// gViewRot and gViewPos.
static void takeCamera(const char* camera, float* rot, float* pos) {
	const float* const at = (const float*)(camera + 0x74);
	for (int c = 0; c < 3; ++c) {
		rot[c * 3] = at[c];
		rot[c * 3 + 1] = at[6 + c];
		rot[c * 3 + 2] = -at[3 + c];
		pos[c] = at[9 + c];
	}
}

// The structure program's bloom mark: whether this building may mark at all, and whether the uniform is on now.
static int gStructMarkable = 0, gStructBloomOut = 0; // uBloomOut's values

// A bloom mark is written as the fragment's alpha, so only where alpha lands as is: no alpha test, alpha writes on,
// blend off or replacing (a translucent material would read the mark as its opacity).
static bool bloomMarkAllowed() {
	if (glIsEnabled(GL_ALPHA_TEST)) return false;
	GLboolean mask[4] = {};
	glGetBooleanv(GL_COLOR_WRITEMASK, mask);
	GLint src = GL_ONE, dst = GL_ZERO;
	if (glIsEnabled(GL_BLEND)) {
		glGetIntegerv(GL_BLEND_SRC_ALPHA, &src);
		glGetIntegerv(GL_BLEND_DST_ALPHA, &dst);
	}
	return mask[3] && src == GL_ONE && dst == GL_ZERO;
}

// Per building batch, with the structure program bound: follows the material state the engine set for this batch.
static void updateStructBloomMark() {
	const int on = gStructMarkable && bloomMarkAllowed() ? gStructMarkable : 0;
	if (on == gStructBloomOut) return;
	gStructBloomOut = on;
	glfn.glUniform1f(gLocStructBloomOut, (float)on);
}

// fogSync: the world haze sync is live, so fog may turn to sky. relief: a swapped building texture may be drawn (each
// batch then says so with setBatchMaster); the program also runs without a sky snapshot, with fog left at the engine's
// own colour.
// shape: one shape batch with gShapeProg instead; hazed: the batch carries the engine's haze layer.
// lightMode: -1 auto (tests), 0 unlit passthrough, 1 per-pixel GL lighting, 2 stock vertex GL lighting.
static bool beginStructureFog(const char* surface, StructFogState& st, bool fogSync = true, bool relief = false,
	bool shape = false, bool hazed = false, int lightMode = -1, int lightMask = 0) {
	relief = relief && (gBldRelief > 0.0f || (!shape && (gBldGlow > 0.0f || gAntiTile)));
	if (!gGlReady || !(shape ? gShapeProg : gStructProg) || wglGetCurrentContext() != gLastContext) return false;
	if (shape && lightMode < 0) {
		if (glIsEnabled(GL_LIGHTING)) {
			lightMode = 2;
			lightMask = 0;
			for (int i = 0; i < 8; ++i) {
				if (glIsEnabled(GL_LIGHT0 + i)) lightMask |= (1 << i);
			}
		} else {
			lightMode = 0;
		}
	}
	const float hazeDist = *(const float*)(surface + 0x28);
	const float visDist = *(const float*)(surface + 0x2c);
	const float* haze = (const float*)(surface + 0x30);
	if (!isfinite(hazeDist) || !isfinite(visDist) || hazeDist < 0.0f || visDist > 100000.0f ||
		visDist < hazeDist + 1.0f || !isfinite(haze[0]) || !isfinite(haze[1]) || !isfinite(haze[2])) return false;
	// The terrain pass takes the snapshot; with no terrain drawn for 250 ms it is stale, so use stock fog.
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	GLint vp[4] = { 0, 0, 0, 0 };
	glGetIntegerv(GL_VIEWPORT, vp);
	const bool skyFresh = gSkyTex && gSkyBlitValid && gSkySnapFreq.QuadPart > 0 &&
		(now.QuadPart - gLastSkyBlitTick.QuadPart) * 4 <= gSkySnapFreq.QuadPart &&
		vp[2] == gLastSkyVp[0] && vp[3] == gLastSkyVp[1];
	const bool sky = fogSync && skyFresh;
	const bool bindSkyRefl = shape && lightMode == 1 && gShapeSpec > 0.001f && skyFresh;
	const bool skyLightOn = !shape && gSkyLightActive;
	const bool shapeLightOn = shape && lightMode == 1;
	if (!sky && !relief && !skyLightOn && !shapeLightOn) return false;

	GLint active = GL_TEXTURE0;
	st.program = st.tex6 = st.sampler6 = st.tex7 = st.sampler7 = 0;
	st.relief = gBatchRelief = relief;
	gReliefBound = 0;
	glGetIntegerv(GL_CURRENT_PROGRAM, &st.program);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
	glfn.glActiveTexture(GL_TEXTURE6);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &st.tex6);
	glBindTexture(GL_TEXTURE_2D, !(sky || bindSkyRefl || (relief && !shape && skyFresh)) ? 0 : gSceneValid ? TEX_ID_SCENE : gSkyTex);
	if (glfn.hasSamplers) {
		glGetIntegerv(GL_SAMPLER_BINDING, &st.sampler6);
		if (st.sampler6) glfn.glBindSampler(6, 0);
	}
	if (relief) {
		glfn.glActiveTexture(GL_TEXTURE7);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &st.tex7);
		if (glfn.hasSamplers) {
			glGetIntegerv(GL_SAMPLER_BINDING, &st.sampler7);
			if (st.sampler7) glfn.glBindSampler(7, 0);
		}
	}
	glfn.glActiveTexture((GLenum)active);

	const float k = 1.0f - (std::max)(0.0f, (std::min)(1.0f, gSkyBlend));
	// Sun-facing relief: the map's sun (else the terrain's fixed one) and world up, turned into the camera's space.
	const bool viewFresh = gViewTick.QuadPart && gSkySnapFreq.QuadPart > 0 &&
		(now.QuadPart - gViewTick.QuadPart) * 4 <= gSkySnapFreq.QuadPart;
	const bool sunOn = relief && gBldNormals && viewFresh;
	float sun[3];
	bool sunReal = false; // the map's own sun, not the fallback: only then are there sun highlights
	pickEffectiveSunDir(sun, sunReal);
	sunReal = sunReal && sunOn;
	const float* r = gViewRot;
	const float sunEye[3] = { r[0] * sun[0] + r[3] * sun[1] + r[6] * sun[2],
		r[1] * sun[0] + r[4] * sun[1] + r[7] * sun[2], r[2] * sun[0] + r[5] * sun[1] + r[8] * sun[2] };
	if (shape) {
		float skyTint[3] = { 1.0f, 1.0f, 1.0f };
		if (gSkyLightActive) {
			const float l = 0.299f * gSkyLightAmbMul[0] + 0.587f * gSkyLightAmbMul[1] + 0.114f * gSkyLightAmbMul[2];
			if (l > 1e-4f) {
				skyTint[0] = gSkyLightAmbMul[0] / l;
				skyTint[1] = gSkyLightAmbMul[1] / l;
				skyTint[2] = gSkyLightAmbMul[2] / l;
			}
		}
		const bool lit = lightMode == 1;
		const ShapeUniforms u = { lightMode, lightMask, sky ? 1.0f - k * k * k * k : 0.0f, relief ? gBldRelief : 0.0f, (float)gBldDebug,
			hazed ? 1.0f : 0.0f, { (float)vp[0], (float)vp[1], (float)vp[2], (float)vp[3] }, { sunEye[0], sunEye[1], sunEye[2] },
			{ r[6], r[7], r[8] }, sunOn ? 1.0f : 0.0f, sunReal ? 1.0f : 0.0f, gBldShine, lit && viewFresh ? gShapeSkyFill : 0.0f,
			{ skyTint[0], skyTint[1], skyTint[2] }, lit ? gShapeSpec : 0.0f, bindSkyRefl && viewFresh ? 1.0f : 0.0f,
			lit && viewFresh ? gShapeRim : 0.0f };
		glfn.glUseProgram(gShapeProg);
		if (memcmp(&u, &gShapeSent, sizeof(u)) == 0) return true;
		gShapeSent = u;
		glfn.glUniform1f(gLocShapeSkyWeight, u.skyWeight);
		glfn.glUniform1f(gLocShapeRelief, u.relief);
		glfn.glUniform1f(gLocShapeDebug, u.debug);
		glfn.glUniform1f(gLocShapeHasHaze, u.hazed);
		glfn.glUniform2f(gLocShapeVpOrigin, u.vp[0], u.vp[1]);
		glfn.glUniform2f(gLocShapeVpSize, u.vp[2], u.vp[3]);
		glfn.glUniform3f(gLocShapeSunEye, u.sun[0], u.sun[1], u.sun[2]);
		glfn.glUniform3f(gLocShapeUpEye, u.up[0], u.up[1], u.up[2]);
		glfn.glUniform1f(gLocShapeSunOn, u.sunOn);
		glfn.glUniform1f(gLocShapeSunReal, u.sunReal);
		glfn.glUniform1f(gLocShapeShine, u.shine);
		if (gLocShapeLightMode >= 0) glfn.glUniform1i(gLocShapeLightMode, u.lightMode);
		if (gLocShapeLightMask >= 0) glfn.glUniform1i(gLocShapeLightMask, u.lightMask);
		if (gLocShapeSkyFill >= 0) glfn.glUniform1f(gLocShapeSkyFill, u.skyFill);
		if (gLocShapeSkyAmbTint >= 0) glfn.glUniform3f(gLocShapeSkyAmbTint, u.skyTint[0], u.skyTint[1], u.skyTint[2]);
		if (gLocShapeSpec >= 0) glfn.glUniform1f(gLocShapeSpec, u.spec);
		if (gLocShapeSkyRefl >= 0) glfn.glUniform1f(gLocShapeSkyRefl, u.skyRefl);
		if (gLocShapeRim >= 0) glfn.glUniform1f(gLocShapeRim, u.rim);
		return true;
	}
	glfn.glUseProgram(gStructProg);
	glfn.glUniform1f(gLocStructHazeDist, hazeDist);
	glfn.glUniform1f(gLocStructVisDist, visDist);
	glfn.glUniform3f(gLocStructHazeColor, haze[0], haze[1], haze[2]);
	glfn.glUniform1f(gLocStructSkyWeight, sky ? 1.0f - k * k * k * k : 0.0f); // same blend as the terrain's far layer
	glfn.glUniform1f(gLocStructReliefStrength, relief ? gBldRelief : 0.0f);
	glfn.glUniform1f(gLocStructGlowStrength, relief ? gBldGlow : 0.0f);
	glfn.glUniform1f(gLocStructBldDebug, (float)gBldDebug);
	glfn.glUniform1f(gLocStructSunReal, sunReal ? 1.0f : 0.0f);
	glfn.glUniform1f(gLocStructShine, gBldShine);
	// Bloom mark only where alpha is written as is. The state here is what the previous draw left: the engine sets
	// each material's blend and alpha test just before its batch, so the flush hook checks again per batch.
	gStructMarkable = relief ? (gBloom > 0.0f ? 1 : 0) + (reflectWanted() ? 2 : 0) : 0;
	gStructBloomOut = gStructMarkable && bloomMarkAllowed() ? gStructMarkable : 0;
	glfn.glUniform1f(gLocStructBloomOut, (float)gStructBloomOut);
	glfn.glUniform1f(gLocStructLamps, gBldLamps ? 1.0f : 0.0f);
	if (gLocStructSkySunMul >= 0) glfn.glUniform3f(gLocStructSkySunMul, gSkyLightSunMul[0], gSkyLightSunMul[1], gSkyLightSunMul[2]);
	if (gLocStructSkyAmbMul >= 0) glfn.glUniform3f(gLocStructSkyAmbMul, gSkyLightAmbMul[0], gSkyLightAmbMul[1], gSkyLightAmbMul[2]);
	glfn.glUniform3f(gLocStructSunEye, sunEye[0], sunEye[1], sunEye[2]);
	glfn.glUniform3f(gLocStructUpEye, r[6], r[7], r[8]);
	glfn.glUniform1f(gLocStructSunOn, sunOn ? 1.0f : 0.0f);
	glfn.glUniform1f(gLocStructAtSeed, gAtSeed);
	glfn.glUniform2f(gLocStructVpOrigin, (float)vp[0], (float)vp[1]);
	glfn.glUniform2f(gLocStructVpSize, (float)vp[2], (float)vp[3]);
	st.wet.begin(gWetStruct, gBldRot, gBldPos);
	glfn.glActiveTexture((GLenum)active);
	return true;
}

static void endStructureFog(StructFogState& st) {
	GLint active = GL_TEXTURE0;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
	st.wet.end();
	glfn.glActiveTexture(GL_TEXTURE6);
	glBindTexture(GL_TEXTURE_2D, (GLuint)st.tex6);
	if (st.sampler6) glfn.glBindSampler(6, (GLuint)st.sampler6);
	if (st.relief) {
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D, (GLuint)st.tex7);
		if (st.sampler7) glfn.glBindSampler(7, (GLuint)st.sampler7);
	}
	glfn.glActiveTexture((GLenum)active);
	glfn.glUseProgram((GLuint)st.program);
}

// Gives the structure program each wall's own part of the lightmap sheet for one building batch. The engine
// (0x004f8840) appends every wall's vertices in one run and its triangles as a fan from the run's first vertex.
// idx, verts and uvs as in hookSurfaceFlush; the lightmap is the second layer. True: endLightBox after the draw.
static std::vector<float> gLightBox;

static bool beginLightBox(int prim, const int* idx, const int* verts, const int* uvs) {
	const int n = verts[0];
	if (!gBldLamps || !(gBldShine > 0.0f) || prim != 4 || n <= 0 || uvs[5] != n || !glfn.glVertexAttribPointer ||
		!glfn.glEnableVertexAttribArray || !glfn.glDisableVertexAttribArray || !glfn.glVertexAttrib4f) return false;
	const int* tri = (const int*)idx[4];
	const float* uv = (const float*)uvs[9];
	gLightBox.assign((size_t)n * 4, 0.0f);
	for (int t = 0; t + 2 < idx[0];) {
		const int first = tri[t];
		int last = first;
		for (; t + 2 < idx[0] && tri[t] == first; t += 3) last = (std::max)(last, tri[t + 2]);
		if (first < 0 || last >= n) return false;
		float box[4] = { uv[first * 2], uv[first * 2 + 1], uv[first * 2], uv[first * 2 + 1] };
		for (int i = first; i <= last; ++i) {
			for (int k = 0; k < 2; ++k) {
				box[k] = (std::min)(box[k], uv[i * 2 + k]);
				box[k + 2] = (std::max)(box[k + 2], uv[i * 2 + k]);
			}
		}
		for (int i = first; i <= last; ++i) memcpy(&gLightBox[(size_t)i * 4], box, sizeof(box));
	}
	glfn.glVertexAttribPointer(7, 4, GL_FLOAT, GL_FALSE, 0, gLightBox.data());
	glfn.glEnableVertexAttribArray(7);
	return true;
}

static void endLightBox() {
	glfn.glDisableVertexAttribArray(7);
	glfn.glVertexAttrib4f(7, 0.0f, 0.0f, 0.0f, 1.0f); // an array draw leaves the current value undefined
}

// ---------------------------------------------------------------------------------------
// Building remaster: draws remastered pictures in place of the engine's own building textures, which stay as they are:
// hookSurfaceFlush gives the stock draw the name of ours. Files: plugins\TangerineTrees\buildings\<name>.png (master)
// and <name>.ref.png (the in-game original it replaces, used to recognise it), plus optional <name>.ref2.png ..
// ref9.png for other copies the engine makes of the same texture (Broadside loads cold_32b twice).
// 1.40's TextureCache (FUN_00426ba0) appends every name it creates to an array (count +0x08, names +0x18, cache at
// Surface+0x2e4); its flush (FUN_00427050) deletes them all and bumps a generation counter. So one int read per
// frame tells when its names are dead, and only names added since the last frame are inspected.
static const volatile int* gTexGeneration = (const volatile int*)0x006c7354;
static const char* gBldSurface = NULL; // OpenGL::Surface, taken from the interior hook
static bool gBldSupported = false;     // the engine code above matches 1.40
static bool gBldEnabled = true;        // TangerineTrees::SetBuildings
static int gBldPack = -1;              // TangerineTrees::SetTexturePacking: BC7, a quarter of the graphics memory. -1: by the card
static bool gBldSmall = false;         // the Fast preset: pictures of more than gBldMost pixels a side come at half their size
static int gBldMost = 1024;            // or less (a few 2048 ones took 40% of the memory). Not const for the tests
static int gBldForm = 0;               // how the loaded pictures were made (packing, gBldSmall): another way loads them anew
// Unless the player says otherwise, for cards with 4 GB or less: unpacked, an evening on a full server takes 3.3 GB of it.
static bool packing() { return gBldPack < 0 ? gCardMb > 0 && gCardMb <= 4096 : gBldPack > 0; }
static bool gBldNoRelief = false;      // a relief was left out, since nothing used it
static unsigned gStructDraws[2] = {};  // interior draws without / with the structure shader, since the last Info
static unsigned gShapeDraws[2] = {};   // shape batches without / with the shape shader, since the last Info
static unsigned gShapeLitDraws = 0;    // shape batches lit per-pixel (uLightMode == 1), since the last Info
static unsigned gFieldDraws = 0;       // force field batches marked for bloom, since the last Info
static GLint gFieldBlend[2] = {};      // the last marked batch's colour blend factors
static unsigned gFxDraws = 0;          // effect batches marked for bloom, since the last Info
static char gFxSeen[24][24] = {};      // effect model names met, for Info; first character '*' when it glows
static int gFxSeenCount = 0;

// Force fields glow: while one draws, only the alpha blend factors change, to ZERO, ZERO, so every pixel it covers
// leaves alpha 0, the bloom pass's full mark; its colour blends as stock. Nothing changes when bloom is off or alpha
// is not written. endFieldMark puts back the factors read here.
// cover (effects: beams, trails, explosions, jets): a blended batch marks by its coverage instead, alpha times
// (1 - source alpha), so a quad's clear texels leave the mark as it was; an unblended one is blended ONE, ZERO and marks
// fully; one that darkens (source factor ZERO) is not marked.
// k (bloom.csv strength): below 1 the source alpha factor is CONSTANT_ALPHA with the blend colour's alpha at
// 0.7 * (1 - k), so a fully covering texel leaves that mark instead of 0; 0 marks nothing. Without cover it is the
// destination's factor instead, so the field's own alpha does not change the strength.
struct FieldMarkState { GLint src, dst, srcA, dstA; GLboolean blend; bool constant; GLfloat color[4]; };
static bool beginFieldMark(FieldMarkState& st, bool cover = false, float k = 1.0f) {
	GLboolean mask[4] = {};
	glGetBooleanv(GL_COLOR_WRITEMASK, mask);
	if (gBloom <= 0.0f || !glfn.hasSeparateBlend || !mask[3] || k <= 0.0f) return false;
	st.blend = glIsEnabled(GL_BLEND);
	if (!st.blend && !cover) return false;
	glGetIntegerv(GL_BLEND_SRC_RGB, &st.src);
	glGetIntegerv(GL_BLEND_DST_RGB, &st.dst);
	glGetIntegerv(GL_BLEND_SRC_ALPHA, &st.srcA);
	glGetIntegerv(GL_BLEND_DST_ALPHA, &st.dstA);
	if (st.blend && cover && st.src == GL_ZERO) return false;
	st.constant = k < 1.0f && glfn.glBlendColor;
	const GLenum markA = st.constant ? GL_CONSTANT_ALPHA : GL_ZERO, srcA = cover ? markA : GL_ZERO;
	if (st.constant) {
		glGetFloatv(GL_BLEND_COLOR, st.color);
		glfn.glBlendColor(st.color[0], st.color[1], st.color[2], 0.7f * (1.0f - k));
	}
	if (!st.blend) {
		glEnable(GL_BLEND);
		glfn.glBlendFuncSeparate(GL_ONE, GL_ZERO, srcA, GL_ZERO);
	} else {
		glfn.glBlendFuncSeparate(st.src, st.dst, srcA, cover ? GL_ONE_MINUS_SRC_ALPHA : markA);
	}
	gGlowSeen = true;
	if (cover) {
		++gFxDraws;
	} else {
		gFieldBlend[0] = st.src;
		gFieldBlend[1] = st.dst;
		++gFieldDraws;
	}
	return true;
}
static void endFieldMark(const FieldMarkState& st) {
	glfn.glBlendFuncSeparate(st.src, st.dst, st.srcA, st.dstA);
	if (!st.blend) glDisable(GL_BLEND);
	if (st.constant) glfn.glBlendColor(st.color[0], st.color[1], st.color[2], st.color[3]);
}

// bloom.csv rows, for effects: model file names (no folder or ".dts") and the names of the effects without a model,
// FX_HOOKS[].name. Read with the building list; unlisted effects bloom fully.
static std::vector<std::pair<std::string, float>> gFxBloom;
static float fxBloomStrength(const char* name, size_t n) {
	for (const auto& row : gFxBloom)
		if (row.first.size() == n && _strnicmp(row.first.c_str(), name, n) == 0) return row.second;
	return 1.0f;
}

// The most force field walls bloom on a map. MirageLT stacks 572 of them: the marks add up, and the see-through walls
// turn white at 1% as at 25%, so they stay off there.
static float wallBloomMost(const char* map) {
	return map && _stricmp(map, "MirageLT") == 0 ? 0.0f : 1.0f;
}
static float gWallBloomMost = 1.0f; // this map's, read each tick

// The stock models drawn whole as glowing effects: explosions, projectiles and their trails, jet flames, shield hits.
// Smoke, dust, steam, shells and grenades are left out. Matched on the model's file name, without folder or ".dts".
static const char* const GLOW_SHAPES[] = {
	"bluex", "chainspk", "discb", "enbolt", "enex", "fiery", "flash_large", "flash_medium", "flash_small", "fusionbolt",
	"fusionex", "hflame", "laserhit", "lflame", "mflame", "mortarex", "plasmabolt", "plasmaex", "plasmatrail",
	"plastrail", "pulse", "shield", "shield_large", "shield_medium", "shockwave", "shockwave_large", "shotgunbolt",
	"shotgunex", "tumult_large", "tumult_medium", "tumult_small", "zap", "zap_5",
};
// The model's name without folder or ".dts": base and n.
static void shapeBaseName(const char* path, const char*& base, size_t& n) {
	base = path;
	for (const char* p = path; *p; ++p)
		if (*p == '/' || *p == '\\') base = p + 1;
	n = strlen(base);
	if (n > 4 && _stricmp(base + n - 4, ".dts") == 0) n -= 4;
}
static bool glowShapeName(const char* path) {
	const char* base;
	size_t n;
	shapeBaseName(path, base, n);
	for (const char* g : GLOW_SHAPES)
		if (strlen(g) == n && _strnicmp(base, g, n) == 0) return true;
	return false;
}

// Only the references of every master stay loaded. Tribes has a 2 GB address space and all 170 decoded masters took
// 820 MB of it, which starved the terrain's own decode (it crashed AntHill). A master is decoded on a worker thread
// when the map uses it, and its pixels are freed as soon as the graphics card has them.
static const int BLD_PRINT = 8;
// An in-game original as grey floats, zero mean, unit length. All 860 took 42 MB of the 2 GB, and comparing a new
// texture with every one of its size took milliseconds, so the picture waits in a bank and its fingerprint decides first.
struct BldRef { float print[BLD_PRINT * BLD_PRINT]; PixelBank grey; };
struct BldMaster {
	std::string name;
	int rw = 0, rh = 0, mw = 0, mh = 0;
	std::vector<BldRef> refs;               // in-game originals (rw x rh)
	// Decoded only when the map uses it, in BldDecode::out:
	double sum[3] = {};                     // colour sums of the master box-averaged to rw x rh, for the colour fit
	std::vector<std::vector<uint8_t>> mips; // master mip chain, RGBA
	bool packed = false;                    // mips are BC7 blocks
	std::vector<uint8_t> relief;            // BLD_RELIEF square and its mip chain: RG = the slope of its brightness, as
	                                        // height, and BA = its masks if it has any
	GLuint reliefTex = 0;                   // the same on the graphics card, as long as one of its pictures is
	bool glow = false;                      // relief BA hold a glow mask
	bool glowWhole = false;                 // the mask covers the whole texture (a screen): models bloom it too
	bool glass = false;                     // relief B holds a glass mask (name_glass.png)
	bool antiTile = false;                  // listed in antitile.csv: frame x, y, lock x, y, turns in at
	float at[5] = {};
	uint8_t mat = 0;                        // materials.csv: metal * 16 + roughness, each 0..15 (0 = not listed)
	uint8_t bloomDim = 0;                   // bloom.csv: (1 - strength) * 100, so 0 = full bloom (not listed)
	bool failed = false;                    // it did not decode or fit on the card: not asked for again on this map
	bool clear = false;                     // see-through (an effect): its reference has alpha below 255, so it is
	                                        // matched by colour times alpha and drawn with its own alpha, no relief
};
static const int BLD_RELIEF = 512;
// A master's picture on the graphics card. The engine's textures that match it stay as they are, and are drawn with this
// one in their place; those of the same picture, colours and edges share it.
struct BldSwap {
	int master;
	double sum[3]; // the engine texture's colour sums, which the picture is fitted to
	GLint edge[3]; // its wrap modes and magnification filter
	GLuint tex;
	size_t bytes;  // on the graphics card
	bool ready;    // all of it is there: drawn from now on
	bool used;     // a texture of this map has matched it
	bool seen;     // one was drawn with the engine's picture meanwhile: its turn comes first
};
// An engine texture on its way back from the graphics card, to be compared with the references. Read straight into
// memory, it made the game wait for all the work the card still had, up to 146 ms. It goes into a buffer instead, which
// is looked at once the fence behind it has passed.
struct BldRead { GLuint name; GLint w, h; GLuint buf; GLsync fence; };
// Object lights (name.light.png, the stock frame): blinkers and dot lights whose whole texture is the light. The engine
// binds each frame of a blink as its own texture, so a light found by the scan blooms by its bound frame: the "off"
// frame (all clear) not at all, a dim one less. Its strength is the frame's brightness where it covers, times bloom.csv.
// A frame that is only partly a lamp has a mask beside it (name_glow.png, the frame's size, white where it emits): it
// is drawn a second time for the mark alone, through the mask. The frames of one animation, name~0.light.png and on,
// share one name, and so one strength.
struct BldLight { std::string name; int w = 0, h = 0; std::vector<uint8_t> rgba, mask; float bright = 0.0f; }; // mask: w x h
struct BldLoad { std::string dir; std::vector<BldMaster> out; std::vector<BldLight> lights; std::vector<std::pair<std::string, float>> fxBloom; volatile LONG done; volatile LONG decoded; DWORD started; bool outOfMemory; };
// A master to decode for swap, NULL once the map that asked for it is gone; out carries name and reference size in, the
// decoded pixels out, at most `most` a side. They are fitted to the colour sums in fit, and packed if asked. Then level
// and row count the upload.
struct BldDecode { std::string dir; BldSwap* swap; double fit[3]; bool pack; int most; BldMaster out; bool ok; volatile LONG done; int level, row; };
static std::vector<BldMaster> gBldMasters;
static std::list<BldSwap> gBldSwaps;
static std::unordered_map<GLuint, BldSwap*> gSwapOf; // the engine's textures that have one, looked up for every batch
static std::vector<BldLight> gBldLights;
static std::vector<std::pair<GLuint, int>> gLightTex; // engine textures found to be lights, with their gBldLights index
static unsigned gLightDraws = 0;                         // light batches marked for bloom, since the last Info
// The light the texture tex is, NULL when it is none.
static const BldLight* lightOf(GLuint tex) {
	for (const auto& l : gLightTex) // ponytail: linear scan (a few dozen at most); a map if it shows in a profile
		if (l.first == tex && l.second < (int)gBldLights.size()) return &gBldLights[l.second];
	return NULL;
}
// The bloom strength of the light texture tex, 0 when it is not one. Its bloom.csv strength is read here, not at the
// scan, so SetBloomItem changes it live.
static float lightBloom(GLuint tex) {
	const BldLight* b = lightOf(tex);
	return b ? b->bright * fxBloomStrength(b->name.c_str(), b->name.size()) : 0.0f;
}
// How brightly a light's frame shines, 0..1, over the part that emits.
static float lightBrightness(const BldLight& l) {
	double lit = 0.0, cover = 0.0;
	for (size_t i = 0; i < l.rgba.size(); i += 4) {
		const double a = l.rgba[i + 3] * (l.mask.empty() ? 1.0 : l.mask[i / 4] / 255.0);
		lit += a * (std::max)({ l.rgba[i], l.rgba[i + 1], l.rgba[i + 2] });
		cover += a;
	}
	return cover > 0.0 ? (float)(lit / cover / 255.0) : 0.0f;
}
// The mask of light k as a texture with the mask in its alpha. The caller guards the upload state (unit 0 is active).
static void uploadLampMask(int k) {
	const BldLight& l = gBldLights[k];
	std::vector<uint8_t> px((size_t)l.w * l.h * 4, 255);
	for (size_t i = 0; i < l.mask.size(); ++i) px[i * 4 + 3] = l.mask[i];
	GLint prev = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
	glBindTexture(GL_TEXTURE_2D, TEX_ID_LAMP_MASKS + k);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, l.w, l.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
	glBindTexture(GL_TEXTURE_2D, (GLuint)prev);
}
// The light whose stock frame the w x h readback is (each channel within 8; colour ignored where both are clear).
static int matchLight(const uint8_t* live, int w, int h) {
	for (int k = 0; k < (int)gBldLights.size(); ++k) {
		const BldLight& l = gBldLights[k];
		if (l.w != w || l.h != h) continue;
		bool same = true;
		for (size_t i = 0; i < (size_t)w * h * 4 && same; i += 4) {
			if (live[i + 3] < 8 && l.rgba[i + 3] < 8) continue;
			for (int c = 0; c < 4 && same; ++c) same = abs((int)live[i + c] - (int)l.rgba[i + c]) <= 8;
		}
		if (same) return k;
	}
	return -1;
}
static BldLoad* gBldLoad = NULL;
static bool gBldLoaded = false;
static std::string gBldDir;

// Per-item bloom strengths. buildings\bloom.csv holds the defaults (shipped, and written by the Skinner). The player's
// own values live apart in plugins\TangerineTrees_bloom.csv, which no release contains, laid over the defaults and
// saved on every change (SetBloomItem, the menu's Bloom per effect screen). gFxBloom holds the result, which effects
// and lights read as they draw; the building list load replaces it, so the player's rows are laid over again then.
typedef std::vector<std::pair<std::string, float>> BloomRows;
static BloomRows gBloomDefaults;              // bloom.csv as loaded
static bool gBloomDefaultsRead = false;       // the building list loads only in Mode 5 with buildings on
static BloomRows gBloomUser;                  // the player's file
static bool gBloomUserRead = false;
static std::string gBloomUserPath;            // set by the smoke test; else plugins\TangerineTrees_bloom.csv
static std::vector<std::string> gFxSeenGlow;  // glowing effects drawn this game, the first seen last
static const char* const FX_NAMES[] = { "beam", "lightning", "repair", "trail", "tracer" }; // FX_HOOKS[].name
// Every effect that can glow: its weapon group (a key starting with '#') and its menu label. Models from the stock
// data blocks (baseProjData.cs, baseExpData.cs, item.cs, turret.cs).
struct BloomPart { const char* name; const char* group; const char* label; };
static const BloomPart BLOOM_PARTS[] = {
	{ "discb", "#disc", "Disc: disc" }, { "bluex", "#disc", "Disc: explosion" },
	{ "plasmabolt", "#plasma", "Plasma: bolt" }, { "plasmaex", "#plasma", "Plasma: explosion" },
	{ "fiery", "#grenade", "Grenade: explosion" }, { "mortarex", "#mortar", "Mortar: explosion" },
	{ "shotgunbolt", "#blaster", "Blaster: bolt" }, { "shotgunex", "#blaster", "Blaster: explosion" },
	{ "chainspk", "#chaingun", "Chaingun: sparks" }, { "tracer", "#chaingun", "Chaingun: tracers" },
	{ "beam", "#laser", "Laser: beam" }, { "laserhit", "#laser", "Laser: hit" },
	{ "lightning", "#elf", "ELF gun: lightning" }, { "repair", "#repair", "Repair gun: beam" },
	{ "fusionbolt", "#turrets", "Turret: fusion bolt" }, { "fusionex", "#turrets", "Turret: fusion blast" },
	{ "enbolt", "#turrets", "Turret: energy bolt" }, { "enex", "#turrets", "Turret: energy blast" },
	{ "tumult_small", "#explosions", "Debris: small" }, { "tumult_medium", "#explosions", "Debris: medium" },
	{ "tumult_large", "#explosions", "Debris: large" }, { "flash_small", "#explosions", "Flash: small" },
	{ "flash_medium", "#explosions", "Flash: medium" }, { "flash_large", "#explosions", "Flash: large" },
	{ "shockwave", "#explosions", "Mine shockwave" }, { "shockwave_large", "#explosions", "Big shockwave" },
	{ "shield", "#shields", "Shield hit" }, { "shield_medium", "#shields", "Shield hit: medium" },
	{ "shield_large", "#shields", "Shield hit: large" },
	{ "lflame", "", "Jets: light armour" }, { "mflame", "", "Jets: medium armour" }, { "hflame", "", "Jets: heavy armour" },
	{ "trail", "", "Swoosh trails" }, { "plasmatrail", "", "Plasma trail" }, { "plastrail", "", "Plasma trail 2" },
	{ "pulse", "", "Pulse" }, { "zap", "", "Electric zap" }, { "zap_5", "", "Electric zap 5" },
	{ "lights", "", "Moving lights on the ground" }, // flags, shots, explosions: the light they add to the terrain
	{ "forcefield", "", "Force field doors" },
	{ "forcefield_wall", "", "Force field walls" },
};
struct BloomGroup { const char* key; const char* label; };
static const BloomGroup BLOOM_GROUPS[] = {
	{ "#disc", "Disc launcher" }, { "#plasma", "Plasma gun" }, { "#grenade", "Grenade launcher" }, { "#mortar", "Mortar" },
	{ "#blaster", "Blaster" }, { "#chaingun", "Chaingun" }, { "#laser", "Laser rifle" }, { "#elf", "ELF gun" },
	{ "#repair", "Repair gun" }, { "#turrets", "Turrets" }, { "#explosions", "Object explosions" },
	{ "#shields", "Shield hits" },
};
static const char* const BLOOM_SECTIONS[] = { "Seen this game", "Weapons", "Jets", "Each effect part", "Building lights",
	"Screens and textures" };
static const int BLOOM_SECTION_COUNT = sizeof(BLOOM_SECTIONS) / sizeof(BLOOM_SECTIONS[0]);
static void readBloomCsv(const std::string& path, BloomRows& rows) { // name,strength; the header line fails the scan
	FILE* fp = fopen(path.c_str(), "r");
	if (!fp) return;
	char line[256], name[96];
	float k = 1.0f;
	while (fgets(line, sizeof(line), fp))
		if (sscanf(line, "%95[^,],%f", name, &k) == 2 && isfinite(k))
			rows.emplace_back(name, (std::max)(0.0f, (std::min)(1.0f, k)));
	fclose(fp);
}
static void setBloomRow(BloomRows& rows, const std::string& name, float k) {
	for (auto& r : rows)
		if (_stricmp(r.first.c_str(), name.c_str()) == 0) { r.second = k; return; }
	rows.emplace_back(name, k);
}
// Effects and lights read gFxBloom as they draw; a texture's strength is uploaded with its material on the next tick.
static void applyBloomItem(const std::string& name, float k) {
	setBloomRow(gFxBloom, name, k);
	for (BldMaster& m : gBldMasters)
		if (_stricmp(m.name.c_str(), name.c_str()) == 0) m.bloomDim = (uint8_t)lroundf((1.0f - k) * 100.0f);
}
static void eraseBloomRow(BloomRows& rows, const std::string& name) {
	for (size_t i = 0; i < rows.size(); ++i)
		if (_stricmp(rows[i].first.c_str(), name.c_str()) == 0) { rows.erase(rows.begin() + i); return; }
}
static const BloomPart* bloomPart(const std::string& name) {
	for (const BloomPart& p : BLOOM_PARTS)
		if (_stricmp(p.name, name.c_str()) == 0) return &p;
	return NULL;
}
static float bloomDefault(const std::string& name) {
	for (const auto& r : gBloomDefaults)
		if (_stricmp(r.first.c_str(), name.c_str()) == 0) return r.second;
	return 1.0f;
}
// The names a key sets: a weapon group's parts, else the name itself, spelt as the plugin knows it.
static std::vector<std::string> bloomNames(const std::string& key) {
	std::vector<std::string> out;
	if (!key.empty() && key[0] == '#') {
		for (const BloomPart& p : BLOOM_PARTS)
			if (_stricmp(p.group, key.c_str()) == 0) out.emplace_back(p.name);
		return out;
	}
	out.push_back(key);
	if (const BloomPart* p = bloomPart(key)) out[0] = p->name;
	for (const BldLight& l : gBldLights)
		if (_stricmp(l.name.c_str(), key.c_str()) == 0) out[0] = l.name;
	for (const BldMaster& m : gBldMasters)
		if (_stricmp(m.name.c_str(), key.c_str()) == 0) out[0] = m.name;
	return out;
}
static std::string bloomLabel(const std::string& key) {
	for (const BloomGroup& g : BLOOM_GROUPS)
		if (_stricmp(g.key, key.c_str()) == 0) return g.label;
	const BloomPart* p = bloomPart(key);
	return p ? p->label : key;
}
// A glowing effect drawn: listed first in Seen this game the first time.
static void noteSeenEffect(const char* name, size_t n) {
	for (const std::string& s : gFxSeenGlow)
		if (s.size() == n && _strnicmp(s.c_str(), name, n) == 0) return;
	gFxSeenGlow.insert(gFxSeenGlow.begin(), std::string(name, n));
}
// The keys menu section s lists (BLOOM_SECTIONS); building sections hold what this map's list has, by name.
static void bloomSection(int s, std::vector<std::string>& keys) {
	if (s == 0) keys = gFxSeenGlow;
	else if (s == 1) for (const BloomGroup& g : BLOOM_GROUPS) keys.emplace_back(g.key);
	else if (s == 2) keys = { "lflame", "mflame", "hflame" };
	else if (s == 3) for (const BloomPart& p : BLOOM_PARTS) keys.emplace_back(p.name);
	else if (s == 4 || s == 5) {
		auto add = [&](const std::string& n) {
			if (bloomPart(n)) return;
			bool light = false;
			for (const BldLight& l : gBldLights) light |= _stricmp(l.name.c_str(), n.c_str()) == 0;
			if (light != (s == 4)) return;
			for (const std::string& k : keys)
				if (_stricmp(k.c_str(), n.c_str()) == 0) return;
			keys.push_back(n);
		};
		for (const BldLight& l : gBldLights) add(l.name);
		for (const BldMaster& m : gBldMasters)
			if (m.glow) add(m.name);
		for (const auto& r : gBloomDefaults) add(r.first);
		for (const auto& r : gBloomUser) add(r.first);
		std::sort(keys.begin(), keys.end());
	}
}
static std::string bloomUserPath() {
	return gBloomUserPath.empty() ? getPluginSubdir("TangerineTrees_bloom.csv") : gBloomUserPath;
}
// The player's file, read once: at startup, so effects use it even before the building list loads.
static void ensureUserBloom() {
	if (gBloomUserRead) return;
	gBloomUserRead = true;
	readBloomCsv(bloomUserPath(), gBloomUser);
	for (const auto& r : gBloomUser) applyBloomItem(r.first, r.second);
}
// Writes the player's file whole, sorted, through a temporary file so a failed write leaves the old one.
static bool saveUserBloom() {
	BloomRows rows = gBloomUser;
	std::sort(rows.begin(), rows.end(), [](const BloomRows::value_type& a, const BloomRows::value_type& b) {
		return strcmp(a.first.c_str(), b.first.c_str()) < 0; });
	const std::string path = bloomUserPath(), tmp = path + ".tmp";
	FILE* fp = fopen(tmp.c_str(), "w");
	if (!fp) return false;
	bool ok = fprintf(fp, "name,strength\n") > 0;
	for (const auto& r : rows) ok = ok && fprintf(fp, "%s,%g\n", r.first.c_str(), r.second) > 0;
	ok = fclose(fp) == 0 && ok && MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
	if (!ok) DeleteFileA(tmp.c_str());
	return ok;
}
// Sets every name of key to k at once and saves; a value equal to the default drops the player's row, so a later
// change of the default reaches it (kept while the defaults are unread). reset: back to the default.
static bool setBloomItem(const std::string& key, float k, bool reset) {
	ensureUserBloom();
	for (const std::string& n : bloomNames(key)) {
		const float v = reset ? bloomDefault(n) : k;
		applyBloomItem(n, v);
		if (reset || (gBloomDefaultsRead && fabsf(v - bloomDefault(n)) < 0.005f)) eraseBloomRow(gBloomUser, n);
		else setBloomRow(gBloomUser, n, v);
	}
	return saveUserBloom();
}
// "60 percent", with "(default 30)" when it differs, or "(parts differ)" for a weapon whose parts were set apart.
static std::string bloomText(const std::string& key) {
	const std::vector<std::string> names = bloomNames(key);
	if (names.empty()) return "";
	const float v = fxBloomStrength(names[0].c_str(), names[0].size()), d = bloomDefault(names[0]);
	bool mixed = false;
	for (const std::string& n : names) mixed |= fabsf(fxBloomStrength(n.c_str(), n.size()) - v) > 0.005f;
	std::string text = std::to_string(lroundf(v * 100.0f)) + " percent";
	if (mixed) text += "  (parts differ)";
	else if (fabsf(v - d) > 0.005f) text += "  (default " + std::to_string(lroundf(d * 100.0f)) + ")";
	return text;
}
static BldDecode* gBldDecode = NULL; // on the worker thread, or finished and waiting for the upload before it
static BldDecode* gBldUpload = NULL; // on its way to the graphics card
static std::vector<BldRead> gBldReads;
static int gBldGeneration = INT_MIN; // INT_MIN: nothing scanned
static int gBldScanned = 0;          // names of the engine's array already inspected
static DWORD gBldFlushed = 0;        // when the engine last flushed its cache; 0 once the last map's pictures are gone

static void freeBuildingRead(const BldRead& r) {
	glfn.glDeleteSync(r.fence);
	glfn.glDeleteBuffers(1, &r.buf);
}
// Takes a picture off the graphics card, and with its master's last one the relief.
static std::list<BldSwap>::iterator eraseBuildingSwap(std::list<BldSwap>::iterator it) {
	const int master = it->master;
	glDeleteTextures(1, &it->tex);
	it = gBldSwaps.erase(it);
	if (std::none_of(gBldSwaps.begin(), gBldSwaps.end(), [=](const BldSwap& s) { return s.master == master; })) {
		glDeleteTextures(1, &gBldMasters[master].reliefTex);
		gBldMasters[master].reliefTex = 0;
	}
	return it;
}
// Frees pictures of earlier maps that this one has not used, until that many bytes are free.
static void dropUnusedSwaps(size_t bytes) {
	size_t freed = 0;
	for (auto it = gBldSwaps.begin(); it != gBldSwaps.end() && freed < bytes;) {
		if (it->used || !it->ready) { ++it; continue; }
		freed += it->bytes;
		it = eraseBuildingSwap(it);
	}
}
// The picture did not decode, or did not fit on the graphics card: its textures stay stock.
static void giveUpBuildingSwap(const BldSwap* s) {
	gBldMasters[s->master].failed = true;
	for (auto it = gSwapOf.begin(); it != gSwapOf.end();) it = it->second == s ? gSwapOf.erase(it) : std::next(it);
	eraseBuildingSwap(std::find_if(gBldSwaps.begin(), gBldSwaps.end(), [=](const BldSwap& o) { return &o == s; }));
}
// Forgets the engine's textures: their names are dead or about to be reused. keep: only its cache was flushed, so the
// pictures stay for the next map's textures, until that map needs the room or a minute has passed.
static void dropBuildingSwaps(bool contextLost, bool keep) {
	if (contextLost) { // all of it is gone already
		for (BldSwap& s : gBldSwaps) s.tex = 0;
		for (BldMaster& m : gBldMasters) m.reliefTex = 0;
		gBldSurface = NULL;
	} else {
		for (const BldRead& r : gBldReads) freeBuildingRead(r);
	}
	gBldReads.clear();
	gSwapOf.clear();
	gLightTex.clear();
	gBldScanned = 0;
	gBldGeneration = INT_MIN;
	delete gBldUpload;
	gBldUpload = NULL;
	if (gBldDecode) gBldDecode->swap = NULL;
	for (auto it = gBldSwaps.begin(); it != gBldSwaps.end();) {
		it->used = false;
		it = keep && it->ready ? std::next(it) : eraseBuildingSwap(it);
	}
	for (BldMaster& m : gBldMasters) m.failed = false; // a decode that ran out of memory may fit now
}

// The image's brightness, zero mean and unit length. With clear, times alpha: the colour under clear pixels is
// arbitrary (the engine's effect frames keep junk there), so it must not count.
static bool greyUnit(const uint8_t* rgba, size_t n, std::vector<float>& out, bool clear = false) {
	out.resize(n);
	double mean = 0.0, ss = 0.0;
	for (size_t i = 0; i < n; ++i) {
		out[i] = 0.299f * rgba[i * 4] + 0.587f * rgba[i * 4 + 1] + 0.114f * rgba[i * 4 + 2];
		if (clear) out[i] *= rgba[i * 4 + 3] / 255.0f;
		mean += out[i];
	}
	mean /= (double)n;
	for (float& v : out) { v -= (float)mean; ss += (double)v * v; }
	if (ss < 1e-3) return false;
	const float k = (float)(1.0 / sqrt(ss));
	for (float& v : out) v *= k;
	return true;
}

// Box-averages an RGBA image down by whole factors fx, fy.
static void boxDownRgba(const uint8_t* src, int w, int fx, int fy, uint8_t* dst, int ow, int oh) {
	if (fx == 2 && fy == 2 && ow % 2 == 0) { // the next smaller size of a picture: two pixels at a time
		const __m128i zero = _mm_setzero_si128(), half = _mm_set1_epi16(2);
		for (int y = 0; y < oh; ++y) {
			const uint8_t *a = src + (size_t)y * 2 * w * 4, *b = a + (size_t)w * 4;
			for (int x = 0; x < ow; x += 2, a += 16, b += 16, dst += 8) {
				const __m128i p = _mm_loadu_si128((const __m128i*)a), q = _mm_loadu_si128((const __m128i*)b);
				const __m128i l = _mm_add_epi16(_mm_unpacklo_epi8(p, zero), _mm_unpacklo_epi8(q, zero));
				const __m128i r = _mm_add_epi16(_mm_unpackhi_epi8(p, zero), _mm_unpackhi_epi8(q, zero));
				const __m128i sum = _mm_add_epi16(_mm_unpacklo_epi64(l, r), _mm_unpackhi_epi64(l, r));
				_mm_storel_epi64((__m128i*)dst, _mm_packus_epi16(_mm_srli_epi16(_mm_add_epi16(sum, half), 2), zero));
			}
		}
		return;
	}
	const int n = fx * fy;
	for (int y = 0; y < oh; ++y)
		for (int x = 0; x < ow; ++x)
			for (int c = 0; c < 4; ++c) {
				int sum = 0;
				for (int j = 0; j < fy; ++j)
					for (int i = 0; i < fx; ++i) sum += src[(((size_t)(y * fy + j) * w) + x * fx + i) * 4 + c];
				dst[((size_t)y * ow + x) * 4 + c] = (uint8_t)((sum + n / 2) / n);
			}
}

// Brightness of an RGBA image, resampled bilinearly (wrapping) to a BLD_RELIEF square.
static void resampleLuma(const uint8_t* img, int w, int h, std::vector<float>& out) {
	const int n = BLD_RELIEF;
	out.resize((size_t)n * n);
	struct Tap { int first, second; float part; };
	auto tap = [=](int i, int size) { // the two source pixels around an output pixel, and the second one's part
		const float f = (i + 0.5f) * size / n - 0.5f;
		const int k = (int)floorf(f);
		return Tap{ (k + size) % size, (k + 1) % size, f - k };
	};
	std::vector<Tap> xs(n);
	for (int x = 0; x < n; ++x) xs[x] = tap(x, w);
	std::vector<float> rows[2] = { std::vector<float>(n), std::vector<float>(n) };
	int held[2] = { -1, -1 }; // the source rows in there, resampled across: most output rows need one again
	auto across = [&](int y, int other) { // row y, without giving up the row other
		const int k = held[0] == y ? 0 : held[1] == y || held[0] == other;
		float* const row = rows[k].data();
		if (held[k] == y) return (const float*)row;
		held[k] = y;
		const uint8_t* const src = img + (size_t)y * w * 4;
		auto luma = [=](int x) { const uint8_t* p = src + x * 4; return (float)(299 * p[0] + 587 * p[1] + 114 * p[2]); };
		for (int x = 0; x < n; ++x)
			row[x] = (luma(xs[x].first) * (1.0f - xs[x].part) + luma(xs[x].second) * xs[x].part) * 0.001f;
		return (const float*)row;
	};
	for (int y = 0; y < n; ++y) {
		const Tap t = tap(y, h);
		const float *a = across(t.first, t.second), *b = across(t.second, t.first);
		float* const o = &out[(size_t)y * n];
		for (int x = 0; x < n; ++x) o[x] = a[x] * (1.0f - t.part) + b[x] * t.part;
	}
}

// The fingerprint of a w x h grey picture: the sum of each of BLD_PRINT x BLD_PRINT blocks over the root of its pixel
// count. That is a projection, so it brings no two pictures further apart: unit pictures that correlate c are
// 2 - 2c apart (squared), and their fingerprints at most that.
static void greyPrint(const std::vector<float>& grey, int w, int h, float* print) {
	int count[BLD_PRINT * BLD_PRINT] = {};
	std::fill(print, print + BLD_PRINT * BLD_PRINT, 0.0f);
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x) {
			const int k = y * BLD_PRINT / h * BLD_PRINT + x * BLD_PRINT / w;
			print[k] += grey[(size_t)y * w + x];
			++count[k];
		}
	for (int k = 0; k < BLD_PRINT * BLD_PRINT; ++k) if (count[k]) print[k] /= sqrtf((float)count[k]);
}

// How well a grey unit picture correlates with a reference of its size; 0 when their fingerprints rule out 0.99.
static float correlateRef(const std::vector<float>& grey, const float* print, const BldRef& ref) {
	float apart = 0.0f, c = 0.0f;
	for (int k = 0; k < BLD_PRINT * BLD_PRINT; ++k) apart += (print[k] - ref.print[k]) * (print[k] - ref.print[k]);
	if (apart > 0.0201f) return 0.0f; // 2 - 2 * 0.99, and a little for rounding
	const std::shared_ptr<const uint8_t> view = openBank(ref.grey);
	const float* px = (const float*)view.get();
	for (size_t i = 0; px && i < grey.size(); ++i) c += grey[i] * px[i];
	return c;
}

// One more in-game copy of the master's texture; every copy has the first one's size.
static bool addBuildingRef(BldMaster& m, const uint8_t* ref, int w, int h) {
	std::vector<float> g;
	if (w != m.rw || h != m.rh || !greyUnit(ref, (size_t)w * h, g, m.clear)) return false;
	BldRef r;
	greyPrint(g, w, h, r.print);
	r.grey = bankPixels({ std::vector<uint8_t>((const uint8_t*)g.data(), (const uint8_t*)(g.data() + g.size())) });
	if (!r.grey.section) return false;
	m.refs.push_back(r);
	return true;
}

// The recognisable part of a master: its name and first reference.
static bool makeBuildingRef(const std::string& name, const uint8_t* ref, int rw, int rh, BldMaster& m) {
	if (rw <= 0 || rh <= 0) return false;
	m.clear = false;
	for (size_t i = 3; i < (size_t)rw * rh * 4 && !m.clear; i += 4) m.clear = ref[i] < 255;
	m.name = name;
	m.rw = rw; m.rh = rh;
	m.refs.clear();
	return addBuildingRef(m, ref, rw, rh);
}

static bool buildMasterPixels(std::vector<uint8_t> rgba, int mw, int mh, BldMaster& m, bool relief);
static void addReliefMips(BldMaster& m);

#ifdef TANGERINE_TEST
static bool makeBuildingMaster(const std::string& name, const uint8_t* ref, int rw, int rh,
	const uint8_t* mas, int mw, int mh, BldMaster& m) {
	if (!makeBuildingRef(name, ref, rw, rh, m) ||
		!buildMasterPixels(std::vector<uint8_t>(mas, mas + (size_t)mw * mh * 4), mw, mh, m, !m.clear)) return false;
	addReliefMips(m);
	return true;
}
#endif

// An RGBA picture's colour sums. A clear texture's colour counts where it shows: weighted by alpha.
static void colourSums(const std::vector<uint8_t>& px, bool clear, double* sum) {
	std::fill(sum, sum + 3, 0.0);
	for (size_t i = 0; i < px.size();) {
		unsigned part[3] = {}; // 65536 pixels fit in 32 bits
		for (const size_t end = (std::min)(px.size(), i + 65536 * 4); i < end; i += 4)
			for (int c = 0; c < 3; ++c) part[c] += (clear ? px[i + 3] : 1u) * px[i + c];
		for (int c = 0; c < 3; ++c) sum[c] += part[c];
	}
}

// Scales each channel of m's pixels so that the master's average matches the engine's texture, whose colour sums are
// fit: the map's palette keeps its look. Opaque like the texture it replaces: the engine draws a model's texture with
// its alpha into the picture, where bloom reads a low one as glow. A clear master keeps its own alpha: the engine
// blends effects with it.
static void fitBuildingPixels(BldMaster& m, const double* fit) {
	uint8_t lut[3][256];
	for (int c = 0; c < 3; ++c) {
		const double g = m.sum[c] > 0.0 ? (std::max)(0.25, (std::min)(4.0, fit[c] / m.sum[c])) : 1.0;
		for (int v = 0; v < 256; ++v) lut[c][v] = (uint8_t)(std::min)(255.0, v * g + 0.5);
	}
	for (std::vector<uint8_t>& level : m.mips)
		for (size_t i = 0; i < level.size(); i += 4) {
			for (int c = 0; c < 3; ++c) level[i + c] = lut[c][level[i + c]];
			if (!m.clear) level[i + 3] = 255;
		}
}

// A 4x4 block of an opaque picture as BC7 mode 6: one line through the block's colours with 16 steps on it, 16 bytes
// instead of 64. A picture smaller than a block repeats itself. Returns the squared error of the three colours.
// Four pixels at a time: one at a time, this was most of a texture's loading time.
static float packBlock(const uint8_t* px, int w, int h, int bx, int by, uint8_t* out) {
	auto all = [](float v) { return _mm_set1_ps(v); };
	auto across = [](__m128 v, const auto& op) { // op between its four numbers
		v = op(v, _mm_movehl_ps(v, v));
		return _mm_cvtss_f32(op(v, _mm_shuffle_ps(v, v, 1)));
	};
	auto add = [](__m128 a, __m128 b) { return _mm_add_ps(a, b); };
	auto dot = [](const __m128* a, const __m128* b) {
		return _mm_add_ps(_mm_add_ps(_mm_mul_ps(a[0], b[0]), _mm_mul_ps(a[1], b[1])), _mm_mul_ps(a[2], b[2]));
	};
	__m128 ch[4][3], off[4][3]; // the pixels by rows and colours, and how far they are from the mean
	float sum[3] = {};
	for (int y = 0; y < 4; ++y) {
		uint32_t row[4];
		const uint8_t* const from = px + (size_t)((by + y) % h) * w * 4;
		if (w >= 4) memcpy(row, from + bx * 4, 16);
		else for (int x = 0; x < 4; ++x) memcpy(&row[x], from + x % w * 4, 4);
		const __m128i four = _mm_loadu_si128((const __m128i*)row);
		for (int c = 0; c < 3; ++c) {
			ch[y][c] = _mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(four, 8 * c), _mm_set1_epi32(255)));
			sum[c] += across(ch[y][c], add);
		}
	}
	// The colours' main direction: their covariance times its longest row, three times.
	__m128 cv[6] = {};
	for (int y = 0; y < 4; ++y) {
		for (int c = 0; c < 3; ++c) off[y][c] = _mm_sub_ps(ch[y][c], all(sum[c] / 16.0f));
		for (int k = 0, a = 0; a < 3; ++a)
			for (int b = a; b < 3; ++b, ++k) cv[k] = _mm_add_ps(cv[k], _mm_mul_ps(off[y][a], off[y][b]));
	}
	float cov[6];
	for (int k = 0; k < 6; ++k) cov[k] = across(cv[k], add);
	const int at[3][3] = { { 0, 1, 2 }, { 1, 3, 4 }, { 2, 4, 5 } };
	const int most = cov[0] >= cov[3] && cov[0] >= cov[5] ? 0 : cov[3] >= cov[5] ? 1 : 2;
	float ax[3] = { cov[at[most][0]], cov[at[most][1]], cov[at[most][2]] };
	for (int pass = 0; pass < 3; ++pass) {
		float v[3];
		for (int c = 0; c < 3; ++c) v[c] = ax[0] * cov[at[c][0]] + ax[1] * cov[at[c][1]] + ax[2] * cov[at[c][2]];
		const float m = (std::max)((std::max)(fabsf(v[0]), fabsf(v[1])), fabsf(v[2]));
		if (m < 1e-6f) break;
		for (int c = 0; c < 3; ++c) ax[c] = v[c] / m;
	}
	const float len = ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2], per = len > 1e-6f ? 1.0f / len : 0.0f;
	const __m128 dir[3] = { all(ax[0] * per), all(ax[1] * per), all(ax[2] * per) };
	__m128 low = _mm_setzero_ps(), high = low;
	for (int y = 0; y < 4; ++y) {
		const __m128 t = dot(off[y], dir);
		low = _mm_min_ps(low, t);
		high = _mm_max_ps(high, t);
	}
	const float t0 = across(low, [](__m128 a, __m128 b) { return _mm_min_ps(a, b); });
	const float t1 = across(high, [](__m128 a, __m128 b) { return _mm_max_ps(a, b); });
	float end[2][3];
	for (int c = 0; c < 3; ++c) { end[0][c] = sum[c] / 16.0f + ax[c] * t0; end[1][c] = sum[c] / 16.0f + ax[c] * t1; }
	int best[2][3] = {};
	__m128i bestSteps[4] = {};
	float bestErr = 1e30f;
	for (int pass = 0; pass < 2; ++pass) {
		int q[2][3]; // the ends' upper 7 bits; the lowest is shared with alpha, 255, so it is 1
		__m128 e0[3], d[3], k[3], err = _mm_setzero_ps(), w1 = err, ww = err, y1[3] = { err, err, err };
		__m128i steps[4];
		float dd = 0.0f;
		for (int c = 0; c < 3; ++c) {
			for (int e = 0; e < 2; ++e) q[e][c] = (std::max)(0, (std::min)(127, (int)(end[e][c] * 0.5f)));
			const float span = (float)((q[1][c] - q[0][c]) * 2);
			e0[c] = all((float)(q[0][c] * 2 + 1));
			d[c] = all(span);
			dd += span * span;
		}
		for (int c = 0; c < 3; ++c) k[c] = _mm_mul_ps(d[c], all(dd > 0.0f ? 15.0f / dd : 0.0f));
		for (int y = 0; y < 4; ++y) {
			const __m128 from[3] = { _mm_sub_ps(ch[y][0], e0[0]), _mm_sub_ps(ch[y][1], e0[1]), _mm_sub_ps(ch[y][2], e0[2]) };
			const __m128 t = _mm_min_ps(_mm_max_ps(_mm_add_ps(dot(from, k), all(0.5f)), _mm_setzero_ps()), all(15.0f));
			steps[y] = _mm_cvttps_epi32(t);
			// BC7's weight of a step: 64 / 15 of it, rounded, of 64
			const __m128i of64 = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(steps[y]), all(64.0f / 15.0f)), all(0.5f)));
			const __m128 part = _mm_mul_ps(_mm_cvtepi32_ps(of64), all(1.0f / 64.0f));
			w1 = _mm_add_ps(w1, part);
			ww = _mm_add_ps(ww, _mm_mul_ps(part, part));
			for (int c = 0; c < 3; ++c) {
				const __m128 miss = _mm_sub_ps(_mm_mul_ps(d[c], part), from[c]);
				err = _mm_add_ps(err, _mm_mul_ps(miss, miss));
				y1[c] = _mm_add_ps(y1[c], _mm_mul_ps(part, ch[y][c]));
			}
		}
		const float total = across(err, add);
		if (total < bestErr) { bestErr = total; memcpy(best, q, sizeof(best)); memcpy(bestSteps, steps, sizeof(steps)); }
		// Next, the ends that fit these steps best: least squares.
		const float s = across(w1, add), b = across(ww, add), a = 16.0f - 2.0f * s + b, ab = s - b, det = a * b - ab * ab;
		if (det < 1e-4f) break;
		for (int c = 0; c < 3; ++c) {
			const float y = across(y1[c], add), x = sum[c] - y;
			end[0][c] = (b * x - ab * y) / det;
			end[1][c] = (a * y - ab * x) / det;
		}
	}
	uint8_t step[16];
	_mm_storeu_si128((__m128i*)step, _mm_packus_epi16(_mm_packs_epi32(bestSteps[0], bestSteps[1]), _mm_packs_epi32(bestSteps[2], bestSteps[3])));
	const bool flip = step[0] > 7; // the first step's top bit is not stored and must be 0
	uint64_t ends = 0x40 | 0xfffeull << 48; // mode 6; alpha 127 and 127 and the first end's lowest bit
	for (int c = 0; c < 3; ++c) ends |= (uint64_t)(best[flip][c] | best[!flip][c] << 7) << (7 + 14 * c);
	uint32_t line[2] = {};
	for (int i = 0; i < 16; ++i) line[i / 8] |= (uint32_t)(flip ? 15 - step[i] : step[i]) << (i % 8 * 4);
	line[0] = (line[0] & ~15u) | (line[0] & 7) << 1 | 1; // the first step in 3 bits, after the second end's lowest bit
	memcpy(out, &ends, 8);
	memcpy(out + 8, line, 8);
	return bestErr;
}

// Packs m's opaque, fitted pixels to a quarter for the graphics card. A picture that would lose visibly by it stays as
// it is: some screens with small bright writing. Visibly is under 42 dB, or 30 dB in a smaller size of 1024 pixels up.
static void packBuildingPixels(BldMaster& m) {
	std::vector<std::vector<uint8_t>> levels(m.mips.size());
	for (size_t level = levels.size(); level--;) { // the small ones lose most, and tell soonest
		const uint8_t* px = m.mips[level].data();
		const int w = (std::max)(1, m.mw >> level), h = (std::max)(1, m.mh >> level);
		levels[level].resize((size_t)((w + 3) / 4) * ((h + 3) / 4) * 16);
		uint8_t* out = levels[level].data();
		double err = 0.0;
		for (int y = 0; y < h; y += 4)
			for (int x = 0; x < w; x += 4, out += 16) err += packBlock(px, w, h, x, y, out);
		if ((!level || w * h >= 1024) && err > 3.0 * w * h * 255.0 * 255.0 / pow(10.0, level ? 3.0 : 4.2)) return;
	}
	m.mips.swap(levels);
	m.packed = true;
}

// Makes m (whose rw, rh are set) from its decoded picture: colour sums, mip chain and, if asked, relief.
static bool buildMasterPixels(std::vector<uint8_t> rgba, int mw, int mh, BldMaster& m, bool relief) {
	const int rw = m.rw, rh = m.rh;
	if (rw <= 0 || rh <= 0 || mw < rw || mh < rh || mw % rw || mh % rh || (mw & (mw - 1)) || (mh & (mh - 1)))
		return false;
	m.mw = mw; m.mh = mh;
	const uint8_t* mas = rgba.data(); // moving the vector below keeps its pixels where they are
	if (m.clear) {
		std::vector<uint8_t> avg((size_t)rw * rh * 4);
		boxDownRgba(mas, mw, mw / rw, mh / rh, avg.data(), rw, rh);
		colourSums(avg, true, m.sum);
	} else { // the same but for the average's rounding
		colourSums(rgba, false, m.sum);
		for (double& s : m.sum) s /= (double)(mw / rw) * (mh / rh);
	}
	m.mips.clear();
	m.mips.push_back(std::move(rgba));
	for (int w = mw, h = mh; w > 1 || h > 1;) {
		const int fx = w > 1 ? 2 : 1, fy = h > 1 ? 2 : 1;
		std::vector<uint8_t> next((size_t)(w / fx) * (h / fy) * 4);
		boxDownRgba(m.mips.back().data(), w, fx, fy, next.data(), w / fx, h / fy);
		m.mips.push_back(std::move(next));
		w /= fx; h /= fy;
	}
	if (!relief) return true;
	// Relief: brightness read as height, resampled (wrapping) to a BLD_RELIEF square. RG holds its slope per master
	// pixel, 128 + 127 * slope / 32: a painted bevel (about 8 levels a pixel) gives a quarter of full scale.
	const int n = BLD_RELIEF;
	std::vector<float> lum;
	resampleLuma(mas, mw, mh, lum);
	m.relief.resize((size_t)n * n * 4);
	for (int y = 0; y < n; ++y)
		for (int x = 0; x < n; ++x) {
			const float sx = (lum[(size_t)y * n + (x + 1) % n] - lum[(size_t)y * n + (x + n - 1) % n]) * 0.5f * n / mw;
			const float sy = (lum[(size_t)((y + 1) % n) * n + x] - lum[(size_t)((y + n - 1) % n) * n + x]) * 0.5f * n / mh;
			uint8_t* o = &m.relief[((size_t)y * n + x) * 4];
			o[0] = (uint8_t)(128.5f + 127.0f * (std::max)(-1.0f, (std::min)(1.0f, sx / 32.0f)));
			o[1] = (uint8_t)(128.5f + 127.0f * (std::max)(-1.0f, (std::min)(1.0f, sy / 32.0f)));
			o[2] = 0; // glow halo, from name_glow.png
			o[3] = 0; // glow core
		}
	return true;
}

// name_glow.png (white where the painted light emits): A = the mask, B = a halo spread about 1/40 of the texture
// around it. Both wrap like the texture.
static void addBuildingGlow(const uint8_t* mask, int w, int h, BldMaster& m) {
	const int n = BLD_RELIEF;
	std::vector<float> core, a, b;
	resampleLuma(mask, w, h, core);
	a = core;
	b.resize(a.size());
	const int r = n / 40;
	std::vector<float> sums(n);
	for (int pass = 0; pass < 3; ++pass) { // three box passes each way: close to a Gaussian
		for (int line = 0; line < n; ++line) {
			const float* const from = &a[(size_t)line * n];
			float sum = 0.0f;
			for (int k = -r; k <= r; ++k) sum += from[(k + n) % n];
			for (int k = 0; k < n; ++k) {
				b[(size_t)line * n + k] = sum / (2 * r + 1);
				sum += from[(k + r + 1) % n] - from[(k - r + n) % n];
			}
		}
		std::fill(sums.begin(), sums.end(), 0.0f); // the columns side by side, a row of all of them at a time
		for (int k = -r; k <= r; ++k)
			for (int x = 0; x < n; ++x) sums[x] += b[(size_t)((k + n) % n) * n + x];
		for (int k = 0; k < n; ++k) {
			float *const to = &a[(size_t)k * n], *const sum = sums.data();
			const float *const add = &b[(size_t)((k + r + 1) % n) * n], *const sub = &b[(size_t)((k - r + n) % n) * n];
			for (int x = 0; x < n; ++x) {
				to[x] = sum[x] / (2 * r + 1);
				sum[x] += add[x] - sub[x];
			}
		}
	}
	for (size_t i = 0; i < core.size(); ++i) {
		m.relief[i * 4 + 2] = (uint8_t)((std::min)(255.0f, a[i] + 0.5f));
		m.relief[i * 4 + 3] = (uint8_t)((std::min)(255.0f, core[i] + 0.5f));
	}
	m.glow = true;
	double sum = 0.0;
	for (float v : core) sum += v;
	m.glowWhole = sum >= 0.9 * 255.0 * core.size();
}

// name_glass.png (white where the texture is glass): B = the mask, in the halo's place, so a texture with a glow mask has
// none. Only these pixels reflect as glass; the frame around them keeps its materials.csv row, if any.
static void addBuildingGlass(const uint8_t* mask, int w, int h, BldMaster& m) {
	std::vector<float> glass;
	resampleLuma(mask, w, h, glass);
	for (size_t i = 0; i < glass.size(); ++i) m.relief[i * 4 + 2] = (uint8_t)((std::min)(255.0f, glass[i] + 0.5f));
	m.glass = true;
}

// Appends the relief's smaller sizes, down to 1 x 1, once its glow or glass mask is in. Without one (780 of 866
// masters) only the slope's two bytes a texel stay: half the graphics memory.
static void addReliefMips(BldMaster& m) {
	if (m.relief.empty()) return;
	size_t at = 0;
	m.relief.resize((size_t)BLD_RELIEF * BLD_RELIEF * 4);
	for (int s = BLD_RELIEF; s > 1; s /= 2) {
		const size_t next = m.relief.size();
		m.relief.resize(next + (size_t)(s / 2) * (s / 2) * 4);
		boxDownRgba(&m.relief[at], s, 2, 2, &m.relief[next], s / 2, s / 2);
		at = next;
	}
	if (m.glow || m.glass) return;
	for (size_t i = 0; i < m.relief.size() / 4; ++i) memmove(&m.relief[i * 2], &m.relief[i * 4], 2);
	m.relief.resize(m.relief.size() / 2);
}

// Puts a decoded master's relief on the graphics card, as a texture of its own that is bound for the batches with its
// picture. Kept in memory for a lost context, the reliefs took 200 MB of the 2 GB; a lost context drops the pictures,
// and each is decoded anew. If it does not fit there, the master draws without it, and so it does while no setting needs
// reliefs (135 MB on Scarabrae) but for those with a glow or glass mask. The caller guards the upload state.
// Effects are shapes and have none.
static bool wantsBuildingRelief() { return gBldRelief > 0.0f || gBldShine > 0.0f || gAntiTile; }
static void uploadBuildingRelief(int master, const std::vector<uint8_t>& relief) {
	BldMaster& m = gBldMasters[master];
	if (relief.empty() || m.reliefTex) return; // another picture of the master has brought it
	const bool masks = m.glow || m.glass;
	if (!masks && !wantsBuildingRelief()) { gBldNoRelief = true; return; }
	GLint prev = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
	m.reliefTex = TEX_ID_RELIEFS + (GLuint)master;
	glBindTexture(GL_TEXTURE_2D, m.reliefTex);
	const uint8_t* px = relief.data();
	for (int level = 0, s = BLD_RELIEF; s; ++level, s /= 2) {
		glTexImage2D(GL_TEXTURE_2D, level, masks ? GL_RGBA8 : GL_RG8, s, s, 0, masks ? GL_RGBA : GL_RG, GL_UNSIGNED_BYTE, px);
		px += (size_t)s * s * (masks ? 4 : 2);
	}
	if (!masks) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ZERO); // two channels read alpha 1: a glow core
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	if (glfn.maxAniso > 1.0f)
		glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, (std::max)(1.0f, (std::min)(glfn.maxAniso, gAniso)));
	glBindTexture(GL_TEXTURE_2D, (GLuint)prev);
	if (glGetError() == GL_NO_ERROR) return;
	glDeleteTextures(1, &m.reliefTex);
	m.reliefTex = 0;
}

static void loadBuildingMasters(BldLoad* job);

// Tribes has a 2 GB address space; an exception escaping this thread would close the game, so a failed allocation
// drops every reference and leaves the buildings stock.
static DWORD WINAPI buildingLoadWorker(LPVOID param) {
	BldLoad* job = (BldLoad*)param;
	try {
		loadBuildingMasters(job);
	} catch (...) {
		std::vector<BldMaster>().swap(job->out);
		job->outOfMemory = true;
	}
	InterlockedExchange(&job->done, 1);
	return 0;
}

static void loadBuildingMasters(BldLoad* job) {
	WicSession wic;
	// antitile.csv: name,frame_x,frame_y,lock_x,lock_y,turns (exported from the DTS Skinner's anti-tiling list).
	std::map<std::string, std::array<float, 5>> antiTile;
	if (FILE* fp = fopen((job->dir + "\\antitile.csv").c_str(), "r")) {
		char line[256], name[96];
		std::array<float, 5> v;
		while (fgets(line, sizeof(line), fp))
			if (sscanf(line, "%95[^,],%f,%f,%f,%f,%f", name, &v[0], &v[1], &v[2], &v[3], &v[4]) == 6) antiTile[name] = v;
		fclose(fp);
	}
	// materials.csv: name,metal,roughness (0..1 each), for shine on swapped building textures.
	std::map<std::string, uint8_t> materials;
	if (FILE* fp = fopen((job->dir + "\\materials.csv").c_str(), "r")) {
		char line[256], name[96];
		float metal = 0.0f, rough = 0.0f;
		while (fgets(line, sizeof(line), fp))
			if (sscanf(line, "%95[^,],%f,%f", name, &metal, &rough) == 3 && isfinite(metal) && isfinite(rough)) {
				const int mq = (int)lroundf((std::max)(0.0f, (std::min)(1.0f, metal)) * 15.0f);
				const int rq = (std::max)(1, (int)lroundf((std::max)(0.0f, (std::min)(1.0f, rough)) * 15.0f));
				materials[name] = (uint8_t)(mq * 16 + rq); // roughness at least 1, so a listed entry is never 0
			}
		fclose(fp);
	}
	// bloom.csv: name,strength (0..1), how strongly a texture's glow mask blooms; unlisted textures bloom fully.
	readBloomCsv(job->dir + "\\bloom.csv", job->fxBloom);
	WIN32_FIND_DATAA fd;
	HANDLE f = FindFirstFileA((job->dir + "\\*.ref.png").c_str(), &fd);
	if (f != INVALID_HANDLE_VALUE) {
		do {
			const std::string file(fd.cFileName);
			const std::string name = file.substr(0, file.size() - 8);
			CachedImage ref;
			BldMaster m;
			if (GetFileAttributesA((job->dir + "\\" + name + ".png").c_str()) != INVALID_FILE_ATTRIBUTES &&
				decodeImageRgbaWic(wic, job->dir + "\\" + file, ref) &&
				makeBuildingRef(name, ref.rgba.data(), ref.w, ref.h, m)) {
				for (int k = 2; k <= 9; ++k) {
					CachedImage extra;
					if (!decodeImageRgbaWic(wic, job->dir + "\\" + name + ".ref" + std::to_string(k) + ".png", extra)) break;
					addBuildingRef(m, extra.rgba.data(), extra.w, extra.h);
				}
				auto at = antiTile.find(name);
				if (at != antiTile.end()) { m.antiTile = true; std::copy(at->second.begin(), at->second.end(), m.at); }
				auto mat = materials.find(name);
				if (mat != materials.end()) m.mat = mat->second;
				for (const auto& r : job->fxBloom) // any case, as effects and SetBloomItem match
					if (_stricmp(r.first.c_str(), name.c_str()) == 0) m.bloomDim = (uint8_t)lroundf((1.0f - r.second) * 100.0f);
				job->out.push_back(std::move(m));
				InterlockedIncrement(&job->decoded);
			}
		} while (FindNextFileA(f, &fd));
		FindClose(f);
	}
	f = FindFirstFileA((job->dir + "\\*.light.png").c_str(), &fd);
	if (f != INVALID_HANDLE_VALUE) {
		do {
			const std::string file(fd.cFileName);
			CachedImage img;
			if (!decodeImageRgbaWic(wic, job->dir + "\\" + file, img) || img.w <= 0 || img.h <= 0) continue;
			BldLight l;
			const std::string frame = file.substr(0, file.size() - 10);
			l.name = frame.substr(0, frame.find('~'));
			l.w = img.w;
			l.h = img.h;
			l.rgba = std::move(img.rgba);
			CachedImage glow;
			if (decodeImageRgbaWic(wic, job->dir + "\\" + frame + "_glow.png", glow) && glow.w == l.w && glow.h == l.h) {
				l.mask.resize((size_t)l.w * l.h);
				for (size_t i = 0; i < l.mask.size(); ++i) l.mask[i] = glow.rgba[i * 4];
			}
			l.bright = lightBrightness(l);
			job->lights.push_back(std::move(l));
		} while (FindNextFileA(f, &fd));
		FindClose(f);
	}
}

// Decodes the requested master and its glow or glass mask. Out of memory, it stays stock.
static DWORD WINAPI buildingDecodeWorker(LPVOID param) {
	BldDecode* job = (BldDecode*)param;
	BldMaster& m = job->out;
	WicSession wic;
	try {
		CachedImage img;
		if (decodeImageRgbaWic(wic, job->dir + "\\" + m.name + ".png", img) &&
			buildMasterPixels(std::move(img.rgba), img.w, img.h, m, !m.clear)) {
			if (!m.clear && decodeImageRgbaWic(wic, job->dir + "\\" + m.name + "_glow.png", img) && img.w > 0 && img.h > 0)
				addBuildingGlow(img.rgba.data(), img.w, img.h, m);
			else if (!m.clear && decodeImageRgbaWic(wic, job->dir + "\\" + m.name + "_glass.png", img) && img.w > 0 && img.h > 0)
				addBuildingGlass(img.rgba.data(), img.w, img.h, m);
			addReliefMips(m);
			for (; (std::max)(m.mw, m.mh) > job->most; m.mw = (std::max)(1, m.mw / 2), m.mh = (std::max)(1, m.mh / 2)) m.mips.erase(m.mips.begin());
			fitBuildingPixels(m, job->fit);
			if (job->pack) packBuildingPixels(m);
			job->ok = true;
		}
	} catch (...) {
		std::vector<std::vector<uint8_t>>().swap(m.mips);
		std::vector<uint8_t>().swap(m.relief);
	}
	InterlockedExchange(&job->done, 1);
	return 0;
}

// Hands a finished decode over to the upload and starts the next: one of each at a time, since a job holds up to 24 MB
// in a 2 GB process. A texture that is on the screen meanwhile goes first. No GL.
static void pumpBuildingDecode() {
	if (gBldDecode && !gBldUpload && InterlockedCompareExchange(&gBldDecode->done, 0, 0) != 0) {
		BldDecode* const job = gBldDecode;
		gBldDecode = NULL;
		if (job->swap && job->ok) {
			BldMaster& m = gBldMasters[job->swap->master];
			m.glow = job->out.glow;
			m.glowWhole = job->out.glowWhole;
			m.glass = job->out.glass;
			gBldUpload = job;
		} else {
			if (job->swap) giveUpBuildingSwap(job->swap);
			delete job;
		}
	}
	if (gBldDecode) return;
	BldSwap* next = NULL;
	for (BldSwap& s : gBldSwaps)
		if (!s.ready && !(gBldUpload && gBldUpload->swap == &s) && (!next || (s.seen && !next->seen))) next = &s;
	if (!next) return;
	const BldMaster& m = gBldMasters[next->master];
	BldDecode* const job = new BldDecode();
	job->dir = gBldDir;
	job->swap = next;
	std::copy(next->sum, next->sum + 3, job->fit);
	job->pack = packing() && glfn.glCompressedTexImage2D && !m.clear; // a clear picture's alpha is part of it
	job->most = gBldSmall ? gBldMost : INT_MAX;
	job->out.name = m.name;
	job->out.rw = m.rw;
	job->out.rh = m.rh;
	job->out.clear = m.clear;
	gBldDecode = job;
#ifdef TANGERINE_TEST
	if (!m.mips.empty()) { // most tests bring the pixels with the master
		job->out = m;
		fitBuildingPixels(job->out, job->fit);
		job->ok = true;
		job->done = 1;
		return;
	}
#endif
	HANDLE t = startLoader(buildingDecodeWorker, job);
	if (t) CloseHandle(t);
	else job->done = 1; // given up
}

// The engine's texture name array, or false when the surface or cache does not look like 1.40's.
static bool readTexCache(const char* surface, const GLuint*& names, int& count) {
	const char* cache = NULL;
	int fields[5] = {}; // the count, the capacity, and at +0x18 the names
	GLuint last = 0;
	if (!surface || !readEngine(&cache, surface + 0x2e4, sizeof(cache)) || !cache ||
		!readEngine(fields, cache + 0x08, sizeof(fields))) return false;
	count = fields[0];
	names = (const GLuint*)(intptr_t)fields[4];
	return count >= 0 && count <= fields[1] && fields[1] < (1 << 20) &&
		(count == 0 || readEngine(&last, names + count - 1, sizeof(last)));
}

// Brings the next piece of gBldUpload to the graphics card, at most about BLD_PIECE bytes, and shows the picture once all
// of it is there: 22 MB at once, a 2048 x 2048 picture, were a visible stutter. The caller guards the upload state; unit 0
// is active.
static const int BLD_PIECE = 1 << 20;
static void uploadBuildingPiece() {
	BldSwap& s = *gBldUpload->swap;
	const BldMaster& d = gBldUpload->out;
	int& level = gBldUpload->level;
	int& row = gBldUpload->row;
	if (!s.tex) {
		uploadBuildingRelief(s.master, d.relief);
		for (const std::vector<uint8_t>& mip : d.mips) s.bytes += mip.size();
		dropUnusedSwaps(s.bytes);
		glGenTextures(1, &s.tex);
		glBindTexture(GL_TEXTURE_2D, s.tex);
		for (size_t i = 0; i < d.mips.size() && !d.packed; ++i)
			glTexImage2D(GL_TEXTURE_2D, (GLint)i, GL_RGBA8, (std::max)(1, d.mw >> i), (std::max)(1, d.mh >> i), 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, s.edge[0]);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, s.edge[1]);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, s.edge[2]);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		if (glfn.maxAniso > 1.0f)
			glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, (std::max)(1.0f, (std::min)(glfn.maxAniso, gAniso)));
	}
	glBindTexture(GL_TEXTURE_2D, s.tex);
	const GLsizei w = (std::max)(1, d.mw >> level), h = (std::max)(1, d.mh >> level);
	const std::vector<uint8_t>& mip = d.mips[level];
	const GLsizei rows = d.packed ? h : (std::min)(h - row, (std::max)(1, BLD_PIECE / (w * 4)));
	if (d.packed) glfn.glCompressedTexImage2D(GL_TEXTURE_2D, level, GL_COMPRESSED_RGBA_BPTC_UNORM, w, h, 0, (GLsizei)mip.size(), mip.data());
	else glTexSubImage2D(GL_TEXTURE_2D, level, 0, row, w, rows, GL_RGBA, GL_UNSIGNED_BYTE, mip.data() + (size_t)row * w * 4);
	row += rows;
	if (row >= h) { row = 0; ++level; }
	const bool failed = glGetError() != GL_NO_ERROR;
	if (!failed && level < (int)d.mips.size()) return;
	if (failed) giveUpBuildingSwap(&s);
	else s.ready = true;
	delete gBldUpload;
	gBldUpload = NULL;
}

// Has the engine's next textures sent back for comparing, 8 under way at a time and at most 64 names looked at. The
// caller guards the pixel store state and the pack buffer.
static void orderBuildingReads(const GLuint* names, int count) {
	for (int looked = 0; gBldScanned < count && gBldReads.size() < 8 && looked < 64; ++looked) {
		BldRead r = { names[gBldScanned++] };
		if (!glIsTexture(r.name)) continue;
		glBindTexture(GL_TEXTURE_2D, r.name);
		GLint fmt = 0;
		glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &r.w);
		glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &r.h);
		glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &fmt);
		bool sized = false;
		for (const BldMaster& m : gBldMasters) sized |= m.rw == r.w && m.rh == r.h;
		for (const BldLight& l : gBldLights) sized |= l.w == r.w && l.h == r.h;
		if (!sized || fmt != GL_RGBA8 || glGetError() != GL_NO_ERROR) continue;
		glfn.glGenBuffers(1, &r.buf);
		glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, r.buf);
		glfn.glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)r.w * r.h * 4, NULL, GL_STREAM_READ);
		glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		r.fence = glfn.glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
		if (glGetError() == GL_NO_ERROR) gBldReads.push_back(r);
		else freeBuildingRead(r);
	}
}

// Compares an engine texture's pixels with the lights and the references, and finds or orders its picture.
static void matchBuildingTexture(GLuint name, const std::vector<uint8_t>& live, int w, int h) {
	const int light = matchLight(live.data(), w, h);
	// it blooms by the stock frame's brightness, and still has a picture if it has a master
	if (light >= 0 && gBldLights[light].bright > 0.0f) {
		gLightTex.emplace_back(name, light);
		if (!gBldLights[light].mask.empty()) uploadLampMask(light);
	}
	bool opaque = true;
	for (size_t i = 3; i < live.size() && opaque; i += 4) opaque = live[i] == 255;
	std::vector<float> grey;
	// a see-through texture is an effect frame: only clear masters are compared with it, and the other way round
	if (!greyUnit(live.data(), (size_t)w * h, grey, !opaque)) return;
	// A true match correlates 1.000 on every map measured; look-alike textures reach 0.96.
	int best = -1;
	float bestCorr = 0.99f, print[BLD_PRINT * BLD_PRINT];
	greyPrint(grey, w, h, print);
	for (int k = 0; k < (int)gBldMasters.size(); ++k) {
		const BldMaster& m = gBldMasters[k];
		if (m.rw != w || m.rh != h || m.clear == opaque) continue;
		for (const BldRef& ref : m.refs) {
			const float c = correlateRef(grey, print, ref);
			if (c >= bestCorr) { bestCorr = c; best = k; }
		}
	}
	if (best < 0 || gBldMasters[best].failed) return;
	BldSwap s = { best };
	colourSums(live, gBldMasters[best].clear, s.sum);
	glBindTexture(GL_TEXTURE_2D, name);
	glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &s.edge[0]);
	glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &s.edge[1]);
	glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, &s.edge[2]);
	auto it = std::find_if(gBldSwaps.begin(), gBldSwaps.end(), [&](const BldSwap& o) {
		return o.master == best && std::equal(s.sum, s.sum + 3, o.sum) && std::equal(s.edge, s.edge + 3, o.edge);
	});
	if (it == gBldSwaps.end()) it = gBldSwaps.insert(it, s);
	it->used = true;
	gSwapOf[name] = &*it;
}

// Looks at the oldest engine texture that was ordered; false when it has not arrived.
static bool takeBuildingRead() {
	if (gBldReads.empty() || glfn.glClientWaitSync(gBldReads[0].fence, 0, 0) == GL_TIMEOUT_EXPIRED) return false;
	const BldRead r = gBldReads[0];
	gBldReads.erase(gBldReads.begin());
	std::vector<uint8_t> live((size_t)r.w * r.h * 4);
	glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, r.buf);
	const void* const px = glfn.glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY);
	if (px) memcpy(live.data(), px, live.size());
	const bool whole = px && glfn.glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
	freeBuildingRead(r);
	if (whole) matchBuildingTexture(r.name, live, r.w, r.h);
	return true;
}

// The longest and the total time of a per-frame job, for Info, which clears them: a stutter while textures load.
struct WorkTime { double longest, total; };
struct WorkTimer {
	WorkTime& work;
	LARGE_INTEGER start;
	explicit WorkTimer(WorkTime& w) : work(w) { QueryPerformanceCounter(&start); }
	double ms() const {
		LARGE_INTEGER now, perSecond;
		QueryPerformanceCounter(&now);
		QueryPerformanceFrequency(&perSecond);
		return 1000.0 * (double)(now.QuadPart - start.QuadPart) / (double)perSecond.QuadPart;
	}
	~WorkTimer() {
		const double t = ms();
		work.longest = (std::max)(work.longest, t);
		work.total += t;
	}
	WorkTimer(const WorkTimer&) = delete;
	WorkTimer& operator=(const WorkTimer&) = delete;
};
static WorkTime gBldWork = {};

// Runs once per frame. Costs two int reads, ensureGLReady's two GL queries and a pass over the pictures when nothing is
// new. Else it works for about BLD_FRAME_MS, a piece at a time: comparing the engine's textures that have arrived, and
// bringing the pictures that the worker has decoded to the graphics card.
// Loading needs no GL, so it starts at the first Mode 5 frame (usually the menu), not when the terrain first sets
// up GL: spawned inside a base, the terrain is not drawn and the references never loaded.
static const double BLD_FRAME_MS = 2.0;
static void tickBuildings() {
	if (!gBldSupported) return;
	WorkTimer timer(gBldWork);
	const int form = packing() + 2 * gBldSmall;
	if (!gBldEnabled || gBldForm != form || (gBldNoRelief && wantsBuildingRelief())) {
		if (gBldGeneration != INT_MIN && gGlReady && wglGetCurrentContext() == gLastContext) dropBuildingSwaps(false);
		gBldForm = form;
		gBldNoRelief = false;
		return;
	}
	if (gMode != 5) return; // nothing draws the pictures, but they stay on the card: a look at stock and back is instant
	if (!gBldLoaded) {
		if (!gBldLoad) {
			gBldLoad = new BldLoad();
			gBldLoad->dir = gBldDir = getPluginSubdir("TangerineTrees\\buildings");
			gBldLoad->done = 0;
			gBldLoad->decoded = 0;
			gBldLoad->started = GetTickCount();
			gBldLoad->outOfMemory = false;
			HANDLE t = startLoader(buildingLoadWorker, gBldLoad);
			if (t) CloseHandle(t);
			else gBldLoad->done = 1;
			return;
		}
		if (InterlockedCompareExchange(&gBldLoad->done, 0, 0) == 0) return;
		gBldMasters = std::move(gBldLoad->out);
		gBldLights = std::move(gBldLoad->lights);
		gFxBloom = std::move(gBldLoad->fxBloom);
		gBloomDefaults = gFxBloom;
		gBloomDefaultsRead = true;
		ensureUserBloom();
		for (const auto& r : gBloomUser) applyBloomItem(r.first, r.second); // the player's values over the defaults
		const DWORD ms = GetTickCount() - gBldLoad->started;
		const bool outOfMemory = gBldLoad->outOfMemory;
		delete gBldLoad;
		gBldLoad = NULL;
		gBldLoaded = true;
		if (outOfMemory) warn("TangerineTrees: building references not loaded, out of memory");
		else print("TangerineTrees: %s building references loaded in %s ms", std::to_string(gBldMasters.size()).c_str(),
			std::to_string(ms).c_str());
	}
	if (!ensureGLReady() || !glfn.hasPbo || !glfn.hasSync) return; // both are in every OpenGL that has the shaders' 3.3
	const GLuint* names = NULL;
	int count = 0;
	if (!readTexCache(gBldSurface, names, count) || (gBldMasters.empty() && gBldLights.empty())) return;
	if (*gTexGeneration != gBldGeneration || count < gBldScanned) { // flushed: the engine deleted every name
		dropBuildingSwaps(false, true);
		gBldGeneration = *gTexGeneration;
		gBldFlushed = GetTickCount() | 1;
	}
	if (gBldFlushed && (int)(GetTickCount() - gBldFlushed) > 60000) { // signed: the | 1 may be a millisecond ahead
		dropUnusedSwaps(SIZE_MAX);
		gBldFlushed = 0;
	}
	pumpBuildingDecode();
	if (!gBldUpload && gBldReads.empty() && gBldScanned >= count) return;

	ScopedGlUploadState guard;
	glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	glPixelStorei(GL_PACK_ROW_LENGTH, 0);
	glPixelStorei(GL_PACK_SKIP_ROWS, 0);
	glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
	GLint packBuf = 0;
	glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &packBuf);
	glfn.glActiveTexture(GL_TEXTURE0);
	while (glGetError() != GL_NO_ERROR) {}
	orderBuildingReads(names, count);
	for (bool more = true; more && timer.ms() < BLD_FRAME_MS;) {
		more = takeBuildingRead();
		if (gBldUpload) {
			uploadBuildingPiece();
			more = true;
		}
		pumpBuildingDecode();
	}
	glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)packBuf);
	glPopClientAttrib();
}

// Screens on models (display stands, pads) are drawn by the stock shape code, which the building shader's glow never
// reaches. A batch whose texture is a swapped master with a whole-screen glow mask is marked for bloom at its bloom.csv
// strength k: alpha factors (CONSTANT_ALPHA, ZERO), the blend colour's alpha set so the batch leaves 0.7 * (1 - k).
// Shapes draw with blending on (Info's counts showed every screen batch blended), so the colour factors stay as they
// are; a darkening batch (source factor ZERO) is not marked. endFieldMark and the saved blend colour put everything back.
// Info counts, since the last Info, the batches drawn with a whole-screen master, by outcome: SCREEN_* below.
enum { SCREEN_MARKED, SCREEN_BLOOM_OFF, SCREEN_NOT_WHOLE, SCREEN_NO_ALPHA, SCREEN_DARKENS, SCREEN_LAYERS, SCREEN_HAZED,
	SCREEN_IN_BUILDING, SCREEN_OUTCOMES, SCREEN_NONE = SCREEN_OUTCOMES };
static unsigned gScreenSeen[SCREEN_OUTCOMES] = {};
struct ScreenMarkState { FieldMarkState fm; GLfloat color[4]; };
// The picture to draw in place of the engine's texture tex, NULL when it has none or not yet.
static const BldSwap* swapOf(GLuint tex) {
	const auto it = gSwapOf.find(tex);
	if (it == gSwapOf.end()) return NULL;
	it->second->seen = true;
	return it->second->ready ? it->second : NULL;
}
// Returns SCREEN_MARKED when the mark is set (endScreenMark puts it back), else why not.
static int beginScreenMark(ScreenMarkState& st, const BldMaster* m) {
	if (!m || !m->glow) return SCREEN_NONE;
	if (gBloom <= 0.0f || !glfn.hasSeparateBlend || !glfn.glBlendColor) return SCREEN_BLOOM_OFF;
	if (!m->glowWhole || m->bloomDim >= 100) return SCREEN_NOT_WHOLE;
	GLboolean mask[4] = {};
	glGetBooleanv(GL_COLOR_WRITEMASK, mask);
	if (!mask[3]) return SCREEN_NO_ALPHA;
	st.fm.constant = false; // the screen's own blend colour is saved in st.color
	st.fm.blend = glIsEnabled(GL_BLEND);
	glGetIntegerv(GL_BLEND_SRC_RGB, &st.fm.src);
	glGetIntegerv(GL_BLEND_DST_RGB, &st.fm.dst);
	glGetIntegerv(GL_BLEND_SRC_ALPHA, &st.fm.srcA);
	glGetIntegerv(GL_BLEND_DST_ALPHA, &st.fm.dstA);
	if (st.fm.blend && st.fm.src == GL_ZERO) return SCREEN_DARKENS;
	glGetFloatv(GL_BLEND_COLOR, st.color);
	if (!st.fm.blend) glEnable(GL_BLEND);
	glfn.glBlendFuncSeparate(st.fm.blend ? st.fm.src : GL_ONE, st.fm.blend ? st.fm.dst : GL_ZERO, GL_CONSTANT_ALPHA, GL_ZERO);
	glfn.glBlendColor(0.0f, 0.0f, 0.0f, 0.7f * m->bloomDim / 100.0f);
	gGlowSeen = true;
	return SCREEN_MARKED;
}
static void endScreenMark(const ScreenMarkState& st) {
	endFieldMark(st.fm);
	glfn.glBlendColor(st.color[0], st.color[1], st.color[2], st.color[3]);
}

// Tells the structure or shape program, bound by beginStructureFog, which master the next batch draws, and binds that
// master's relief. NULL: the engine's own texture.
static void setBatchMaster(const BldMaster* m, bool shape) {
	float v[8] = { 0.0f, 0.0f, -1.0f };
	if (m && m->reliefTex && gBatchRelief) {
		if (m->glow && !shape) gGlowSeen = true;
		v[0] = 1.0f;
		v[1] = m->mat + 256.0f * m->bloomDim + (m->glass ? 65536.0f : 0.0f);
		if (m->antiTile && gAntiTile && !shape) {
			v[2] = m->at[4];
			std::copy(m->at, m->at + 4, v + 4);
		}
		if (gReliefBound != m->reliefTex) {
			GLint active = GL_TEXTURE0;
			glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
			glfn.glActiveTexture(GL_TEXTURE7);
			glBindTexture(GL_TEXTURE_2D, m->reliefTex);
			glfn.glActiveTexture((GLenum)active);
			gReliefBound = m->reliefTex;
		}
	}
	if (memcmp(v, gMasterSent[shape], sizeof(v)) == 0) return;
	memcpy(gMasterSent[shape], v, sizeof(v));
	glfn.glUniform4fv(shape ? gLocShapeMaster : gLocStructMaster, 2, v);
}

static void* gOrigSurfaceFlush = NULL;
typedef void(__thiscall* SurfaceFlushFn)(void* self, int prim, int* idx, int* verts, int* normals, int* uvs,
	int* colors, int* haze, int arrays);
// A partly lit lamp's mark: the batch drawn again with the mask as its texture, changing alpha only, by coverage as in
// beginFieldMark. The flush binds the texture from self + 0x244 at every call. The first draw may have used the shape
// shader; its depth is the fixed one's (ftransform), and a small offset keeps rounding from hiding the mark.
static bool drawLampMark(char* self, GLuint mask, float k, int prim, int* idx, int* verts, int* normals, int* uvs,
	int* colors, int* haze, int arrays) {
	FieldMarkState fm;
	if (!beginFieldMark(fm, true, k)) return false;
	glfn.glBlendFuncSeparate(GL_ZERO, GL_ONE, fm.constant ? GL_CONSTANT_ALPHA : GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
	glPushAttrib(GL_DEPTH_BUFFER_BIT | GL_POLYGON_BIT | GL_ENABLE_BIT);
	glDepthMask(GL_FALSE);
	glDepthFunc(GL_LEQUAL);
	glDisable(GL_ALPHA_TEST);
	glEnable(GL_POLYGON_OFFSET_FILL);
	glPolygonOffset(-1.0f, -1.0f);
	GLuint* const tex = (GLuint*)(self + 0x244);
	const GLuint own = *tex;
	*tex = mask;
	((SurfaceFlushFn)gOrigSurfaceFlush)(self, prim, idx, verts, normals, uvs, colors, haze, arrays);
	*tex = own;
	glPopAttrib();
	endFieldMark(fm);
	return true;
}

struct SoftFxState { GLint program, active, tex6, sampler6; bool alphaTest; };
static void resetSoftFxView() {
	gFxDepthValid = false;
	gFxDepthFailed = false; // avoid retrying every batch, but let the next view recover
	gPartView = 0;
}
static bool beginSoftFx(SoftFxState& st) {
	if (!gSoftFxProg || gSoftParticles <= 0.0f || gFxDepthFailed) return false;
	if (!gGlReady || !gLastContext || wglGetCurrentContext() != gLastContext) return false;
	if (!glIsEnabled(GL_BLEND) || !glIsEnabled(GL_DEPTH_TEST) || !glIsEnabled(GL_TEXTURE_2D)) return false;
	GLboolean depthWrite = GL_TRUE;
	glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrite);
	if (depthWrite) return false;
	GLint srcRgb = 0, dstRgb = 0;
	glGetIntegerv(GL_BLEND_SRC_RGB, &srcRgb);
	glGetIntegerv(GL_BLEND_DST_RGB, &dstRgb);
	const bool isAlpha = (dstRgb == GL_ONE_MINUS_SRC_ALPHA) && (srcRgb == GL_SRC_ALPHA || srcRgb == GL_ONE);
	const bool isAdd = (dstRgb == GL_ONE) && (srcRgb == GL_ONE || srcRgb == GL_SRC_ALPHA);
	if (!isAlpha && !isAdd) return false;
	float alphaRef = -1.0f;
	if (glIsEnabled(GL_ALPHA_TEST)) {
		GLint alphaFunc = GL_ALWAYS;
		glGetIntegerv(GL_ALPHA_TEST_FUNC, &alphaFunc);
		if (alphaFunc != GL_GREATER) return false;
		glGetFloatv(GL_ALPHA_TEST_REF, &alphaRef);
	}
	GLint vp[4] = {};
	glGetIntegerv(GL_VIEWPORT, vp);
	if (vp[2] < 16 || vp[3] < 16) return false;
	float proj[16] = {};
	glGetFloatv(GL_PROJECTION_MATRIX, proj);
	if (fabsf(proj[15]) > 1e-4f || proj[14] >= -1e-6f || proj[10] >= -0.5f) return false;
	GLint readFbo = 0, readBuf = GL_BACK, drawFbo = 0, depthBits = 0;
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
	glGetIntegerv(GL_DEPTH_BITS, &depthBits);
	if (readFbo != drawFbo || !depthBits) {
		gFxDepthValid = false;
		return false;
	}
	glGetIntegerv(GL_READ_BUFFER, &readBuf);

	glGetIntegerv(GL_CURRENT_PROGRAM, &st.program);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &st.active);
	glfn.glActiveTexture(GL_TEXTURE6);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &st.tex6);
	st.sampler6 = 0;
	if (glfn.hasSamplers) {
		glGetIntegerv(GL_SAMPLER_BINDING, &st.sampler6);
		if (st.sampler6) glfn.glBindSampler(6, 0);
	}
	auto restoreTex6 = [&]() {
		glBindTexture(GL_TEXTURE_2D, (GLuint)st.tex6);
		if (glfn.hasSamplers && st.sampler6) glfn.glBindSampler(6, (GLuint)st.sampler6);
		glfn.glActiveTexture((GLenum)st.active);
	};
	glBindTexture(GL_TEXTURE_2D, TEX_ID_FX_DEPTH);
	if (gFxDepthW != vp[2] || gFxDepthH != vp[3]) {
		while (glGetError() != GL_NO_ERROR) {}
		{
			ScopedGlUploadState glGuard;
			glfn.glActiveTexture(GL_TEXTURE6);
			glBindTexture(GL_TEXTURE_2D, TEX_ID_FX_DEPTH);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, vp[2], vp[3], 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
		}
		if (glGetError() != GL_NO_ERROR) {
			gFxDepthW = gFxDepthH = 0;
			gFxDepthValid = false;
			gFxDepthFailed = true;
			restoreTex6();
			return false;
		}
		glfn.glActiveTexture(GL_TEXTURE6);
		glBindTexture(GL_TEXTURE_2D, TEX_ID_FX_DEPTH);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
		gFxDepthW = vp[2];
		gFxDepthH = vp[3];
		gFxDepthValid = false;
	}
	const bool vpChanged = (vp[0] != gFxVp[0] || vp[1] != gFxVp[1] || vp[2] != gFxVp[2] || vp[3] != gFxVp[3]);
	const bool projChanged = memcmp(proj, gFxProj, sizeof(proj)) != 0;
	const bool srcChanged = (readFbo != gFxReadFbo || readBuf != gFxReadBuf);
	if (!gFxDepthValid || vpChanged || projChanged || srcChanged) {
		while (glGetError() != GL_NO_ERROR) {}
		glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vp[0], vp[1], vp[2], vp[3]);
		if (glGetError() != GL_NO_ERROR) {
			gFxDepthValid = false;
			gFxDepthFailed = true;
			restoreTex6();
			return false;
		}
		memcpy(gFxVp, vp, sizeof(vp));
		memcpy(gFxProj, proj, sizeof(proj));
		gFxReadFbo = readFbo;
		gFxReadBuf = readBuf;
		gFxDepthValid = true;
	}
	glfn.glActiveTexture((GLenum)st.active);
	int fogMode = 0;
	float fogCol[4] = {}, fogStart = 0.0f, fogEnd = 1.0f, fogDensity = 0.0f;
	if (glIsEnabled(GL_FOG)) {
		GLint m = 0;
		glGetIntegerv(GL_FOG_MODE, &m);
		if (m == GL_LINEAR) fogMode = 1;
		else if (m == GL_EXP) fogMode = 2;
		else if (m == GL_EXP2) fogMode = 3;
		if (fogMode > 0) {
			if (!isAdd) glGetFloatv(GL_FOG_COLOR, fogCol);
			glGetFloatv(GL_FOG_START, &fogStart);
			glGetFloatv(GL_FOG_END, &fogEnd);
			glGetFloatv(GL_FOG_DENSITY, &fogDensity);
		}
	}
	glfn.glUseProgram(gSoftFxProg);
	if (gLocSoftVpOrigin >= 0) glfn.glUniform2f(gLocSoftVpOrigin, (float)vp[0], (float)vp[1]);
	if (gLocSoftVpSize >= 0) glfn.glUniform2f(gLocSoftVpSize, (float)vp[2], (float)vp[3]);
	if (gLocSoftProjZ >= 0) glfn.glUniform2f(gLocSoftProjZ, proj[10], proj[14]);
	if (gLocSoftDist >= 0) glfn.glUniform1f(gLocSoftDist, gSoftParticles);
	if (gLocSoftScaleRgb >= 0) glfn.glUniform1i(gLocSoftScaleRgb, (srcRgb == GL_ONE) ? 1 : 0);
	if (gLocSoftAlphaRef >= 0) glfn.glUniform1f(gLocSoftAlphaRef, alphaRef);
	if (gLocSoftFogMode >= 0) glfn.glUniform1i(gLocSoftFogMode, fogMode);
	if (gLocSoftFogColor >= 0) glfn.glUniform3f(gLocSoftFogColor, fogCol[0], fogCol[1], fogCol[2]);
	if (gLocSoftFogParams >= 0) glfn.glUniform3f(gLocSoftFogParams, fogStart, fogEnd, fogDensity);
	// The shader tests source alpha. Testing the faded output again cuts off the soft edge.
	st.alphaTest = alphaRef >= 0.0f;
	if (st.alphaTest) glDisable(GL_ALPHA_TEST);
	return true;
}
static void endSoftFx(const SoftFxState& st) {
	if (st.alphaTest) glEnable(GL_ALPHA_TEST);
	glfn.glUseProgram((GLuint)st.program);
	GLint active = GL_TEXTURE0;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
	glfn.glActiveTexture(GL_TEXTURE6);
	glBindTexture(GL_TEXTURE_2D, (GLuint)st.tex6);
	if (glfn.hasSamplers && st.sampler6) glfn.glBindSampler(6, (GLuint)st.sampler6);
	glfn.glActiveTexture((GLenum)active);
}

// What the render hooks below are drawing, for the flush hook that every batch passes.
static bool gInStructure = false; // a building, with the structure program
static const char* gBldDrawing = NULL; // the InteriorShape being drawn, until its first batch gives the matrix
static bool gShapeFogSync = false, gShapeRelief = false, gInMoveable = false, gInShapeBase = false, gInForceField = false;
static bool gInGlowFx = false;
static float gFxBloomK = 1.0f; // the glowing effect's bloom.csv strength

// The shape program stays on from one batch of an object to the next: all its draws go through hookSurfaceFlush, so
// nothing stock is drawn in between. Another kind of batch and the object's end (hookShapeRender) take it off. Asking for
// the driver's state and switching twice for every batch took a tenth of the frame with 32 players in view.
static StructFogState gHeldShape;
static int gHeldKind = 0; // 0: not on, else what it was switched on for

static void releaseShape() {
	if (gHeldKind) endStructureFog(gHeldShape);
	gHeldKind = 0;
}

static bool holdShape(const char* surface, bool relief, bool hazed, int lightMode, int lightMask) {
	const int kind = 1 + relief + 2 * lightMode;
	if (gHeldKind != kind) {
		releaseShape();
		if (beginStructureFog(surface, gHeldShape, gShapeFogSync, relief, true, hazed, lightMode, lightMask)) gHeldKind = kind;
		return gHeldKind != 0;
	}
	const float haze = hazed ? 1.0f : 0.0f;
	if (gShapeSent.hazed != haze) glfn.glUniform1f(gLocShapeHasHaze, gShapeSent.hazed = haze);
	if (gShapeSent.lightMask != lightMask) glfn.glUniform1i(gLocShapeLightMask, gShapeSent.lightMask = lightMask);
	return true;
}

#ifndef TANGERINE_TEST
// InteriorShape::RenderImage::render vtable hook: recolours fog only. Scoping, culling, geometry and the
// stock fog amount are untouched, and any failed check leaves the stock draw exactly as it was.
static void* gOrigInteriorRender = NULL;

static void __fastcall hookInteriorRender(void* self, void* /*edx*/, void* rc) {
	StructFogState st;
	bool active = false;
	if (rc) gBldSurface = *(const char* const*)rc;
	{
		LARGE_INTEGER now;
		QueryPerformanceCounter(&now);
		if (gMode > 0 && (!gSkyLightTick.QuadPart ||
			(gSkySnapFreq.QuadPart > 0 && (now.QuadPart - gSkyLightTick.QuadPart) * 60 > gSkySnapFreq.QuadPart)))
			refreshSkyLighting();
	}
	gAtSeed = (float)(((uintptr_t)self >> 4) % 1021); // each building keeps its render image while it exists
	// With the camera inside a building the engine draws that building before the terrain, so the sky has to be
	// sampled and the haze bank drawn here: at the terrain it would be painted over the walls.
	if (self && rc && gBackdrop == BackdropPending && gMode == 5 && gSkyBlend > 0.001f) {
		const char* surface = *(const char* const*)rc;
		const char* camera = *((const char* const*)rc + 1);
		if (surface && camera && *(const int*)(camera + 0x04) == 0 &&
			(*(void* const* const*)surface)[0x144 / 4] == SET_DEPTH_MODE && ensureGLReady()) {
			gSceneValid = false;
			drawBackdrop(camera);
			gBackdrop = BackdropDone;
		}
	}
	const char* maskSurface = rc ? *(const char* const*)rc : NULL;
	const char* maskCamera = rc ? *((const char* const*)rc + 1) : NULL;
	const bool view3D = maskSurface && maskCamera && *(const int*)(maskCamera + 0x04) == 0 &&
		(*(void* const* const*)maskSurface)[0x144 / 4] == SET_DEPTH_MODE;
	if (view3D && gMode > 0) {
		captureCamera(); // before beginStructureFog lights the relief with it
		if (gWet != 0.0f) moveWet(); // and draws what still lies there from the last map
	}
	// gHasLastWrittenWorldHaze: the Mode 5 world haze sync (SetWorldHaze) is live right now.
	const bool fogSync = gWorldHazeSync && gHasLastWrittenWorldHaze && !gSkyClamp;
	const bool relief = !gSwapOf.empty();
	if (self && rc && gMode == 5 && (fogSync || relief || gSkyLightActive) &&
		// The multitexture path must serve every batch: the glBegin path blends one layer per pass instead.
		*GFX_HAS_VERTEX_ARRAYS && *GFX_USE_VERTEX_ARRAYS && *GFX_MIN_ARRAY_INDICES <= 0) {
		const char* surface = *(const char* const*)rc;
		const char* camera = *((const char* const*)rc + 1);
		if (camera && gWet != 0.0f) takeCamera(camera, gBldRot, gBldPos);
		active = surface && camera && *(const int*)(camera + 0x04) == 0 &&
			(*(void* const* const*)surface)[0x144 / 4] == SET_DEPTH_MODE &&
			*(const int*)(surface + 0x170) >= 3 && // base + lightmap + haze fit in one pass
			beginStructureFog(surface, st, fogSync, relief);
	}
	++gStructDraws[active ? 1 : 0];
	if (view3D) {
		captureBounceView("building");
		if (gMode > 0) captureAoIndoor();
	}
	BldStencil mask(true, view3D);
	gBldDrawing = view3D && self && sunMapWanted() ? (const char*)self - 0x270 : NULL;
	gInStructure = active;
	((TerrainRenderFn)gOrigInteriorRender)(self, rc);
	gInStructure = false;
	gBldDrawing = NULL;
	if (!active) return;
	endStructureFog(st);
}

// ShapeBase shapes (players, vehicles, weapons, turrets, items, static shapes, moveables) draw with GL lighting.
// Moveables also take building fog sync, relief and force-field bloom marks. Every non-MODULATE, translucent or
// normal-less batch stays stock.
static void* gOrigShapeRender = NULL;

// The player whose eyes the camera is at: Player::onSimRenderQueryImage (0x004ac4a0) still poses and queues its main
// image, but clears the byte that has BaseShadowRenderImage::render draw the model (image +0x8d; +0x8c is the engine's
// own shadow). This runs that draw with the byte set and gOwnDraw on, so the flush copies each mesh for the sun map and
// draws nothing. The engine's own call follows untouched. Then the same for what the player carries: getImage
// (0x004b1fc0) leaves out packs in first person, but they stay mounted. Drawing the weapon's meshes twice is harmless.
static void* const IMAGE_RENDER = (void*)0x00402150;    // BaseShadowRenderImage::render
static void* const MOUNT_TRANSFORM = (void*)0x004b1da0; // Player::getImageTransform: an item on the player, false: no such mount
typedef int(__thiscall* MountTransformFn)(void* player, int slot, float* out);
static bool gOwnItemsOk = false;                        // both begin with the known bytes

static void castOwnBody(char* image, void* rc) {
	char* const owner = image - 0x2ac;
	const char* surface = *(const char* const*)rc;
	char* camera = *((char* const*)rc + 1);
	if (*(char* const*)(image + 0x23c) != owner || !surface || !camera || *(const int*)(camera + 0x04) != 0 ||
		(*(void* const* const*)surface)[0x144 / 4] != SET_DEPTH_MODE)
		return;
	// The newest entry of the camera's visibility stack: 0 has TS::Camera::testVisibility (0x00582c20) keep every part,
	// in view or not. The stack may move while the model draws.
	const int depth = *(const int*)(camera + 0x120);
	auto visible = [&]() { return *(uint32_t**)(camera + 0x130) + depth - 1; };
	if (depth < 1 || depth > 256 || !isReadableMemoryRange(visible(), sizeof(uint32_t))) return;
	const uint32_t seen = *visible();
	*visible() = 0;
	gOwnDraw = true;
	auto draw = [&](char* img, void* render) {
		const char shadow = img[0x8c], model = img[0x8d];
		img[0x8c] = 0;
		img[0x8d] = 1;
		((TerrainRenderFn)render)(img, rc);
		img[0x8c] = shadow;
		img[0x8d] = model;
	};
	draw(image, gOrigShapeRender);
	for (int i = 0; i < 8 && gOwnItemsOk; ++i) {
		char* item = owner + 0x16cc + i * 0x374;
		float mount[13], place[13];
		if (*(const int*)(item - 0x28) == -1 || !*(void* const*)(item + 0x88)) continue; // no item, or no model
		if (!(((MountTransformFn)MOUNT_TRANSFORM)(owner, i, mount) & 0xff)) continue;
		memcpy(place, item + 0x50, sizeof(place));
		mountOnBody(mount, (const float*)(owner + 0xa0), (float*)(item + 0x50));
		if (i == 0) { // the weapon is the one item the engine has placed itself this frame: Info compares
			gOwnGunOff = 0.0f;
			for (int k = 1; k < 13; ++k) gOwnGunOff = (std::max)(gOwnGunOff, fabsf(((const float*)(item + 0x50))[k] - place[k]));
		}
		draw(item, IMAGE_RENDER);
		memcpy(item + 0x50, place, sizeof(place));
		++gSunStats.ownItems;
	}
	gOwnDraw = false;
	gSunMesh.faces = 0;
	*visible() = seen;
}

static void __fastcall hookShapeRender(void* self, void* /*edx*/, void* rc) {
	noteSeeThrough((const char*)self);
	if (self && rc && ((const char*)self)[0x8d] == 0 && sunMapWanted()) {
		++gSunStats.hidden;
		castOwnBody((char*)self, rc);
	}
	// The main image sits at ShapeBase+0x2ac; Car keeps an array of these images elsewhere, so check the owner.
	const char* owner = self ? (const char*)self - 0x2ac : NULL;
	const bool moveable = owner && *(void* const*)owner == MOVEABLE_VTABLE;
	// Force fields: in stock scripts the six DoorForceField datablocks are the only Moveables with isTranslucent, a byte
	// at datablock +0xf4 (StaticBaseData::unpack) that StaticShape's query (0x004dde10) reads through owner +0x7e8.
	const char* data = moveable ? *(const char* const*)(owner + 0x7e8) : NULL;
	// A shape in front of a building still casts contact shadows. A translucent force field leaves the building's depth,
	// so it keeps the building's mark.
	BldStencil unmask(false, !(data && data[0xf4] != 0));
	const bool prevFogSync = gShapeFogSync, prevRelief = gShapeRelief;
	const bool prevInMoveable = gInMoveable, prevInShapeBase = gInShapeBase, prevInForceField = gInForceField;
	gInForceField = data && data[0xf4] != 0 && gMode > 0;
	gShapeFogSync = moveable && gWorldHazeSync && gHasLastWrittenWorldHaze && !gSkyClamp;
	gShapeRelief = moveable && !gSwapOf.empty();
	const char* surface = rc ? *(const char* const*)rc : NULL;
	const char* camera = rc ? *((const char* const*)rc + 1) : NULL;
	const bool okEnv = gMode == 5 && *GFX_HAS_VERTEX_ARRAYS && *GFX_USE_VERTEX_ARRAYS &&
		*GFX_MIN_ARRAY_INDICES <= 0 && surface && camera && *(const int*)(camera + 0x04) == 0 &&
		(*(void* const* const*)surface)[0x144 / 4] == SET_DEPTH_MODE && !glIsEnabled(GL_FOG);
	if (!okEnv || !(gShapeLight || gShapeFogSync || gShapeRelief)) {
		((TerrainRenderFn)gOrigShapeRender)(self, rc);
		gShapeFogSync = prevFogSync; gShapeRelief = prevRelief;
		gInMoveable = prevInMoveable; gInShapeBase = prevInShapeBase; gInForceField = prevInForceField;
		return;
	}
	gInShapeBase = true;
	gInMoveable = moveable;
	releaseShape(); // should one object ever be drawn inside another
	((TerrainRenderFn)gOrigShapeRender)(self, rc);
	releaseShape();
	gShapeFogSync = prevFogSync; gShapeRelief = prevRelief;
	gInMoveable = prevInMoveable; gInShapeBase = prevInShapeBase; gInForceField = prevInForceField;
}

// Effects glow: each of these render images flushes its batches through drawSurfaceToBitmap before it returns, and
// while one renders they are marked for bloom by coverage (beginFieldMark). 0-4 always glow: laser and repair beams,
// lightning, swoosh trails, tracers (they draw through TS::PointArray). 5: fxRenderImage, the model of every explosion
// and projectile (shape instance at +0x74); 6: TribesShadowRenderImage, which draws the jet flame (Player+0xd84, shape
// instance at +0x88) and every shape's shadow. 5 and 6 glow only when the model is in GLOW_SHAPES. name: the
// bloom.csv row of an effect without a model.
struct FxHook { void** slot; const BYTE* orig; BYTE head[8]; int shapeAt; const char* name; };
static const FxHook FX_HOOKS[] = {
	{ (void**)0x0065e244, (const BYTE*)0x004c59e0, { 0x83, 0xec, 0x4c, 0x8b, 0x44, 0x24, 0x50, 0x53 }, -1, "beam" }, // laser beam
	{ (void**)0x0065e47c, (const BYTE*)0x004c8910, { 0x81, 0xec, 0xcc, 0x00, 0x00, 0x00, 0x53, 0x8b }, -1, "lightning" },
	{ (void**)0x0065e71c, (const BYTE*)0x004c9ee0, { 0x81, 0xec, 0xc8, 0x00, 0x00, 0x00, 0x53, 0x8b }, -1, "repair" }, // repair beam
	{ (void**)0x0065db90, (const BYTE*)0x004bdab0, { 0x83, 0xec, 0x44, 0x56, 0x8b, 0xf1, 0x80, 0x7e }, -1, "trail" }, // swoosh trail
	{ (void**)0x0065dbd0, (const BYTE*)0x004c02c0, { 0x83, 0xec, 0x54, 0x53, 0x56, 0x8b, 0xf1, 0xd9 }, -1, "tracer" },
	{ (void**)0x0064bcc8, (const BYTE*)0x00558b20, { 0x81, 0xec, 0x88, 0x00, 0x00, 0x00, 0x53, 0x55 }, 0x74, NULL }, // fx model
	{ (void**)0x00660328, (const BYTE*)0x00402150, { 0x81, 0xec, 0x88, 0x00, 0x00, 0x00, 0x83, 0x49 }, 0x88, NULL }, // jet
};
static const int FX_HOOK_COUNT = sizeof(FX_HOOKS) / sizeof(FX_HOOKS[0]);
static void* gOrigFxRender[FX_HOOK_COUNT] = {};

// The model file a shape instance draws: its resource (+0x94), whose name ResourceManager::lock reads at +0x28.
static bool readShapeName(const char* inst, char* out, size_t len) {
	__try {
		const char* res = inst ? *(const char* const*)(inst + 0x94) : NULL;
		const char* name = res ? *(const char* const*)(res + 0x28) : NULL;
		if (!name) return false;
		size_t i = 0;
		for (; i + 1 < len && name[i]; ++i) out[i] = name[i];
		out[i] = 0;
		return i > 0;
	} __except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// The effect model's bloom strength: 0 when it does not glow, else its bloom.csv strength (1 when unlisted).
static float glowFxModel(const char* image, int shapeAt) {
	char name[64];
	if (!image || !readShapeName(*(const char* const*)(image + shapeAt), name, sizeof(name))) return 0.0f;
	const bool glow = glowShapeName(name);
	bool seen = false;
	for (int i = 0; i < gFxSeenCount && !seen; ++i) seen = strcmp(gFxSeen[i] + 1, name) == 0;
	if (!seen && gFxSeenCount < 24 && strlen(name) < 23) {
		gFxSeen[gFxSeenCount][0] = glow ? '*' : ' ';
		strcpy_s(gFxSeen[gFxSeenCount++] + 1, 23, name);
	}
	if (!glow) return 0.0f;
	const char* base;
	size_t n;
	shapeBaseName(name, base, n);
	noteSeenEffect(base, n);
	return fxBloomStrength(base, n);
}

static bool isJetFlameShape(const char* image, int shapeAt) {
	char name[64];
	if (!image || !readShapeName(*(const char* const*)(image + shapeAt), name, sizeof(name))) return false;
	const char* base; size_t n;
	shapeBaseName(name, base, n);
	return (n == 6 && (_strnicmp(base, "lflame", 6) == 0 || _strnicmp(base, "mflame", 6) == 0 || _strnicmp(base, "hflame", 6) == 0));
}

template <int I> static void __fastcall hookFxRender(void* self, void* /*edx*/, void* rc) {
	noteSeeThrough((const char*)self);
	const bool was = gInGlowFx;
	const bool wasSoft = gInSoftFx;
	const float wasK = gFxBloomK;
	gFxBloomK = !(gMode > 0 && gBloom > 0.0f) ? 0.0f : FX_HOOKS[I].shapeAt < 0 ?
		fxBloomStrength(FX_HOOKS[I].name, strlen(FX_HOOKS[I].name)) : glowFxModel((const char*)self, FX_HOOKS[I].shapeAt);
	gInGlowFx = gFxBloomK > 0.0f;
	if (gMode > 0 && gSoftParticles > 0.0f) {
		switch (I) {
		case 3: gInSoftFx = true; break;
		case 5: gInSoftFx = self && *(const int*)((const char*)self + 4) == 1; break;
		case 6: gInSoftFx = isJetFlameShape((const char*)self, FX_HOOKS[I].shapeAt); break;
		default: gInSoftFx = false; break;
		}
	} else {
		gInSoftFx = false;
	}
	if (FX_HOOKS[I].shapeAt < 0 && gMode > 0 && gBloom > 0.0f)
		noteSeenEffect(FX_HOOKS[I].name, strlen(FX_HOOKS[I].name));
	((TerrainRenderFn)gOrigFxRender[I])(self, rc);
	gInGlowFx = was;
	gInSoftFx = wasSoft;
	gFxBloomK = wasK;
}
static void* const FX_HOOK_FNS[FX_HOOK_COUNT] = { (void*)hookFxRender<0>, (void*)hookFxRender<1>,
	(void*)hookFxRender<2>, (void*)hookFxRender<3>, (void*)hookFxRender<4>, (void*)hookFxRender<5>,
	(void*)hookFxRender<6> };

// Rain and snow: Snowfall::Image::render, its one draw function. It still runs, for its drops, its sound and its option,
// but while ours are on its flush is dropped and applyFxaa draws ours (drawWeather). The view is noted here.
static void** const WEATHER_RENDER_SLOT = (void**)0x0065fa70;
static void* const WEATHER_RENDER_ORIG = (void*)0x004dac50;
static const char* const WEATHER_POOL = (const char*)0x007269a0;  // the most drops at +0, those the map wants at +8
static const bool* const WEATHER_OPTION = (const bool*)0x006d4438; // $pref::weatherPrecipitation
static void* gOrigWeatherRender = NULL;

static void __fastcall hookWeatherRender(void* self, void* /*edx*/, void* rc) {
	const char* const surface = rc ? *(const char* const*)rc : NULL;
	const char* const camera = rc ? *((const char* const*)rc + 1) : NULL;
	const bool view3D = surface && camera && *(const int*)(camera + 0x04) == 0 &&
		(*(void* const* const*)surface)[0x144 / 4] == SET_DEPTH_MODE;
	Weather& w = gWx;
	bool ours = view3D && gHudHooked && gMode > 0 && gWeather > 0.0f && *WEATHER_OPTION && !gBounceDebug && !gReflectDebug &&
		ensureGLReady() && ensureWeather();
	if (ours) {
		glGetFloatv(GL_PROJECTION_MATRIX, w.proj);
		glGetIntegerv(GL_VIEWPORT, w.vp);
		glGetFloatv(GL_DEPTH_RANGE, w.range);
		ours = w.proj[11] == -1.0f && w.proj[15] == 0.0f && w.proj[5] > 0.0f && w.vp[2] > 0 && w.vp[3] > 0;
	}
	gWxSwallow = ours;
	((TerrainRenderFn)gOrigWeatherRender)(self, rc);
	gWxSwallow = false;
	if (!ours) return;
	takeCamera(camera, w.rot, w.pos);
	const bool rain = WEATHER_POOL[0x20064] != 0;
	const int most = *(const int*)WEATHER_POOL, wanted = *(const int*)(WEATHER_POOL + 8);
	w.rain = rain;
	w.amount = most > 0 ? (float)wanted / (float)most : 1.0f;
	memcpy(w.wind, WEATHER_POOL + 0x20058, sizeof(w.wind));
	for (float& v : w.wind) if (!isfinite(v)) v = 0.0f;
	memcpy(w.haze, surface + 0x30, sizeof(w.haze));
	for (float& v : w.haze) v = isfinite(v) ? clampUnit(v) : 0.5f;
	w.object = (const char*)self - 0x7c;
	static LARGE_INTEGER last = {}, freq = {};
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
	moveWeather(last.QuadPart ? (float)((double)(now.QuadPart - last.QuadPart) / (double)freq.QuadPart) : 0.0f);
	last = now;
	w.pending = true;
	gWxSeen = 60;
}

// Weather under a roof. The game asks the Snowfall object about itself in every view (Snowfall::processQuery): there it
// hides the weather in rooms that cannot see out, but also on some open ledges of buildings, and fades its sound by a step
// a frame, so in a tenth of a second at 500 frames. We know the roofs, so ours is never hidden and its sound
// follows what falls around the camera (hearWeather). Rain under a roof has its own sound: rain_indoor.ogg, a loop beside the game's, for which that one
// fades down. The volumes count downwards: 0 full, 0.069 for each halving, 1 silent.
typedef bool (__thiscall* WeatherQueryFn)(void* self, int* query);
typedef const void* const* (__thiscall* SfxFindFn)(void* sfx, int id);
typedef const void* (__thiscall* StringInsertFn)(void* table, const char* text, int caseSensitive);
typedef int (__thiscall* SfxPlayFn)(void* sfx, const void* file, float priority, const void* profile);
typedef int (__thiscall* SfxSelectFn)(void* sfx, int handle);
typedef void (__thiscall* SfxVolumeFn)(void* sfx, float quieter);
typedef void (__thiscall* SfxDoFn)(void* sfx);
static void** const WEATHER_QUERY_SLOT = (void**)0x0065faf8;
static void* const WEATHER_QUERY_ORIG = (void*)0x004da2d0;
static const int SFX_RAIN = 0x6ddfe;   // the game's SoundRain
static void* gOrigWeatherQuery = NULL;
static const void* gRoofRainFor = NULL; // the Snowfall object that was given its loop, if there is a file for it
static int gRoofRainSeen = 0;          // frames until it counts as gone

static void* soundManager() {
	void* const manager = *(void* const*)0x006d4fbc;
	return manager ? ((void* (__thiscall*)(void*, int))(*(void***)manager)[0x6c / 4])(manager, 0x15) : NULL;
}

static float quieterBy(float share) { return share > 0.0f ? (std::min)(1.0f, -0.069f * log2f(share)) : 1.0f; }

static void stopRoofRain() {
	void* const sfx = gRoofRain ? soundManager() : NULL;
	if (sfx && ((SfxSelectFn)0x00562ba0)(sfx, gRoofRain)) {
		((SfxDoFn)0x00561d30)(sfx); // stop
		((SfxDoFn)0x00561df0)(sfx); // release
	}
	gRoofRain = 0;
	gRoofRainFor = NULL;
	gRoofIn = 0.0f;
}

static bool __fastcall hookWeatherQuery(void* self, void* /*edx*/, int* query) {
	const bool view = *query == 0x402;
	const bool answer = ((WeatherQueryFn)gOrigWeatherQuery)(self, query);
	const bool ours = *WEATHER_OPTION && gMode > 0 && gWeather > 0.0f && gHudHooked && !gWxFailed;
	if (view && ours) query[2] = 1; // draw it
	void* const sfx = view ? soundManager() : NULL;
	if (!sfx) return answer;
	const bool rain = ((const char*)self)[0x101] != 0;
	if (gRoofRainFor != self) {
		stopRoofRain();
		gRoofRainFor = self;
		const void* const* sound = rain ? ((SfxFindFn)0x00562510)(sfx, SFX_RAIN) : NULL;
		const void* const* like = sound ? ((SfxFindFn)0x00562af0)(sfx, *(const int*)(sound + 1)) : NULL;
		if (like) {
			float profile[11]; // the rain's own, but silent: the volumes below count from there
			memcpy(profile, like, sizeof(profile));
			profile[2] = 1.0f;
			gRoofRain = ((SfxPlayFn)0x005633f0)(sfx, ((StringInsertFn)0x00416da0)((void*)0x006ffc9c, "rain_indoor.wav", 0),
				*(const float*)(sound + 2), profile);
		}
	}
	gRoofRainSeen = 30;
	if (gRoofRain && !((SfxSelectFn)0x00562ba0)(sfx, gRoofRain)) { // the sound was started anew
		stopRoofRain();
		return answer;
	}
	static DWORD last = 0;
	const DWORD now = GetTickCount();
	gRoofIn += ((ours ? gWx.muffled : 0.0f) - gRoofIn) * (1.0f - expf(-(float)(std::min)(now - last, (DWORD)100) / 400.0f)); // evens out jumps
	last = now;
	if (gRoofRain) ((SfxVolumeFn)0x00561e70)(sfx, (ours ? quieterBy(sqrtf(gRoofIn)) : 1.0f) - 1.0f);
	// The game's own goes on from what stands here, 0.01 at most in its next frame; 0.35 is what it uses in a closed room.
	if (ours) ((float*)self)[0x74 / 4] = (std::min)(0.35f, quieterBy(sqrtf(1.0f - gRoofIn)));
	return answer;
}
#endif

// Forgets all held parts (HeldPart); what the graphics card is still drawing stays valid. What the sun's shadow map was to
// draw of them in this view is left out: once, when the buffer is full or the map changes.
static bool emptyParts() {
	gCasters.erase(std::remove_if(gCasters.begin(), gCasters.end(), [](const SunBatch& b) { return b.vbo != 0; }), gCasters.end());
	gParts.clear();
	gPart = NULL;
	gPartEnd = 0;
	gPartGeneration = *gTexGeneration;
	while (glGetError() != GL_NO_ERROR) {}
	if (!gPartVbo) glfn.glGenBuffers(1, &gPartVbo);
	glfn.glBindBuffer(GL_ARRAY_BUFFER, gPartVbo);
	glfn.glBufferData(GL_ARRAY_BUFFER, PART_ROOM, NULL, GL_STATIC_DRAW);
	glfn.glBindBuffer(GL_ARRAY_BUFFER, 0);
	return glGetError() == GL_NO_ERROR;
}

// Once a view: nobody else's buffer or culling may be in the way, and ours must still be there.
static bool partsReady() {
	if (gPartView) return gPartView > 0;
	gPartView = -1;
	gPartSkip = 0;
	if (!gGlReady || wglGetCurrentContext() != gLastContext || !glfn.glIsBuffer) return false;
	GLint buffer = 0, side = 0;
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
	glGetIntegerv(GL_CULL_FACE_MODE, &side);
	if (buffer || side != GL_BACK || glIsEnabled(GL_CULL_FACE)) return false;
	const bool there = gPartVbo && glfn.glIsBuffer(gPartVbo);
	if (!there) gPartVbo = 0;
	if ((!there || gPartGeneration != *gTexGeneration) && !emptyParts()) return false;
	gPartView = 1;
	return true;
}

// The corners of face f, counter-clockwise as seen from where it looks: some models mix both ways, and the graphics card
// goes by that. The first corner stays the first.
static void faceCorners(int f, const float* verts, const int* corners, const int* uvCorners, const float* planes, int* out,
	int* uvOut) {
	const float *a = verts + 4 * corners[f * 3], *b = verts + 4 * corners[f * 3 + 1], *c = verts + 4 * corners[f * 3 + 2];
	const float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
	const float* n = planes + 4 * f;
	const bool turned = (u[1] * v[2] - u[2] * v[1]) * n[0] + (u[2] * v[0] - u[0] * v[2]) * n[1] + (u[0] * v[1] - u[1] * v[0]) * n[2] < 0.0f;
	for (int k = 0; k < 3; ++k) {
		const int from = f * 3 + (turned && k ? 3 - k : k);
		out[k] = corners[from];
		uvOut[k] = uvCorners[from];
	}
}

// The engine is about to prepare a mesh. Is it a part we hold? Then it gets one triangle of it, or all of them if we are
// to hold it from now on. Returns how many corners it gets, 0: let it go its own way.
static int pickPart(int faces, const float* verts, const int* corners, const int* uvCorners, const float* planes,
	const float* eye, int* kept, int* uvKept) {
	gPart = NULL;
	if (!gHoldParts || gMode != 5 || gOwnDraw || !gPartSurface || faces <= 0 || faces > 65536 || !partsReady()) return 0;
	HeldPart& p = gParts[planes];
	if (p.changes > 4) return 0;
	bool same = p.faces == faces && p.corners == corners;
	if (same && p.held) {
		gPartFirst = p.turn * 3;
		faceCorners(p.turn, verts, corners, uvCorners, planes, kept, uvKept);
		for (int k = 0; k < 3; ++k) same = same && !memcmp(verts + 4 * kept[k], &p.copy[(gPartFirst + k) * 16], 12);
		p.turn = (p.turn + 1) % faces;
	}
	if (!same) {
		const int changes = p.changes + (p.faces != 0);
		p = HeldPart();
		p.corners = corners;
		p.faces = faces;
		p.changes = changes;
		float lo[3] = { FLT_MAX, FLT_MAX, FLT_MAX }, hi[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
		for (int i = 0; i < faces * 3; ++i)
			for (int c = 0; c < 3; ++c) {
				lo[c] = (std::min)(lo[c], verts[4 * corners[i] + c]);
				hi[c] = (std::max)(hi[c], verts[4 * corners[i] + c]);
			}
		for (int c = 0; c < 3; ++c) p.mid[c] = 0.5f * (lo[c] + hi[c]);
		p.radius = 0.5f * sqrtf((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]));
	}
	const float d[3] = { eye[0] - p.mid[0], eye[1] - p.mid[1], eye[2] - p.mid[2] };
	float clear = 0.0f; // how near its middle must be: a little before the haze begins
	if (!readEngine(&clear, gPartSurface + 0x28, sizeof(clear))) return 0;
	clear = clear * 0.99f - p.radius;
	if (!(clear > 0.0f) || !(d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < clear * clear)) return 0;
	if (!p.held) {
		// ponytail: a single view with more than 100,000 such corners would start over in every frame; more room then
		if (gPartEnd + faces * 3 * PART_CORNER > PART_ROOM) { emptyParts(); return 0; }
		gPartFirst = 0;
		for (int f = 0; f < faces; ++f) faceCorners(f, verts, corners, uvCorners, planes, kept + f * 3, uvKept + f * 3);
	}
	gPartKept = p.held ? 3 : faces * 3;
	memcpy(gPartSpot, verts + 4 * kept[0], sizeof(gPartSpot));
	gPart = &p;
	return gPartKept;
}

// For one batch: if it is the part picked last, the engine's arrays ({count, capacity, -, -, data}) point at the held
// corners, and are put back at the end. Object lights, marks and shaders work as with the engine's own corners.
struct PartDraw {
	int *place[9], was[9];
	bool on = false, card = false;

	PartDraw(const char* s, const int* idx, int* verts, int* normals, int* uvs, int* colors, int* haze, int arrays) {
		HeldPart* const p = gPart;
		gPartSurface = s;
		if (!p || verts[0] != gPartKept || memcmp((const void*)(intptr_t)verts[4], gPartSpot, sizeof(gPartSpot)) != 0) return; // another batch
		const int all = p->faces * 3;
		const char *const pos = (const char*)(intptr_t)verts[4], *const nrm = (const char*)(intptr_t)normals[4],
			*const uv = (const char*)(intptr_t)uvs[4];
		const bool lit = normals[0] != 0;
		const bool plain = arrays && uvs[0] == gPartKept && !uvs[5] && !colors[0] && (!lit || normals[0] == gPartKept);
		if (!p->held && gPartKept == all) { // its first draw, with all its corners
			if (!plain) { p->changes = 5; return; }
			p->copy.assign((size_t)all * PART_CORNER, 0);
			memcpy(p->copy.data(), pos, (size_t)all * 16);
			if (lit) memcpy(&p->copy[(size_t)all * 16], nrm, (size_t)all * 16);
			memcpy(&p->copy[(size_t)all * 32], uv, (size_t)all * 8);
			p->at = gPartEnd;
			gPartEnd += (all * PART_CORNER + 15) & ~15; // positions start at whole corners of 16 bytes (SunMesh.held)
			glfn.glBindBuffer(GL_ARRAY_BUFFER, gPartVbo);
			glfn.glBufferSubData(GL_ARRAY_BUFFER, p->at, (GLsizeiptr)p->copy.size(), p->copy.data());
			glfn.glBindBuffer(GL_ARRAY_BUFFER, 0);
			p->held = true;
			p->lit = lit;
		} else if (p->held) {
			bool same = plain && (p->lit || !lit) && !memcmp(uv, &p->copy[(size_t)all * 32 + gPartFirst * 8], 24);
			for (int k = 0; k < 3 && lit && same; ++k) same = !memcmp(nrm + k * 16, &p->copy[(size_t)(all + gPartFirst + k) * 16], 12);
			if (!same) { p->held = false; ++p->changes; } // drawn once more as it was, and taken anew the next time
		}
		// Where the engine reads the corners itself (an environment map, small batches), it gets those in memory.
		card = *GFX_HAS_VERTEX_ARRAYS && *GFX_USE_VERTEX_ARRAYS && *GFX_MIN_ARRAY_INDICES <= idx[0] &&
			*(const int*)(s + 0x244) != *(const int*)(s + 0x180);
		const int from = card ? p->at : (int)(intptr_t)p->copy.data();
		int* const at[9] = { verts, verts + 4, normals, normals + 4, uvs, uvs + 4, uvs + 5, colors, haze };
		const int now[9] = { all, from, lit && p->lit ? all : 0, from + all * 16, all, from + all * 32, 0, 0, 0 };
		for (int i = 0; i < 9; ++i) {
			place[i] = at[i];
			was[i] = *at[i];
			*at[i] = now[i];
		}
		if (card) glfn.glBindBuffer(GL_ARRAY_BUFFER, gPartVbo);
		if (!gPartSkip) gPartSkip = turnedAway();
		if (gPartSkip == GL_FRONT) glCullFace(GL_FRONT);
		glEnable(GL_CULL_FACE);
		on = true;
	}
	~PartDraw() {
		if (!on) return;
		for (int i = 0; i < 9; ++i) *place[i] = was[i];
		glDisable(GL_CULL_FACE);
		if (gPartSkip == GL_FRONT) glCullFace(GL_BACK);
		if (card) glfn.glBindBuffer(GL_ARRAY_BUFFER, 0);
	}
	// The side of the faces turned away from the camera. A face that looks at it has its corners (faceCorners) clockwise on
	// the screen when the matrix that takes a direction from the eye to the screen's x, y and depth has a positive
	// determinant. And the engine has told OpenGL that clockwise is the front (0x00422110).
	static GLenum turnedAway() {
		GLint front = 0;
		glGetIntegerv(GL_FRONT_FACE, &front);
		float mv[16], pr[16], m[3][3];
		glGetFloatv(GL_MODELVIEW_MATRIX, mv);
		glGetFloatv(GL_PROJECTION_MATRIX, pr);
		const int row[3] = { 0, 1, 3 };
		for (int r = 0; r < 3; ++r)
			for (int c = 0; c < 3; ++c) {
				m[r][c] = 0.0f;
				for (int k = 0; k < 4; ++k) m[r][c] += pr[row[r] + 4 * k] * mv[k + 4 * c];
			}
		const bool clockwise = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
			m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]) > 0.0f;
		return clockwise == (front == GL_CW) ? GL_BACK : GL_FRONT;
	}
};

// The engine's math object (0x006d5bf8 points to it; one class per CPU type) has at vtable +4 the step that keeps a
// mesh's faces turned towards the camera: TS::CelAnimMesh::render (0x00586500) calls it before each flush with the whole
// mesh in object space. It returns the number of corners kept and lists their vertex numbers. The engine's own result
// is passed on untouched, but for parts we hold (pickPart) and castOwnBody's unseen draw; noteCaster reads the inputs
// when that mesh is flushed.
static void** const ENGINE_MATH = (void**)0x006d5bf8;
static void** const PLAIN_CULL_SLOT = (void**)0x006648a8;            // the plain class's entry (vtable 0x006648a4, +4)
static BYTE* const PLAIN_CULL = (BYTE*)0x0050cb70;                   // and its routine, 1020 bytes
static void* gOrigCullFaces = NULL;
typedef int(__fastcall* CullFacesFn)(void* self, void* edx, int faces, const float* verts, const int* corners,
	const int* uvCorners, const float* planes, const float* eye, int* keptCorners, int* keptUvCorners);

static int __fastcall hookCullFaces(void* self, void* edx, int faces, const float* verts, const int* corners,
	const int* uvCorners, const float* planes, const float* eye, int* keptCorners, int* keptUvCorners) {
	float front[3];
	if (gOwnDraw && faces > 0) {
		eyeBeforeFirstFace(verts, corners, planes, front);
		eye = front;
		++gSunStats.ownMeshes;
	}
	int kept = pickPart(faces, verts, corners, uvCorners, planes, eye, keptCorners, keptUvCorners);
	if (!kept) kept = ((CullFacesFn)gOrigCullFaces)(self, edx, faces, verts, corners, uvCorners, planes, eye, keptCorners,
		keptUvCorners);
	gSunMesh.faces = 0;
	if (gShapeShadow && kept > 0) {
		gSunMesh = { faces, verts, corners, kept, keptCorners[0], gPart && gPart->held ? gPart->at / 16 + 1 : 0 };
		++gSunStats.meshes;
	}
	return kept;
}

// OpenGL::Surface::drawSurfaceToBitmap (0x00424790): uvs = four texcoord arrays {count, cap, -, -, data}, haze = the
// per-vertex haze amounts (1 = none). Its layer count and haze test are repeated here exactly.
static void __fastcall hookSurfaceFlush(void* self, void* /*edx*/, int prim, int* idx, int* verts, int* normals,
	int* uvs, int* colors, int* haze, int arrays) {
	if (gOwnDraw || gWxSwallow || gDropTerrain) { // not drawn; the flush would also have dropped a used-up environment map
		if (gOwnDraw) noteCaster(verts);
		if (gDropTerrain) dropTerrainDraw();
		int* const tex = (int*)((char*)self + 0x244);
		if (*tex == *(const int*)((const char*)self + 0x180)) *tex = -1;
		return;
	}
	CPU_MARK("all batches");
	GLuint* const base = (GLuint*)((char*)self + 0x244); // the base texture's name, which the engine binds from here
	// Between a flush of its cache and the next tick, the engine's names may already be other textures'.
	const bool remastered = gMode == 5 && gBldEnabled && *gTexGeneration == gBldGeneration;
	const BldSwap* const swap = remastered ? swapOf(*base) : NULL;
	const BldMaster* const master = swap ? &gBldMasters[swap->master] : NULL;
	const auto draw = [&]() {
		CPU_MARK("all batches: the engine's own part");
		const GLuint own = *base;
		if (swap) *base = swap->tex;
		((SurfaceFlushFn)gOrigSurfaceFlush)(self, prim, idx, verts, normals, uvs, colors, haze, arrays);
		if (swap) *base = own;
	};
	// Buildings: ITRRender::renderSurfacesOGLSP (0x004f8840) sets each material's state, then flushes here.
	if (gInStructure) {
		updateStructBloomMark();
		setBatchMaster(master, false);
	}
	if (gBldDrawing) {
		BldDrawn drawn = { gBldDrawing, {} };
		glGetFloatv(GL_MODELVIEW_MATRIX, drawn.modelview);
		gBldDrawn.push_back(drawn);
		gBldDrawing = NULL;
	}
	if (!gInStructure && !gInForceField && !gInGlowFx && !gInSoftFx) noteCaster(verts); // before unmask's scope
	const PartDraw part((const char*)self, idx, verts, normals, uvs, colors, haze, arrays); // after noteCaster: it reads verts
	BldStencil unmask(false, looseBatchClearsMask());
	const char* s = (const char*)self;
	int layers = *(const int*)(s + 0x244) == *(const int*)(s + 0x180);
	for (int i = 0; i < 4; ++i) layers += uvs[i * 5] != 0;
	bool hazed = false;
	for (int i = 0; i < haze[0] && !hazed; ++i) hazed = ((const float*)haze[4])[i] != 1.0f;
	FieldMarkState fm;
	// Object lights: one texture layer, no haze pass, outside buildings; marked by coverage like an effect, at the
	// bound frame's strength, so the bloom blinks with the light.
	// Force fields that are no doors (StaticShapes) are known by their pictures, forcefield_wall~*.
	const BldLight* const lamp = !remastered || gBloom <= 0.0f || gInForceField || gInGlowFx || gInStructure || layers != 1 || hazed ? NULL :
		lightOf(*base);
	const bool wall = lamp && lamp->name == "forcefield_wall", field = gInForceField || wall;
	const float fieldK = gInForceField ? fxBloomStrength("forcefield", 10) : wall ? (std::min)(gWallBloomMost, fxBloomStrength("forcefield_wall", 15)) : 0.0f;
	const float lightK = lamp && !field ? lightBloom(*base) : 0.0f;
	const GLuint lampMask = lightK > 0.0f && !lamp->mask.empty() ? TEX_ID_LAMP_MASKS + (GLuint)(lamp - gBldLights.data()) : 0;
	if (field && gBloom > 0.0f) noteSeenEffect(wall ? "forcefield_wall" : "forcefield", wall ? 15 : 10);
	const bool marked = field ? fieldK > 0.0f && beginFieldMark(fm, false, fieldK) :
		gInGlowFx ? beginFieldMark(fm, true, gFxBloomK) : lightK > 0.0f && !lampMask && beginFieldMark(fm, true, lightK);
	auto lampMark = [&]() {
		if (lampMask && drawLampMark((char*)self, lampMask, lightK, prim, idx, verts, normals, uvs, colors,
			haze, arrays)) { --gFxDraws; ++gLightDraws; }
	};
	if (marked && lightK > 0.0f) { --gFxDraws; ++gLightDraws; }
	// Model screens: one texture layer, at +0x244 (drawSurfaceToBitmap binds it from there), and no haze pass, so
	// the flush changes no blend state of its own while the mark is set.
	ScreenMarkState sm;
	int why = SCREEN_NONE;
	if (!marked && master && master->glow)
		why = gInStructure ? SCREEN_IN_BUILDING : layers != 1 ? SCREEN_LAYERS : hazed ? SCREEN_HAZED :
			beginScreenMark(sm, master);
	if (why != SCREEN_NONE) ++gScreenSeen[why];
	const bool screen = why == SCREEN_MARKED;
	if (!gInShapeBase) {
		SoftFxState sfx;
		const bool soft = gInSoftFx && !gInStructure && !gInForceField && layers == 1 && !hazed &&
			*(const int*)(s + 0x264) == 1 /* MODULATE */ && beginSoftFx(sfx);
		if (soft) ++gSoftFxDraws;
		const bool boxed = gInStructure && beginLightBox(prim, idx, verts, uvs);
		draw();
		if (boxed) endLightBox();
		if (soft) endSoftFx(sfx);
		if (marked) endFieldMark(fm);
		if (screen) endScreenMark(sm);
		lampMark();
		return;
	}
	const int shadeSource = *(const int*)(s + 0x218);
	const bool hasNormals = normals && normals[0] != 0;
	const bool glLit = shadeSource == 4 && hasNormals;
	const bool doPerPixel = gShapeLight && glLit;
	const bool doMoveableFx = gInMoveable && (gShapeFogSync || gShapeRelief);
	int lightMask = 0;
	if (glLit) {
		const int maxLights = (std::min)(8, (std::max)(0, *(const int*)(s + 0x23c)));
		for (int i = 0; i < maxLights; ++i) {
			if (*(const int*)(s + 0x284 + i * 4) != 0) lightMask |= (1 << i);
		}
	}
	const int lightMode = doPerPixel ? 1 : (glLit ? 2 : 0);
	const bool active = (doPerPixel || doMoveableFx) &&
		layers == 1 && *(const int*)(s + 0x264) == 1 /* MODULATE */ && *(const int*)(s + 0x154) == 0 &&
		*(const int*)(s + 0x170) >= 2 && holdShape(s, gShapeRelief && master && master->reliefTex, hazed, lightMode, lightMask);
	if (active) setBatchMaster(master, true);
	else releaseShape();
	++gShapeDraws[active ? 1 : 0];
	if (active && lightMode == 1) ++gShapeLitDraws;
	draw();
	if (marked) endFieldMark(fm);
	if (screen) endScreenMark(sm);
	if (lampMask) releaseShape(); // the mark is a stock draw
	lampMark();
}

// ITRInstance::setDetailByPixels (0x004f3890, "Box3F::contains" in the export) picks an interior's detail level from
// its size on screen and relights it at each change. The size comes from the depth of the base's centre along the view,
// so near a big base the level, and its lighting, flip as the camera moves or turns. Its one call, in
// InteriorShape::RenderImage::render, is redirected here; scaling the size keeps every level to k times its range.
static void* const ITR_DETAIL_BY_PIXELS = (void*)0x004f3890;
static BYTE* const ITR_DETAIL_CALL = (BYTE*)0x0049db11; // e8 rel32, after fstp [esp] of the pixel size
typedef void(__fastcall* DetailByPixelsFn)(void* itr, void* edx, float pixels);

static void __fastcall hookDetailByPixels(void* itr, void* edx, float pixels) {
	if (gMode == 5) pixels *= gBldDetailRange;
	((DetailByPixelsFn)ITR_DETAIL_BY_PIXELS)(itr, edx, pixels);
}

static bool patchDetailCall() {
	static const BYTE before[3] = { 0xd9, 0x1c, 0x24 };
	BYTE* call = ITR_DETAIL_CALL;
	if (!isReadableMemoryRange(call - 3, 8) || memcmp(call - 3, before, 3) != 0 || call[0] != 0xe8) return false;
	if ((BYTE*)ITR_DETAIL_BY_PIXELS != call + 5 + *(const int32_t*)(call + 1)) return false;
	DWORD previous, ignored;
	if (!VirtualProtect(call + 1, 4, PAGE_EXECUTE_READWRITE, &previous)) return false;
	*(int32_t*)(call + 1) = (int32_t)((BYTE*)hookDetailByPixels - (call + 5)); // setup runs at a frame's end, between draws
	VirtualProtect(call + 1, 4, previous, &ignored);
	FlushInstructionCache(GetCurrentProcess(), call, 5);
	return true;
}

// SimGui::TSControl::onRender (0x005578a0) draws the 3D view, then calls SimGui::Control::onRender, which draws its
// child controls: the HUD. That one call is redirected here, so FXAA runs on the finished view and never on the HUD.
static void* const CONTROL_RENDER = (void*)0x00546890;   // SimGui::Control::onRender
static BYTE* const TS_HUD_CALL = (BYTE*)0x00557cb3;       // e8 rel32, after push eax/ecx/edx/ebp, mov ecx, esi
typedef void(__fastcall* ControlRenderFn)(void* ctl, void* edx, int* surface, int a, int* b, int* c);

static void discardPostView() {
	gAoProjValid = gAoIndoor = false;
	gBounceView = gBounceClean = false;
	gGroundDrop = 0;
	gBldMaskFrame = 0;
	gWx.pending = false;
	endSunView();
}

static void postBeforeHud(const void* ctl) {
	resetSoftFxView();
	if (gMode > 0) moveWet();
	const bool wantPost = (gWx.pending || gFxaa || gSharpen > 0.0f || gSunShafts > 0.0f || gBloom > 0.0f ||
		gAo > 0.0f || gSunShadow > 0.0f || gAoDebug || gradeActive() || bounceWanted() || reflectWanted()) && gMode > 0;
	// ensureGLReady also detects a reused context handle and lost objects, so a HUD-first frame (indoors,
	// or right after Alt-Tab) rebuilds here instead of waiting for the terrain pass to restore post (M8).
	if (wantPost && ctl && ensureGLReady() && wglGetCurrentContext() == gLastContext) {
		// The control's rectangle in window pixels (Control::localToGlobalCoord: positions summed up the parents).
		// The top control (the canvas content) spans the window, so its extent is the window's size.
		const char* p = (const char*)ctl;
		const char* root = p;
		int left = 0, top = 0;
		for (int depth = 0; p && depth < 64; ++depth, p = *(const char* const*)(p + 0xcc)) {
			left += *(const int*)(p + 0x1f0);
			top += *(const int*)(p + 0x1f4);
			root = p;
		}
		const int w = *(const int*)((const char*)ctl + 0x1f8), h = *(const int*)((const char*)ctl + 0x1fc);
		const int winW = *(const int*)(root + 0x1f8), winH = *(const int*)(root + 0x1fc);
		const int x0 = (std::max)(0, left), x1 = (std::min)(winW, left + w);
		const int y0 = (std::max)(0, top), y1 = (std::min)(winH, top + h);
		if (x1 > x0 && y1 > y0) applyFxaa(x0, winH - y1, x1 - x0, y1 - y0);
		else {
			gShaftsLastRan = false;
			gShaftsLastSkip = "clipped view";
		}
	} else {
		gShaftsLastRan = false;
		gShaftsLastSkip = gMode <= 0 ? "mode 0" : (gSunShafts <= 0.0f ? "off" : "no post");
	}
	// Even a disabled or fully clipped view owns its terrain snapshot.
	discardPostView();
}

#ifndef TANGERINE_TEST
static void __fastcall hookTsHudRender(void* ctl, void* edx, int* surface, int a, int* b, int* c) {
	postBeforeHud(ctl);
	((ControlRenderFn)CONTROL_RENDER)(ctl, edx, surface, a, b, c);
}

static bool patchTsHudCall() {
	static const BYTE before[6] = { 0x50, 0x51, 0x52, 0x55, 0x8b, 0xce };
	BYTE* call = TS_HUD_CALL;
	if (!isReadableMemoryRange(call - 6, 11) || memcmp(call - 6, before, 6) != 0 || call[0] != 0xe8) return false;
	if ((BYTE*)CONTROL_RENDER != call + 5 + *(const int32_t*)(call + 1)) return false;
	DWORD previous, ignored;
	if (!VirtualProtect(call + 1, 4, PAGE_EXECUTE_READWRITE, &previous)) return false;
	*(int32_t*)(call + 1) = (int32_t)((BYTE*)hookTsHudRender - (call + 5)); // setup runs at a frame's end, between draws
	VirtualProtect(call + 1, 4, previous, &ignored);
	FlushInstructionCache(GetCurrentProcess(), call, 5);
	return true;
}
#endif

// ---------------------------------------------------------------------------------------
// SimTerrain::RenderImage::render vtable hook.

static void* gOrigTerrainRender = NULL;

static bool rgbMatchesApprox(const float a[3], const float b[3]) {
	return fabsf(a[0] - b[0]) < 1e-4f && fabsf(a[1] - b[1]) < 1e-4f && fabsf(a[2] - b[2]) < 1e-4f;
}

// The engine's own terrain. The terrain pass paints over all of it in Mode 5, so once it does, the engine only picks the
// squares: its draws are dropped (hookSurfaceFlush), and with them most of the work of preparing them. The pass lays down
// the depth in its place. In a frame where the pass does not run after all (a new map's textures are still loading), the
// engine starts again and draws.
// ponytail: squares further off still get their corners and their mixed textures, together a hundredth of a frame at 80 m/s;
// to skip those too takes a hook before the engine's first draw.
struct HiddenTerrain {
	void* const self;
	void* const rc;
	HiddenTerrain(void* s, void* r) : self(s), rc(r) {
		CPU_MARK("the engine's terrain routine");
		gDropTerrain = gMode == 5 && gTerrainCovered;
		gTerrainCovered = gTerrainUnseen = false;
		((TerrainRenderFn)gOrigTerrainRender)(self, rc);
		gDropTerrain = false;
		for (int i = 0; i < 2 && gTerrainUnseen; ++i)
			*(int*)((char*)*TERRAIN_RENDER_STATE_PTR + NEAR_SQUARES[i]) = gNearSquares[i];
	}
	~HiddenTerrain() {
		if (gTerrainUnseen && !gTerrainCovered) ((TerrainRenderFn)gOrigTerrainRender)(self, rc);
		gTerrainUnseen = false;
	}
	HiddenTerrain(const HiddenTerrain&) = delete;
	HiddenTerrain& operator=(const HiddenTerrain&) = delete;
};

static void __fastcall hookTerrainRender(void* self, void* /*edx*/, void* rc) {
	// Capture live rendered sky (stock or MarmaladeSkies) BEFORE stock terrain overdraws the viewport,
	// and optionally sync Tribes' global world fog color (surface +0x30) so distant bases/buildings
	// share the exact same atmospheric horizon haze as the terrain behind them!
	gHasSkyTex = gSkyBlitValid;
	gHasFrameStockHaze = false;
	// Mode 0 is stock: no provider probe and no post matrices (M9). The haze restore below still runs.
	if (gMode > 0) refreshSkyLighting();
	if (gBackdrop != BackdropDone) gSceneValid = false;
	resetSoftFxView(); // identical viewport and projection can still be a different camera
	// renderTerrainPass may return before reading this view's visibility and haze.
	gLastTrsVisDist = gLastTrsHazeDist = 0.0f;
	if (gMode > 0 && (gAo > 0.0f || gSunShadow > 0.0f || gAoDebug || gFxaa || gSharpen > 0.0f || gSunShafts > 0.0f || weatherWanted()))
		captureAoView(); // fillAllButSky and the sun shafts
	captureBounceView("terrain");
	if (rc && self) {
		char* camPre = *((char**)rc + 1);
		char* surfPre = *(char**)rc;
		void* setterPre = surfPre ? (*(void***)surfPre)[0x144 / 4] : NULL;
		const bool eligiblePre = (camPre && *(int*)(camPre + 0x04) == 0 && setterPre == SET_DEPTH_MODE);
		if (eligiblePre) {
			float curSurfHaze[3];
			memcpy(curSurfHaze, surfPre + 0x30, sizeof(curSurfHaze));
			for (int i = 0; i < 3; ++i) {
				if (!isfinite(curSurfHaze[i])) curSurfHaze[i] = 0.5f;
				else if (curSurfHaze[i] < 0.0f) curSurfHaze[i] = 0.0f;
				else if (curSurfHaze[i] > 1.0f) curSurfHaze[i] = 1.0f;
			}
			// Distinguish an engine/Sky::render refresh from our own prior override (M03).
			if (!gHasLastWrittenWorldHaze || !rgbMatchesApprox(curSurfHaze, gLastWrittenWorldHaze)) {
				memcpy(gMapStockHaze, curSurfHaze, sizeof(gMapStockHaze));
				gHasMapStockHaze = true;
				gHasLastWrittenWorldHaze = false;
			}
			const bool wantSkySync = (gMode == 5 && gHasTileArray && (gSkyBlend > 0.001f || gSkyAmbient > 0.001f));
			if (wantSkySync && ensureGLReady()) {
				memcpy(gFrameStockHaze, gHasMapStockHaze ? gMapStockHaze : curSurfHaze, sizeof(gFrameStockHaze));
				gHasFrameStockHaze = true;
				if (gBackdrop != BackdropDone) drawBackdrop(camPre);
				gBackdrop = BackdropUsed;
#ifndef TANGERINE_TEST
				if (gWorldHazeSync && gHasSkyAvg && gSkyBlend > 0.001f) {
					const float b = (std::max)(0.0f, (std::min)(1.0f, gSkyBlend));
					const float skyLum = 0.299f * gSkyHorizAvg[0] + 0.587f * gSkyHorizAvg[1] + 0.114f * gSkyHorizAvg[2];
					const float stockLum = (std::max)(0.299f * gFrameStockHaze[0] + 0.587f * gFrameStockHaze[1] + 0.114f * gFrameStockHaze[2], 1e-4f);
					const float adaptT = (b >= 0.5f) ? 1.0f : (b * 2.0f);
					const float adaptW = adaptT * adaptT * (3.0f - 2.0f * adaptT);
					const float cappedLum = (std::min)(stockLum, skyLum * 1.15f + 0.02f);
					const float targetLum = stockLum + (cappedLum - stockLum) * adaptW;
					const float stockScale = targetLum / stockLum;
					const float oneMinusB = 1.0f - b;
					const float oneMinusB2 = oneMinusB * oneMinusB;
					const float bWorld = 1.0f - oneMinusB2 * oneMinusB2;
					float synced[3] = {
						(std::min)(1.0f, (std::max)(0.0f, gFrameStockHaze[0] * stockScale * (1.0f - bWorld) + gSkyHorizAvg[0] * bWorld)),
						(std::min)(1.0f, (std::max)(0.0f, gFrameStockHaze[1] * stockScale * (1.0f - bWorld) + gSkyHorizAvg[1] * bWorld)),
						(std::min)(1.0f, (std::max)(0.0f, gFrameStockHaze[2] * stockScale * (1.0f - bWorld) + gSkyHorizAvg[2] * bWorld))
					};
					setSurfaceHazeColor(surfPre, synced);
					memcpy(gLastWrittenWorldHaze, synced, sizeof(gLastWrittenWorldHaze));
					gHasLastWrittenWorldHaze = true;
				} else if (gHasLastWrittenWorldHaze && gHasMapStockHaze) {
					setSurfaceHazeColor(surfPre, gMapStockHaze);
					gHasLastWrittenWorldHaze = false;
				}
#endif
			}
#ifndef TANGERINE_TEST
			else if (gHasLastWrittenWorldHaze && gHasMapStockHaze) {
				// Restore original map haze cleanly on skyless maps when disabled or worldHaze=0 (M03/L01).
				setSurfaceHazeColor(surfPre, gMapStockHaze);
				gHasLastWrittenWorldHaze = false;
			}
#endif
		}
	}

	if (gMode > 0 && rc && self) { // the camera's own matrix: building relief, contact shadows, sun shafts
		captureCamera();
#ifdef TT_GROUND_BENCH
		glGetFloatv(GL_MODELVIEW_MATRIX, groundMatrix);
#endif
		// SimTerrain::RenderImage +0x18 is its SimTerrain (constructor, 0x005352f0).
		if (!readEngine(&gSunWorld, (const char*)self + 0x18, sizeof(gSunWorld))) gSunWorld = NULL;
	}
	// SetContactMask(2), the default: terrain is marked like buildings, so only shapes cast contact shadows. With 1,
	// terrain in front of a building (the camera's own, drawn first) clears the building's mark.
	BldStencil unmask(gContactMask == 2);
	TerrainDrop drop(gMode == 5 && rc && self); // until return: the engine's terrain and the terrain pass
	HiddenTerrain hidden(self, rc);

	if ((gMode == 0 && !gDumpRequested) || !rc || !self) return;

	char* camera = *((char**)rc + 1);
	if (!camera || *(int*)(camera + 0x04) != 0) return;

	char* surface = *(char**)rc;
	void* setter = surface ? (*(void***)surface)[0x144 / 4] : NULL;
	if (setter != SET_DEPTH_MODE) return;

	if (gMode == 0 && gDumpRequested) {
		const char* trs = (const char*)(*TERRAIN_RENDER_STATE_PTR);
		if (trs) {
			const void* block = *(const void* const*)(trs + 0x58b0);
			if (block) {
				const uint8_t* matMap = *(const uint8_t* const*)((const char*)block + 0x00);
				const void* matList = *(const void* const*)((const char*)block + 0x04);
				if (matMap && matList && ensureGLReady()) {
					syncMaterialTextures(block, matMap, matList);
					gDumpRequested = false;
					writeMaterialsDump();
				}
			}
		}
		return;
	}

	renderTerrainPass(self, surface);
	if (drop.on) captureGroundDepth(gTerrainDrop);
}

// ---------------------------------------------------------------------------------------
// Console commands (strict finite-number validation per M20; zero GL calls on console thread).

static bool parseFiniteFloat(const char* text, float& out) {
	if (!text) return false;
	while (*text && isspace((unsigned char)*text)) ++text;
	if (!*text) return false;
	char* end = NULL;
	double val = strtod(text, &end);
	if (end == text) return false;
	while (*end && isspace((unsigned char)*end)) ++end;
	if (*end != '\0') return false;
	if (!isfinite(val) || val > (double)FLT_MAX || val < -(double)FLT_MAX) return false;
	out = (float)val;
	return true;
}

static bool parseStrictInt(const char* text, int& out) {
	if (!text) return false;
	while (*text && isspace((unsigned char)*text)) ++text;
	if (!*text) return false;
	char* end = NULL;
	long val = strtol(text, &end, 10);
	if (end == text) return false;
	while (*end && isspace((unsigned char)*end)) ++end;
	if (*end != '\0') return false;
	if (val < INT_MIN || val > INT_MAX) return false;
	out = (int)val;
	return true;
}

static void setConsoleVarSafe(const char* name, const char* value) {
#ifndef TANGERINE_TEST
	if (*CONSOLE) setVariable(name, value);
#else
	(void)name;
	(void)value;
#endif
}

static const char* modeName(int m) {
	switch (m) {
	case 0: return "0 (Stock)";
	case 1: return "1 (Physical Material)";
	case 2: return "2 (Grenade Elasticity)";
	case 3: return "3 (LOD Render Tier)";
	case 4: return "4 (Orientation & Transitions)";
	case 5: return "5 (Remaster)";
	default: return "Unknown";
	}
}

static void setMode(int m) {
	if (m < 0) m = 0;
	if (m > 5) m = 5;
	gMode = m;
	if (m > 0) gLastActiveMode = m;
	setConsoleVarSafe("TangerineTrees::Mode", modeName(gMode));
	setConsoleVarSafe("TangerineTrees::Enabled", gMode > 0 ? "True" : "False");
	print("TangerineTrees: mode = %s", modeName(gMode));
}

static const char* __cdecl cmdEnable(void*, int, int, const char**) {
	setMode(gLastActiveMode > 0 ? gLastActiveMode : 5);
	return "True";
}

static const char* __cdecl cmdDisable(void*, int, int, const char**) {
	setMode(0);
	return "True";
}

static const char* __cdecl cmdToggle(void*, int, int, const char**) {
	setMode(gMode == 0 ? (gLastActiveMode > 0 ? gLastActiveMode : 5) : 0);
	return gMode > 0 ? "True" : "False";
}

static const char* __cdecl cmdMode(void*, int, int argc, const char** argv) {
	int m = 0;
	if (argc < 2 || !parseStrictInt(argv[1], m)) {
		print("Usage: TangerineTrees::Mode(0=Stock|1=PhysMat|2=Elasticity|3=LOD|4=Orient|5=Remaster); current=%s",
			modeName(gMode));
		return "False";
	}
	setMode(m);
	return "True";
}

static const char* __cdecl cmdNextMode(void*, int, int, const char**) {
	setMode((gMode + 1) % 6);
	return "True";
}

static const char* __cdecl cmdSetAlpha(void*, int, int argc, const char** argv) {
	float a = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], a)) return "False";
	if (a < 0.0f) a = 0.0f;
	if (a > 1.0f) a = 1.0f;
	gAlpha = a;
	char buf[48];
	snprintf(buf, sizeof(buf), "%.2f", gAlpha);
	print("TangerineTrees: alpha = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetGrid(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v)) return "False";
	gShowGrid = v != 0;
	print("TangerineTrees: 8m square grid = %s", gShowGrid ? "on" : "off");
	return "True";
}

static const char* __cdecl cmdSetAniso(void*, int, int argc, const char** argv) {
	float a = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], a)) return "False";
	if (a < 1.0f) a = 1.0f;
	if (a > 16.0f) a = 16.0f;
	gAniso = a;
	gAnisoDirty = true;
	char buf[48];
	snprintf(buf, sizeof(buf), "%.0fx (max %.0fx)", gAniso, glfn.maxAniso);
	print("TangerineTrees: anisotropy = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetDetail(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 2.0f) v = 2.0f;
	gDetailStrength = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.2f", gDetailStrength);
	print("TangerineTrees: world detail strength = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetNormals(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 2.0f) v = 2.0f;
	gNormalStrength = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.2f", gNormalStrength);
	print("TangerineTrees: normal relief strength = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetLighting(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 2.0f) v = 2.0f;
	gLightingStrength = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.2f", gLightingStrength);
	print("TangerineTrees: material lighting/AO strength = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetSunDir(void*, int, int argc, const char** argv) {
	if (argc == 2 && (!_stricmp(argv[1], "map") || !_stricmp(argv[1], "auto") || !_stricmp(argv[1], "reset"))) {
		gCustomSunDirSet = false;
		gHillShadowSunDirty = true;
		print("TangerineTrees: sun direction = map's own (sky fallback)");
		return "True";
	}
	float x = 0.0f, y = 0.0f, z = 0.0f;
	if (argc < 4 || !parseFiniteFloat(argv[1], x) || !parseFiniteFloat(argv[2], y) || !parseFiniteFloat(argv[3], z))
		return "False";
	double lenSq = (double)x * (double)x + (double)y * (double)y + (double)z * (double)z;
	if (!isfinite(lenSq) || lenSq < 1e-8) return "False";
	double invLen = 1.0 / sqrt(lenSq);
	gSunDir[0] = (float)((double)x * invLen);
	gSunDir[1] = (float)((double)y * invLen);
	gSunDir[2] = (float)((double)z * invLen);
	gCustomSunDirSet = true;
	gHillShadowSunDirty = true;
	char buf[64];
	snprintf(buf, sizeof(buf), "(%.3f, %.3f, %.3f)", gSunDir[0], gSunDir[1], gSunDir[2]);
	print("TangerineTrees: sun direction = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetSkyBlend(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 1.0f) v = 1.0f;
	gSkyBlend = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.2f", gSkyBlend);
	print("TangerineTrees: sky horizon dissolve blend = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetSkyClamp(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v)) return "False";
	gSkyClamp = v != 0;
	print("TangerineTrees: far sky-dissolve horizon clamp = %s",
		gSkyClamp ? "on (legacy safeY)" : "off (exact screenUv.y)");
	return "True";
}

static const char* __cdecl cmdSetAtmoFog(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 2.0f) v = 2.0f;
	gAtmoFog = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.2f", gAtmoFog);
	print("TangerineTrees: layer-1 atmospheric & valley height fog = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetOcclusion(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 2.0f) v = 2.0f;
	gOcclusionStrength = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.2f", gOcclusionStrength);
	print("TangerineTrees: macro terrain occlusion = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetSkyAmbient(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 1.0f) v = 1.0f;
	gSkyAmbient = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.2f", gSkyAmbient);
	print("TangerineTrees: sky shadow ambient fill = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetWorldHaze(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v)) return "False";
	gWorldHazeSync = v != 0;
	gHasSkyAvg = false;
	print("TangerineTrees: world/building haze sync = %s", gWorldHazeSync ? "on" : "off");
	return "True";
}

static const char* __cdecl cmdSetMist(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v)) return "False";
	gMist = v != 0;
	print("TangerineTrees: horizon haze bank = %s", gMist ? "on" : "off");
	return "True";
}

static const char* __cdecl cmdSetFxaa(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v)) return "False";
	gFxaa = v != 0;
	print("TangerineTrees: FXAA = %s", gFxaa ? "on" : "off");
	return "True";
}

static const char* __cdecl cmdSetSharpen(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 1.0f) return "False";
	gSharpen = v;
	print("TangerineTrees: sharpening = %s", std::to_string(lroundf(v * 100.0f)).c_str());
	return "True";
}

static const char* __cdecl cmdSetBloom(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 4.0f) return "False";
	gBloom = v;
	print("TangerineTrees: bloom = %s%%", std::to_string(lroundf(v * 100.0f)).c_str());
	return "True";
}

// Per-item bloom, for the menu's Bloom per effect screen and the console. A key is a name from bloom.csv (a model,
// an effect, a light or a texture) or a weapon group ("#disc"), which sets all its parts.
static const char* __cdecl cmdBloomSection(void*, int, int argc, const char** argv) { // its name, "" past the end
	const int s = argc > 1 && argv[1] ? atoi(argv[1]) : -1;
	return s >= 0 && s < BLOOM_SECTION_COUNT ? BLOOM_SECTIONS[s] : "";
}
static const char* __cdecl cmdBloomEntry(void*, int, int argc, const char** argv) { // section, index: a key or ""
	static std::string result;
	std::vector<std::string> keys;
	if (argc > 2 && argv[1] && argv[2]) bloomSection(atoi(argv[1]), keys);
	const int i = argc > 2 && argv[2] ? atoi(argv[2]) : -1;
	result = i >= 0 && i < (int)keys.size() ? keys[i] : "";
	return result.c_str();
}
static const char* __cdecl cmdBloomEntryLabel(void*, int, int argc, const char** argv) {
	static std::string result;
	result = bloomLabel(argc > 1 && argv[1] ? argv[1] : "");
	return result.c_str();
}
static const char* __cdecl cmdBloomItemText(void*, int, int argc, const char** argv) {
	static std::string result;
	ensureUserBloom();
	result = bloomText(argc > 1 && argv[1] ? argv[1] : "");
	return result.c_str();
}
static const char* __cdecl cmdListBloomItems(void*, int, int, const char**) {
	ensureUserBloom();
	for (int s = 0; s < BLOOM_SECTION_COUNT; ++s) {
		std::vector<std::string> keys;
		bloomSection(s, keys);
		print("%s:", BLOOM_SECTIONS[s]);
		for (const std::string& k : keys) {
			char line[200];
			snprintf(line, sizeof(line), "  %-22s %-18s %s", bloomLabel(k).c_str(), k.c_str(), bloomText(k).c_str());
			print("%s", line);
		}
	}
	print("TangerineTrees: SetBloomItem(key, 0..1) changes one, ResetBloomItem(key) puts its default back; your values "
		"are saved in %s", bloomUserPath().c_str());
	return "True";
}
static const char* __cdecl cmdGetBloomItem(void*, int, int argc, const char** argv) { // a group: its first part
	static char result[16];
	ensureUserBloom();
	const std::vector<std::string> names = bloomNames(argc > 1 && argv[1] ? argv[1] : "");
	snprintf(result, sizeof(result), "%g", names.empty() ? 1.0f : fxBloomStrength(names[0].c_str(), names[0].size()));
	return result;
}
static const char* __cdecl cmdSetBloomItem(void*, int, int argc, const char** argv) {
	float k = 0.0f;
	if (argc < 3 || !argv[1] || !argv[1][0] || strlen(argv[1]) > 95 || strchr(argv[1], ',') ||
		!parseFiniteFloat(argv[2], k) || k < 0.0f || k > 1.0f) {
		print("TangerineTrees::SetBloomItem(name, strength 0..1); ListBloomItems() lists the names");
		return "False";
	}
	k = roundf(k * 100.0f) / 100.0f;
	if (bloomNames(argv[1]).empty()) {
		warn("TangerineTrees: no weapon %s; ListBloomItems() lists them", argv[1]);
		return "False";
	}
	if (!setBloomItem(argv[1], k, false)) {
		warn("TangerineTrees: failed to save %s", bloomUserPath().c_str());
		return "False";
	}
	print("TangerineTrees: %s blooms at %s%%", bloomLabel(argv[1]).c_str(), std::to_string(lroundf(k * 100.0f)).c_str());
	return "True";
}
static const char* __cdecl cmdResetBloomItem(void*, int, int argc, const char** argv) {
	if (argc < 2 || !argv[1] || !argv[1][0]) return "False";
	if (!setBloomItem(argv[1], 1.0f, true)) {
		warn("TangerineTrees: failed to save %s", bloomUserPath().c_str());
		return "False";
	}
	return "True";
}

// The colour grades: plugins\TangerineTrees\luts\*.png, listed once.
static void scanLuts() {
	if (gLutScanned) return;
	gLutScanned = true;
	WIN32_FIND_DATAA fd;
	HANDLE f = FindFirstFileA((getPluginSubdir("TangerineTrees\\luts") + "\\*.png").c_str(), &fd);
	if (f == INVALID_HANDLE_VALUE) return;
	do {
		std::string stem = fd.cFileName;
		stem.resize(stem.size() - 4);
		for (char& c : stem) c = (char)tolower((unsigned char)c);
		gLutNames.push_back(stem);
	} while (FindNextFileA(f, &fd));
	FindClose(f);
	std::sort(gLutNames.begin(), gLutNames.end());
}

// Chooses grade g (0 off, else 1 + index in gLutNames) and reads its table; the next frame uploads it.
static bool chooseGrade(int g) {
	scanLuts();
	if (g < 0 || g > (int)gLutNames.size()) return false;
	if (g == 0) {
		gGrade = 0;
		return true;
	}
	const std::string path = getPluginSubdir("TangerineTrees\\luts") + "\\" + gLutNames[g - 1] + ".png";
	WicSession wic;
	CachedImage img;
	if (!decodeImageRgbaWic(wic, path, img) || !((img.h == 16 || img.h == 32) && img.w == img.h * img.h)) {
		warn("TangerineTrees: %s is not a colour grade (a 256x16 or 1024x32 strip).", path.c_str());
		return false;
	}
	gLutRgba = std::move(img.rgba);
	gLutN = img.h;
	gLutDirty = true;
	gGrade = g;
	return true;
}

static const char* __cdecl cmdSetToneCurve(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 1.0f) return "False";
	gToneCurve = v;
	print("TangerineTrees: tone curve = %s%%", std::to_string(lroundf(v * 100.0f)).c_str());
	return "True";
}

// SetGrade(index or name): 0 or "off" turns it off; 1.. are the luts folder's files in name order.
static const char* __cdecl cmdSetGrade(void*, int, int argc, const char** argv) {
	if (argc < 2 || !argv[1]) return "False";
	scanLuts();
	int g = -1;
	std::string name = argv[1];
	for (char& c : name) c = (char)tolower((unsigned char)c);
	if (name == "off" || name.empty()) g = 0;
	else if (!parseStrictInt(argv[1], g))
		for (size_t i = 0; i < gLutNames.size(); ++i) if (gLutNames[i] == name) g = (int)i + 1;
	if (!chooseGrade(g)) return "False";
	print("TangerineTrees: colour grade = %s", g == 0 ? "off" : gLutNames[g - 1].c_str());
	return "True";
}

static const char* __cdecl cmdSetGradeStrength(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 1.0f) return "False";
	gGradeStrength = v;
	print("TangerineTrees: colour grade strength = %s%%", std::to_string(lroundf(v * 100.0f)).c_str());
	return "True";
}

static const char* __cdecl cmdSetAo(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 2.0f) return "False";
	gAo = v;
	print("TangerineTrees: ambient occlusion = %s%%", std::to_string(lroundf(v * 100.0f)).c_str());
	return "True";
}

static const char* __cdecl cmdSetBounce(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 2.0f) return "False";
	gBounce = v;
	print("TangerineTrees: light bounce = %s%%", std::to_string(lroundf(v * 100.0f)).c_str());
	return "True";
}

static const char* __cdecl cmdSetBounceDebug(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v) || v < 0 || v > 1) return "False";
	gBounceDebug = v;
	print("TangerineTrees: light bounce debug view = %s", v ? "tint" : "off");
	return "True";
}

static const char* __cdecl cmdSetReflect(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 2.0f) return "False";
	gReflect = v;
	print("TangerineTrees: reflections = %s%%", std::to_string(lroundf(v * 100.0f)).c_str());
	return "True";
}

static const char* __cdecl cmdSetReflectDebug(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v) || v < 0 || v > 1) return "False";
	gReflectDebug = v;
	print("TangerineTrees: reflections debug view = %s", v ? "reflections" : "off");
	return "True";
}

static const char* __cdecl cmdSetSunShadow(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 1.0f) return "False";
	gSunShadow = v;
	print("TangerineTrees: sun shadows = %s%%", std::to_string(lroundf(v * 100.0f)).c_str());
	return "True";
}

static const char* __cdecl cmdSetHillShadow(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 1.0f) return "False";
	gHillShadow = v;
	print("TangerineTrees: hill shadows = %s%%", std::to_string(lroundf(v * 100.0f)).c_str());
	return "True";
}

static const char* __cdecl cmdSetAoRadius(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.25f || v > 5.0f) return "False";
	gAoRadius = v;
	char text[16];
	snprintf(text, sizeof(text), "%.2f", v);
	print("TangerineTrees: ambient occlusion radius = %s m", text);
	return "True";
}

static const char* __cdecl cmdSetAoBias(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 0.9f) return "False";
	gAoBias = v;
	print("TangerineTrees: ambient occlusion bias = %s%%", std::to_string(lroundf(v * 100.0f)).c_str());
	return "True";
}

static const char* __cdecl cmdSetAoDebug(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v) || v < 0 || v > 2) return "False";
	gAoDebug = v;
	print("TangerineTrees: ambient occlusion debug view = %s", v == 1 ? "occlusion" : v == 2 ? "facing" : "off");
	return "True";
}

static const char* __cdecl cmdSetContactMask(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v) || v < 0 || v > 2) return "False";
	gContactMask = v;
	print("TangerineTrees: contact shadows cast by %s", v == 2 ? "shapes only" : v ? "shapes and terrain" :
		"shapes, terrain and buildings");
	return "True";
}

static const char* __cdecl cmdSetShapeShadow(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v) || v < 0 || v > 1) return "False";
	gShapeShadow = v;
	print("TangerineTrees: shape sun shadows = %s", v ? "whole model" : "contact march");
	return "True";
}

static const char* __cdecl cmdSetBloomDebug(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v) || v < 0 || v > 2) return "False";
	gBloomDebug = v;
	print("TangerineTrees: bloom debug view = %s", v == 1 ? "glow marks" : v == 2 ? "bloom alone" : "off");
	return "True";
}

static const char* __cdecl cmdSetTerrainDrop(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 0.5f) return "False";
	gTerrainDrop = v;
	print("TangerineTrees: terrain drop = %s cm", std::to_string(lroundf(v * 100.0f)).c_str());
	return "True";
}

static const char* __cdecl cmdSetAntiTile(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v)) return "False";
	gAntiTile = v != 0;
	print("TangerineTrees: building anti-tiling = %s", gAntiTile ? "on" : "off");
	return "True";
}

static const char* __cdecl cmdSetFacets(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 2.0f) v = 2.0f;
	gFacetStrength = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.2f", gFacetStrength);
	print("TangerineTrees: polygon face facet contrast = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetEdges(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 2.0f) v = 2.0f;
	gEdgeStrength = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.2f", gEdgeStrength);
	print("TangerineTrees: polygon triangle edge lines = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetPolyGrid(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 2.0f) v = 2.0f;
	gPolyGridStrength = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.2f", gPolyGridStrength);
	print("TangerineTrees: competitive 8m square grid = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetPicmip(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 9.0f) v = 9.0f;
	gPicmip = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.1f", gPicmip);
	print("TangerineTrees: picmip LOD clamp = %s (0=full 512px, 9=flat 1x1)", buf);
	return "True";
}

static const char* __cdecl cmdSetSaturation(void*, int, int argc, const char** argv) {
	float v = 1.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 2.0f) v = 2.0f;
	gSaturation = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.2f", gSaturation);
	print("TangerineTrees: terrain saturation = %s", buf);
	return "True";
}

static const char* __cdecl cmdSetShadowLift(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 1.0f) v = 1.0f;
	gShadowLift = v;
	char buf[32];
	snprintf(buf, sizeof(buf), "%.2f", gShadowLift);
	print("TangerineTrees: terrain shadow lift & matte fade = %s", buf);
	return "True";
}

struct BenchState {
	bool active;
	bool hasPrev;
	int targetFrames;
	LARGE_INTEGER freq;
	LARGE_INTEGER prevTick;
	std::string label;
	std::vector<double> frameMs;
	std::vector<double> passMs;
};
static BenchState gBench = {};

static double percentileOf(const std::vector<double>& sorted, double p) {
	if (sorted.empty()) return 0.0;
	double idx = p * (double)(sorted.size() - 1);
	size_t i = (size_t)(idx + 0.5);
	if (i >= sorted.size()) i = sorted.size() - 1;
	return sorted[i];
}

// ---------------------------------------------------------------------------------------
// Texture census (read only): DumpTextures() writes every 2D texture the engine has loaded to <dir>\<name>.tga
// with index.csv, at the next frame, so building textures can be matched to their names offline.
static bool gDumpTexturesPending = false;

static bool writeTgaRgba(const std::string& path, int w, int h, const unsigned char* rgba) {
	FILE* f = NULL;
	if (fopen_s(&f, path.c_str(), "wb") != 0 || !f) return false;
	const unsigned char hdr[18] = { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		(unsigned char)(w & 255), (unsigned char)(w >> 8), (unsigned char)(h & 255), (unsigned char)(h >> 8), 32, 8 };
	fwrite(hdr, 1, sizeof(hdr), f);
	std::vector<unsigned char> row((size_t)w * 4);
	for (int y = 0; y < h; ++y) { // GL rows start at the bottom, as TGA's default origin does
		const unsigned char* s = rgba + (size_t)y * w * 4;
		for (int x = 0; x < w; ++x) {
			row[x * 4 + 0] = s[x * 4 + 2];
			row[x * 4 + 1] = s[x * 4 + 1];
			row[x * 4 + 2] = s[x * 4 + 0];
			row[x * 4 + 3] = s[x * 4 + 3];
		}
		fwrite(row.data(), 1, row.size(), f);
	}
	return fclose(f) == 0;
}

// Names below 16384 only: the engine's own textures. Returns how many were written.
static int dumpTextures(const std::string& dir) {
	CreateDirectoryA(dir.c_str(), NULL);
	FILE* idx = NULL;
	if (fopen_s(&idx, (dir + "\\index.csv").c_str(), "w") != 0 || !idx) return 0;
	fprintf(idx, "name,width,height,internalFormat,levels,fnv1a\n");
	GLint active = GL_TEXTURE0, prevTex = 0, prevPackBuf = 0;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
	glfn.glActiveTexture(GL_TEXTURE0);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
	if (glfn.hasPbo) {
		glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &prevPackBuf);
		if (prevPackBuf) glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
	}
	glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	glPixelStorei(GL_PACK_ROW_LENGTH, 0);
	glPixelStorei(GL_PACK_SKIP_ROWS, 0);
	glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
	while (glGetError() != GL_NO_ERROR) {}
	std::vector<unsigned char> px;
	int written = 0;
	for (GLuint name = 1; name < 16384; ++name) {
		if (!glIsTexture(name)) continue;
		glBindTexture(GL_TEXTURE_2D, name);
		if (glGetError() != GL_NO_ERROR) continue; // another target
		GLint w = 0, h = 0, fmt = 0;
		glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
		glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
		glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &fmt);
		if (w <= 0 || h <= 0 || w > 4096 || h > 4096) continue;
		int levels = 1;
		for (GLint lw = 0; levels < 16; ++levels) {
			lw = 0;
			glGetTexLevelParameteriv(GL_TEXTURE_2D, levels, GL_TEXTURE_WIDTH, &lw);
			if (lw <= 0) break;
		}
		px.resize((size_t)w * h * 4);
		glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
		if (glGetError() != GL_NO_ERROR) continue;
		uint32_t hash = 2166136261u;
		for (unsigned char b : px) hash = (hash ^ b) * 16777619u;
		char file[32];
		snprintf(file, sizeof(file), "\\%u.tga", name);
		if (!writeTgaRgba(dir + file, w, h, px.data())) continue;
		fprintf(idx, "%u,%d,%d,0x%04x,%d,%08x\n", name, w, h, fmt, levels, hash);
		++written;
	}
	glPopClientAttrib();
	if (prevPackBuf) glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)prevPackBuf);
	glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
	glfn.glActiveTexture((GLenum)active);
	fclose(idx);
	return written;
}

static const char* __cdecl cmdSetBuildings(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v)) return "False";
	gBldEnabled = v != 0; // the swap or restore happens at the next frame
	print("TangerineTrees: building remaster = %s", gBldEnabled ? "on" : "off");
	return "True";
}

static const char* __cdecl cmdSetTexturePacking(void*, int, int argc, const char** argv) {
	if (argc < 2 || (strcmp(argv[1], "0") && strcmp(argv[1], "1"))) return "False";
	gBldPack = argv[1][0] == '1'; // the pictures follow at the next frame
	print("TangerineTrees: texture packing %s%s", gBldPack ? "on" : "off",
		gBldPack && gGlReady && !glfn.glCompressedTexImage2D ? ", but this graphics card cannot read packed textures" : "");
	return "True";
}

static const char* __cdecl cmdSetBuildingRelief(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 4.0f) return "False";
	gBldRelief = v;
	char text[32];
	snprintf(text, sizeof(text), "%.2f", gBldRelief);
	print("TangerineTrees: building relief = %s", text);
	return "True";
}

static const char* __cdecl cmdSetBuildingGlow(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 4.0f) return "False";
	gBldGlow = v;
	char text[32];
	snprintf(text, sizeof(text), "%.2f", gBldGlow);
	print("TangerineTrees: building glow = %s", text);
	return "True";
}

// Debug view 1: remastered building textures tinted green, the engine's own magenta (a picture without a relief
// also shows magenta). 2: grey = the relief's light factor alone (mid grey = unchanged). 3: the shine alone (black =
// none). Only interior draws that run the structure shader are shown.
static const char* __cdecl cmdSetBuildingDebug(void*, int, int argc, const char** argv) {
	if (argc < 2 || !argv[1][0] || argv[1][1] || argv[1][0] < '0' || argv[1][0] > '3') return "False";
	gBldDebug = argv[1][0] - '0';
	print("TangerineTrees: building debug view %s",
		gBldDebug == 3 ? "shine" : gBldDebug == 2 ? "relief light" : gBldDebug ? "on" : "off");
	return "True";
}

static const char* __cdecl cmdSetBuildingShine(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 0.0f || v > 4.0f) return "False";
	gBldShine = v;
	char text[32];
	snprintf(text, sizeof(text), "%.2f", gBldShine);
	print("TangerineTrees: building shine = %s", text);
	return "True";
}

static const char* __cdecl cmdSetBuildingLamps(void*, int, int argc, const char** argv) {
	if (argc < 2 || (strcmp(argv[1], "0") && strcmp(argv[1], "1"))) return "False";
	gBldLamps = argv[1][0] == '1';
	print("TangerineTrees: building lamp highlights %s", gBldLamps ? "on" : "off");
	return "True";
}

static const char* __cdecl cmdSetBuildingNormals(void*, int, int argc, const char** argv) {
	if (argc < 2 || (strcmp(argv[1], "0") && strcmp(argv[1], "1"))) return "False";
	gBldNormals = argv[1][0] == '1';
	print("TangerineTrees: building relief lit by %s", gBldNormals ? "the map's sun" : "the top left");
	return "True";
}

static const char* __cdecl cmdSetShapeLight(void*, int, int argc, const char** argv) {
	if (argc < 2 || !argv[1] || (strcmp(argv[1], "0") && strcmp(argv[1], "1"))) return "False";
	gShapeLight = argv[1][0] == '1';
	print("TangerineTrees: per-pixel shape lighting %s", gShapeLight ? "on" : "off (stock vertex lighting)");
	return "True";
}

static const char* __cdecl cmdSetHoldParts(void*, int, int argc, const char** argv) {
	if (argc < 2 || !argv[1] || (strcmp(argv[1], "0") && strcmp(argv[1], "1"))) return "False";
	gHoldParts = argv[1][0] == '1';
	print("TangerineTrees: body parts kept on the graphics card: %s", gHoldParts ? "on" : "off (sent anew in every frame)");
	return "True";
}

static const char* __cdecl cmdSetShapeSkyFill(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 3.0f) v = 3.0f;
	gShapeSkyFill = v;
	char text[32];
	snprintf(text, sizeof(text), "%.2f", gShapeSkyFill);
	print("TangerineTrees: shape sky fill = %s", text);
	return "True";
}

static const char* __cdecl cmdSetShapeSpec(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 3.0f) v = 3.0f;
	gShapeSpec = v;
	char text[32];
	snprintf(text, sizeof(text), "%.2f", gShapeSpec);
	print("TangerineTrees: shape specular/sheen = %s", text);
	return "True";
}

static const char* __cdecl cmdSetSoftParticles(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 3.0f) v = 3.0f;
	gSoftParticles = v;
	if (gSoftParticles <= 0.0f) gFxDepthValid = false;
	char text[32];
	snprintf(text, sizeof(text), "%.2f", gSoftParticles);
	print("TangerineTrees: soft particles fade = %sm", text);
	return "True";
}

static const char* __cdecl cmdSetWeather(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	gWeather = (std::max)(0.0f, (std::min)(v, 2.0f));
	char text[48];
	if (gWeather > 0.0f) snprintf(text, sizeof(text), "%ld%%", lroundf(gWeather * 100.0f));
	else snprintf(text, sizeof(text), "the game's own");
	print("TangerineTrees: rain and snow = %s", text);
	return "True";
}

static const char* __cdecl cmdSetWeatherDebug(void*, int, int argc, const char** argv) {
	int v = 0;
	if (argc < 2 || !parseStrictInt(argv[1], v)) return "False";
	gWeatherDebug = v == 1 ? 1 : 0;
	print("TangerineTrees: weather debug %s", gWeatherDebug ? "on: what roofs stop is red" : "off");
	return "True";
}

static const char* __cdecl cmdSetSunShafts(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 1.0f) v = 1.0f;
	gSunShafts = v;
	if (gSunShafts <= 0.0f) {
		gShaftsLastRan = false;
		gShaftsLastSkip = "off";
	}
	char text[32];
	snprintf(text, sizeof(text), "%ld", lroundf(gSunShafts * 100.0f));
	print("TangerineTrees: sun shafts = %s%%", text);
	return "True";
}

static const char* __cdecl cmdSetShapeRim(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 1.0f) v = 1.0f;
	gShapeRim = v;
	char text[32];
	snprintf(text, sizeof(text), "%.2f", gShapeRim);
	print("TangerineTrees: shape rim light = %s", text);
	return "True";
}

static const char* __cdecl cmdSetBuildingDetail(void*, int, int argc, const char** argv) {
	float v = 0.0f;
	if (argc < 2 || !parseFiniteFloat(argv[1], v) || v < 1.0f || v > 64.0f) return "False";
	gBldDetailRange = v; // 1 = stock; levels change at the next draw
	char text[32];
	snprintf(text, sizeof(text), "%.2f", gBldDetailRange);
	print("TangerineTrees: building detail range = x%s", text);
	return "True";
}

static const char* __cdecl cmdDumpTextures(void*, int, int, const char**) {
	gDumpTexturesPending = true; // GL work waits for the next frame
	return "True";
}

static void tickDumpTextures() {
	if (!gDumpTexturesPending || !gGlReady || wglGetCurrentContext() != gLastContext) return;
	gDumpTexturesPending = false;
	const std::string dir = getPluginSubdir("TangerineTrees\\census");
	CreateDirectoryA(getPluginSubdir("TangerineTrees").c_str(), NULL);
	char buf[MAX_PATH + 64];
	snprintf(buf, sizeof(buf), "%d textures to %s", dumpTextures(dir), dir.c_str());
	print("TangerineTrees: census wrote %s", buf);
}

static void tickBench() {
	GPU_FRAME();
#ifdef TT_GROUND_BENCH
	const bool contactSeen = groundContactSeen, copied = groundCopied;
	groundContactSeen = groundCopied = false;
#endif
	if (!gBench.active || gBench.freq.QuadPart <= 0) return;
#ifdef TT_GROUND_BENCH
	const HWND window = WindowFromDC(wglGetCurrentDC());
	RECT client = {};
	if (!groundLocked) {
		memcpy(groundReference, groundMatrix, sizeof(groundMatrix));
		memcpy(groundProjection, gAoProj, sizeof(gAoProj));
		groundLocked = true;
	}
	const bool groundMoved = memcmp(groundMatrix, groundReference, sizeof(groundMatrix)) != 0 ||
		memcmp(gAoProj, groundProjection, sizeof(gAoProj)) != 0;
	if (!window || window != GetForegroundWindow() || !IsWindowVisible(window) || IsIconic(window) ||
		!GetClientRect(window, &client) || client.right != 1920 || client.bottom != 1080 ||
		gAoVp[2] != 1920 || gAoVp[3] != 1080 || !gHasTileArray || !gHasNormalArray ||
		!gHasDetailArray || !gHasSkyTex || groundMoved || !contactSeen || copied == holdGroundColor) {
		char reason[256];
		snprintf(reason, sizeof(reason), "GroundBench rejected %s: moved=%d contact=%d copied=%d hold=%d client=%ldx%ld",
			gBench.label.c_str(), groundMoved, contactSeen, copied, holdGroundColor, client.right, client.bottom);
		warn("%s", reason);
		gBench.active = holdGroundColor = false;
		return;
	}
	holdGroundColor = gBench.label.compare(0, 5, "hold#") == 0;
#endif
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	if (!gBench.hasPrev) {
#ifdef TT_GPU_TIME
		for (auto* sums : { &gGpuMs, &gCpuMs })
			for (auto& p : *sums) p.second = 0.0;
#endif
		gBench.prevTick = now;
		gBench.hasPrev = true;
		return;
	}
	double dtMs = (double)(now.QuadPart - gBench.prevTick.QuadPart) * 1000.0 / (double)gBench.freq.QuadPart;
	if (dtMs < 0.0) dtMs = 0.0;
	gBench.prevTick = now;
	gBench.frameMs.push_back(dtMs);
	gBench.passMs.push_back(gMode > 0 ? gStats.lastRenderMs : 0.0);

	if ((int)gBench.frameMs.size() >= gBench.targetFrames) {
#ifdef TT_GROUND_BENCH
		print("GroundBench %s: primed, static foreground 1920x1080 contact, refresh=%s",
			gBench.label.c_str(), holdGroundColor ? "off" : "on");
		holdGroundColor = false;
#endif
		gBench.active = false;
		double sumF = 0.0, sumP = 0.0;
		for (size_t i = 0; i < gBench.frameMs.size(); ++i) {
			sumF += gBench.frameMs[i];
			sumP += gBench.passMs[i];
		}
		const double n = (double)gBench.frameMs.size();
		const double avgF = sumF / n;
		const double avgFps = (avgF > 1e-4) ? (1000.0 / avgF) : 0.0;
		const double avgP = sumP / n;

		std::sort(gBench.frameMs.begin(), gBench.frameMs.end());
		std::sort(gBench.passMs.begin(), gBench.passMs.end());
		const double p50 = percentileOf(gBench.frameMs, 0.50);
		const double p95 = percentileOf(gBench.frameMs, 0.95);
		const double p99 = percentileOf(gBench.frameMs, 0.99);
		const double maxF = gBench.frameMs.back();
		const double passP99 = percentileOf(gBench.passMs, 0.99);

		char line[256];
		snprintf(line, sizeof(line),
			"TangerineTrees BENCH [%s | %s | N=%d]: avg=%.1f FPS (%.2fms) | P50=%.2fms P95=%.2fms P99=%.2fms max=%.2fms | passAvg=%.3fms passP99=%.3fms",
			gBench.label.c_str(), modeName(gMode), (int)gBench.frameMs.size(),
			avgFps, avgF, p50, p95, p99, maxF, avgP, passP99);
		print("%s", line);
#ifdef TT_GPU_TIME
		for (const auto* sums : { &gGpuMs, &gCpuMs })
			for (const auto& p : *sums) {
				if (p.second <= 0.0) continue;
				snprintf(line, sizeof(line), "TangerineTrees %s [%s]: %.3f ms a frame %s", sums == &gGpuMs ? "GPU" : "CPU",
					gBench.label.c_str(), p.second / n, p.first.c_str());
				print("%s", line);
			}
#endif
	}
}

static const char* __cdecl cmdBench(void*, int, int argc, const char** argv) {
	int frames = 240;
	if (argc >= 2 && argv[1] && argv[1][0]) {
		if (!parseStrictInt(argv[1], frames)) return "False";
		if (frames < 30) frames = 30;
		if (frames > 2000) frames = 2000;
	}
	gBench.label = (argc >= 3 && argv[2] && argv[2][0]) ? argv[2] : modeName(gMode);
	gBench.targetFrames = frames;
	gBench.frameMs.clear();
	gBench.frameMs.reserve((size_t)frames);
	gBench.passMs.clear();
	gBench.passMs.reserve((size_t)frames);
	QueryPerformanceFrequency(&gBench.freq);
	gBench.hasPrev = false;
	gBench.active = true;
	char buf[96];
	snprintf(buf, sizeof(buf), "%d frames (%s)", frames, gBench.label.c_str());
	print("TangerineTrees: started benchmark for %s", buf);
	return "True";
}

struct VisualPreset {
	const char* name;
	const char* desc;
	float aniso;
	float detail;
	float normals;
	float lighting;
	float occlusion;
	float skyBlend;
	float atmoFog;
	float skyAmbient;
	float facets;
	float edges;
	float polyGrid;
	float picmip;
	float saturation;
	float shadowLift;
	bool worldHaze;
	bool quality = false, fast = false;
};

static const VisualPreset kPresets[] = {
	{ "balanced",    "Natural balanced remaster (default)",               8.0f, 0.85f, 0.95f, 0.85f, 0.90f, 0.85f, 1.00f, 0.38f, 0.00f, 0.00f, 0.00f, 0.0f, 1.00f, 0.00f, true },
	{ "punchy",      "Bold relief, deep valleys & warm mineral sheen",    8.0f, 1.25f, 1.50f, 1.40f, 1.55f, 0.88f, 1.15f, 0.45f, 0.00f, 0.00f, 0.00f, 0.0f, 1.00f, 0.00f, true },
	{ "competitive", "Clean ski clarity, subtle slope facets, no noise",  8.0f, 0.00f, 0.45f, 0.00f, 0.35f, 0.72f, 0.35f, 0.10f, 0.30f, 0.00f, 0.00f, 0.0f, 1.00f, 0.00f, true },
	{ "classic",     "Pure crisp 512px tiles + stock lightmap & sky fog", 8.0f, 0.00f, 0.00f, 0.00f, 0.00f, 0.80f, 0.50f, 0.00f, 0.00f, 0.00f, 0.00f, 0.0f, 1.00f, 0.00f, true },
	{ "atmospheric", "Deep MarmaladeSkies shadow fill & horizon blend",   8.0f, 0.75f, 1.15f, 1.00f, 1.65f, 0.96f, 1.40f, 0.85f, 0.00f, 0.00f, 0.00f, 0.0f, 1.00f, 0.00f, true },
	{ "hyper",       "Hyper-competitive capper: crisp 8m grid + sharp 512",8.0f, 0.75f, 0.80f, 0.65f, 0.45f, 0.75f, 0.30f, 0.10f, 0.35f, 0.00f, 1.00f, 0.0f, 1.00f, 0.00f, true },
	{ "picmip",      "Quake picmip: faded matte ground, slope shading, no grid", 8.0f, 0.00f, 0.00f, 0.00f, 0.35f, 0.75f, 0.30f, 0.08f, 0.42f, 0.00f, 0.00f, 4.5f, 0.52f, 0.45f, true },
	{ "quality",     "Full detail, 16x filtering, building relief, AO and shadows", 16.0f, 0.95f, 1.10f, 1.00f, 0.90f, 0.95f, 1.10f, 0.50f, 0.00f, 0.00f, 0.00f, 0.0f, 1.00f, 0.00f, true, true },
	{ "fast",        "For slow graphics cards: remastered textures, no effects", 4.0f, 0.00f, 0.00f, 0.00f, 0.00f, 0.80f, 0.50f, 0.00f, 0.00f, 0.00f, 0.00f, 0.0f, 1.00f, 0.00f, true, false, true },
};
static const int kPresetCount = (int)(sizeof(kPresets) / sizeof(kPresets[0]));
static int gCurrentPreset = 0;

// Only Quality and Fast take over these controls, and only Fast the second lot. Cycling through them must not change
// the settings the other seven presets share: their values are kept for this session.
struct OwnSettings {
	float ao, sun, hill, tone, relief, shine, bounce, reflect;
	bool buildings, normals, lamps, antiTile, shapeLight, fxaa;
	float sharpen, bloom, shafts, smoke, weather;
	int pack; // as gBldPack
};
static const OwnSettings kShared = { 0.0f, 0.0f, 0.30f, 0.0f, 1.0f, 0.20f, 0.0f, 0.0f, true, true, true, true, true, true,
	0.3f, 1.0f, 0.25f, 0.75f, 0.5f, -1 };
static const OwnSettings kQuality = { 0.60f, 0.40f, 0.40f, 0.20f, 1.10f, 0.30f, 1.0f, 0.75f, true, true, true, true, true, true,
	0.3f, 1.0f, 0.25f, 0.75f, 0.5f, -1 };
static const OwnSettings kFast = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, true, true, true, false, true, false,
	0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1 };
static OwnSettings gBeforeOwn;

static void setOwnSettings(const OwnSettings& q, bool second) {
	gAo = q.ao;
	gSunShadow = q.sun;
	gHillShadow = q.hill;
	gToneCurve = q.tone;
	gBldRelief = q.relief;
	gBldShine = q.shine;
	gBounce = q.bounce;
	gReflect = q.reflect;
	gBldEnabled = q.buildings;
	gBldNormals = q.normals;
	gBldLamps = q.lamps;
	gAntiTile = q.antiTile;
	gShapeLight = q.shapeLight;
	gFxaa = q.fxaa;
	if (!second) return;
	gSharpen = q.sharpen;
	gBloom = q.bloom;
	gSunShafts = q.shafts;
	gSoftParticles = q.smoke;
	gWeather = q.weather;
	gBldPack = q.pack;
}

static void syncStatusVars() {
	setConsoleVarSafe("TangerineTrees::Mode", modeName(gMode));
	setConsoleVarSafe("TangerineTrees::Preset", kPresets[gCurrentPreset].name);
	setConsoleVarSafe("TangerineTrees::Enabled", gMode > 0 ? "True" : "False");
}

static int resolvePresetIndex(const char* arg) {
	if (!arg || !arg[0]) return -1;
	while (*arg && isspace((unsigned char)*arg)) ++arg;
	if (!*arg) return -1;
	char* endp = NULL;
	long num = strtol(arg, &endp, 10);
	if (endp && endp != arg) {
		while (*endp && isspace((unsigned char)*endp)) ++endp;
		if (*endp == '\0' && num >= 1 && num <= kPresetCount) return (int)num - 1;
	}
	std::string q;
	for (const char* s = arg; *s; ++s) {
		if (!isspace((unsigned char)*s)) q.push_back((char)tolower((unsigned char)*s));
	}
	if (q.empty()) return -1;
	// Friendly & backward-compatible preset aliases
	if (q == "albedo") q = "classic";
	if (q == "subtle") q = "competitive";
	if (q == "capper" || q == "grid" || q == "hyper-competitive" || q == "hypercompetitive" || q == "hypercomp" || q == "poly") q = "hyper";
	if (q == "quake" || q == "flat" || q == "fade" || q == "faded" || q == "clean" || q == "low") q = "picmip";
	for (int i = 0; i < kPresetCount; ++i) {
		if (strncmp(kPresets[i].name, q.c_str(), q.size()) == 0) return i;
	}
	return -1;
}

static void applyPresetInternal(int idx, bool announce, bool autoEnable) {
	if (idx < 0) idx = 0;
	if (idx >= kPresetCount) idx = kPresetCount - 1;
	const VisualPreset& p = kPresets[idx];
	const VisualPreset& was = kPresets[gCurrentPreset];
	if (was.quality || was.fast) setOwnSettings(gBeforeOwn, was.fast);
	if (p.quality || p.fast) {
		gBeforeOwn = { gAo, gSunShadow, gHillShadow, gToneCurve, gBldRelief, gBldShine, gBounce, gReflect,
			gBldEnabled, gBldNormals, gBldLamps, gAntiTile, gShapeLight, gFxaa,
			gSharpen, gBloom, gSunShafts, gSoftParticles, gWeather, gBldPack };
		setOwnSettings(p.fast ? kFast : kQuality, p.fast);
	}
	gBldSmall = p.fast;
	gCurrentPreset = idx;
	gAniso = p.aniso;
	gAnisoDirty = true;
	gDetailStrength = p.detail;
	gNormalStrength = p.normals;
	gLightingStrength = p.lighting;
	gOcclusionStrength = p.occlusion;
	gSkyBlend = p.skyBlend;
	gAtmoFog = p.atmoFog;
	gSkyAmbient = p.skyAmbient;
	gFacetStrength = p.facets;
	gEdgeStrength = p.edges;
	gPolyGridStrength = p.polyGrid;
	gPicmip = p.picmip;
	gSaturation = p.saturation;
	gShadowLift = p.shadowLift;
	gWorldHazeSync = p.worldHaze;
	gHasSkyAvg = false;
	if (autoEnable && gMode == 0) setMode(5);
	syncStatusVars();
	if (announce) {
		char buf[160];
		snprintf(buf, sizeof(buf), "[%d/%d] %s - %s", idx + 1, kPresetCount, p.name, p.desc);
		print("TangerineTrees: preset %s", buf);
	}
}

static void applyPreset(int idx) {
	applyPresetInternal(idx, true, true);
}

static const char* __cdecl cmdPreset(void*, int, int argc, const char** argv) {
	if (argc < 2 || !argv[1] || !argv[1][0]) {
		char buf[160];
		snprintf(buf, sizeof(buf), "[%d/%d] %s (use ListPresets() or Preset(1..%d|name))",
			gCurrentPreset + 1, kPresetCount, kPresets[gCurrentPreset].name, kPresetCount);
		print("TangerineTrees: current preset %s", buf);
		return kPresets[gCurrentPreset].name;
	}
	int idx = resolvePresetIndex(argv[1]);
	if (idx >= 0) {
		applyPreset(idx);
		return kPresets[gCurrentPreset].name;
	}
	warn("TangerineTrees: unknown preset '%s' (run TangerineTrees::ListPresets();)", argv[1]);
	return "False";
}

static const char* __cdecl cmdNextPreset(void*, int, int, const char**) {
	applyPreset((gCurrentPreset + 1) % kPresetCount);
	return kPresets[gCurrentPreset].name;
}

static const char* __cdecl cmdListPresets(void*, int, int, const char**) {
	print("TangerineTrees presets (use TangerineTrees::Preset(1..%s | name), NextPreset(), Save()):", std::to_string(kPresetCount).c_str());
	for (int i = 0; i < kPresetCount; ++i) {
		char line[160];
		snprintf(line, sizeof(line), "  %s[%d] %-12s - %s",
			(i == gCurrentPreset ? "*" : " "), i + 1, kPresets[i].name, kPresets[i].desc);
		print("%s", line);
	}
	return "True";
}

// Lets scripts such as the terrain menu read what the other commands set.
static const char* __cdecl cmdGet(void*, int, int argc, const char** argv) {
	static char result[32];
	std::string key = argc > 1 && argv[1] ? argv[1] : "";
	for (char& c : key) c = (char)tolower((unsigned char)c);
	float v;
	if (key == "presetname") return kPresets[gCurrentPreset].name;
	if (key == "gradename") {
		scanLuts();
		return gGrade > 0 && gGrade <= (int)gLutNames.size() ? gLutNames[gGrade - 1].c_str() : "off";
	}
	if (key == "gradecount") { scanLuts(); v = (float)gLutNames.size(); }
	else if (key == "grade") v = (float)gGrade;
	else if (key == "gradestrength") v = gGradeStrength;
	else if (key == "tonecurve") v = gToneCurve;
	else if (key == "enabled") v = gMode > 0 ? 1.0f : 0.0f;
	else if (key == "preset") v = (float)(gCurrentPreset + 1);
	else if (key == "presetcount") v = (float)kPresetCount;
	else if (key == "aniso") v = gAniso;
	else if (key == "detail") v = gDetailStrength;
	else if (key == "normals") v = gNormalStrength;
	else if (key == "lighting") v = gLightingStrength;
	else if (key == "occlusion") v = gOcclusionStrength;
	else if (key == "skyblend") v = gSkyBlend;
	else if (key == "atmofog") v = gAtmoFog;
	else if (key == "mist") v = gMist ? 1.0f : 0.0f;
	else if (key == "fxaa") v = gFxaa ? 1.0f : 0.0f;
	else if (key == "sharpen") v = gSharpen;
	else if (key == "bloom") v = gBloom;
	else if (key == "antitile") v = gAntiTile ? 1.0f : 0.0f;
	else if (key == "buildingnormals") v = gBldNormals ? 1.0f : 0.0f;
	else if (key == "terraindrop") v = gTerrainDrop;
	else if (key == "facets") v = gFacetStrength;
	else if (key == "polygrid") v = gPolyGridStrength;
	else if (key == "picmip") v = gPicmip;
	else if (key == "saturation") v = gSaturation;
	else if (key == "shadowlift") v = gShadowLift;
	else if (key == "skyambient") v = gSkyAmbient;
	else if (key == "edges") v = gEdgeStrength;
	else if (key == "worldhaze") v = gWorldHazeSync ? 1.0f : 0.0f;
	else if (key == "skyclamp") v = gSkyClamp ? 1.0f : 0.0f;
	else if (key == "bloomdebug") v = (float)gBloomDebug;
	else if (key == "ao") v = gAo;
	else if (key == "bounce") v = gBounce;
	else if (key == "bouncedebug") v = (float)gBounceDebug;
	else if (key == "reflect") v = gReflect;
	else if (key == "reflectdebug") v = (float)gReflectDebug;
	else if (key == "aoradius") v = gAoRadius;
	else if (key == "aobias") v = gAoBias;
	else if (key == "sunshadow") v = gSunShadow;
	else if (key == "hillshadow") v = gHillShadow;
	else if (key == "aodebug") v = (float)gAoDebug;
	else if (key == "contactmask") v = (float)gContactMask;
	else if (key == "buildings") v = gBldEnabled ? 1.0f : 0.0f;
	else if (key == "buildingrelief") v = gBldRelief;
	else if (key == "buildingglow") v = gBldGlow;
	else if (key == "buildingshine") v = gBldShine;
	else if (key == "buildinglamps") v = gBldLamps ? 1.0f : 0.0f;
	else if (key == "texturepacking") v = packing() ? 1.0f : 0.0f;
	else if (key == "buildingdetail") v = gBldDetailRange;
	else if (key == "buildingdebug") v = (float)gBldDebug;
	else if (key == "shapelight") v = gShapeLight ? 1.0f : 0.0f;
	else if (key == "shapeskyfill") v = gShapeSkyFill;
	else if (key == "shapespec") v = gShapeSpec;
	else if (key == "shaperim") v = gShapeRim;
	else if (key == "softparticles") v = gSoftParticles;
	else if (key == "sunshafts") v = gSunShafts;
	else if (key == "weather") v = gWeather;
	else {
		print("TangerineTrees::Get(enabled | preset | presetname | presetcount | aniso | detail | normals | lighting | "
			"occlusion | skyblend | atmofog | mist | fxaa | sharpen | bloom | bloomdebug | antitile | terraindrop | facets | "
			"edges | polygrid | picmip | saturation | shadowlift | skyambient | worldhaze | skyclamp | buildings | "
			"buildingrelief | buildingglow | buildingshine | buildinglamps | buildingnormals | buildingdetail | buildingdebug | texturepacking | "
			"shapelight | shapeskyfill | shapespec | shaperim | softparticles | sunshafts | weather | bounce | bouncedebug | reflect | reflectdebug)");
		return "";
	}
	snprintf(result, sizeof(result), "%g", v);
	return result;
}

// ---------------------------------------------------------------------------------------
// Preferences persistence: plugins\TangerineTrees.ini

static std::string trimPrefText(const std::string& s) {
	size_t a = 0;
	while (a < s.size() && isspace((unsigned char)s[a])) ++a;
	size_t b = s.size();
	while (b > a && isspace((unsigned char)s[b - 1])) --b;
	std::string out = s.substr(a, b - a);
	if (out.size() >= 2 && ((out.front() == '"' && out.back() == '"') ||
		(out.front() == '\'' && out.back() == '\''))) {
		out = out.substr(1, out.size() - 2);
	}
	return out;
}

static std::string lowerAsciiStr(const std::string& s) {
	std::string out;
	out.reserve(s.size());
	for (char c : s) out.push_back((char)tolower((unsigned char)c));
	return out;
}

static bool parseBoolText(const char* text, bool& out) {
	if (!text) return false;
	std::string t = lowerAsciiStr(trimPrefText(text));
	if (t == "1" || t == "true" || t == "yes" || t == "on") { out = true; return true; }
	if (t == "0" || t == "false" || t == "no" || t == "off") { out = false; return true; }
	return false;
}

static void resetToDefaults() {
	gCurrentPreset = 0; // discard any pre-Quality session settings before resetting the controls
	gMode = 5;
	gLastActiveMode = 5;
	gAlpha = 0.55f;
	gMist = true;
	setOwnSettings(kShared, true);
	gBounceDebug = gReflectDebug = 0;
	gAoRadius = 1.5f;
	gAoBias = 0.5f;
	gAoDebug = 0;
	gContactMask = 2;
	gShapeShadow = 1;
	gGrade = 0;
	gGradeStrength = 1.0f;
	gTerrainDrop = kTerrainDropDefault;
	gShowGrid = true;
	gSkyClamp = false;
	gBldGlow = 1.0f;
	gBldDetailRange = 6.0f;
	gShapeSkyFill = 1.0f;
	gShapeSpec = 1.0f;
	gShapeRim = 0.0f;
	gCustomSunDirSet = false;
	gHillShadowSunDirty = true;
	applyPresetInternal(0, false, false);
}

static float clampFloat(float v, float lo, float hi) {
	return v < lo ? lo : (v > hi ? hi : v);
}

static bool applyPrefEntries(const std::map<std::string, std::string>& rawEntries) {
	if (rawEntries.empty()) return false;
	std::map<std::string, std::string> kv;
	for (const auto& p : rawEntries) {
		std::string k = lowerAsciiStr(trimPrefText(p.first));
		std::string v = trimPrefText(p.second);
		if (!k.empty() && !v.empty()) kv[k] = v;
	}
	if (kv.empty()) return false;

	bool anyApplied = false;

	// 1. Apply preset first so explicit per-knob overrides win regardless of file order.
	auto itPreset = kv.find("preset");
	if (itPreset != kv.end()) {
		int idx = resolvePresetIndex(itPreset->second.c_str());
		if (idx >= 0) {
			applyPresetInternal(idx, false, false);
			anyApplied = true;
		}
	}

	// 2. Apply Enabled, then Mode (explicit Mode overrides Enabled).
	auto itEnabled = kv.find("enabled");
	if (itEnabled != kv.end()) {
		bool en = true;
		if (parseBoolText(itEnabled->second.c_str(), en)) {
			gMode = en ? (gLastActiveMode > 0 ? gLastActiveMode : 5) : 0;
			anyApplied = true;
		}
	}
	auto itMode = kv.find("mode");
	if (itMode != kv.end()) {
		int m = 5;
		if (parseStrictInt(itMode->second.c_str(), m)) {
			if (m < 0) m = 0;
			if (m > 5) m = 5;
			gMode = m;
			if (m > 0) gLastActiveMode = m;
			anyApplied = true;
		}
	}

	// 3. Apply any fine-tuning overrides.
	float fv = 0.0f;
	bool bv = false;
	auto tryFloat = [&](const char* key, float& dst, float lo, float hi) -> bool {
		auto it = kv.find(key);
		if (it != kv.end() && parseFiniteFloat(it->second.c_str(), fv)) {
			dst = clampFloat(fv, lo, hi);
			anyApplied = true;
			return true;
		}
		return false;
	};
	auto tryBool = [&](const char* key, bool& dst) -> bool {
		auto it = kv.find(key);
		if (it != kv.end() && parseBoolText(it->second.c_str(), bv)) {
			dst = bv;
			anyApplied = true;
			return true;
		}
		return false;
	};

	if (tryFloat("aniso", gAniso, 1.0f, 16.0f)) gAnisoDirty = true;
	tryFloat("detail", gDetailStrength, 0.0f, 2.0f);
	tryFloat("terraindrop", gTerrainDrop, 0.0f, 0.5f);
	tryFloat("sharpen", gSharpen, 0.0f, 1.0f);
	tryFloat("bloom", gBloom, 0.0f, 4.0f);
	tryFloat("ao", gAo, 0.0f, 2.0f);
	tryFloat("bounce", gBounce, 0.0f, 2.0f);
	tryFloat("reflect", gReflect, 0.0f, 2.0f);
	tryFloat("aoradius", gAoRadius, 0.25f, 5.0f);
	tryFloat("aobias", gAoBias, 0.0f, 0.9f);
	tryFloat("sunshadow", gSunShadow, 0.0f, 1.0f);
	tryFloat("hillshadow", gHillShadow, 0.0f, 1.0f);
	tryFloat("tonecurve", gToneCurve, 0.0f, 1.0f);
	tryFloat("gradestrength", gGradeStrength, 0.0f, 1.0f);
	{
		auto it = kv.find("grade");
		if (it != kv.end()) {
			scanLuts();
			std::string name = it->second;
			for (char& c : name) c = (char)tolower((unsigned char)c);
			for (size_t i = 0; i < gLutNames.size(); ++i)
				if (gLutNames[i] == name && chooseGrade((int)i + 1)) anyApplied = true;
		}
	}
	tryFloat("normals", gNormalStrength, 0.0f, 2.0f);
	tryFloat("lighting", gLightingStrength, 0.0f, 2.0f);
	tryFloat("occlusion", gOcclusionStrength, 0.0f, 2.0f);
	tryFloat("skyblend", gSkyBlend, 0.0f, 1.0f);
	tryFloat("atmofog", gAtmoFog, 0.0f, 2.0f);
	tryFloat("skyambient", gSkyAmbient, 0.0f, 1.0f);
	tryFloat("facets", gFacetStrength, 0.0f, 2.0f);
	tryFloat("edges", gEdgeStrength, 0.0f, 2.0f);
	tryFloat("polygrid", gPolyGridStrength, 0.0f, 2.0f);
	tryFloat("picmip", gPicmip, 0.0f, 9.0f);
	tryFloat("saturation", gSaturation, 0.0f, 2.0f);
	tryFloat("shadowlift", gShadowLift, 0.0f, 1.0f);
	tryFloat("alpha", gAlpha, 0.0f, 1.0f);
	if (tryBool("worldhaze", gWorldHazeSync)) gHasSkyAvg = false;
	tryBool("mist", gMist);
	tryBool("fxaa", gFxaa);
	tryBool("antitile", gAntiTile);
	tryBool("grid", gShowGrid);
	tryBool("skyclamp", gSkyClamp);
	tryBool("buildings", gBldEnabled);
	tryFloat("buildingrelief", gBldRelief, 0.0f, 4.0f);
	tryFloat("buildingglow", gBldGlow, 0.0f, 4.0f);
	tryFloat("buildingshine", gBldShine, 0.0f, 4.0f);
	tryBool("buildinglamps", gBldLamps);
	bool pack = false;
	if (tryBool("texturepacking", pack)) gBldPack = pack;
	tryBool("buildingnormals", gBldNormals);
	tryFloat("buildingdetail", gBldDetailRange, 1.0f, 64.0f);
	tryBool("shapelight", gShapeLight);
	tryFloat("shapeskyfill", gShapeSkyFill, 0.0f, 3.0f);
	tryFloat("shapespec", gShapeSpec, 0.0f, 3.0f);
	tryFloat("shaperim", gShapeRim, 0.0f, 1.0f);
	tryFloat("softparticles", gSoftParticles, 0.0f, 3.0f);
	tryFloat("sunshafts", gSunShafts, 0.0f, 1.0f);
	tryFloat("weather", gWeather, 0.0f, 2.0f);

	auto itSun = kv.find("sundir");
	if (itSun != kv.end()) {
		std::string s = itSun->second;
		for (char& c : s) { if (c == ',') c = ' '; }
		float sx = 0.0f, sy = 0.0f, sz = 0.0f;
		if (sscanf_s(s.c_str(), "%f %f %f", &sx, &sy, &sz) == 3 &&
			isfinite(sx) && isfinite(sy) && isfinite(sz)) {
			double lenSq = (double)sx * sx + (double)sy * sy + (double)sz * sz;
			if (isfinite(lenSq) && lenSq >= 1e-8) {
				double inv = 1.0 / sqrt(lenSq);
				gSunDir[0] = (float)(sx * inv);
				gSunDir[1] = (float)(sy * inv);
				gSunDir[2] = (float)(sz * inv);
				gCustomSunDirSet = true;
				gHillShadowSunDirty = true;
				anyApplied = true;
			}
		}
	}

	syncStatusVars();
	return anyApplied;
}

static std::string getPrefsPath() {
	char path[MAX_PATH] = {};
	if (gDllModule && GetModuleFileNameA(gDllModule, path, MAX_PATH) > 0) {
		char* slash = strrchr(path, '\\');
		if (slash) {
			strcpy_s(slash + 1, sizeof(path) - (size_t)(slash + 1 - path), "TangerineTrees.ini");
			return std::string(path);
		}
	}
	return "TangerineTrees.ini";
}

static bool loadPrefsFromFile(const std::string& path) {
	FILE* fp = NULL;
	if (fopen_s(&fp, path.c_str(), "r") != 0 || !fp) return false;
	std::map<std::string, std::string> entries;
	char line[512];
	while (fgets(line, sizeof(line), fp)) {
		std::string s = trimPrefText(line);
		if (s.empty() || s[0] == '#' || s[0] == ';' || s[0] == '[') continue;
		if (s.size() >= 2 && s[0] == '/' && s[1] == '/') continue;
		size_t eq = s.find('=');
		if (eq == std::string::npos) continue;
		std::string k = trimPrefText(s.substr(0, eq));
		std::string v = trimPrefText(s.substr(eq + 1));
		// Strip trailing inline comments (# or //)
		size_t cpos = v.find("//");
		if (cpos != std::string::npos) v = trimPrefText(v.substr(0, cpos));
		cpos = v.find('#');
		if (cpos != std::string::npos) v = trimPrefText(v.substr(0, cpos));
		if (!k.empty() && !v.empty()) entries[k] = v;
	}
	fclose(fp);
	return applyPrefEntries(entries);
}

static bool savePrefsToFile(const std::string& path) {
	FILE* fp = NULL;
	if (fopen_s(&fp, path.c_str(), "w") != 0 || !fp) return false;
	const VisualPreset& p = kPresets[gCurrentPreset];
	const OwnSettings& own = p.fast ? kFast : p.quality ? kQuality : kShared;
	const auto onOff = [&](const char* key, bool v, bool usual) { if (v != usual) fprintf(fp, "%s=%s\n", key, v ? "true" : "false"); };
	fprintf(fp, "# TangerineTrees %s settings (written by TangerineTrees::Save())\n", VERSION);
	fprintf(fp, "[Settings]\n");
	fprintf(fp, "Enabled=%s\n", gMode > 0 ? "true" : "false");
	fprintf(fp, "Mode=%d\n", gMode);
	fprintf(fp, "Preset=%s\n", p.name);
	if (fabsf(gAniso - p.aniso) > 1e-3f) fprintf(fp, "Aniso=%.0f\n", gAniso);
	if (fabsf(gDetailStrength - p.detail) > 1e-3f) fprintf(fp, "Detail=%.6g\n", gDetailStrength);
	if (fabsf(gNormalStrength - p.normals) > 1e-3f) fprintf(fp, "Normals=%.6g\n", gNormalStrength);
	if (fabsf(gLightingStrength - p.lighting) > 1e-3f) fprintf(fp, "Lighting=%.6g\n", gLightingStrength);
	if (fabsf(gOcclusionStrength - p.occlusion) > 1e-3f) fprintf(fp, "Occlusion=%.6g\n", gOcclusionStrength);
	if (fabsf(gSkyBlend - p.skyBlend) > 1e-3f) fprintf(fp, "SkyBlend=%.6g\n", gSkyBlend);
	if (fabsf(gAtmoFog - p.atmoFog) > 1e-3f) fprintf(fp, "AtmoFog=%.6g\n", gAtmoFog);
	if (fabsf(gSkyAmbient - p.skyAmbient) > 1e-3f) fprintf(fp, "SkyAmbient=%.6g\n", gSkyAmbient);
	if (fabsf(gFacetStrength - p.facets) > 1e-3f) fprintf(fp, "Facets=%.6g\n", gFacetStrength);
	if (fabsf(gEdgeStrength - p.edges) > 1e-3f) fprintf(fp, "Edges=%.6g\n", gEdgeStrength);
	if (fabsf(gPolyGridStrength - p.polyGrid) > 1e-3f) fprintf(fp, "PolyGrid=%.6g\n", gPolyGridStrength);
	if (fabsf(gPicmip - p.picmip) > 1e-3f) fprintf(fp, "Picmip=%.6g\n", gPicmip);
	if (fabsf(gSaturation - p.saturation) > 1e-3f) fprintf(fp, "Saturation=%.6g\n", gSaturation);
	if (fabsf(gShadowLift - p.shadowLift) > 1e-3f) fprintf(fp, "ShadowLift=%.6g\n", gShadowLift);
	if (gWorldHazeSync != p.worldHaze) fprintf(fp, "WorldHaze=%s\n", gWorldHazeSync ? "true" : "false");
	if (fabsf(gAlpha - 0.55f) > 1e-3f) fprintf(fp, "Alpha=%.6g\n", gAlpha);
	if (!gMist) fprintf(fp, "Mist=false\n");
	onOff("Fxaa", gFxaa, own.fxaa);
	if (fabsf(gSharpen - own.sharpen) > 1e-3f) fprintf(fp, "Sharpen=%.6g\n", gSharpen);
	if (fabsf(gBloom - own.bloom) > 1e-3f) fprintf(fp, "Bloom=%.6g\n", gBloom);
	if (gAo != own.ao) fprintf(fp, "Ao=%.6g\n", gAo);
	if (gBounce != own.bounce) fprintf(fp, "Bounce=%.6g\n", gBounce);
	if (gReflect != own.reflect) fprintf(fp, "Reflect=%.6g\n", gReflect);
	if (fabsf(gAoRadius - 1.5f) > 1e-3f) fprintf(fp, "AoRadius=%.6g\n", gAoRadius);
	if (gAoBias != 0.5f) fprintf(fp, "AoBias=%.6g\n", gAoBias);
	if (gSunShadow != own.sun) fprintf(fp, "SunShadow=%.6g\n", gSunShadow);
	if (gHillShadow != own.hill) fprintf(fp, "HillShadow=%.6g\n", gHillShadow);
	if (gToneCurve != own.tone) fprintf(fp, "ToneCurve=%.6g\n", gToneCurve);
	if (gGrade > 0 && gGrade <= (int)gLutNames.size()) fprintf(fp, "Grade=%s\n", gLutNames[gGrade - 1].c_str());
	if (fabsf(gGradeStrength - 1.0f) > 1e-3f) fprintf(fp, "GradeStrength=%.6g\n", gGradeStrength);
	onOff("AntiTile", gAntiTile, own.antiTile);
	if (fabsf(gTerrainDrop - kTerrainDropDefault) > 1e-5f) fprintf(fp, "TerrainDrop=%g\n", gTerrainDrop);
	if (!gShowGrid) fprintf(fp, "Grid=false\n");
	if (gSkyClamp) fprintf(fp, "SkyClamp=true\n");
	onOff("Buildings", gBldEnabled, own.buildings);
	if (fabsf(gBldRelief - own.relief) > 1e-3f) fprintf(fp, "BuildingRelief=%.6g\n", gBldRelief);
	if (fabsf(gBldGlow - 1.0f) > 1e-3f) fprintf(fp, "BuildingGlow=%.6g\n", gBldGlow);
	if (fabsf(gBldShine - own.shine) > 1e-3f) fprintf(fp, "BuildingShine=%.6g\n", gBldShine);
	onOff("BuildingLamps", gBldLamps, own.lamps);
	if (gBldPack != own.pack) fprintf(fp, "TexturePacking=%s\n", gBldPack ? "true" : "false");
	onOff("BuildingNormals", gBldNormals, own.normals);
	if (fabsf(gBldDetailRange - 6.0f) > 1e-3f) fprintf(fp, "BuildingDetail=%.6g\n", gBldDetailRange);
	onOff("ShapeLight", gShapeLight, own.shapeLight);
	if (gShapeSkyFill != 1.0f) fprintf(fp, "ShapeSkyFill=%.6g\n", gShapeSkyFill);
	if (gShapeSpec != 1.0f) fprintf(fp, "ShapeSpec=%.6g\n", gShapeSpec);
	if (gShapeRim > 0.0f) fprintf(fp, "ShapeRim=%.6g\n", gShapeRim);
	if (gSoftParticles != own.smoke) fprintf(fp, "SoftParticles=%.6g\n", gSoftParticles);
	if (gSunShafts != own.shafts) fprintf(fp, "SunShafts=%.6g\n", gSunShafts);
	if (gWeather != own.weather) fprintf(fp, "Weather=%.6g\n", gWeather);
	if (gCustomSunDirSet)
		fprintf(fp, "SunDir=%.4f %.4f %.4f\n", gSunDir[0], gSunDir[1], gSunDir[2]);
	fclose(fp);
	return true;
}

static void loadAllPrefs(bool announce) {
	resetToDefaults();
	const std::string path = getPrefsPath();
	bool fromIni = loadPrefsFromFile(path);
	syncStatusVars();
	if (announce) {
		char buf[160];
		snprintf(buf, sizeof(buf), "mode=%s, preset=%s (%s)",
			modeName(gMode), kPresets[gCurrentPreset].name,
			fromIni ? "TangerineTrees.ini" : "defaults");
		print("TangerineTrees: loaded prefs: %s", buf);
	}
}

static const char* __cdecl cmdSavePrefs(void*, int, int, const char**) {
	const std::string path = getPrefsPath();
	if (!savePrefsToFile(path)) {
		warn("TangerineTrees: failed to save prefs to %s", path.c_str());
		return "False";
	}
	print("TangerineTrees: saved prefs to %s (preset=%s)", path.c_str(), kPresets[gCurrentPreset].name);
	return "True";
}

static const char* __cdecl cmdLoadPrefs(void*, int, int, const char**) {
	loadAllPrefs(true);
	return "True";
}

static const char* __cdecl cmdResetPrefs(void*, int, int, const char**) {
	resetToDefaults();
	print("TangerineTrees: reset to defaults (Mode 5, preset balanced). Run Save() to persist.");
	return "True";
}

static const char* __cdecl cmdReload(void*, int, int, const char**) {
	if (gAsyncJob) {
		InterlockedExchange(&gAsyncJob->cancel, 1);
		gClearCacheWhenJobIdle = true;
	} else {
		clearImageCache();
		gForceReupload = true;
	}
	print("TangerineTrees: cleared RAM cache & queued zero-stall texture reload.");
	return "True";
}

static const char* __cdecl cmdDumpMaterials(void*, int, int, const char**) {
	gForceReupload = true;
	gDumpRequested = true;
	print("TangerineTrees: queued live material dump on next terrain frame.");
	return "True";
}

static const char* __cdecl cmdInfo(void*, int, int, const char**) {
	const char* ver = gGlVersionStr.empty() ? "not yet rendered" : gGlVersionStr.c_str();
	print("TangerineTrees %s | GL: %s", VERSION, ver);
	if (!gGlRendererStr.empty()) print("  Renderer: %s, %s MB", gGlRendererStr.c_str(), gCardMb ? std::to_string(gCardMb).c_str() : "unknown");
	char line[400];
	snprintf(line, sizeof(line),
		"  Mode: %s | preset=%s [%d/%d] | aniso=%.0fx | det=%.2f nrm=%.2f lit=%.2f | sky=%.2f fog=%.2f occ=%.2f amb=%.2f | fac=%.2f grd=%.2f | pic=%.1f sat=%.2f lift=%.2f",
		modeName(gMode), kPresets[gCurrentPreset].name, gCurrentPreset + 1, kPresetCount,
		gAniso,
		gDetailStrength, gNormalStrength, gLightingStrength,
		gSkyBlend, gAtmoFog, gOcclusionStrength, gSkyAmbient,
		gFacetStrength, gPolyGridStrength,
		gPicmip, gSaturation, gShadowLift);
	print("%s", line);
	snprintf(line, sizeof(line),
		"  Arrays: albedo=%s(%dx%d x%d, %d ov) | normals=%s(%d) | detail=%s | skySnap=%s | cache=%zu (%.1fMB)",
		gHasTileArray ? "ready" : "off", gTileArrayRes, gTileArrayRes, gTileSliceCount, gOverrideCount,
		gHasNormalArray ? "ready" : "off", gNormalOverrideCount,
		gHasDetailArray ? "ready" : "off",
		gHasSkyTex ? "ready" : "off",
		gImageCache.size(), (double)gImageCacheBytes / (1024.0 * 1024.0));
	print("%s", line);
	snprintf(line, sizeof(line),
		"  Frame: sqSize=%dm verts=%d tris=%d (L0=%d L0dyn=%d Mid=%d Far=%d) | fogRange=%.0f..%.0fm | pass=%.3fms",
		gStats.squareSize, gStats.trsVertCount, gStats.emittedTris,
		gStats.level0Squares, gStats.level0DynSquares, gStats.midSquares, gStats.farSquares,
		gLastTrsHazeDist, gLastTrsVisDist, gStats.lastRenderMs);
	print("%s", line);
	size_t held = 0; // pixels on their way to the graphics card
	if (gBldUpload) for (const std::vector<uint8_t>& level : gBldUpload->out.mips) held += level.size();
	size_t pictures = 0, unused = 0, reliefs = 0; // bytes on the graphics card
	int withRelief = 0, withGlow = 0, queued = 0, swapped = 0;
	for (const BldSwap& s : gBldSwaps) {
		pictures += s.bytes;
		if (!s.used) unused += s.bytes;
		queued += !s.ready;
	}
	for (const auto& name : gSwapOf) swapped += name.second->ready;
	for (const BldMaster& m : gBldMasters) {
		if (!m.reliefTex) continue;
		++withRelief;
		withGlow += m.glow;
		reliefs += (size_t)BLD_RELIEF * BLD_RELIEF * 4 / 3 * (m.glow || m.glass ? 4 : 2);
	}
	snprintf(line, sizeof(line), "  Buildings: %s | masters=%d (%d MB held, %d queued) swapped=%d | engine names "
		"scanned=%d | relief %.2f on %d, glow %.2f on %d | detail range x%.1f%s | interior draws stock=%u shader=%u | elevator batches stock=%u shader=%u",
		!gBldSupported ? "unavailable" : gBldEnabled ? "on" : "off", (int)gBldMasters.size(),
		(int)(held >> 20), queued, swapped, gBldScanned, gBldRelief, withRelief, gBldGlow, withGlow,
		gBldDetailRange, gBldDetailPatched ? "" : " (unavailable)", gStructDraws[0], gStructDraws[1],
		gShapeDraws[0], gShapeDraws[1]);
	print("%s", line);
	snprintf(line, sizeof(line), "  Graphics memory: %d building and armour pictures %d MB (%d MB of an earlier map)%s, reliefs %d MB, terrain %d MB",
		(int)gBldSwaps.size(), (int)(pictures >> 20), (int)(unused >> 20),
		packing() && glfn.glCompressedTexImage2D ? " packed" : "", (int)(reliefs >> 20),
		(int)(((size_t)gTileArrayRes * gTileArrayRes * 16 / 3 * gTileSliceCount * (gHasTileArray + gHasNormalArray)) >> 20));
	print("%s", line);
	snprintf(line, sizeof(line), "  Building textures: longest frame's work %.1f ms, %.0f ms since the last Info", gBldWork.longest, gBldWork.total);
	print("%s", line);
	gBldWork = {};
	snprintf(line, sizeof(line), "  Force field batches marked for bloom: %u (blend 0x%x 0x%x)", gFieldDraws,
		(unsigned)gFieldBlend[0], (unsigned)gFieldBlend[1]);
	print("%s", line);
	gFieldDraws = 0;
	int n = snprintf(line, sizeof(line), "  Effect batches marked for bloom: %u | models met (* glows):", gFxDraws);
	for (int i = 0; i < gFxSeenCount && n > 0 && n < (int)sizeof(line) - 30; ++i)
		n += snprintf(line + n, sizeof(line) - n, " %s%s", gFxSeen[i][0] == '*' ? "*" : "", gFxSeen[i] + 1);
	print("%s", line);
	gFxDraws = 0;
	snprintf(line, sizeof(line), "  Model screen batches: marked %u | not marked: bloom off %u, mask not whole %u, "
		"no alpha %u, darkening %u, layers %u, hazed %u, in a building %u", gScreenSeen[SCREEN_MARKED],
		gScreenSeen[SCREEN_BLOOM_OFF], gScreenSeen[SCREEN_NOT_WHOLE], gScreenSeen[SCREEN_NO_ALPHA],
		gScreenSeen[SCREEN_DARKENS], gScreenSeen[SCREEN_LAYERS], gScreenSeen[SCREEN_HAZED], gScreenSeen[SCREEN_IN_BUILDING]);
	print("%s", line);
	memset(gScreenSeen, 0, sizeof(gScreenSeen));
	snprintf(line, sizeof(line), "  Object lights: %u frames loaded, %u found, %u batches marked", (unsigned)gBldLights.size(),
		(unsigned)gLightTex.size(), gLightDraws);
	print("%s", line);
	gLightDraws = 0;
	if (!gBldLoaded) {
		if (gBldLoad)
			snprintf(line, sizeof(line), "  Buildings loading: %ld decoded in %lu ms", gBldLoad->decoded,
				GetTickCount() - gBldLoad->started);
		else
			snprintf(line, sizeof(line), "  Buildings loading: not started");
		print("%s", line);
	}
	float selectedSun[3];
	bool mapSun = false;
	pickEffectiveSunDir(selectedSun, mapSun);
	snprintf(line, sizeof(line), "  Sky light: active=%s w=%.2f | sunMul=(%.2f,%.2f,%.2f) ambMul=(%.2f,%.2f,%.2f)%s | hillShadow=%.2f (%s, %.1fms)",
		gSkyLightActive ? "yes" : "no", gSkyLightWeight,
		gSkyLightSunMul[0], gSkyLightSunMul[1], gSkyLightSunMul[2],
		gSkyLightAmbMul[0], gSkyLightAmbMul[1], gSkyLightAmbMul[2],
		gCustomSunDirSet ? " | sunDir=custom" : (mapSun ? " | sunDir=map" : (gSkySunValid ? " | sunDir=sky" : " | sunDir=default")),
		gHillShadow, gHillShadowEpoch ? "512x512" : "pending", gHillShadowBuildMs);
	print("%s", line);
	snprintf(line, sizeof(line), "  Shape light: %s | fill=%.2f spec=%.2f rim=%.2f | per-pixel batches=%u | softFx=%.2fm (%u batches)",
		gShapeLight ? "on" : "off", gShapeSkyFill, gShapeSpec, gShapeRim, gShapeLitDraws, gSoftParticles, gSoftFxDraws);
	print("%s", line);
	snprintf(line, sizeof(line), "  Body parts kept on the graphics card: %s | %d of %d known, %d KB", gHoldParts ? "on" : "off",
		(int)std::count_if(gParts.begin(), gParts.end(), [](const std::pair<const void* const, HeldPart>& p) { return p.second.held; }),
		(int)gParts.size(), gPartEnd >> 10);
	print("%s", line);
	snprintf(line, sizeof(line), "  Contact mask: %d (2 shapes only) | stencil texturing %s | stencil bits %d (-1 not yet read)",
		gContactMask, gBldStencilOk ? "yes" : "no", gBldStencilBits);
	print("%s", line);
	snprintf(line, sizeof(line), "  Shape shadow: %d%s | meshes %u, casters %u (%u tris), unmatched %u, other view %u | "
		"buildings %u of %u (%u tris, off %.4f), terrain blocks %u | own body %u of %u meshes, %u items, gun off %.4f | light %.2f %.2f %.2f",
		gShapeShadow, gSunNoHook ? " (no hook)" : gSunFailed ? " (failed)" : "", gSunLast.meshes, gSunLast.casters, gSunLast.triangles,
		gSunLast.unmatched, gSunLast.otherProj, gSunLast.buildings, gSunLast.listed, gSunLast.wallTriangles, gBldOff, gSunLast.terrainBlocks,
		gSunLast.own, gSunLast.ownMeshes, gSunLast.ownItems, gOwnGunOff,
		gPlanetShadowDir[0], gPlanetShadowDir[1], gPlanetShadowDir[2]);
	print("%s", line);
	if (gShaftsLastRan)
		snprintf(line, sizeof(line), "  Sun shafts: %.2f | active (fwd=%.2f uv=%.2f,%.2f)",
			gSunShafts, gShaftsLastFwd, gShaftsLastUv[0], gShaftsLastUv[1]);
	else
		snprintf(line, sizeof(line), "  Sun shafts: %.2f | skipped (%s)", gSunShafts, gShaftsLastSkip);
	print("%s", line);
	snprintf(line, sizeof(line), "  Weather: %.2f | %s | %.0f%% of the most drops, wind %.1f %.1f, falling %.1f %.1f %.1f, camera %.0f m/s | roofs %s, %u buildings, %s | roof overhead %.2f, muffled %.2f, indoor sound %s",
		gWeather, gWxFailed ? "failed" : gWeather <= 0.0f ? "the game's own" : !gWxSeen ? "none in view" : gWx.rain ? "rain" : "snow",
		100.0f * gWx.amount, gWx.wind[0], gWx.wind[1], gWx.fall[0], gWx.fall[1], gWx.fall[2],
		sqrtf(gWx.velocity[0] * gWx.velocity[0] + gWx.velocity[1] * gWx.velocity[1] + gWx.velocity[2] * gWx.velocity[2]),
		gWx.cover ? "known" : "unknown",
		gWx.buildings, gWx.ground ? "ground" : "no ground", gWx.roofed, gWx.muffled, gRoofRain ? "playing" : "none");
	print("%s", line);
	snprintf(line, sizeof(line), "  Light bounce: %.2f | %s | view from %s | %u solid before the first see-through; %u see-through, %u solid after",
		gBounce, gBounceLast.ran ? "active" : !bounceWanted() ? "off" : "no view", gBounceLast.from, gBounceLast.solid[0],
		gBounceLast.clear[0] + gBounceLast.clear[1], gBounceLast.solid[1]);
	print("%s", line);
	snprintf(line, sizeof(line), "  Reflections: %.2f | %s", gReflect, gBounceLast.reflected ? "active" :
		!reflectWanted() ? "off" : gMode != 5 ? "needs Mode 5" : !gBldStencilOk ? "no stencil" : "no building in view");
	print("%s", line);
	gStructDraws[0] = gStructDraws[1] = gShapeDraws[0] = gShapeDraws[1] = 0;
	gShapeLitDraws = 0;
	gSoftFxDraws = 0;
	return "True";
}

#ifndef TANGERINE_TEST

static bool gCommandsAdded = false;

static void addCommands() {
	void* console = *CONSOLE;
	if (!console || gCommandsAdded) return;
	addCommand(console, 0, "TangerineTrees::Enable", cmdEnable, 0);
	addCommand(console, 0, "TangerineTrees::Disable", cmdDisable, 0);
	addCommand(console, 0, "TangerineTrees::Toggle", cmdToggle, 0);
	addCommand(console, 0, "TangerineTrees::Mode", cmdMode, 0);
	addCommand(console, 0, "TangerineTrees::NextMode", cmdNextMode, 0);
	addCommand(console, 0, "TangerineTrees::SetAlpha", cmdSetAlpha, 0);
	addCommand(console, 0, "TangerineTrees::SetGrid", cmdSetGrid, 0);
	addCommand(console, 0, "TangerineTrees::SetAniso", cmdSetAniso, 0);
	addCommand(console, 0, "TangerineTrees::SetDetail", cmdSetDetail, 0);
	addCommand(console, 0, "TangerineTrees::SetNormals", cmdSetNormals, 0);
	addCommand(console, 0, "TangerineTrees::SetLighting", cmdSetLighting, 0);
	addCommand(console, 0, "TangerineTrees::SetSunDir", cmdSetSunDir, 0);
	addCommand(console, 0, "TangerineTrees::SetSkyBlend", cmdSetSkyBlend, 0);
	addCommand(console, 0, "TangerineTrees::SetSkyClamp", cmdSetSkyClamp, 0);
	addCommand(console, 0, "TangerineTrees::SetAtmoFog", cmdSetAtmoFog, 0);
	addCommand(console, 0, "TangerineTrees::SetOcclusion", cmdSetOcclusion, 0);
	addCommand(console, 0, "TangerineTrees::SetSkyAmbient", cmdSetSkyAmbient, 0);
	addCommand(console, 0, "TangerineTrees::SetWorldHaze", cmdSetWorldHaze, 0);
	addCommand(console, 0, "TangerineTrees::SetMist", cmdSetMist, 0);
	addCommand(console, 0, "TangerineTrees::SetFxaa", cmdSetFxaa, 0);
	addCommand(console, 0, "TangerineTrees::SetAntiTile", cmdSetAntiTile, 0);
	addCommand(console, 0, "TangerineTrees::SetTerrainDrop", cmdSetTerrainDrop, 0);
	addCommand(console, 0, "TangerineTrees::SetSharpen", cmdSetSharpen, 0);
	addCommand(console, 0, "TangerineTrees::SetBloom", cmdSetBloom, 0);
	addCommand(console, 0, "TangerineTrees::SetBloomDebug", cmdSetBloomDebug, 0);
	addCommand(console, 0, "TangerineTrees::BloomSection", cmdBloomSection, 0);
	addCommand(console, 0, "TangerineTrees::BloomEntry", cmdBloomEntry, 0);
	addCommand(console, 0, "TangerineTrees::BloomEntryLabel", cmdBloomEntryLabel, 0);
	addCommand(console, 0, "TangerineTrees::BloomItemText", cmdBloomItemText, 0);
	addCommand(console, 0, "TangerineTrees::ListBloomItems", cmdListBloomItems, 0);
	addCommand(console, 0, "TangerineTrees::GetBloomItem", cmdGetBloomItem, 0);
	addCommand(console, 0, "TangerineTrees::SetBloomItem", cmdSetBloomItem, 0);
	addCommand(console, 0, "TangerineTrees::ResetBloomItem", cmdResetBloomItem, 0);
	addCommand(console, 0, "TangerineTrees::SetAo", cmdSetAo, 0);
	addCommand(console, 0, "TangerineTrees::SetBounce", cmdSetBounce, 0);
	addCommand(console, 0, "TangerineTrees::SetBounceDebug", cmdSetBounceDebug, 0);
	addCommand(console, 0, "TangerineTrees::SetReflect", cmdSetReflect, 0);
	addCommand(console, 0, "TangerineTrees::SetReflectDebug", cmdSetReflectDebug, 0);
	addCommand(console, 0, "TangerineTrees::SetAoRadius", cmdSetAoRadius, 0);
	addCommand(console, 0, "TangerineTrees::SetSunShadow", cmdSetSunShadow, 0);
	addCommand(console, 0, "TangerineTrees::SetHillShadow", cmdSetHillShadow, 0);
	addCommand(console, 0, "TangerineTrees::SetAoDebug", cmdSetAoDebug, 0);
	addCommand(console, 0, "TangerineTrees::SetContactMask", cmdSetContactMask, 0);
	addCommand(console, 0, "TangerineTrees::SetShapeShadow", cmdSetShapeShadow, 0);
	addCommand(console, 0, "TangerineTrees::SetAoBias", cmdSetAoBias, 0);
	addCommand(console, 0, "TangerineTrees::SetToneCurve", cmdSetToneCurve, 0);
	addCommand(console, 0, "TangerineTrees::SetGrade", cmdSetGrade, 0);
	addCommand(console, 0, "TangerineTrees::SetGradeStrength", cmdSetGradeStrength, 0);
	addCommand(console, 0, "TangerineTrees::SetFacets", cmdSetFacets, 0);
	addCommand(console, 0, "TangerineTrees::SetEdges", cmdSetEdges, 0);
	addCommand(console, 0, "TangerineTrees::SetPolyGrid", cmdSetPolyGrid, 0);
	addCommand(console, 0, "TangerineTrees::SetPicmip", cmdSetPicmip, 0);
	addCommand(console, 0, "TangerineTrees::SetSaturation", cmdSetSaturation, 0);
	addCommand(console, 0, "TangerineTrees::SetShadowLift", cmdSetShadowLift, 0);
	addCommand(console, 0, "TangerineTrees::Preset", cmdPreset, 0);
	addCommand(console, 0, "TangerineTrees::NextPreset", cmdNextPreset, 0);
	addCommand(console, 0, "TangerineTrees::ListPresets", cmdListPresets, 0);
	addCommand(console, 0, "TangerineTrees::Get", cmdGet, 0);
	addCommand(console, 0, "TangerineTrees::Save", cmdSavePrefs, 0);
	addCommand(console, 0, "TangerineTrees::SavePrefs", cmdSavePrefs, 0);
	addCommand(console, 0, "TangerineTrees::Load", cmdLoadPrefs, 0);
	addCommand(console, 0, "TangerineTrees::LoadPrefs", cmdLoadPrefs, 0);
	addCommand(console, 0, "TangerineTrees::ResetPrefs", cmdResetPrefs, 0);
	addCommand(console, 0, "TangerineTrees::Bench", cmdBench, 0);
	addCommand(console, 0, "TangerineTrees::DumpTextures", cmdDumpTextures, 0);
	addCommand(console, 0, "TangerineTrees::SetBuildings", cmdSetBuildings, 0);
	addCommand(console, 0, "TangerineTrees::SetBuildingRelief", cmdSetBuildingRelief, 0);
	addCommand(console, 0, "TangerineTrees::SetBuildingGlow", cmdSetBuildingGlow, 0);
	addCommand(console, 0, "TangerineTrees::SetBuildingDebug", cmdSetBuildingDebug, 0);
	addCommand(console, 0, "TangerineTrees::SetBuildingNormals", cmdSetBuildingNormals, 0);
	addCommand(console, 0, "TangerineTrees::SetBuildingShine", cmdSetBuildingShine, 0);
	addCommand(console, 0, "TangerineTrees::SetBuildingLamps", cmdSetBuildingLamps, 0);
	addCommand(console, 0, "TangerineTrees::SetTexturePacking", cmdSetTexturePacking, 0);
	addCommand(console, 0, "TangerineTrees::SetBuildingDetail", cmdSetBuildingDetail, 0);
	addCommand(console, 0, "TangerineTrees::SetHoldParts", cmdSetHoldParts, 0);
	addCommand(console, 0, "TangerineTrees::SetShapeLight", cmdSetShapeLight, 0);
	addCommand(console, 0, "TangerineTrees::SetShapeSkyFill", cmdSetShapeSkyFill, 0);
	addCommand(console, 0, "TangerineTrees::SetShapeSpec", cmdSetShapeSpec, 0);
	addCommand(console, 0, "TangerineTrees::SetShapeRim", cmdSetShapeRim, 0);
	addCommand(console, 0, "TangerineTrees::SetSoftParticles", cmdSetSoftParticles, 0);
	addCommand(console, 0, "TangerineTrees::SetSunShafts", cmdSetSunShafts, 0);
	addCommand(console, 0, "TangerineTrees::SetWeather", cmdSetWeather, 0);
	addCommand(console, 0, "TangerineTrees::SetWeatherDebug", cmdSetWeatherDebug, 0);
	addCommand(console, 0, "TangerineTrees::Reload", cmdReload, 0);
	addCommand(console, 0, "TangerineTrees::DumpMaterials", cmdDumpMaterials, 0);
	addCommand(console, 0, "TangerineTrees::Info", cmdInfo, 0);
	setVariable("TangerineTrees::Version", VERSION);
	syncStatusVars();
	gCommandsAdded = true;
}

static void* gOldEndFrame = NULL;
static bool gStarted = false;
enum HookResult { HookFailed, HookInstalled, HookProtectionError };
static volatile LONG gBootstrap = HookFailed;

static void __stdcall onFrame();
static void frameHook();

static HookResult installHook(void** slot, void* hook, void*& predecessor) {
	DWORD previous;
	if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &previous)) return HookFailed;
	bool installed = false;
	__try {
		for (int attempt = 0; attempt < 8; ++attempt) {
			void* current = *(void* volatile*)slot;
			if (!current || current == hook) break;
			predecessor = current;
			if (InterlockedCompareExchangePointer(slot, hook, current) == current) {
				installed = true;
				break;
			}
		}
	} __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ?
		EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
	}
	DWORD ignored;
	BOOL restored = VirtualProtect(slot, sizeof(*slot), previous, &ignored);
	if (!installed) return HookFailed;
	return restored ? HookInstalled : HookProtectionError;
}

// Installed only where the plain class still names the known routine and that routine removes its eight arguments from
// the stack (ret 0x20), as every class's version of it then must.
static bool hookFaceCulling() {
	if (!isReadableMemoryRange(PLAIN_CULL_SLOT, sizeof(void*)) || *PLAIN_CULL_SLOT != PLAIN_CULL ||
		!isReadableMemoryRange(PLAIN_CULL, 1040))
		return false;
	bool pops8 = false;
	for (int i = 1000; i < 1032 && !pops8; ++i) pops8 = PLAIN_CULL[i] == 0xc2 && PLAIN_CULL[i + 1] == 0x20 && PLAIN_CULL[i + 2] == 0;
	void** math = isReadableMemoryRange(ENGINE_MATH, sizeof(void*)) ? (void**)*ENGINE_MATH : NULL;
	if (!pops8 || !isReadableMemoryRange(math, sizeof(void*))) return false;
	void** const vtable = (void**)*math;
	return isReadableMemoryRange(vtable, 2 * sizeof(void*)) && isReadableMemoryRange(vtable[1], 16) &&
		installHook(vtable + 1, (void*)hookCullFaces, gOrigCullFaces) != HookFailed;
}

static void setup() {
	if (!isSupportedTribesExe()) {
		setVariable("TangerineTrees::Loaded", "False");
		warn("TangerineTrees: unsupported Tribes.exe.");
		return;
	}
	HookResult result = installHook(TERRAIN_RENDER_SLOT, (void*)hookTerrainRender, gOrigTerrainRender);
	if (result == HookFailed) {
		setVariable("TangerineTrees::Loaded", "False");
		warn("TangerineTrees: could not install SimTerrain::RenderImage::render hook.");
		return;
	}
	if (result == HookProtectionError)
		warn("TangerineTrees: could not restore terrain vtable page protection.");
	if (!isInteriorHookSupported() ||
		installHook(INTERIOR_RENDER_SLOT, (void*)hookInteriorRender, gOrigInteriorRender) == HookFailed)
		warn("TangerineTrees: structure sky fog unavailable; structures keep the flat haze colour.");
	// Elevators: the flush hook first, so the render hook never flags a draw nothing will handle.
	static const BYTE shapeFn[12] = { 0x8b, 0x44, 0x24, 0x04, 0xd9, 0xe8, 0x83, 0xec, 0x28, 0x53, 0x55, 0x56 };
	static const BYTE flushFn12[12] = { 0x83, 0xec, 0x28, 0x8b, 0x44, 0x24, 0x34, 0x8b, 0x00, 0x83, 0x05, 0x78 };
	if (!gOrigInteriorRender || !isReadableMemoryRange(SHAPE_RENDER_ORIG, 12) ||
		!isReadableMemoryRange(SURFACE_FLUSH_ORIG, 12) || !isReadableMemoryRange(SHAPE_RENDER_SLOT, sizeof(void*)) ||
		!isReadableMemoryRange(SURFACE_FLUSH_SLOT, sizeof(void*)) || memcmp(SHAPE_RENDER_ORIG, shapeFn, 12) != 0 ||
		memcmp(SURFACE_FLUSH_ORIG, flushFn12, 12) != 0 ||
		installHook(SURFACE_FLUSH_SLOT, (void*)hookSurfaceFlush, gOrigSurfaceFlush) == HookFailed ||
		installHook(SHAPE_RENDER_SLOT, (void*)hookShapeRender, gOrigShapeRender) == HookFailed)
		warn("TangerineTrees: elevator shading unavailable; elevators draw stock.");
	static const BYTE imageFn[8] = { 0x81, 0xec, 0x88, 0x00, 0x00, 0x00, 0x83, 0x49 };
	static const BYTE mountFn[8] = { 0x81, 0xec, 0x80, 0x00, 0x00, 0x00, 0x8b, 0x84 };
	gOwnItemsOk = isReadableMemoryRange(IMAGE_RENDER, 8) && memcmp(IMAGE_RENDER, imageFn, 8) == 0 &&
		isReadableMemoryRange(MOUNT_TRANSFORM, 8) && memcmp(MOUNT_TRANSFORM, mountFn, 8) == 0;
	if (!gOrigSurfaceFlush || !hookFaceCulling()) {
		gSunNoHook = true;
		char msg[128];
		snprintf(msg, sizeof(msg), "TangerineTrees: whole-model shape shadows unavailable on this Tribes.exe (%p).",
			isReadableMemoryRange(PLAIN_CULL_SLOT, sizeof(void*)) ? *PLAIN_CULL_SLOT : NULL);
		warn("%s", msg);
	}
	int fxHooked = 0;
	for (int i = 0; gOrigSurfaceFlush && i < FX_HOOK_COUNT; ++i)
		fxHooked += isReadableMemoryRange(FX_HOOKS[i].orig, 8) && isReadableMemoryRange(FX_HOOKS[i].slot, sizeof(void*)) &&
			*FX_HOOKS[i].slot == FX_HOOKS[i].orig && memcmp(FX_HOOKS[i].orig, FX_HOOKS[i].head, 8) == 0 &&
			installHook(FX_HOOKS[i].slot, FX_HOOK_FNS[i], gOrigFxRender[i]) != HookFailed;
	if (fxHooked < FX_HOOK_COUNT) {
		char msg[96];
		snprintf(msg, sizeof(msg), "TangerineTrees: %d of %d effect types glow with bloom.", fxHooked, FX_HOOK_COUNT);
		warn("%s", msg);
	}
	gBldDetailPatched = patchDetailCall();
	if (!gBldDetailPatched) warn("TangerineTrees: building detail range unavailable on this Tribes.exe.");
	gHudHooked = patchTsHudCall();
	if (!gHudHooked) warn("TangerineTrees: FXAA unavailable on this Tribes.exe.");
	static const BYTE weatherFn[8] = { 0x83, 0xec, 0x38, 0x53, 0x8b, 0x5c, 0x24, 0x40 };
	if (!gHudHooked || !gOrigSurfaceFlush || !isReadableMemoryRange(WEATHER_RENDER_SLOT, sizeof(void*)) ||
		*WEATHER_RENDER_SLOT != WEATHER_RENDER_ORIG || memcmp(WEATHER_RENDER_ORIG, weatherFn, 8) != 0 ||
		installHook(WEATHER_RENDER_SLOT, (void*)hookWeatherRender, gOrigWeatherRender) == HookFailed)
		warn("TangerineTrees: rain and snow unavailable on this Tribes.exe; weather draws stock.");
	static const BYTE queryFn[8] = { 0x8b, 0x44, 0x24, 0x04, 0x83, 0xec, 0x08, 0x81 };
	if (gOrigWeatherRender && isReadableMemoryRange(WEATHER_QUERY_SLOT, sizeof(void*)) && *WEATHER_QUERY_SLOT == WEATHER_QUERY_ORIG &&
		memcmp(WEATHER_QUERY_ORIG, queryFn, 8) == 0)
		installHook(WEATHER_QUERY_SLOT, (void*)hookWeatherQuery, gOrigWeatherQuery);
	// Building remaster: the texture cache's flush (generation counter, name count) and bind (Surface+0x2e4).
	static const BYTE flushFn[13] = { 0x83, 0x05, 0x54, 0x73, 0x6c, 0x00, 0x01, 0x56, 0x8b, 0xf1, 0x8b, 0x46, 0x08 };
	static const BYTE bindFn[13] = { 0x53, 0x55, 0x8b, 0x6c, 0x24, 0x0c, 0x56, 0x8b, 0xb5, 0xe4, 0x02, 0x00, 0x00 };
	gBldSupported = gOrigInteriorRender && isReadableMemoryRange((const void*)0x00427050, 13) &&
		isReadableMemoryRange((const void*)0x00423c30, 13) && isReadableMemoryRange((const void*)gTexGeneration, 4) &&
		memcmp((const void*)0x00427050, flushFn, 13) == 0 && memcmp((const void*)0x00423c30, bindFn, 13) == 0;
	if (!gBldSupported) warn("TangerineTrees: building remaster unavailable on this Tribes.exe.");
	const std::string root = getPluginSubdir("TangerineTrees"), empty = emptyPictureFolders(root);
	if (!empty.empty())
		warn("TangerineTrees: no textures in %s (%s). Extract the TangerineTrees folder of the full ZIP into plugins; the "
			"update ZIP alone is not enough.", root.c_str(), empty.c_str());

	setVariable("TangerineTrees::Loaded", "True");
	if (*CONSOLE)
		consolePrintf(*CONSOLE, 6, "TangerineTrees %s loaded (Mode %s, preset %s)",
			VERSION, modeName(gMode), kPresets[gCurrentPreset].name);
}

static void __stdcall onFrame() {
	if (!gStarted) {
		if (gBootstrap == HookFailed || !*CONSOLE) return;
		gStarted = true;
		// Pin this DLL for process lifetime before exposing permanent hooks/commands/workers (H04).
		HMODULE pinned = NULL;
		GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
			(LPCSTR)&onFrame, &pinned);
		if (gBootstrap == HookProtectionError)
			warn("TangerineTrees: could not restore endFrame page protection.");
		addCommands();
		loadAllPrefs(false);
		ensureUserBloom();
		setup();
	}
	// Reap completed background decode workers even when disabled or outside a mission (H01).
	pollAsyncDecodeJob();
	tickBench();
	tickDumpTextures();
	tickBuildings();
	gWallBloomMost = wallBloomMost(getVariable("ServerMission"));
	gBackdrop = BackdropPending;
	resetSoftFxView();
	if (gWxSeen > 0) --gWxSeen;
	if (gRoofRainFor && --gRoofRainSeen <= 0) stopRoofRain(); // the map is over
	discardPostView(); // some frames never render a HUD
}

__declspec(naked) static void frameHook() {
	__asm {
		pushfd
		pushad
		call onFrame
		popad
		popfd
		jmp dword ptr [gOldEndFrame]
	}
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
	if (reason == DLL_PROCESS_ATTACH) {
		gDllModule = hModule;
		const std::string note = getPluginSubdir("TangerineTrees_error.txt");
		if (!isSupportedTribesExe()) {
			writeWrongExeNote(note);
			return TRUE;
		}
		DeleteFileA(note.c_str()); // left by an earlier start with the wrong exe
		InterlockedExchange(&gBootstrap, installHook(ENDFRAME_SLOT, (void*)frameHook, gOldEndFrame));
	}
	return TRUE;
}

#endif // !TANGERINE_TEST
