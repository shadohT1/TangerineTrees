// Hidden OpenGL smoke test for TangerineTrees:
//  - Verifies GLSL 330 compatibility shaders compile & link on this GPU driver
//  - Verifies classifyTileName, emitLevel0Square, emitSubdividedSquare, RGB444 lightmap decode
//  - Verifies Modes 1..4 (Diagnostic) AND Mode 5 (Texture2DArray + textureGrad + lightmap + 8 orientations)
//  - Verifies zero GL errors and exact per-quadrant pixel readbacks

#define TANGERINE_TEST
#include "../TangerineTrees.cpp"

static int gFailures = 0;

static void check(bool cond, const char* msg) {
	if (!cond) {
		fprintf(stderr, "FAIL: %s\n", msg);
		gFailures++;
	} else {
		printf("PASS: %s\n", msg);
	}
}

static void testLogic() {
	check(classifyTileName("lCCCC.BMP") == 0, "classify lCCCC.BMP == base");
	check(classifyTileName("lCCCC4.BMP") == 0, "classify lCCCC4.BMP == base");
	check(classifyTileName("lFFFF3.BMP") == 0, "classify lFFFF3.BMP == base");
	check(classifyTileName("lCCFF.BMP") == 1, "classify lCCFF.BMP == transition");
	check(classifyTileName("lNNFF.BMP") == 1, "classify lNNFF.BMP == transition");
	check(classifyTileName("lCFFF.BMP") == 1, "classify lCFFF.BMP == transition");
	check(classifyTileName("lPath1.bmp") == 2, "classify lPath1.bmp == path/special");
	check(classifyTileName("lPathCURVE2.bmp") == 2, "classify lPathCURVE2.bmp == path/special");

	// Verify RGB444 lightmap decode matches 0x00426720 (| 0x0f)
	std::vector<uint16_t> lmPixels(256 * 256, 0x0842); // R=8->0x8f, G=4->0x4f, B=2->0x2f
	char fakeLm[0x64] = {};
	*(int*)(fakeLm + 0x10) = 256;
	*(int*)(fakeLm + 0x14) = 256;
	*(int*)(fakeLm + 0x1c) = 16;
	*(const uint16_t**)(fakeLm + 0x30) = lmPixels.data();
	std::vector<uint8_t> lmRgb;
	int lmW = 0, lmH = 0;
	check(extractLightmapRgb(fakeLm, lmRgb, lmW, lmH) && lmW == 256 && lmH == 256 &&
		lmRgb[0] == 0x8f && lmRgb[1] == 0x4f && lmRgb[2] == 0x2f,
		"extractLightmapRgb matches 0x00426720 RGB444 | 0x0f");

	// Verify Level 0 & subdivided square emission
	float verts[16] = { 0, 8, 10, 0,  8, 8, 11, 0,  8, 0, 12, 0,  0, 0, 13, 0 };
	float haze[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	TerrainEdge edges[4] = { {0,1,0xffff,0}, {1,2,0xffff,0}, {3,2,0xffff,0}, {0,3,0xffff,0} };
	uint16_t sq[12] = {};
	sq[0] = 0; sq[1] = 1; sq[2] = 2; sq[3] = 3;
	std::vector<DiagVert> out;
	emitLevel0Square(sq, edges, 4, verts, haze, 4, 0.0f, out);
	check(out.size() == 6 && out[0].z == 10.0f && out[1].z == 11.0f && out[2].z == 12.0f,
		"emitLevel0Square emits 6 verts");

	float verts5[20] = { 0, 8, 10, 0,  8, 8, 11, 0,  8, 0, 12, 0,  0, 0, 13, 0,  4, 8, 15, 0 };
	float haze5[5] = { 1, 1, 1, 1, 1 };
	TerrainEdge edges6[6] = { {0,1,4,4}, {1,2,0xffff,0}, {3,2,0xffff,0}, {0,3,0xffff,0}, {0,4,0xffff,0}, {4,1,0xffff,0} };
	out.clear();
	emitSubdividedSquare(sq, edges6, 6, verts5, haze5, 5, 1.0f, out);
	check(out.size() == 9, "emitSubdividedSquare with 1 split edge emits 3 fan triangles");

	// Verify linear-light mipmap generator preserves emitted luminance across mips (eliminates 10-15m ring!)
	{
		ensureSrgbLut();
		std::vector<uint8_t> checker(16 * 16 * 4, 255);
		for (int y = 0; y < 16; ++y) {
			for (int x = 0; x < 16; ++x) {
				uint8_t v = ((x ^ y) & 1) ? 224 : 32; // high-contrast checkerboard
				size_t p = ((size_t)y * 16 + (size_t)x) * 4;
				checker[p + 0] = v; checker[p + 1] = v; checker[p + 2] = v; checker[p + 3] = 255;
			}
		}
		std::vector<std::vector<uint8_t>> mips;
		buildLinearSrgbMipChain(checker.data(), 16, mips);
		// Gamma average would be (224+32)/2 = 128; linear-light average is ~166!
		check(mips.size() == 5 && mips[1][0] >= 163 && mips[1][0] <= 169 && abs((int)mips[2][0] - (int)mips[1][0]) <= 1,
			"buildLinearSrgbMipChain preserves exact linear luminance across mip 0..4");
	}

	// Verify atomic triangle emission: an out-of-range vertex drops the whole triangle so size % 3 == 0 ALWAYS
	{
		std::vector<DiagVert> badOut;
		TerrainEdge badEdges[4] = { {0, 1, 0xffff, 0}, {1, 2, 0xffff, 0}, {3, 99, 0xffff, 0}, {0, 3, 0xffff, 0} };
		emitLevel0Square(sq, badEdges, 4, verts, haze, 4, 0.0f, badOut);
		check((badOut.size() % 3) == 0 && badOut.size() == 0,
			"emitLevel0Square drops invalid triangles atomically (size % 3 == 0)");
	}

	// Verify strict console float/int parsing rejects NaN/Inf/garbage (M20)
	{
		float fv = 0.0f;
		int iv = 0;
		check(!parseFiniteFloat("nan", fv) && !parseFiniteFloat("inf", fv) &&
			!parseFiniteFloat("-inf", fv) && !parseFiniteFloat("1.5abc", fv) &&
			parseFiniteFloat(" 0.85 ", fv) && fabsf(fv - 0.85f) < 1e-5f,
			"parseFiniteFloat rejects NaN/Inf/garbage and parses finite floats");
		check(!parseStrictInt("abc", iv) && !parseStrictInt("12x", iv) &&
			parseStrictInt(" 5 ", iv) && iv == 5,
			"parseStrictInt rejects garbage and parses strict integers");
		const float prevDet = gDetailStrength;
		const char* nanArgv[2] = { "SetDetail", "nan" };
		const char* res = cmdSetDetail(NULL, 0, 2, nanArgv);
		check(strcmp(res, "False") == 0 && gDetailStrength == prevDet,
			"cmdSetDetail rejects NaN without poisoning gDetailStrength");
	}

	// Verify LRU cache eviction drops old epochs while preserving active map epoch
	{
		clearImageCache();
		gCacheEpoch = 10;
		CachedImage oldImg = {};
		oldImg.w = 64; oldImg.h = 64;
		oldImg.rgba.resize(kMaxImageCacheBytes / 2 + 1024, 1);
		putCachedImage("old_map_tile.png", std::move(oldImg));
		gCacheEpoch = 11;
		CachedImage curImg = {};
		curImg.w = 64; curImg.h = 64;
		curImg.rgba.resize(kMaxImageCacheBytes / 2 + 1024, 2);
		putCachedImage("cur_map_tile.png", std::move(curImg));
		evictImageCacheIfNeeded();
		check(gImageCache.find("old_map_tile.png") == gImageCache.end() &&
			gImageCache.find("cur_map_tile.png") != gImageCache.end() &&
			gImageCacheBytes <= kMaxImageCacheBytes,
			"LRU image cache evicts old map epoch while keeping current map resident");
		clearImageCache();
	}

	// Verify all 7 visual presets have live sky-fog sync enabled (zero white-fog regression)
	{
		bool allSynced = (kPresetCount == 7);
		for (int i = 0; i < kPresetCount; ++i) {
			if (!kPresets[i].worldHaze || kPresets[i].skyBlend < 0.60f) allSynced = false;
		}
		check(allSynced && kPresets[5].polyGrid >= 0.99f && kPresets[5].facets > 0.3f &&
			kPresets[6].picmip >= 4.0f && kPresets[6].saturation < 0.7f &&
			kPresets[6].shadowLift > 0.2f && kPresets[6].polyGrid == 0.0f,
			"all 7 built-in presets sync distant fog with live sky, preset 6=hyper grid, preset 7=picmip faded");
	}

	// Verify auto-enable default (Mode 5, balanced) and TangerineTrees.ini persistence
	{
		check(gMode == 5 && gCurrentPreset == 0, "default startup is Mode 5 (Remaster), preset balanced");

		applyPresetInternal(6, false, true); // picmip
		gSkyBlend = 0.62f;                   // custom override on top of preset
		gAtmoFog = 1.25f;
		gBldEnabled = false;                 // building and horizon settings the menu sets are kept too
		gBldShine = 0.75f;
		gBldDetailRange = 12.0f;
		gBldLamps = false;
		gSkyClamp = true;
		const std::string iniPath = "Release\\test_tangerine_prefs.ini";
		check(savePrefsToFile(iniPath), "savePrefsToFile writes clean .ini");

		resetToDefaults();
		check(gMode == 5 && gCurrentPreset == 0 && fabsf(gPicmip) < 1e-4f && fabsf(gAtmoFog - 1.0f) < 1e-3f,
			"resetToDefaults restores balanced");
		check(gBldEnabled && fabsf(gBldShine - 0.2f) < 1e-3f && gBldDetailRange == 6.0f && gBldLamps && !gSkyClamp,
			"resetToDefaults restores the building and horizon settings");

		check(loadPrefsFromFile(iniPath), "loadPrefsFromFile reads saved .ini");
		check(gMode == 5 && gCurrentPreset == 6 && fabsf(gPicmip - 4.5f) < 1e-3f &&
			fabsf(gSkyBlend - 0.62f) < 1e-3f && fabsf(gAtmoFog - 1.25f) < 1e-3f && fabsf(gSaturation - 0.52f) < 1e-3f,
			"ini round-trip restores preset and fine-tune override");
		check(!gBldEnabled && fabsf(gBldShine - 0.75f) < 1e-3f && gBldDetailRange == 12.0f && !gBldLamps && gSkyClamp,
			"ini round-trip restores the building and horizon settings");

		// Verify switching preset in .ini clears stale knobs cleanly
		std::map<std::string, std::string> nextEntries;
		nextEntries["Preset"] = "hyper";
		nextEntries["Enabled"] = "false";
		check(applyPrefEntries(nextEntries), "applyPrefEntries applies preset+enabled");
		check(gMode == 0 && gCurrentPreset == 5 && fabsf(gPolyGridStrength - 1.0f) < 1e-3f &&
			fabsf(gPicmip) < 1e-3f,
			"switching preset in .ini does not leak stale picmip");

		DeleteFileA(iniPath.c_str());
		resetToDefaults();
	}

	{
		// The per-map normals equal the per-frame ones wherever a vertex has all its triangles: a 20x20-square
		// patch of a 257x257 map, built with the same checkerboard diagonals, compared on its inner vertices.
		std::vector<float> h(257 * 257);
		for (int y = 0; y < 257; ++y)
			for (int x = 0; x < 257; ++x) h[y * 257 + x] = 80.0f * sinf(x * 0.21f) * cosf(y * 0.17f) + (float)((x * 7 + y * 13) % 5);
		std::vector<float> tex;
		buildMapNormals(h.data(), 8.0f, true, true, tex);
		const int x0 = 100, y0 = 40, n = 21; // patch corner and vertices per side
		std::vector<DiagVert> patch(n * n);
		for (int j = 0; j < n; ++j)
			for (int i = 0; i < n; ++i) {
				DiagVert& d = patch[j * n + i];
				memset(&d, 0, sizeof(d));
				d.x = (x0 + i) * 8.0f; d.y = (y0 + j) * 8.0f; d.z = h[(y0 + j) * 257 + x0 + i];
			}
		std::vector<uint16_t> idx;
		for (int j = 0; j + 1 < n; ++j)
			for (int i = 0; i + 1 < n; ++i) {
				const uint16_t c[4] = { (uint16_t)(j * n + i), (uint16_t)(j * n + i + 1), (uint16_t)((j + 1) * n + i + 1),
					(uint16_t)((j + 1) * n + i) };
				const int s = (((x0 + i + y0 + j) & 1) == 0) ? 0 : 1;
				idx.insert(idx.end(), { c[s], c[(s + 1) & 3], c[(s + 2) & 3], c[s], c[(s + 2) & 3], c[(s + 3) & 3] });
			}
		std::vector<float> acc;
		computeSmoothNormalsIndexed(patch, idx, n * n, 8.0f, acc);
		float worst = 0.0f;
		for (int j = 1; j + 1 < n; ++j)
			for (int i = 1; i + 1 < n; ++i) {
				const DiagVert& d = patch[j * n + i];
				const float* t = &tex[(size_t)(((y0 + j) << 8) | (x0 + i)) * 4];
				worst = (std::max)(worst, (std::max)((std::max)(fabsf(t[0] - d.nx), fabsf(t[1] - d.ny)),
					(std::max)(fabsf(t[2] - d.nz), fabsf(t[3] - d.occ))));
			}
		printf("Per-map normals: worst difference %.2g\n", worst);
		check(worst < 1e-5f, "per-map normals match the per-frame mesh normals inside the visible mesh");
		const float* edge = &tex[(size_t)((5 << 8) | 0) * 4]; // x = 0 also takes the squares at x = 255
		check(fabsf(edge[0] * edge[0] + edge[1] * edge[1] + edge[2] * edge[2] - 1.0f) < 1e-4f && edge[2] > 0.0f,
			"per-map normals wrap at the grid edge");
	}

	// Level-0 triangle list: rotated squares, a triangle with an out-of-range vertex, a bad edge and a null square.
	{
		const TerrainEdge l0Edges[4] = { {0, 1, 0xffff, 0}, {3, 2, 0xffff, 0}, {5, 9, 0xffff, 0}, {4, 6, 0xffff, 0} };
		uint16_t l0Sq[4][8] = {};
		l0Sq[0][0] = 0; l0Sq[0][2] = 1;
		l0Sq[1][0] = 0; l0Sq[1][2] = 1; l0Sq[1][7] = 1; // flag byte 0x0e: rotate
		l0Sq[2][0] = 2; l0Sq[2][2] = 3;               // vertex 9 is past vertCount 8: first triangle skipped
		l0Sq[3][0] = 7; l0Sq[3][2] = 1;               // edge 7 does not exist
		const uint16_t* list[5] = { l0Sq[0], l0Sq[1], l0Sq[2], l0Sq[3], nullptr };
		std::vector<uint16_t> idx(1, 42);
		emitLevel0ListIdx(list, 5, l0Edges, 4, 8, idx);
		const std::vector<uint16_t> want = { 42, 0, 1, 2, 0, 2, 3, 1, 2, 3, 1, 3, 0, 5, 6, 4 };
		check(idx == want, "level-0 triangle list matches, skips and appends as before");
	}
}

static void testOpenGL() {
	WNDCLASSA wc = {};
	wc.lpfnWndProc = DefWindowProcA;
	wc.hInstance = GetModuleHandleA(NULL);
	wc.lpszClassName = "TangerineTreesSmokeWnd";
	RegisterClassA(&wc);

	HWND hwnd = CreateWindowA(wc.lpszClassName, "smoke", WS_POPUP,
		0, 0, 128, 128, NULL, NULL, wc.hInstance, NULL);
	check(hwnd != NULL, "hidden Win32 window created");
	if (!hwnd) return;

	HDC hdc = GetDC(hwnd);
	PIXELFORMATDESCRIPTOR pfd = {};
	pfd.nSize = sizeof(pfd);
	pfd.nVersion = 1;
	pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
	pfd.iPixelType = PFD_TYPE_RGBA;
	pfd.cColorBits = 32;
	pfd.cDepthBits = 24;
	int pf = ChoosePixelFormat(hdc, &pfd);
	check(pf != 0 && SetPixelFormat(hdc, pf, &pfd), "OpenGL pixel format set");

	HGLRC hglrc = wglCreateContext(hdc);
	check(hglrc != NULL && wglMakeCurrent(hdc, hglrc), "OpenGL context current");
	if (!hglrc) {
		ReleaseDC(hwnd, hdc);
		DestroyWindow(hwnd);
		return;
	}

	check(ensureGLReady(), "ensureGLReady compiled & linked unified terrain shader");
	printf("  GL_VERSION:  %s\n  GL_RENDERER: %s\n  MAX_ANISO:   %.0fx\n",
		gGlVersionStr.c_str(), gGlRendererStr.c_str(), glfn.maxAniso);

	// Synthetic 256x256 MaterialMap
	std::vector<uint8_t> matMap(256 * 256 * 2, 0);
	for (int y = 0; y < 256; ++y) {
		for (int x = 0; x < 256; ++x) {
			uint8_t idx = (uint8_t)(((x / 4) + (y / 4)) & 3);
			uint8_t flags = (uint8_t)((x + y) & 7);
			matMap[(y * 256 + x) * 2 + 0] = flags;
			matMap[(y * 256 + x) * 2 + 1] = idx;
		}
	}

	// Build 4 synthetic 128x128 RGBA stock GFXBitmaps (distinct colors) + fake TS::MaterialList
	std::vector<std::vector<uint8_t>> tilePixels(4);
	uint8_t tileCols[4][4] = {
		{  40, 180,  60, 255 }, // 0: SoftEarth green
		{ 220, 170,  80, 255 }, // 1: Sand tan
		{ 140, 100,  70, 255 }, // 2: PackedEarth brown
		{ 160, 160, 170, 255 }, // 3: Concrete gray
	};
	char fakeBmps[4][0x64] = {};
	char fakeRes[4][0x20] = {};
	std::vector<char> matEntries(4 * 0x48, 0);
	struct InitMat { const char* name; int fType; };
	InitMat init[4] = {
		{ "lCCCC.BMP", 13 },
		{ "lFFFF.BMP", 10 },
		{ "lNNFF.BMP", 14 },
		{ "lGGGG.BMP", 1  },
	};
	for (int i = 0; i < 4; ++i) {
		tilePixels[i].resize(128 * 128 * 4);
		for (int p = 0; p < 128 * 128; ++p) memcpy(&tilePixels[i][p * 4], tileCols[i], 4);
		*(int*)(fakeBmps[i] + 0x10) = 128;
		*(int*)(fakeBmps[i] + 0x14) = 128;
		*(int*)(fakeBmps[i] + 0x18) = 128;
		*(int*)(fakeBmps[i] + 0x1c) = 32;
		*(const uint8_t**)(fakeBmps[i] + 0x30) = tilePixels[i].data();
		*(const char**)(fakeRes[i] + 0x14) = fakeBmps[i];

		char* m = &matEntries[i * 0x48];
		*(const char**)(m + 0x00) = fakeRes[i];
		strcpy_s(m + 0x18, 32, init[i].name);
		*(int*)(m + 0x38) = init[i].fType;
		*(float*)(m + 0x3c) = 0.5f;
		*(float*)(m + 0x40) = 1.0f;
		*(int*)(m + 0x44) = 1;
	}
	char fakeMatList[0x30] = {};
	*(int*)(fakeMatList + 0x08) = 0;
	*(const char**)(fakeMatList + 0x20) = matEntries.data();
	*(int*)(fakeMatList + 0x28) = 4;

	// Build fake 256x256 RGB444 lightmap (0x0888 -> 0x8f = 143/255 ≈ 0.561 brightness)
	std::vector<uint16_t> lmPixels(256 * 256, 0x0888);
	char fakeLm[0x64] = {};
	*(int*)(fakeLm + 0x10) = 256;
	*(int*)(fakeLm + 0x14) = 256;
	*(int*)(fakeLm + 0x1c) = 16;
	*(const uint16_t**)(fakeLm + 0x30) = lmPixels.data();

	char fakeBlock[0x20] = {};
	*(const uint8_t**)(fakeBlock + 0x00) = matMap.data();
	*(const char**)(fakeBlock + 0x04) = fakeMatList;
	*(const char**)(fakeBlock + 0x0c) = fakeLm;

	std::string emptyDir = "C:\\__nonexistent_tangerine_dir__";
	// Hostile inherited GL_PIXEL_UNPACK_BUFFER test (M08): syncMaterialTextures must unbind, upload, and restore!
	GLuint dummyPbo = 0;
	if (glfn.hasPbo) {
		glfn.glGenBuffers(1, &dummyPbo);
		glfn.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, dummyPbo);
		glfn.glBufferData(GL_PIXEL_UNPACK_BUFFER, 256, NULL, GL_STREAM_DRAW);
	}
	syncMaterialTextures(fakeBlock, matMap.data(), fakeMatList, &emptyDir);
	GLint afterUnpackBuf = -1;
	if (glfn.hasPbo) {
		glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &afterUnpackBuf);
		glfn.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
		glfn.glDeleteBuffers(1, &dummyPbo);
	}
	check(gHasTileArray && gTileArrayRes == 128 && gTileSliceCount == 4 &&
		(!glfn.hasPbo || (GLuint)afterUnpackBuf == dummyPbo),
		"syncMaterialTextures built 128x128x4 Texture2DArray + preserved GL_PIXEL_UNPACK_BUFFER (M08)");

	glViewport(0, 0, 128, 128);
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glOrtho(0, 64, 0, 64, -100, 100);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();

	DiagVert quad[6] = {
		{  0,  0, 0, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
		{ 64,  0, 0, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
		{ 64, 64, 0, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
		{  0,  0, 0, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
		{ 64, 64, 0, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
		{  0, 64, 0, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
	};

	// Verify computeSmoothNormals produces upward unit normals + macro concavity occlusion
	{
		std::vector<DiagVert> sv(6);
		for (int i = 0; i < 6; ++i) sv[i] = quad[i];
		sv[1].z = 64.0f; sv[2].z = 64.0f; sv[4].z = 64.0f; // 45-degree slope rising in +X
		std::vector<uint16_t> sids = { 0, 1, 2, 0, 2, 3 };
		std::vector<float> accum;
		computeSmoothNormals(sv, sids, 4, 8.0f, accum);
		check(sv[0].nz > 0.65f && sv[0].nx < -0.65f && fabsf(sv[0].ny) < 0.05f,
			"computeSmoothNormals computes exact upward slope normal (-0.707, 0, 0.707)");
		check(sv[0].occ < 1.0f && sv[1].occ > 1.0f,
			"computeSmoothNormals computes lower occ in trough and higher occ on crest");
	}

	glfn.glBindVertexArray(gVao);
	glfn.glBindBuffer(GL_ARRAY_BUFFER, gVbo);
	glfn.glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STREAM_DRAW);

	for (int mode = 1; mode <= 5; ++mode) {
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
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
		glfn.glUseProgram(gTerrainProg);
		glfn.glUniform1i(gLocMatMap, 0);
		glfn.glUniform1i(gLocPhysLut, 1);
		glfn.glUniform1i(gLocTileArray, 2);
		glfn.glUniform1i(gLocLightMap, 3);
		glfn.glUniform1i(gLocNormalArray, 4);
		glfn.glUniform1i(gLocDetailArray, 5);
		glfn.glUniform1i(gLocSkyTex, 6);
		glfn.glUniform1i(gLocSceneTex, 6);
		glfn.glUniform1i(gLocMode, mode);
		glfn.glUniform1i(gLocHasTileArray, gHasTileArray ? 1 : 0);
		glfn.glUniform1i(gLocHasNormalArray, gHasNormalArray ? 1 : 0);
		glfn.glUniform1i(gLocHasDetailArray, gHasDetailArray ? 1 : 0);
		glfn.glUniform1i(gLocHasSkyTex, 0);
		glfn.glUniform1i(gLocTileSliceCount, gTileSliceCount);
		glfn.glUniform1f(gLocSquareSize, 8.0f);
		glfn.glUniform1f(gLocAlpha, 1.0f);
		glfn.glUniform1i(gLocShowGrid, 1);
		glfn.glUniform3f(gLocHazeColor, 0.5f, 0.5f, 0.5f);
		glfn.glUniform1f(gLocDetailStrength, 0.0f);
		glfn.glUniform1f(gLocNormalStrength, 0.0f);
		glfn.glUniform1f(gLocLightingStrength, 0.0f);
		glfn.glUniform3f(gLocSunDir, -0.6124f, 0.3536f, 0.7071f);
		glfn.glUniform2f(gLocViewportOrigin, 0.0f, 0.0f);
		glfn.glUniform2f(gLocViewportSize, 128.0f, 128.0f);
		glfn.glUniform1f(gLocSkyBlend, 0.0f);
		glfn.glUniform1f(gLocAtmoFog, 0.0f);
		glfn.glUniform1f(gLocHazeDist, 0.0f);
		glfn.glUniform1f(gLocVisDist, 0.0f);
		glfn.glUniform1f(gLocOcclusionStrength, 0.0f);
		glfn.glUniform1f(gLocSkyAmbient, 0.0f);
		glfn.glUniform1f(gLocFacetStrength, 0.0f);
		glfn.glUniform1f(gLocEdgeStrength, 0.0f);
		glfn.glUniform1f(gLocPolyGridStrength, 0.0f);
		glfn.glUniform1f(gLocPicmip, 0.0f);
		glfn.glUniform1f(gLocSaturation, 1.0f);
		glfn.glUniform1f(gLocShadowLift, 0.0f);
		glDrawArrays(GL_TRIANGLES, 0, 6);
		glFinish();

		GLenum err = glGetError();
		unsigned char px[128 * 128 * 4] = {};
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, px);
		int nonBlack = 0;
		for (int i = 0; i < 128 * 128; ++i) {
			if (px[i * 4 + 0] > 10 || px[i * 4 + 1] > 10 || px[i * 4 + 2] > 10) nonBlack++;
		}
		char msg[128];
		snprintf(msg, sizeof(msg), "mode %d rendered cleanly (err=0x%x, litPixels=%d/%d)",
			mode, (unsigned)err, nonBlack, 128 * 128);
		check(err == GL_NO_ERROR && nonBlack > 14000, msg);

		auto samplePx = [&](int cellX, int cellY, unsigned char outRgb[3]) {
			int off = ((cellY * 16 + 8) * 128 + (cellX * 16 + 8)) * 4;
			outRgb[0] = px[off + 0];
			outRgb[1] = px[off + 1];
			outRgb[2] = px[off + 2];
		};

		if (mode == 1) {
			unsigned char cSoft[3], cSand[3], cPacked[3];
			samplePx(1, 1, cSoft); samplePx(5, 1, cSand); samplePx(5, 5, cPacked);
			check(cSoft[1] > cSoft[0] && cSoft[1] > cSoft[2], "Mode 1 SoftEarth green");
			check(cSand[0] > cSand[1] && cSand[1] > cSand[2], "Mode 1 Sand yellow-orange");
			check(cPacked[0] > cPacked[1] && cPacked[2] > cPacked[1], "Mode 1 PackedEarth magenta");
		} else if (mode == 5) {
			// Verify Mode 5 modulates tile albedo by lightmap (0x8f/255 = 0.5608) in display RGB!
			// Tile 0 (40,180,60) * 0.5608 ≈ (22, 101, 34); Tile 1 (220,170,80) * 0.5608 ≈ (123, 95, 45)
			unsigned char c0[3], c1[3];
			samplePx(1, 1, c0); samplePx(5, 1, c1);
			printf("  Mode 5 samples: tile0=(%u,%u,%u) expect~(22,101,34) | tile1=(%u,%u,%u) expect~(123,95,45)\n",
				c0[0], c0[1], c0[2], c1[0], c1[1], c1[2]);
			check(abs((int)c0[0] - 22) <= 2 && abs((int)c0[1] - 101) <= 2 && abs((int)c0[2] - 34) <= 2,
				"Mode 5 tile0 albedo * lightmap exact display-RGB match");
			check(abs((int)c1[0] - 123) <= 2 && abs((int)c1[1] - 95) <= 2 && abs((int)c1[2] - 45) <= 2,
				"Mode 5 tile1 albedo * lightmap exact display-RGB match");

			// Also verify Mode 5 with Steps 3, 4 & 5 (sky snapshot + async PBO + atmospheric haze + occlusion) active
			glClearColor(0.55f, 0.15f, 0.72f, 1.0f); // Simulated purple sky
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			for (int f = 0; f < 14; ++f) captureSkySnapshot();
			check(gHasSkyTex && gHasSkyAvg, "captureSkySnapshot + async PBO readback populated sky snapshot & haze avg");
			glfn.glActiveTexture(GL_TEXTURE6);
			glBindTexture(GL_TEXTURE_2D, gSkyTex);
			glfn.glUniform1i(gLocHasSkyTex, gHasSkyTex ? 1 : 0);
			glfn.glUniform1f(gLocDetailStrength, 0.85f);
			glfn.glUniform1f(gLocNormalStrength, 0.95f);
			glfn.glUniform1f(gLocLightingStrength, 0.85f);
			glfn.glUniform1f(gLocSkyBlend, 0.85f);
			glfn.glUniform1f(gLocAtmoFog, 1.00f);
			glfn.glUniform1f(gLocOcclusionStrength, 0.90f);
			glfn.glUniform1f(gLocSkyAmbient, 0.38f);
			glfn.glUniform1f(gLocFacetStrength, 0.0f);
			glfn.glUniform1f(gLocEdgeStrength, 0.0f);
			glfn.glUniform1f(gLocPolyGridStrength, 0.0f);
			glDrawArrays(GL_TRIANGLES, 0, 6);
			glFinish();
			GLenum errPbr = glGetError();
			check(errPbr == GL_NO_ERROR, "Mode 5 Steps 3+4+5 sky/atmo/occlusion pass GL_NO_ERROR");

			// Also verify Preset 6 (hyper-competitive: sharp remaster + bold 8m grid + facets + triangle creases)
			glfn.glUniform1f(gLocDetailStrength, 0.70f);
			glfn.glUniform1f(gLocNormalStrength, 0.85f);
			glfn.glUniform1f(gLocLightingStrength, 0.65f);
			glfn.glUniform1f(gLocOcclusionStrength, 0.55f);
			glfn.glUniform1f(gLocSkyBlend, 0.75f);
			glfn.glUniform1f(gLocAtmoFog, 0.30f);
			glfn.glUniform1f(gLocSkyAmbient, 0.10f);
			glfn.glUniform1f(gLocFacetStrength, 0.55f);
			glfn.glUniform1f(gLocEdgeStrength, 0.35f);
			glfn.glUniform1f(gLocPolyGridStrength, 1.0f);
			glDrawArrays(GL_TRIANGLES, 0, 6);
			glFinish();
			GLenum errHyper = glGetError();
			check(errHyper == GL_NO_ERROR, "Mode 5 Preset 6 (hyper-competitive 8m grid + facets + edges) GL_NO_ERROR");

			// Also verify Preset 7 (picmip: Quake LOD clamp + faded matte desaturation + lifted shadows, no grid)
			glfn.glUniform1f(gLocDetailStrength, 0.0f);
			glfn.glUniform1f(gLocNormalStrength, 0.0f);
			glfn.glUniform1f(gLocLightingStrength, 0.0f);
			glfn.glUniform1f(gLocOcclusionStrength, 0.35f);
			glfn.glUniform1f(gLocSkyBlend, 0.75f);
			glfn.glUniform1f(gLocAtmoFog, 0.30f);
			glfn.glUniform1f(gLocSkyAmbient, 0.08f);
			glfn.glUniform1f(gLocFacetStrength, 0.42f);
			glfn.glUniform1f(gLocEdgeStrength, 0.0f);
			glfn.glUniform1f(gLocPolyGridStrength, 0.0f);
			glfn.glUniform1f(gLocPicmip, 4.5f);
			glfn.glUniform1f(gLocSaturation, 0.52f);
			glfn.glUniform1f(gLocShadowLift, 0.45f);
			glDrawArrays(GL_TRIANGLES, 0, 6);
			glFinish();
			GLenum errPicmip = glGetError();
			check(errPicmip == GL_NO_ERROR, "Mode 5 Preset 7 (picmip LOD + fade + shadow lift, no grid) GL_NO_ERROR");

			// Verify Two-Layer Sky-Dissolve Fog: dark aurora sky behind bright-haze daytime map
			// must dissolve far ridges (vHaze=0) into exact left/right sky colors with zero gray floor!
			{
				glEnable(GL_SCISSOR_TEST);
				glScissor(0, 0, 64, 128);
				glClearColor(0.03f, 0.02f, 0.08f, 1.0f); // Left half: deep night indigo
				glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
				glScissor(64, 0, 64, 128);
				glClearColor(0.06f, 0.32f, 0.36f, 1.0f); // Right half: teal aurora glow
				glClear(GL_COLOR_BUFFER_BIT);
				glDisable(GL_SCISSOR_TEST);

				gSkyBlitValid = false;
				gHasSkyAvg = false;
				captureSkySnapshot(0.0f);

				// Upload far-clip terrain quad (vHaze = 0.0)
				DiagVert farQuad[6];
				memcpy(farQuad, quad, sizeof(quad));
				for (int i = 0; i < 6; ++i) farQuad[i].haze = 0.0f;
				glfn.glBindBuffer(GL_ARRAY_BUFFER, gVbo);
				glfn.glBufferData(GL_ARRAY_BUFFER, sizeof(farQuad), farQuad, GL_STREAM_DRAW);

				glfn.glActiveTexture(GL_TEXTURE6);
				glBindTexture(GL_TEXTURE_2D, gSkyTex);
				glfn.glUseProgram(gTerrainProg);
				glfn.glUniform1i(gLocHasSkyTex, 1);
				glfn.glUniform3f(gLocHazeColor, 0.72f, 0.78f, 0.84f); // Bright daytime stock haze
				glfn.glUniform1f(gLocSkyBlend, 0.85f);
				glfn.glUniform1f(gLocAtmoFog, 1.00f);
				glfn.glUniform1f(gLocPicmip, 0.0f);
				glfn.glUniform1f(gLocSaturation, 1.0f);
				glfn.glUniform1f(gLocShadowLift, 0.0f);
				glfn.glUniform1f(gLocFacetStrength, 0.0f);
				glDrawArrays(GL_TRIANGLES, 0, 6);
				glFinish();

				unsigned char farPx[128 * 128 * 4] = {};
				glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, farPx);
				const int offL = (96 * 128 + 20) * 4;
				const int offR = (96 * 128 + 108) * 4;
				printf("  Two-layer far dissolve: left=(%u,%u,%u) right=(%u,%u,%u) avg=(%.3f,%.3f,%.3f)\n",
					farPx[offL], farPx[offL + 1], farPx[offL + 2],
					farPx[offR], farPx[offR + 1], farPx[offR + 2],
					gSkyHorizAvg[0], gSkyHorizAvg[1], gSkyHorizAvg[2]);
				check(farPx[offL] < 18 && farPx[offL + 1] < 18 && farPx[offL + 2] < 32,
					"Far ridge dissolves into dark night sky with zero gray floor cutout");
				check(farPx[offR] < 32 && farPx[offR + 1] > 65 && farPx[offR + 2] > 75,
					"Far ridge tracks spatial teal aurora sky gradient directly behind ridge");
				check(gSkyHorizAvg[0] < 0.14f && gSkyHorizAvg[1] < 0.22f && gSkyHorizAvg[2] < 0.26f,
					"World/building sky haze avg stays dark under night aurora (no 0.16/0.21 gray floor)");

				// Verify uSkyBlend=0.0 still falls back cleanly to pure stock haze
				glfn.glUniform1f(gLocSkyBlend, 0.0f);
				glDrawArrays(GL_TRIANGLES, 0, 6);
				glFinish();
				glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, farPx);
				check(farPx[offL] > 170 && farPx[offL + 1] > 185 && farPx[offL + 2] > 200,
					"SetSkyBlend(0) cleanly restores pure stock haze fallback");

				// Verify per-pixel radial fog ([uHazeDist, uVisDist]): even if vertex vHaze=1.0,
				// pixels near uVisDist (within clipMargin) reach 100% sky dissolve before tile culling!
				DiagVert radialQuad[6];
				memcpy(radialQuad, quad, sizeof(quad));
				for (int i = 0; i < 6; ++i) {
					radialQuad[i].x += 730.0f; // 730m horizontal distance (inside uVisDist=750m, past farEnd=720m)
					radialQuad[i].haze = 1.0f; // deliberately stale vertex haze
				}
				glfn.glBufferData(GL_ARRAY_BUFFER, sizeof(radialQuad), radialQuad, GL_STREAM_DRAW);
				glMatrixMode(GL_PROJECTION);
				glPushMatrix();
				glLoadIdentity();
				glOrtho(730, 794, 0, 64, -100, 100);
				glfn.glUniform1f(gLocSkyBlend, 0.85f);
				glfn.glUniform1f(gLocHazeDist, 375.0f);
				glfn.glUniform1f(gLocVisDist, 750.0f);
				glDrawArrays(GL_TRIANGLES, 0, 6);
				glFinish();
				glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, farPx);
				check(farPx[offL] < 18 && farPx[offL + 1] < 18 && farPx[offL + 2] < 32,
					"Per-pixel radial fog reaches 100% sky dissolve before Tribes' uVisDist clip boundary");

				// Map haze is a floor: same quad, now nearer than uHazeDist so our own curve adds no fog.
				// Engine haze 1 (clear) must leave terrain visible; engine haze 0 must fog it completely.
				glfn.glUniform1f(gLocHazeDist, 900.0f);
				glfn.glUniform1f(gLocVisDist, 2000.0f);
				glfn.glUniform1f(gLocAtmoFog, 0.0f);
				glDrawArrays(GL_TRIANGLES, 0, 6);
				glFinish();
				glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, farPx);
				const int clearSum = farPx[offL] + farPx[offL + 1] + farPx[offL + 2];
				for (int i = 0; i < 6; ++i) radialQuad[i].haze = 0.0f;
				glfn.glBufferData(GL_ARRAY_BUFFER, sizeof(radialQuad), radialQuad, GL_STREAM_DRAW);
				glDrawArrays(GL_TRIANGLES, 0, 6);
				glFinish();
				glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, farPx);
				printf("  Map haze floor: clear sum=%d, fogged=(%u,%u,%u)\n",
					clearSum, farPx[offL], farPx[offL + 1], farPx[offL + 2]);
				check(clearSum > 100 && farPx[offL] < 18 && farPx[offL + 1] < 18 && farPx[offL + 2] < 32,
					"Terrain is never clearer than the engine's own map haze");
				glfn.glUniform1f(gLocAtmoFog, 1.0f);
				glPopMatrix();
				glMatrixMode(GL_MODELVIEW);
				glfn.glUniform1f(gLocHazeDist, 0.0f);
				glfn.glUniform1f(gLocVisDist, 0.0f);

				// Verify pitched-down perspective camera (KilikenDangerousCrossing3 75..300m):
				// When camera is pitched down 25 deg, projected horizon sits high in the upper magenta
				// sky band (uv.y ~ 0.73), while 290m distant terrain sits below the horizon in the
				// lower dark-slate sky band (uv.y < 0.45). Far dissolve (skyExactUv) must match the
				// actual dark-slate sky behind the ridge (uSkyClamp=0) instead of silhouetting magenta!
				{
					glEnable(GL_SCISSOR_TEST);
					glScissor(0, 0, 128, 64);
					glClearColor(0.10f, 0.18f, 0.24f, 1.0f); // Lower half (below horizon): cool dark slate
					glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
					glScissor(0, 64, 128, 64);
					glClearColor(0.82f, 0.14f, 0.72f, 1.0f); // Upper half (above horizon): bright magenta nebula
					glClear(GL_COLOR_BUFFER_BIT);
					glDisable(GL_SCISSOR_TEST);

					gSkyBlitValid = false;
					captureSkySnapshot(-0.42f);

					// Far ridge quad at x=290m, y=-300..300m, z=-320..0m (below camera at z=150m)
					DiagVert pitchedFarQuad[6] = {
						{ 290.0f, -300.0f, -320.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
						{ 290.0f,  300.0f, -320.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
						{ 290.0f,  300.0f,    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
						{ 290.0f, -300.0f, -320.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
						{ 290.0f,  300.0f,    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
						{ 290.0f, -300.0f,    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
					};
					glfn.glBufferData(GL_ARRAY_BUFFER, sizeof(pitchedFarQuad), pitchedFarQuad, GL_STREAM_DRAW);

					// Camera at (0, 0, 150) looking +X pitched down 25 deg (+Z_local = UP)
					const float alignMat[16] = {
						 0.0f,    0.0f, -1.0f, 0.0f, // +X_local -> -Z_eye
						-1.0f,    0.0f,  0.0f, 0.0f, // +Y_local -> -X_eye
						 0.0f,    1.0f,  0.0f, 0.0f, // +Z_local -> +Y_eye
						 0.0f, -150.0f,  0.0f, 1.0f  // cam at z_local = 150m
					};
					glMatrixMode(GL_PROJECTION);
					glPushMatrix();
					glLoadIdentity();
					glFrustum(-1.0, 1.0, -1.0, 1.0, 1.0, 1000.0);
					glMatrixMode(GL_MODELVIEW);
					glPushMatrix();
					glLoadIdentity();
					glRotatef(25.0f, 1.0f, 0.0f, 0.0f);
					glMultMatrixf(alignMat);

					glfn.glActiveTexture(GL_TEXTURE6);
					glBindTexture(GL_TEXTURE_2D, gSkyTex);
					glfn.glUniform1f(gLocSkyBlend, 0.85f);
					glfn.glUniform1f(gLocHazeDist, 75.0f);
					glfn.glUniform1f(gLocVisDist, 300.0f);
					glfn.glUniform1i(gLocSkyClamp, 0);
					glDrawArrays(GL_TRIANGLES, 0, 6);
					glFinish();

					unsigned char pitchPx[128 * 128 * 4] = {};
					glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, pitchPx);
					const int offBelow = (28 * 128 + 64) * 4; // uv.y ~ 0.22, well below horizonUvY ~ 0.73
					printf("  Pitched-down far dissolve (uSkyClamp=0): ridge=(%u,%u,%u) expect~(26,46,61)\n",
						pitchPx[offBelow], pitchPx[offBelow + 1], pitchPx[offBelow + 2]);
					check(pitchPx[offBelow] < 40 && pitchPx[offBelow + 1] > pitchPx[offBelow] + 10 &&
						pitchPx[offBelow + 2] > pitchPx[offBelow + 1],
						"Pitched-down far ridge dissolves into exact screenUv.y sky behind it (no magenta horizon-clamp silhouette)");

					// Verify SetSkyClamp(1) A/B toggle reproduces legacy safeY horizon-clamped sample
					glClear(GL_DEPTH_BUFFER_BIT);
					glfn.glUniform1i(gLocSkyClamp, 1);
					glDrawArrays(GL_TRIANGLES, 0, 6);
					glFinish();
					glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, pitchPx);
					printf("  Pitched-down far dissolve (uSkyClamp=1): ridge=(%u,%u,%u) expect~(209,36,184)\n",
						pitchPx[offBelow], pitchPx[offBelow + 1], pitchPx[offBelow + 2]);
					check(pitchPx[offBelow] > 170 && pitchPx[offBelow] > pitchPx[offBelow + 1] + 110,
						"SetSkyClamp(1) A/B toggle reproduces legacy horizon-clamped far sample");

					glfn.glUniform1i(gLocSkyClamp, 0);
					glfn.glUniform1f(gLocHazeDist, 0.0f);
					glfn.glUniform1f(gLocVisDist, 0.0f);
					glPopMatrix();
					glMatrixMode(GL_PROJECTION);
					glPopMatrix();
					glMatrixMode(GL_MODELVIEW);
				}

				// Verify structure/bridge sky haze (gSkyHorizAvg) samples just below the projected
				// horizon (adjusted for camera pitch & live TS::Camera FOV) rather than overhead clouds:
				{
					// Simulate Dangerous Crossing pitched down ~22 deg at wide FOV (fWsY/fNear = 1.33 -> horizonUvY ~ 0.640):
					char fakeCam[0x1c0] = {};
					*(int*)(fakeCam + 0x04) = 0; // perspective camera
					float* cm = (float*)(fakeCam + 0x74);
					const float sinP = -0.371f;  // ~21.8 deg downward pitch
					const float cosP = sqrtf(1.0f - sinP * sinP);
					cm[0] = 1.0f; cm[1] = 0.0f; cm[2] = 0.0f;
					cm[3] = 0.0f; cm[4] = cosP; cm[5] = sinP;
					cm[6] = 0.0f; cm[7] = -sinP; cm[8] = cosP;
					*(float*)(fakeCam + 0x158) = 2.36f; // fWsX
					*(float*)(fakeCam + 0x15c) = 1.33f; // fWsY (wide FOV)
					*(float*)(fakeCam + 0x160) = 0.0f;  // fWcX
					*(float*)(fakeCam + 0x164) = 0.0f;  // fWcY
					*(float*)(fakeCam + 0x1a8) = 1.0f;  // fNear

					const float uvSamplePitch = computeBelowHorizonSkyUvY(fakeCam, sinP);
					const float uvHorizonPitch = 0.5f - 0.5f * (sinP / (1.33f * cosP)); // ~0.650
					check(uvSamplePitch < uvHorizonPitch - 0.04f && uvSamplePitch > 0.45f,
						"computeBelowHorizonSkyUvY places pitched-down wide-FOV sample cleanly below projected horizon");

					// Render two-band sky split at the projected horizon y = 83/128 (uv.y = 0.648):
					// below horizon = pale neutral haze (0.76, 0.76, 0.76); above horizon = bright green clouds (0.20, 0.85, 0.30)
					glEnable(GL_SCISSOR_TEST);
					glScissor(0, 0, 128, 83);
					glClearColor(0.76f, 0.76f, 0.76f, 1.0f);
					glClear(GL_COLOR_BUFFER_BIT);
					glScissor(0, 83, 128, 128 - 83);
					glClearColor(0.20f, 0.85f, 0.30f, 1.0f);
					glClear(GL_COLOR_BUFFER_BIT);
					// Also paint bright green clouds down the extreme left/right wide-FOV corners (x < 20, x >= 108)
					glScissor(0, 48, 20, 35);
					glClear(GL_COLOR_BUFFER_BIT);
					glScissor(108, 48, 20, 35);
					glClear(GL_COLOR_BUFFER_BIT);
					glDisable(GL_SCISSOR_TEST);

					gSkyBlitValid = false;
					gHasSkyAvg = false;
					gLastSkyPboTick.QuadPart = 0;
					captureSkySnapshot(sinP, fakeCam);
					printf("  Pitched-down structure gSkyHorizAvg: (%.3f, %.3f, %.3f) expect~(0.760, 0.760, 0.760)\n",
						gSkyHorizAvg[0], gSkyHorizAvg[1], gSkyHorizAvg[2]);
					check(fabsf(gSkyHorizAvg[0] - 0.76f) < 0.03f &&
						fabsf(gSkyHorizAvg[1] - 0.76f) < 0.03f &&
						fabsf(gSkyHorizAvg[2] - 0.76f) < 0.03f,
						"Pitched-down structure gSkyHorizAvg matches below-horizon haze without overhead or edge-cloud bleed");

					// Verify extreme pitches stay finite and bounded inside texture UV range
					const float uvDownSteep = computeBelowHorizonSkyUvY(NULL, -0.95f);
					const float uvUpSteep = computeBelowHorizonSkyUvY(NULL, 0.95f);
					check(isfinite(uvDownSteep) && uvDownSteep >= 0.03f && uvDownSteep <= 0.97f &&
						isfinite(uvUpSteep) && uvUpSteep >= 0.03f && uvUpSteep <= 0.97f,
						"computeBelowHorizonSkyUvY clamps extreme upward/downward pitches safely");
				}

				// Restore original quad buffer
				glfn.glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STREAM_DRAW);
			}
		}
	}

	// Verify M07: captureSkySnapshot preserves separate READ vs DRAW FBO bindings
	if (glfn.hasFboBlit && gSkyFbo) {
		gSkyBlitValid = false; // force actual blit path
		glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, gSkyFbo);
		glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
		captureSkySnapshot();
		GLint postRead = -1, postDraw = -1;
		glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &postRead);
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &postDraw);
		glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
		check((GLuint)postRead == gSkyFbo && postDraw == 0 && glGetError() == GL_NO_ERROR,
			"captureSkySnapshot preserves separate READ and DRAW FBO bindings (M07)");
	}

	// Structure fog: near pixels match the engine's fixed-function base * lightmap draw, fully fogged
	// pixels match the sky behind them, GL state is restored, and bad inputs fall back to stock.
	if (gHasSkyTex) {
		glfn.glUseProgram(0);
		glfn.glBindVertexArray(0);
		glfn.glBindBuffer(GL_ARRAY_BUFFER, 0);
		glDisable(GL_BLEND);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		glDisable(GL_SCISSOR_TEST);
		glMatrixMode(GL_MODELVIEW);
		glLoadIdentity();

		// Split sky, snapshotted exactly as the terrain hook does
		glClearColor(0.10f, 0.05f, 0.30f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		glEnable(GL_SCISSOR_TEST);
		glScissor(64, 0, 64, 128);
		glClearColor(0.10f, 0.60f, 0.50f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		glDisable(GL_SCISSOR_TEST);
		gSkyBlitValid = false;
		captureSkySnapshot();
		unsigned char skyPx[128 * 128 * 4] = {}, px[128 * 128 * 4] = {}, ref[128 * 128 * 4] = {};
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, skyPx);

		GLuint tex[3] = {};
		glGenTextures(3, tex);
		const unsigned char texel[3][4] = { { 200, 100, 60, 255 }, { 128, 192, 255, 255 }, { 1, 2, 3, 255 } };
		const GLenum units[3] = { GL_TEXTURE0, GL_TEXTURE1, GL_TEXTURE6 };
		for (int i = 0; i < 3; ++i) {
			glfn.glActiveTexture(units[i]);
			glBindTexture(GL_TEXTURE_2D, tex[i]);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel[i]);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		}
		glfn.glActiveTexture(GL_TEXTURE0);
		glEnable(GL_TEXTURE_2D);
		glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
		glfn.glActiveTexture(GL_TEXTURE1);
		glEnable(GL_TEXTURE_2D);
		glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

		// 16-byte vertices with a junk 4th float, like the engine's. Every corner is >= 50 from the eye.
		const float verts[4][4] = { { 0, 0, -50, 9 }, { 64, 0, -50, 9 }, { 64, 64, -50, 9 }, { 0, 64, -50, 9 } };
		glEnableClientState(GL_VERTEX_ARRAY);
		glVertexPointer(3, GL_FLOAT, 16, verts);
		glDrawArrays(GL_QUADS, 0, 4);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, ref);

		char surf[0x40] = {};
		float* fog = (float*)(surf + 0x28); // [hazeDist, visibleDist, r, g, b]
		fog[2] = 1.0f; fog[3] = 0.0f; fog[4] = 0.0f;
		auto maxDiff = [&](const unsigned char* want) {
			int worst = 0;
			for (int y = 8; y < 120; ++y)
				for (int x = 8; x < 120; ++x) {
					if (x >= 60 && x < 68) continue; // snapshot filtering across the sky split
					for (int c = 0; c < 3; ++c)
						worst = (std::max)(worst, abs((int)px[(y * 128 + x) * 4 + c] - (int)want[(y * 128 + x) * 4 + c]));
				}
			return worst;
		};
		StructFogState st;
		auto draw = [&](float hazeDist, float visDist) {
			fog[0] = hazeDist; fog[1] = visDist;
			QueryPerformanceCounter(&gLastSkyBlitTick); // keep the split-sky snapshot "fresh" on slow machines
			const bool ok = beginStructureFog(surf, st);
			if (ok) { glDrawArrays(GL_QUADS, 0, 4); endStructureFog(st); }
			glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, px);
			return ok;
		};
		check(draw(1000.0f, 2000.0f) && maxDiff(ref) <= 1, "Structure fog: unfogged pixels match fixed-function draw");
		check(draw(0.0f, 10.0f) && maxDiff(skyPx) <= 2, "Structure fog: 100% fogged pixels match the sky behind them");

		GLint prog = -1, active = -1, tex6 = -1;
		glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
		glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
		glfn.glActiveTexture(GL_TEXTURE6);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex6);
		check(prog == 0 && active == GL_TEXTURE1 && (GLuint)tex6 == tex[2] && glGetError() == GL_NO_ERROR,
			"Structure fog: program, active unit and unit 6 binding restored, GL_NO_ERROR");

		gLastSkyBlitTick.QuadPart -= gSkySnapFreq.QuadPart;
		check(!beginStructureFog(surf, st), "Structure fog: stale sky snapshot falls back to stock");
		fog[1] = fog[0];
		QueryPerformanceCounter(&gLastSkyBlitTick);
		check(!beginStructureFog(surf, st), "Structure fog: invalid haze range falls back to stock");

		// Building relief: runs without a sky snapshot, leaves opaque (engine) textures exactly as fixed-function
		// draws them, shades a swapped texture (alpha 254 = layer 0) and restores unit 7.
		GLuint reliefTex = 0, keep7 = 0;
		glGenTextures(1, &reliefTex);
		glGenTextures(1, &keep7);
		const unsigned char slope[4] = { 255, 255, 0, 0 }; // steepest slope towards the light: x1.5, no glow
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D_ARRAY, reliefTex);
		glfn.glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, slope);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glBindTexture(GL_TEXTURE_2D_ARRAY, keep7);
		glfn.glActiveTexture(GL_TEXTURE1);
		gBldReliefTex = reliefTex;
		gLastSkyBlitTick.QuadPart -= gSkySnapFreq.QuadPart; // stale: relief alone must bind the program
		auto drawRelief = [&]() {
			fog[0] = 1000.0f; fog[1] = 2000.0f;
			const bool ok = beginStructureFog(surf, st, true, true);
			if (ok) { glDrawArrays(GL_QUADS, 0, 4); endStructureFog(st); }
			glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, px);
			return ok;
		};
		check(drawRelief() && maxDiff(ref) <= 1, "Building relief: engine textures (alpha 255) draw exactly as stock");
		const unsigned char swapped[4] = { 200, 100, 60, 254 };
		glfn.glActiveTexture(GL_TEXTURE0);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, swapped);
		glfn.glActiveTexture(GL_TEXTURE1);
		bool lit = drawRelief();
		for (int c = 0; c < 3 && lit; ++c) lit = abs((int)px[(64 * 128 + 32) * 4 + c] - (int)(ref[(64 * 128 + 32) * 4 + c] * 1.5f)) <= 2;
		GLint tex7 = -1;
		glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
		glfn.glActiveTexture(GL_TEXTURE7);
		glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &tex7);
		glfn.glActiveTexture((GLenum)active);
		check(lit && active == GL_TEXTURE1 && (GLuint)tex7 == keep7 && glGetError() == GL_NO_ERROR,
			"Building relief: swapped texture shaded x1.5 at full slope, unit 7 restored");
		// Glow core, flat relief, no halo, under a dim blue-ish lightmap (64, 96, 128): the texel keeps the
		// lightmap's colour at full brightness, base * (0.5, 0.75, 1.0), instead of base * lightmap.
		const unsigned char core[4] = { 128, 128, 0, 255 }, dim[4] = { 64, 96, 128, 255 };
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D_ARRAY, reliefTex);
		glfn.glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, core);
		glBindTexture(GL_TEXTURE_2D_ARRAY, keep7);
		glfn.glActiveTexture(GL_TEXTURE1);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, dim);
		bool glows = drawRelief();
		const float tint[3] = { 0.5f, 0.75f, 1.0f };
		for (int c = 0; c < 3 && glows; ++c) glows = abs((int)px[(64 * 128 + 32) * 4 + c] - (int)(swapped[c] * tint[c])) <= 2;
		check(glows, "Building glow: a glow-core texel keeps the lightmap's colour at full brightness");
		// Bloom mark: the glow core leaves alpha 0 (full glow, no haze); with bloom off, or drawn blended (the mark
		// would make the wall see-through), alpha stays 255.
		const int markOn = px[(64 * 128 + 32) * 4 + 3];
		const float bloomWas = gBloom;
		gBloom = 0.0f;
		drawRelief();
		const int markOff = px[(64 * 128 + 32) * 4 + 3];
		gBloom = 1.0f;
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		drawRelief();
		glDisable(GL_BLEND);
		const int markBlend = px[(64 * 128 + 32) * 4 + 3];
		const uint8_t blendedRgb[3] = { px[(64 * 128 + 32) * 4], px[(64 * 128 + 32) * 4 + 1], px[(64 * 128 + 32) * 4 + 2] };
		// bloom.csv strength 0.3 (dim 70 above the material code): the mark falls to 0.3, alpha 0.7 * 0.7; the colour
		// and a material code below it (metal 1, roughness 1) are unchanged.
		const uint8_t fullRgb[3] = { px[(64 * 128 + 32) * 4], px[(64 * 128 + 32) * 4 + 1], px[(64 * 128 + 32) * 4 + 2] };
		gMatCode[0] = 15.0f * 16.0f + 15.0f + 256.0f * 70.0f;
		++gMatVersion;
		drawRelief();
		const int markDim = px[(64 * 128 + 32) * 4 + 3];
		const bool dimRgb = memcmp(px + (64 * 128 + 32) * 4, fullRgb, 3) == 0;
		gMatCode[0] = 0.0f;
		++gMatVersion;
		printf("  bloom mark alpha at strength 0.3: %d (full glow %d), colour unchanged %d\n", markDim, markOn, dimRgb);
		check(abs(markDim - 125) <= 2 && dimRgb, "Bloom strength per texture: bloom.csv 0.3 marks 0.3 of the glow");
		gBloom = bloomWas;
		printf("  bloom mark alpha: glow %d, bloom off %d, blended %d\n", markOn, markOff, markBlend);
		check(markOn <= 1 && markOff == 255 && markBlend == 255 && glGetError() == GL_NO_ERROR,
			"Bloom mark: a glow core marks alpha; bloom off or a blended draw leaves it opaque");
		// The engine sets each material's blend just before its batch, after the building's render began with the
		// previous draw's state (Rollercoaster: blending left on, so no building marked). The flush hook re-checks.
		auto drawBatch = [&](bool leftoverBlend, bool batchBlend) {
			fog[0] = 1000.0f; fog[1] = 2000.0f;
			glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
			glClear(GL_COLOR_BUFFER_BIT);
			if (leftoverBlend) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); }
			const bool ok = beginStructureFog(surf, st, true, true);
			glEnable(GL_BLEND);
			if (batchBlend) glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			else glBlendFunc(GL_ONE, GL_ZERO);
			if (ok) { updateStructBloomMark(); glDrawArrays(GL_QUADS, 0, 4); endStructureFog(st); }
			glDisable(GL_BLEND);
			glBlendFunc(GL_ONE, GL_ZERO);
			glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, px);
			return px[(64 * 128 + 32) * 4 + 3];
		};
		const int markLate = drawBatch(true, false), markLateBlend = drawBatch(false, true);
		// A mark read as opacity would hide the blended batch: its colour must match the plain blended draw's.
		const bool lateRgb = memcmp(&px[(64 * 128 + 32) * 4], blendedRgb, 3) == 0;
		printf("  bloom mark per batch: replacing batch after leftover blending %d, blended batch after replacing %d "
			"(colour %d,%d,%d, plain blended %d,%d,%d)\n", markLate, markLateBlend, px[(64 * 128 + 32) * 4],
			px[(64 * 128 + 32) * 4 + 1], px[(64 * 128 + 32) * 4 + 2], blendedRgb[0], blendedRgb[1], blendedRgb[2]);
		check(markLate <= 1 && markLateBlend == 255 && lateRgb && glGetError() == GL_NO_ERROR,
			"Bloom mark per batch: follows the batch's own blend, not the state left before the building");

		// Sun-facing relief: a wall facing the camera (identity camera, so world = eye), u running across it, height
		// rising along u at full slope, under a white lightmap. The map's sun comes in through the planet globals. The
		// relief normal leans 45 degrees towards -u: lit from the -u side the wall gains 0.293 from the sun and loses
		// 0.146 from the sky (x1.146); lit from the +u side it faces away (x0.5, the floor). With u running the other way
		// across the wall the two swap, so the slope follows the texture, not the screen. SetBuildingNormals(0) keeps the
		// top-left light: x1.5 whatever the sun (200 x 1.5 clips at 255).
		{
			static float testShadowDir[3];
			static char testShadows = 1;
			gPlanetShadowDir = testShadowDir;
			gPlanetShadows = &testShadows;
			const unsigned char uphillU[4] = { 255, 128, 0, 0 }, white[4] = { 255, 255, 255, 255 };
			glfn.glActiveTexture(GL_TEXTURE7);
			glBindTexture(GL_TEXTURE_2D_ARRAY, reliefTex);
			glfn.glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, uphillU);
			glBindTexture(GL_TEXTURE_2D_ARRAY, keep7);
			glfn.glActiveTexture(GL_TEXTURE1);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
			const float id[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
			memcpy(gViewRot, id, sizeof(id));
			// Pixel (32, 64) of the wall (u along x, v along y), lit by a sun from direction (sunX, sunY) at 45 degrees.
			// shape: the same wall through the elevator program, lit by its white vertex colour instead of a lightmap.
			auto shadeAt = [&](float sunX, bool uAlongX, float sunY = 0.0f, bool shape = false) {
				const float s = 0.70710678f;
				testShadowDir[0] = -sunX * s; testShadowDir[1] = -sunY * s; testShadowDir[2] = -s; // away from the sun
				QueryPerformanceCounter(&gViewTick);
				fog[0] = 1000.0f; fog[1] = 2000.0f;
				if (!beginStructureFog(surf, st, true, true, shape)) return -1.0f;
				glDisableClientState(GL_VERTEX_ARRAY);
				glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
				glBegin(GL_QUADS);
				for (int i = 0; i < 4; ++i) {
					glTexCoord2f(uAlongX ? verts[i][0] / 64.0f : 1.0f - verts[i][0] / 64.0f, verts[i][1] / 64.0f);
					glVertex3f(verts[i][0], verts[i][1], verts[i][2]);
				}
				glEnd();
				glEnableClientState(GL_VERTEX_ARRAY);
				endStructureFog(st);
				glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, px);
				return px[(64 * 128 + 32) * 4] / (float)swapped[0];
			};
			const float fromMinusU = shadeAt(-1.0f, true), fromPlusU = shadeAt(1.0f, true);
			const float flippedMinus = shadeAt(-1.0f, false), flippedPlus = shadeAt(1.0f, false);
			// Elevators: no vertex shader (the engine's own lighting colours the vertices), so the program rebuilds the
			// eye position from the depth; the factors must match the wall's.
			const float shapeMinusU = shadeAt(-1.0f, true, 0.0f, true), shapePlusU = shadeAt(1.0f, true, 0.0f, true);
			const float shapeFlipMinus = shadeAt(-1.0f, false, 0.0f, true), shapeFlipPlus = shadeAt(1.0f, false, 0.0f, true);
			printf("  elevator sun-facing relief: sun from -u x%.3f, from +u x%.3f; u reversed x%.3f, x%.3f\n", shapeMinusU,
				shapePlusU, shapeFlipMinus, shapeFlipPlus);
			check(fabsf(shapeMinusU - 1.146f) < 0.02f && fabsf(shapePlusU - 0.5f) < 0.02f &&
				fabsf(shapeFlipMinus - 0.5f) < 0.02f && fabsf(shapeFlipPlus - 1.146f) < 0.02f && glGetError() == GL_NO_ERROR,
				"Elevator relief: lit by the map's sun through the shape's own normal, as a building wall");
			gBldNormals = false;
			const float topLeft = shadeAt(1.0f, true);
			gBldNormals = true;
			// Height rising along v instead (v runs along y): the same, along y.
			const unsigned char uphillV[4] = { 128, 255, 0, 0 };
			glfn.glActiveTexture(GL_TEXTURE7);
			glBindTexture(GL_TEXTURE_2D_ARRAY, reliefTex);
			glfn.glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, uphillV);
			glBindTexture(GL_TEXTURE_2D_ARRAY, keep7);
			glfn.glActiveTexture(GL_TEXTURE1);
			const float fromMinusV = shadeAt(0.0f, true, -1.0f), fromPlusV = shadeAt(0.0f, true, 1.0f);
			printf("  sun-facing relief: sun from -u x%.3f, from +u x%.3f; u reversed x%.3f, x%.3f; -v x%.3f, +v x%.3f; "
				"top-left light x%.3f\n", fromMinusU, fromPlusU, flippedMinus, flippedPlus, fromMinusV, fromPlusV, topLeft);
			check(fabsf(fromMinusU - 1.146f) < 0.02f && fabsf(fromPlusU - 0.5f) < 0.02f &&
				fabsf(flippedMinus - 0.5f) < 0.02f && fabsf(flippedPlus - 1.146f) < 0.02f && fabsf(topLeft - 255.0f / 200.0f) < 0.01f &&
				fabsf(fromMinusV - 1.146f) < 0.02f && fabsf(fromPlusV - 0.5f) < 0.02f && glGetError() == GL_NO_ERROR,
				"Building relief: lit by the map's sun through the wall's own normal, following the texture's direction");

			// Shine: a flat wall (no relief) of the same texture, the sun straight in front of it. With no materials.csv
			// entry it draws exactly as before (red 200); listed as fully rough metal, the sun's highlight adds about
			// 3/8 * F0 (the texture's own colour, red 0.78) and red reaches the top. With the map's sun missing (the
			// fallback sun), no highlight. No sky snapshot here, so no sky reflection either.
			const unsigned char flat[4] = { 128, 128, 0, 0 };
			glfn.glActiveTexture(GL_TEXTURE7);
			glBindTexture(GL_TEXTURE_2D_ARRAY, reliefTex);
			glfn.glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, flat);
			glBindTexture(GL_TEXTURE_2D_ARRAY, keep7);
			glfn.glActiveTexture(GL_TEXTURE1);
			int plainRed = -1, metalRed = -1, fallbackRed = -1;
			auto drawFront = [&](int& red, bool shape = false) {
				QueryPerformanceCounter(&gViewTick);
				fog[0] = 1000.0f; fog[1] = 2000.0f;
				if (!beginStructureFog(surf, st, true, true, shape)) return;
				glDisableClientState(GL_VERTEX_ARRAY);
				glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
				glBegin(GL_QUADS);
				for (int i = 0; i < 4; ++i) {
					glTexCoord2f(verts[i][0] / 64.0f, verts[i][1] / 64.0f);
					glVertex3f(verts[i][0], verts[i][1], verts[i][2]);
				}
				glEnd();
				glEnableClientState(GL_VERTEX_ARRAY);
				endStructureFog(st);
				glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, px);
				red = px[(64 * 128 + 32) * 4];
			};
			testShadowDir[0] = 0.0f; testShadowDir[1] = 0.0f; testShadowDir[2] = -1.0f; // the sun behind the camera
			const float shineWas = gBldShine;
			gBldShine = 1.0f; // full strength, so the highlight clips
			drawFront(plainRed);
			gMatCode[0] = 15.0f * 16.0f + 15.0f; // metal 1, roughness 1
			++gMatVersion;
			drawFront(metalRed);
			int shapePlain = -1, shapeMetal = -1;
			drawFront(shapeMetal, true);
			gMatCode[0] = 0.0f;
			++gMatVersion;
			drawFront(shapePlain, true);
			gMatCode[0] = 15.0f * 16.0f + 15.0f;
			++gMatVersion;
			printf("  elevator shine: red unlisted %d, metal %d\n", shapePlain, shapeMetal);
			check(abs(shapePlain - 200) <= 1 && shapeMetal >= 245 && glGetError() == GL_NO_ERROR,
				"Elevator shine: a listed metal catches the map's sun; unlisted, unchanged");
			testShadows = 0;
			drawFront(fallbackRed);
			// Lamps: no map sun (indoors), the same metal wall under a lightmap that brightens across it (4 texels,
			// 60..180 along u) catches a highlight from the lamp it points to; under an even lightmap of the same
			// mean brightness, or with SetBuildingLamps(0), none. Read in debug view 3 (the shine alone).
			typedef void(APIENTRY * MultiTexCoord2f)(GLenum, GLfloat, GLfloat);
			const MultiTexCoord2f multiTexCoord2f = (MultiTexCoord2f)wglGetProcAddress("glMultiTexCoord2f");
			GLuint lampTex = 0;
			GLint keepLight = 0;
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &keepLight); // unit 1 is active here
			glGenTextures(1, &lampTex);
			auto lampGlint = [&](const unsigned char* lightmap) {
				glBindTexture(GL_TEXTURE_2D, lampTex);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 4, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, lightmap);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
				gBldDebug = 3;
				int best = -1;
				QueryPerformanceCounter(&gViewTick);
				fog[0] = 1000.0f; fog[1] = 2000.0f;
				if (multiTexCoord2f && beginStructureFog(surf, st, true, true)) {
					glDisableClientState(GL_VERTEX_ARRAY);
					glBegin(GL_QUADS);
					for (int i = 0; i < 4; ++i) {
						glTexCoord2f(verts[i][0] / 64.0f, verts[i][1] / 64.0f);
						multiTexCoord2f(GL_TEXTURE1, verts[i][0] / 64.0f, 0.5f);
						glVertex3f(verts[i][0], verts[i][1], verts[i][2]);
					}
					glEnd();
					glEnableClientState(GL_VERTEX_ARRAY);
					endStructureFog(st);
					glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, px);
					for (int x = 0; x < 128; ++x) best = (std::max)(best, (int)px[(64 * 128 + x) * 4]);
				}
				gBldDebug = 0;
				return best;
			};
			// A lamp straight in front of the wall: the lightmap peaks mid-wall (lightmap u 0.5, screen column 64), where
			// its slope is zero but the light is plainly along the normal. The highlight must not drop out there.
			const unsigned char peak[16] = { 60, 60, 60, 255, 180, 180, 180, 255, 180, 180, 180, 255, 60, 60, 60, 255 };
			lampGlint(peak);
			int peakProfile[9], peakMax = 0;
			for (int i = 0; i < 9; ++i) {
				peakProfile[i] = px[(64 * 128 + 32 + i * 8) * 4];
				peakMax = (std::max)(peakMax, peakProfile[i]);
			}
			const int peakMid = peakProfile[4];
			printf("  lamp shine under a peaked lightmap, columns 32..96: %d %d %d %d [%d] %d %d %d %d\n", peakProfile[0],
				peakProfile[1], peakProfile[2], peakProfile[3], peakProfile[4], peakProfile[5], peakProfile[6], peakProfile[7],
				peakProfile[8]);
			check(peakMax >= 20 && peakMid * 10 >= peakMax * 6,
				"Building lamps: no gap in the highlight where the lightmap peaks (a lamp straight in front)");
			const unsigned char ramp[16] = { 60, 60, 60, 255, 100, 100, 100, 255, 140, 140, 140, 255, 180, 180, 180, 255 };
			const unsigned char even[16] = { 120, 120, 120, 255, 120, 120, 120, 255, 120, 120, 120, 255, 120, 120, 120, 255 };
			const int lampRamp = lampGlint(ramp), lampEven = lampGlint(even);
			gBldLamps = false;
			const int lampOff = lampGlint(ramp);
			gBldLamps = true;
			glBindTexture(GL_TEXTURE_2D, (GLuint)keepLight);
			glDeleteTextures(1, &lampTex);
			printf("  lamp shine (debug view, brightest red in a row): sloped lightmap %d, even %d, lamps off %d\n", lampRamp,
				lampEven, lampOff);
			check(lampRamp >= 20 && lampEven <= 1 && lampOff <= 1 && glGetError() == GL_NO_ERROR,
				"Building lamps: indoors a listed metal catches a highlight from the lamp its lightmap brightens towards");
			testShadows = 1;
			gBldShine = shineWas;
			gMatCode[0] = 0.0f;
			++gMatVersion;
			gViewTick.QuadPart = 0; // the tests after this one light relief from the top left
			printf("  shine: red unlisted %d, metal %d, fallback sun %d\n", plainRed, metalRed, fallbackRed);
			check(abs(plainRed - 200) <= 1 && metalRed >= 245 && abs(fallbackRed - 200) <= 1 && glGetError() == GL_NO_ERROR,
				"Building shine: a listed metal catches the map's sun; unlisted, or with the fallback sun, unchanged");
		}

		// Anti-tiling: a 2x2 swapped texture repeated 4x4 times over the quad, listed with its lines locked both ways
		// and every turn allowed, turns some repeats; switched off it draws exactly as before.
		{
			const unsigned char flat[4] = { 128, 128, 0, 0 }, quad2[16] = { 250, 0, 0, 254, 0, 250, 0, 254, 0, 0, 250, 254, 250, 250, 250, 254 };
			const float uvs[4][2] = { { 0, 0 }, { 4, 0 }, { 4, 4 }, { 0, 4 } };
			glfn.glActiveTexture(GL_TEXTURE7);
			glBindTexture(GL_TEXTURE_2D_ARRAY, reliefTex);
			glfn.glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, flat);
			glBindTexture(GL_TEXTURE_2D_ARRAY, keep7);
			glfn.glActiveTexture(GL_TEXTURE0);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, quad2);
			glfn.glActiveTexture(GL_TEXTURE1);
			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			glTexCoordPointer(2, GL_FLOAT, 0, uvs);
			unsigned char plain[128 * 128 * 4] = {};
			drawRelief();
			memcpy(plain, px, sizeof(plain));
			const float key[4] = { 0, 255, 0, 0 }, info[4] = { 0, 0, 1, 1 };
			memcpy(gAtKey, key, sizeof(key));
			memcpy(gAtInfo, info, sizeof(info));
			gAtCount = 1;
			const bool turned = drawRelief() && maxDiff(plain) > 100;
			gAntiTile = false;
			const bool off = drawRelief() && maxDiff(plain) == 0;
			gAntiTile = true;
			// Plain stone (blend path) at Tribes-sized world and texture coordinates, the camera moved 1/2000 of a
			// unit: no patch may move. Narrow perspective views, as about 2000 px across a 90 degree view would show
			// them: an oblique wall (the first port scaled its noise by rounding-prone derivatives and flickered all
			// over) and a floor seen almost edge-on (scaling the noise by octaves still flickered there).
			const float blend[4] = { 0, 0, 0, 1 };
			memcpy(gAtInfo, blend, sizeof(blend));
			glfn.glActiveTexture(GL_TEXTURE0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glfn.glActiveTexture(GL_TEXTURE1);
			auto flicker = [&](const float (*v)[4], const float (*uv)[2], float tilt, float camY, float camZ) {
				glVertexPointer(3, GL_FLOAT, 16, v);
				glTexCoordPointer(2, GL_FLOAT, 0, uv);
				glMatrixMode(GL_PROJECTION);
				glPushMatrix();
				glLoadIdentity();
				glFrustum(-0.067, 0.067, -0.067, 0.067, 1.0, 5000.0);
				glMatrixMode(GL_MODELVIEW);
				glPushMatrix();
				for (int k = 0; k < 2; ++k) {
					glLoadIdentity();
					glRotatef(tilt, 1, 0, 0);
					glTranslatef(k ? -1000.3005f : -1000.3f, -camY, -camZ);
					drawRelief();
					if (!k) memcpy(plain, px, sizeof(plain));
				}
				glPopMatrix();
				glMatrixMode(GL_PROJECTION);
				glPopMatrix();
				glMatrixMode(GL_MODELVIEW);
				int n = 0;
				for (int i = 0; i < 128 * 128; ++i)
					for (int c = 0; c < 3; ++c)
						if (abs((int)px[i * 4 + c] - (int)plain[i * 4 + c]) > 24) { ++n; break; }
				return n;
			};
			const float wallVerts[4][4] = { { 960, 1180, 270, 9 }, { 1040, 1180, 230, 9 }, { 1040, 1220, 230, 9 }, { 960, 1220, 270, 9 } };
			const float wallUvs[4][2] = { { 300, 40 }, { 316, 40 }, { 316, 48 }, { 300, 48 } };
			const float floorVerts[4][4] = { { 900, 1190, 300, 9 }, { 1100, 1190, 300, 9 }, { 1100, 1700, 300, 9 }, { 900, 1700, 300, 9 } };
			const float floorUvs[4][2] = { { 1500, 800 }, { 1550, 800 }, { 1550, 927.5f }, { 1500, 927.5f } };
			const int wallJumps = flicker(wallVerts, wallUvs, 0.0f, 1200.7f, 330.2f);
			const int floorJumps = flicker(floorVerts, floorUvs, -75.0f, 1185.7f, 302.2f);
			const int jumps = wallJumps + floorJumps;
			printf("  anti-tiling flicker: wall %d, edge-on floor %d of %d pixels jump\n", wallJumps, floorJumps, 128 * 128);
			glVertexPointer(3, GL_FLOAT, 16, verts);
			gAtCount = 0;
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			check(turned && off && glGetError() == GL_NO_ERROR,
				"Building anti-tiling: a listed texture's repeats turn; SetAntiTile(0) draws exactly as before");
			check(jumps <= 2, "Building anti-tiling: plain stone holds still when the camera moves a hair at Tribes coordinates");
		}

		// Elevator (shape) batches: GL-lit base MODULATE plus the engine's DECAL haze layer on unit 1. The shape
		// program keeps fixed-function vertex lighting, so an engine texture matches stock; a swapped one gets relief.
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D_ARRAY, reliefTex);
		glfn.glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, slope);
		glBindTexture(GL_TEXTURE_2D_ARRAY, keep7);
		const unsigned char opaque[4] = { 200, 100, 60, 255 }, hazeTexel[4] = { 10, 200, 30, 128 };
		glfn.glActiveTexture(GL_TEXTURE0);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, opaque);
		glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		glfn.glActiveTexture(GL_TEXTURE1);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, hazeTexel);
		glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_DECAL);
		const float diffuse[4] = { 0.8f, 0.6f, 0.4f, 1.0f }, black[4] = { 0, 0, 0, 1 }, dir[4] = { 0.3f, 0.2f, 1.0f, 0 },
			ambient[4] = { 0.1f, 0.1f, 0.1f, 1.0f };
		glLightfv(GL_LIGHT0, GL_DIFFUSE, diffuse);
		glLightfv(GL_LIGHT0, GL_SPECULAR, black);
		glLightfv(GL_LIGHT0, GL_POSITION, dir);
		glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambient);
		glColorMaterial(GL_FRONT, GL_AMBIENT_AND_DIFFUSE);
		glEnable(GL_COLOR_MATERIAL);
		glEnable(GL_LIGHT0);
		glEnable(GL_LIGHTING);
		glColor4f(0.9f, 0.8f, 0.7f, 1.0f);
		glNormal3f(0.0f, 0.0f, 1.0f);
		unsigned char refHazed[128 * 128 * 4] = {}, refBare[128 * 128 * 4] = {};
		glDrawArrays(GL_QUADS, 0, 4);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, refHazed);
		auto drawShape = [&](bool hazed) {
			const bool ok = beginStructureFog(surf, st, false, true, true, hazed);
			if (ok) { glDrawArrays(GL_QUADS, 0, 4); endStructureFog(st); }
			glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, px);
			return ok;
		};
		check(drawShape(true) && maxDiff(refHazed) <= 1, "Elevator shading: lit, hazed engine texture draws exactly as stock");
		glDisable(GL_TEXTURE_2D); // unit 1: a batch with no haze layer
		glDrawArrays(GL_QUADS, 0, 4);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, refBare);
		glfn.glActiveTexture(GL_TEXTURE0);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, swapped);
		glfn.glActiveTexture(GL_TEXTURE1);
		bool shaped = drawShape(false);
		for (int c = 0; c < 3 && shaped; ++c)
			shaped = abs((int)px[(64 * 128 + 32) * 4 + c] - (std::min)(255, (int)(refBare[(64 * 128 + 32) * 4 + c] * 1.5f))) <= 2;
		glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
		check(shaped && prog == 0 && glGetError() == GL_NO_ERROR,
			"Elevator shading: swapped texture lit x1.5 at full slope, program restored, GL_NO_ERROR");
		glDisable(GL_LIGHTING);
		glDisable(GL_LIGHT0);
		glDisable(GL_COLOR_MATERIAL);
		glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
		glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE); // unit 1
		glfn.glActiveTexture(GL_TEXTURE0);
		glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
		gBldReliefTex = 0;
		glDeleteTextures(1, &reliefTex);
		glDeleteTextures(1, &keep7);

		glDisableClientState(GL_VERTEX_ARRAY);
		glfn.glActiveTexture(GL_TEXTURE1);
		glDisable(GL_TEXTURE_2D);
		glfn.glActiveTexture(GL_TEXTURE0);
		glDisable(GL_TEXTURE_2D);
		glDeleteTextures(3, tex);
	}

	// Haze bank: camera 10 m up looking along +X, with a 300 m ridge 450 m away, past a 300 m visibleDistance.
	// The bank must cover the horizon over the sky's depth and must not show the ridge.
	{
		std::vector<char> blk(0x40848, 0);
		float* h = (float*)(blk.data() + 0x18);
		for (int y = 0; y < 257; ++y)
			for (int x = 56; x < 59; ++x) h[y * 257 + x] = 300.0f; // camera is at square 0 of the middle tile
		const float camLocal = 256 * 8.0f;
		const float axes[16] = { 0, 0, -1, 0,  -1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 0, 1 }; // +X ahead, +Z up

		unsigned char p[128 * 128 * 4];
		auto hazy = [&](int col, int row) { // 0.5625 = tan(half fov); sky is (8,8,31)
			const int o = (row * 128 + col) * 4;
			return abs(p[o] - 8) + abs(p[o + 1] - 8) + abs(p[o + 2] - 31) > 60;
		};
		glViewport(0, 0, 128, 128);
		glMatrixMode(GL_PROJECTION);
		glPushMatrix();
		glLoadIdentity();
		glFrustum(-0.5625, 0.5625, -0.5625, 0.5625, 1.0, 300.0); // far plane at visibleDistance
		glMatrixMode(GL_MODELVIEW);
		glPushMatrix();
		glLoadMatrixf(axes);
		glTranslatef(-camLocal, -camLocal, -10.0f);

		GLint vao = 0, buf = 0;
		glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
		glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buf);
		glEnable(GL_DEPTH_TEST);
		glDepthFunc(GL_LEQUAL);
		glDepthMask(GL_TRUE);
		glDisable(GL_BLEND);
		glDisable(GL_CULL_FACE);
		bool restored = false;
		auto draw = [&](float clearDepth, bool stockSky = false) {
			glClearColor(8 / 255.0f, 8 / 255.0f, 31 / 255.0f, 1.0f);
			glClearDepth(clearDepth);
			glDepthMask(GL_TRUE);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glEnable(GL_SCISSOR_TEST);
			if (stockSky) { // green clouds above a flat band of the map's haze colour, like Raindance
				glScissor(0, 0, 128, 64);
				glClearColor(0.72f, 0.78f, 0.84f, 1.0f);
				glClear(GL_COLOR_BUFFER_BIT);
				glScissor(0, 64, 128, 64);
				glClearColor(0.40f, 0.70f, 0.50f, 1.0f);
				glClear(GL_COLOR_BUFFER_BIT);
			}
			// something inside the base, drawn before the bank
			glScissor(20, 20, 10, 10);
			glClearDepth(0.5);
			glClear(GL_DEPTH_BUFFER_BIT);
			glDisable(GL_SCISSOR_TEST);
			glDepthMask(GL_FALSE);
			gSkyBlitValid = gHasSkyAvg = false;
			captureSkySnapshot(0.0f);
			glfn.glActiveTexture(GL_TEXTURE6);
			glBindTexture(GL_TEXTURE_2D, gSkyTex);
			glfn.glUseProgram(gTerrainProg);
			glfn.glUniform1i(gLocMode, 5);
			glfn.glUniform1i(gLocHasSkyTex, 1);
			glfn.glUniform3f(gLocHazeColor, 0.72f, 0.78f, 0.84f);
			glfn.glUniform1f(gLocStockSky, gStockSky);
			glfn.glUniform1f(gLocSkyBlend, stockSky ? 0.85f : 0.05f); // keep the haze colour distinct from the dark sky
			glfn.glUniform1f(gLocSquareSize, 8.0f);
			glfn.glUniform1f(gLocHazeDist, 75.0f);
			glfn.glUniform1f(gLocVisDist, 300.0f);
			gMistEpoch = 0;
			prepareMist(blk.data(), 0.0f, 300.0f);
			gSceneValid = false;
			glfn.glBindVertexArray((GLuint)vao);
			glfn.glUseProgram(0);
			glfn.glActiveTexture(GL_TEXTURE1);
			drawMist();
			GLint prog = -1, unit = 0, boundVao = -1;
			glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
			glGetIntegerv(GL_ACTIVE_TEXTURE, &unit);
			glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &boundVao);
			restored = prog == 0 && unit == GL_TEXTURE1 && boundVao == vao && glIsEnabled(GL_DEPTH_TEST);
			glFinish();
			glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, p);
		};
		const float skyDepth = (1.0f - 1.0f / 280.0f) / (1.0f - 1.0f / 300.0f); // the real sky is ~0.93 x 300 m away
		draw(skyDepth);
		check(hazy(4, 4) && hazy(64, 4) && hazy(64, 58) && hazy(124, 58), "Haze bank: covers the sky below the horizon");
		check(!hazy(25, 25), "Haze bank: never covers something nearer, like an object inside a base");
		float depth = 0.0f;
		glReadPixels(64, 58, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
		check(fabsf(depth - skyDepth) < 1e-5f, "Haze bank: depth untouched");
		const std::vector<unsigned char> ahead(p, p + sizeof(p));
		for (int y = 0; y < 257; ++y)
			for (int x = 56; x < 59; ++x) std::swap(h[y * 257 + x], h[y * 257 + x + 140]); // now behind the camera
		draw(skyDepth);
		check(memcmp(ahead.data(), p, sizeof(p)) == 0, "Haze bank: gives away no hill past visibleDistance");
		check(gSceneValid, "Haze bank: scene snapshot taken");
		check(restored, "Haze bank: GL state restored");
		float prevHaze[3];
		memcpy(prevHaze, gFrameStockHaze, sizeof(prevHaze));
		const float mapHaze[3] = { 0.72f, 0.78f, 0.84f };
		memcpy(gFrameStockHaze, mapHaze, sizeof(mapHaze));
		draw(skyDepth, true);
		const unsigned char* c = p + (58 * 128 + 64) * 4;
		printf("  bank over a stock sky: (%u,%u,%u), map haze (184,199,214)\n", c[0], c[1], c[2]);
		check(abs(c[0] - 184) <= 2 && abs(c[1] - 199) <= 2 && abs(c[2] - 214) <= 2,
			"Haze bank: over a stock sky it is the map's haze colour, not the clouds'");
		glClearColor(0.40f, 0.70f, 0.50f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		for (int i = 0; i < 6; ++i) { gSkyBlitValid = false; gSkyPboTimerInit = false; captureSkySnapshot(0.95f); }
		check(gStockSky == 1.0f, "Haze bank: looking up keeps the colour");
		for (int i = 0; i < 40; ++i) { gSkyBlitValid = false; gSkyPboTimerInit = false; captureSkySnapshot(0.0f); }
		check(gStockSky < 0.01f, "Haze bank: a custom sky below the horizon is followed instead");
		gStockSky = 0.0f;
		memcpy(gFrameStockHaze, prevHaze, sizeof(prevHaze));
		gMistDist = 0.0f;
		check(glGetError() == GL_NO_ERROR, "Haze bank: GL_NO_ERROR");

		glClearDepth(1.0);
		glDepthMask(GL_TRUE);
		glfn.glUseProgram(0);
		glfn.glBindVertexArray((GLuint)vao);
		glfn.glBindBuffer(GL_ARRAY_BUFFER, (GLuint)buf);
		glPopMatrix();
		glMatrixMode(GL_PROJECTION);
		glPopMatrix();
		glMatrixMode(GL_MODELVIEW);
	}

	// Texture census: writes a known texture's pixels and restores unit 0's binding.
	{
		GLuint tex = 0, keep = 0;
		glGenTextures(1, &tex);
		glGenTextures(1, &keep);
		const unsigned char rgba[16] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 128, 10, 20, 30, 40 };
		glfn.glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, tex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
		glBindTexture(GL_TEXTURE_2D, keep);
		char tmp[MAX_PATH];
		GetTempPathA(MAX_PATH, tmp);
		const std::string dir = std::string(tmp) + "tt_census_test";
		const int n = dumpTextures(dir);
		GLint bound = 0;
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
		unsigned char got[18 + 16] = {};
		FILE* f = NULL;
		if (fopen_s(&f, (dir + "\\" + std::to_string(tex) + ".tga").c_str(), "rb") == 0 && f) {
			fread(got, 1, sizeof(got), f);
			fclose(f);
		}
		// TGA stores BGRA, bottom row first, as GL does.
		const bool same = got[12] == 2 && got[14] == 2 && got[16] == 32 && got[18] == 0 && got[19] == 0 &&
			got[20] == 255 && got[21] == 255 && got[18 + 8] == 255 && got[18 + 11] == 128 && got[18 + 12] == 30 &&
			got[18 + 15] == 40;
		check(n >= 1 && same && bound == (GLint)keep && glGetError() == GL_NO_ERROR,
			"Texture census: pixels written as TGA, unit 0 binding restored, GL_NO_ERROR");
		glDeleteTextures(1, &tex);
		glDeleteTextures(1, &keep);
	}

	// Building remaster: a fake engine texture cache holds an 8x8 "building" texture (4 levels) and a look-alike.
	// The tick swaps only the building texture, colour-scaled to the engine's level 0; Mode 0 puts every level back
	// byte for byte; after a cache flush (generation bump) the restore writes nothing.
	{
		check(ensureGLReady(), "Buildings: GL ready");
		auto pattern = [](int x, int y, int c, int seed) {
			return (unsigned char)(20 + ((x * 37 + y * 91 + c * 13 + seed * 57) % 100));
		};
		GLuint tex = 0, other = 0, keep = 0;
		glGenTextures(1, &tex);
		glGenTextures(1, &other);
		glGenTextures(1, &keep);
		std::vector<std::vector<unsigned char>> orig;
		for (int level = 0, s = 8; s >= 1; ++level, s /= 2) {
			orig.emplace_back((size_t)s * s * 4);
			for (int y = 0; y < s; ++y)
				for (int x = 0; x < s; ++x)
					for (int c = 0; c < 4; ++c) orig.back()[((size_t)y * s + x) * 4 + c] = c == 3 ? 255 : pattern(x, y, c, level);
		}
		glfn.glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, tex);
		for (int level = 0, s = 8; s >= 1; ++level, s /= 2)
			glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, s, s, 0, GL_RGBA, GL_UNSIGNED_BYTE, orig[level].data());
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
		std::vector<unsigned char> look(8 * 8 * 4, 255);
		for (int i = 0; i < 64; ++i)
			for (int c = 0; c < 3; ++c) look[i * 4 + c] = pattern(i % 8, i / 8, c, 5) ^ (unsigned char)(i * 29);
		glBindTexture(GL_TEXTURE_2D, other);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, look.data());
		glBindTexture(GL_TEXTURE_2D, keep);
		glfn.glActiveTexture(GL_TEXTURE2);

		// Master: 32x32, each 4x4 block twice as bright as the original's pixel, so the colour fit halves it.
		std::vector<unsigned char> mas(32 * 32 * 4);
		for (int y = 0; y < 32; ++y)
			for (int x = 0; x < 32; ++x)
				for (int c = 0; c < 4; ++c)
					mas[((size_t)y * 32 + x) * 4 + c] = c == 3 ? 255 : (unsigned char)(2 * orig[0][((size_t)(y / 4) * 8 + x / 4) * 4 + c]);
		BldMaster m;
		check(makeBuildingMaster("ext_test", orig[0].data(), 8, 8, mas.data(), 32, 32, m) && m.mips.size() == 6,
			"Buildings: master built with a 32x32..1x1 mip chain");

		char cache[0x20] = {};
		GLuint names[4] = { other, tex, 0, 0 };
		*(int*)(cache + 0x08) = 2;
		*(int*)(cache + 0x0c) = 2;
		*(GLuint**)(cache + 0x18) = names;
		static char surface[0x2e8] = {};
		*(char**)(surface + 0x2e4) = cache;
		volatile int generation = 7;
		const int prevMode = gMode;
		gTexGeneration = &generation;
		gBldSupported = true;
		gBldEnabled = true;
		gBldLoaded = true;
		gBldMasters.assign(1, m);
		gBldSurface = surface;
		gMode = 5;

		auto levelOf = [](GLuint t, int level, int& w) {
			glfn.glActiveTexture(GL_TEXTURE0);
			GLint prev = 0;
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
			glBindTexture(GL_TEXTURE_2D, t);
			w = 0;
			glGetTexLevelParameteriv(GL_TEXTURE_2D, level, GL_TEXTURE_WIDTH, &w);
			std::vector<unsigned char> px((size_t)(w > 0 ? w * w : 0) * 4);
			if (w > 0) glGetTexImage(GL_TEXTURE_2D, level, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
			glBindTexture(GL_TEXTURE_2D, (GLuint)prev);
			glfn.glActiveTexture(GL_TEXTURE2);
			return px;
		};
		auto unitsKept = [&]() {
			GLint active = 0, bound = 0;
			glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
			glfn.glActiveTexture(GL_TEXTURE0);
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
			glfn.glActiveTexture((GLenum)active);
			return active == GL_TEXTURE2 && bound == (GLint)keep;
		};

		tickBuildings();
		int w = 0, wo = 0;
		const std::vector<unsigned char> l2 = levelOf(tex, 2, w); // 8x8 level of the swapped 32x32
		levelOf(other, 0, wo);
		int maxDiff = 0;
		for (size_t i = 0; i < l2.size() && w == 8; ++i) maxDiff = (std::max)(maxDiff, abs((int)l2[i] - (int)orig[0][i]));
		levelOf(tex, 0, w);
		check(gBldSwaps.size() == 1 && w == 32 && wo == 8 && maxDiff <= 1 && unitsKept() && glGetError() == GL_NO_ERROR,
			"Buildings: only the matching texture swapped, colour-scaled to the engine's, units restored");

		GLint minFilter = 0;
		gMode = 0;
		tickBuildings();
		bool exact = true;
		for (int level = 0; level < 4; ++level) exact = exact && levelOf(tex, level, w) == orig[level];
		levelOf(tex, 4, w);
		const int extra = w;
		glfn.glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, tex);
		glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &minFilter);
		glBindTexture(GL_TEXTURE_2D, keep);
		glfn.glActiveTexture(GL_TEXTURE2);
		check(exact && extra == 0 && minFilter == GL_LINEAR_MIPMAP_NEAREST && gBldSwaps.empty() && unitsKept() &&
			glGetError() == GL_NO_ERROR, "Buildings: Mode 0 restores every level byte for byte, the filter and the units");

		gMode = 5;
		tickBuildings();
		const size_t swapped = gBldSwaps.size();
		generation = 8; // the engine flushed its cache: these names are no longer ours
		gMode = 0;
		tickBuildings();
		levelOf(tex, 0, w);
		check(swapped == 1 && w == 32 && gBldSwaps.empty() && glGetError() == GL_NO_ERROR,
			"Buildings: after a cache flush the restore writes nothing");

		// A second copy of the texture that the master's first reference does not match (Broadside's bright
		// cold_32b): stock until the copy is added as an extra reference, then swapped.
		{
			GLuint copy = 0;
			glGenTextures(1, &copy);
			glfn.glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, copy);
			for (int level = 0, s = 8; s >= 1; ++level, s /= 2)
				glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, s, s, 0, GL_RGBA, GL_UNSIGNED_BYTE, orig[level].data());
			glBindTexture(GL_TEXTURE_2D, keep);
			glfn.glActiveTexture(GL_TEXTURE2);
			BldMaster m2;
			const bool built = makeBuildingMaster("ext_test2", look.data(), 8, 8, mas.data(), 32, 32, m2);
			names[0] = copy;
			*(int*)(cache + 0x08) = 1;
			gBldMasters.assign(1, m2);
			gMode = 5;
			generation = 9;
			tickBuildings();
			const size_t without = gBldSwaps.size();
			const bool added = addBuildingRef(gBldMasters[0], orig[0].data(), 8, 8) &&
				!addBuildingRef(gBldMasters[0], orig[1].data(), 4, 4);
			generation = 10;
			tickBuildings();
			levelOf(copy, 0, w);
			check(built && without == 0 && added && gBldSwaps.size() == 1 && w == 32 && unitsKept() &&
				glGetError() == GL_NO_ERROR, "Buildings: a copy matching only an extra reference is swapped");
			gMode = 0;
			tickBuildings();
			glDeleteTextures(1, &copy);
		}

		// A see-through effect frame (alpha below 255, junk colour under its clear pixels) beside an opaque texture of the
		// same colours: the clear master matches only the frame, is swapped with its own alpha and gets no relief layer.
		{
			std::vector<unsigned char> fx(8 * 8 * 4), solid(8 * 8 * 4), fxMas(32 * 32 * 4);
			for (int y = 0; y < 8; ++y)
				for (int x = 0; x < 8; ++x) {
					unsigned char* p = &fx[((size_t)y * 8 + x) * 4];
					const int a = (std::max)(0, 255 - 45 * (abs(x - 3) + abs(y - 4))); // a soft blob
					for (int c = 0; c < 3; ++c) p[c] = a ? pattern(x, y, c, 3) : (unsigned char)(x * 37 + y * 11 + c * 91);
					p[3] = (unsigned char)a;
					unsigned char* q = &solid[((size_t)y * 8 + x) * 4];
					for (int c = 0; c < 3; ++c) q[c] = p[c];
					q[3] = 255;
				}
			for (int y = 0; y < 32; ++y)
				for (int x = 0; x < 32; ++x)
					for (int c = 0; c < 4; ++c) {
						const unsigned char v = fx[((size_t)(y / 4) * 8 + x / 4) * 4 + c];
						fxMas[((size_t)y * 32 + x) * 4 + c] = c == 3 ? v : (unsigned char)(2 * v / 2 + v / 2); // 1.5x
					}
			GLuint fxTex = 0, solidTex = 0;
			glGenTextures(1, &fxTex);
			glGenTextures(1, &solidTex);
			glfn.glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, fxTex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, fx.data());
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glBindTexture(GL_TEXTURE_2D, solidTex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, solid.data());
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glBindTexture(GL_TEXTURE_2D, keep);
			glfn.glActiveTexture(GL_TEXTURE2);
			BldMaster mf;
			const bool built = makeBuildingMaster("fx_test", fx.data(), 8, 8, fxMas.data(), 32, 32, mf) &&
				mf.relief.empty();
			names[0] = solidTex;
			names[1] = fxTex;
			*(int*)(cache + 0x08) = 2;
			gBldMasters.assign(1, mf);
			gMode = 5;
			generation = 20;
			tickBuildings();
			int ws = 0;
			levelOf(solidTex, 0, ws);
			const std::vector<unsigned char> f2 = levelOf(fxTex, 2, w); // 8x8 level of the swapped 32x32
			int alphaDiff = 255, colourDiff = 255;
			if (w == 8) {
				alphaDiff = colourDiff = 0;
				for (int i = 0; i < 64; ++i) {
					alphaDiff = (std::max)(alphaDiff, abs((int)f2[i * 4 + 3] - (int)fx[i * 4 + 3]));
					if (fx[i * 4 + 3] >= 128) // the colour fit, weighted by alpha, scales the 1.5x master back
						for (int c = 0; c < 3; ++c) colourDiff = (std::max)(colourDiff, abs((int)f2[i * 4 + c] - (int)fx[i * 4 + c]));
				}
			}
			check(built && gBldSwaps.size() == 1 && gBldSwaps[0].name == fxTex && ws == 8 && alphaDiff <= 1 &&
				colourDiff <= 2 && gBldMasters[0].layer < 0 && unitsKept() && glGetError() == GL_NO_ERROR,
				"Buildings: a see-through effect frame is swapped with its own alpha; its opaque look-alike stays stock");
			gMode = 0;
			tickBuildings();
			glDeleteTextures(1, &fxTex);
			glDeleteTextures(1, &solidTex);
		}

		// Object lights: blink frames are separate textures. The scan finds each stock frame, swaps nothing, and gives it
		// a strength from its brightness where it covers: the bright frame near 1, the dim one less, the clear "off"
		// frame and a texture of another colour none.
		{
			auto frame = [](int r, int g, int bl, bool on) {
				std::vector<unsigned char> px(4 * 4 * 4, 0);
				for (int i = 0; i < 16; ++i) {
					const bool in = on && (i % 4) > 0 && (i % 4) < 3; // a cutout bar, clear around it
					px[i * 4] = (unsigned char)r; px[i * 4 + 1] = (unsigned char)g; px[i * 4 + 2] = (unsigned char)bl;
					px[i * 4 + 3] = in ? 255 : 0;
				}
				return px;
			};
			const std::vector<unsigned char> bright = frame(10, 240, 250, true), dim = frame(5, 90, 95, true),
				off = frame(10, 240, 250, false), other = frame(250, 40, 10, true);
			GLuint tex[4] = {};
			glGenTextures(4, tex);
			glfn.glActiveTexture(GL_TEXTURE0);
			const std::vector<unsigned char>* px[4] = { &bright, &dim, &off, &other };
			for (int i = 0; i < 4; ++i) {
				glBindTexture(GL_TEXTURE_2D, tex[i]);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px[i]->data());
				names[i] = tex[i];
			}
			glBindTexture(GL_TEXTURE_2D, keep);
			glfn.glActiveTexture(GL_TEXTURE2);
			gBldLights.clear();
			const char* lightNames[3] = { "blink1", "blink4", "blink0" };
			for (int i = 0; i < 3; ++i) {
				BldLight l;
				l.name = lightNames[i]; l.w = l.h = 4; l.rgba = *px[i];
				double lit = 0.0, cover = 0.0;
				for (int k = 0; k < 16; ++k) {
					lit += l.rgba[k * 4 + 3] * (std::max)({ l.rgba[k * 4], l.rgba[k * 4 + 1], l.rgba[k * 4 + 2] });
					cover += l.rgba[k * 4 + 3];
				}
				l.bright = cover > 0.0 ? (float)(lit / cover / 255.0) : 0.0f;
				gBldLights.push_back(l);
			}
			*(int*)(cache + 0x08) = 4;
			*(int*)(cache + 0x0c) = 4;
			gBldMasters.clear();
			gMode = 5;
			generation = 21;
			for (int t = 0; t < 2; ++t) tickBuildings();
			const float kb = lightBloom(tex[0]), kd = lightBloom(tex[1]), ko = lightBloom(tex[2]), kx = lightBloom(tex[3]);
			int wb = 0;
			levelOf(tex[0], 0, wb);
			printf("  lights: bright %.2f dim %.2f off %.2f other %.2f\n", kb, kd, ko, kx);
			check(fabsf(kb - 250.0f / 255.0f) < 0.01f && fabsf(kd - 95.0f / 255.0f) < 0.01f && ko == 0.0f && kx == 0.0f &&
				gBldSwaps.empty() && wb == 4 && unitsKept() && glGetError() == GL_NO_ERROR,
				"Lights: each blink frame is found unswapped with its own bloom strength; the off frame and another "
				"colour get none");
			{ // Bloom items: the player's file over bloom.csv's defaults, weapons set all parts, every change saved, reset
				char tmpDir[MAX_PATH];
				GetTempPathA(MAX_PATH, tmpDir);
				gBloomUserPath = std::string(tmpDir) + "tt_bloom_user.csv";
				if (FILE* fp = fopen(gBloomUserPath.c_str(), "w")) { fputs("name,strength\nlflame,0.2\n", fp); fclose(fp); }
				auto userFile = [&]() {
					std::string text;
					if (FILE* fp = fopen(gBloomUserPath.c_str(), "r")) {
						char buf[512] = {};
						text.assign(buf, fread(buf, 1, sizeof(buf) - 1, fp));
						fclose(fp);
					}
					return text;
				};
				auto approx = [](float a, float b) { return fabsf(a - b) < 1e-4f; };
				gBloomUserRead = false;
				gBloomUser.clear();
				gBloomDefaults = { { "dsply_x", 0.3f }, { "bluex", 0.5f } };
				gFxBloom = gBloomDefaults;
				gBldMasters.resize(1);
				gBldMasters[0].name = "dsply_x";
				gBldMasters[0].glow = true;
				gBldMasters[0].bloomDim = 70;
				ensureUserBloom();
				const bool userRead = approx(fxBloomStrength("lflame", 6), 0.2f);
				// before the building list has loaded, a value that may equal its default is kept, not dropped
				const BloomRows defaults = gBloomDefaults;
				gBloomDefaults.clear();
				gBloomDefaultsRead = false;
				const char* early[3] = { "", "dsply_x", "1" };
				const bool keptEarly = strcmp(cmdSetBloomItem(0, 0, 3, early), "True") == 0 &&
					userFile() == "name,strength\ndsply_x,1\nlflame,0.2\n";
				gBloomDefaults = defaults;
				gBloomDefaultsRead = true;
				const char* setDisc[3] = { "", "#disc", "0.4" };
				const char* setLight[3] = { "", "blink1", "0.5" };
				const char* setTex[3] = { "", "DSPLY_X", "0.25" };
				const char* setJet[3] = { "", "lflame", "1" };
				const char* badGroup[3] = { "", "#nope", "0.5" };
				const char* badK[3] = { "", "plasmabolt", "2" };
				const bool set = strcmp(cmdSetBloomItem(0, 0, 3, setDisc), "True") == 0 &&
					strcmp(cmdSetBloomItem(0, 0, 3, setLight), "True") == 0 &&
					strcmp(cmdSetBloomItem(0, 0, 3, setTex), "True") == 0 &&
					strcmp(cmdSetBloomItem(0, 0, 3, setJet), "True") == 0 &&
					strcmp(cmdSetBloomItem(0, 0, 3, badGroup), "False") == 0 &&
					strcmp(cmdSetBloomItem(0, 0, 3, badK), "False") == 0;
				const float kl = lightBloom(tex[0]);
				const bool live = approx(kl, kb * 0.5f) && gBldMasters[0].bloomDim == 75 &&
					approx(fxBloomStrength("discb", 5), 0.4f) && approx(fxBloomStrength("bluex", 5), 0.4f) &&
					approx(fxBloomStrength("lflame", 6), 1.0f);
				const std::string saved = userFile();
				const bool texts = bloomText("#disc") == "40 percent  (default 100)" &&
					bloomText("dsply_x") == "25 percent  (default 30)" && bloomText("lflame") == "100 percent";
				const char* setPart[3] = { "", "discb", "0.6" };
				cmdSetBloomItem(0, 0, 3, setPart);
				const bool mixed = bloomText("#disc") == "60 percent  (parts differ)";
				const char* resetDisc[2] = { "", "#disc" };
				const bool reset = strcmp(cmdResetBloomItem(0, 0, 2, resetDisc), "True") == 0 &&
					approx(fxBloomStrength("discb", 5), 1.0f) && approx(fxBloomStrength("bluex", 5), 0.5f) &&
					userFile() == "name,strength\nblink1,0.5\ndsply_x,0.25\n";
				noteSeenEffect("plasmabolt", 10);
				noteSeenEffect("beam", 4);
				noteSeenEffect("plasmabolt", 10);
				const char* sec1[2] = { "", "1" };
				const char* weapon0[3] = { "", "1", "0" };
				const char* seen0[3] = { "", "0", "0" };
				const char* seen2[3] = { "", "0", "2" };
				const char* labelDisc[2] = { "", "#disc" };
				std::vector<std::string> lights, screens;
				bloomSection(4, lights);
				bloomSection(5, screens);
				const bool sections = strcmp(cmdBloomSection(0, 0, 2, sec1), "Weapons") == 0 &&
					strcmp(cmdBloomEntry(0, 0, 3, weapon0), "#disc") == 0 &&
					strcmp(cmdBloomEntryLabel(0, 0, 2, labelDisc), "Disc launcher") == 0 &&
					strcmp(cmdBloomEntry(0, 0, 3, seen0), "beam") == 0 && strcmp(cmdBloomEntry(0, 0, 3, seen2), "") == 0 &&
					bloomLabel("plasmabolt") == "Plasma: bolt" &&
					std::find(lights.begin(), lights.end(), "blink4") != lights.end() &&
					std::find(screens.begin(), screens.end(), "dsply_x") != screens.end() &&
					std::find(screens.begin(), screens.end(), "blink1") == screens.end();
				bool labelled = true; // every effect that can glow has a menu label
				for (const char* n : GLOW_SHAPES) labelled &= bloomPart(n) != NULL;
				for (const char* n : FX_NAMES) labelled &= bloomPart(n) != NULL;
				printf("  bloom items: light %.3f (was %.3f), texture dim %d, disc %s; saved:\n%s", kl, kb,
					gBldMasters[0].bloomDim, bloomText("#disc").c_str(), saved.c_str());
				printf("  read %d early %d set %d live %d texts %d mixed %d reset %d sections %d labelled %d\n", userRead,
					keptEarly, set, live, texts, mixed, reset, sections, labelled);
				check(userRead && keptEarly && set && live && texts && mixed && reset && sections && labelled &&
					saved == "name,strength\nblink1,0.5\nbluex,0.4\ndiscb,0.4\ndsply_x,0.25\n",
					"Bloom items: the player's file is laid over bloom.csv; a weapon sets all its parts; a light, a "
					"texture and an effect change live and are saved at once, a default value drops its row; texts show "
					"the default or mixed parts; reset puts defaults back; sections and seen list; every effect labelled");
				DeleteFileA(gBloomUserPath.c_str());
				gBloomUserPath.clear();
				gBloomUserRead = false;
				gBloomUser.clear();
				gBloomDefaults.clear();
				gBloomDefaultsRead = false;
				gFxBloom.clear();
				gFxSeenGlow.clear();
				gBldMasters.clear();
			}
			gMode = 0;
			tickBuildings();
			const bool cleared = lightBloom(tex[0]) == 0.0f;
			check(cleared, "Lights: leaving Mode 5 forgets them, so nothing blooms in stock");
			gBldLights.clear();
			glDeleteTextures(4, tex);
			*(int*)(cache + 0x08) = 2;
			*(int*)(cache + 0x0c) = 2;
		}

		// Only the reference is loaded: the first match queues the master's decode, the swap follows when the worker
		// has it, and the decoded master is freed once no swap uses it and the budget is passed.
		{
			char dir[MAX_PATH];
			GetTempPathA(MAX_PATH, dir);
			const std::string bldDir = std::string(dir) + "tt_smoke_bld";
			CreateDirectoryA(bldDir.c_str(), NULL);
			{ // the master as a 24-bit BMP: WIC goes by the content, not the .png name
				std::vector<unsigned char> bmp(54 + 32 * 32 * 3, 0);
				bmp[0] = 'B'; bmp[1] = 'M';
				*(uint32_t*)&bmp[2] = (uint32_t)bmp.size();
				*(uint32_t*)&bmp[10] = 54;
				*(uint32_t*)&bmp[14] = 40;
				*(int32_t*)&bmp[18] = 32;
				*(int32_t*)&bmp[22] = -32; // top-down
				*(uint16_t*)&bmp[26] = 1;
				*(uint16_t*)&bmp[28] = 24;
				for (int i = 0; i < 32 * 32; ++i)
					for (int c = 0; c < 3; ++c) bmp[54 + i * 3 + c] = mas[i * 4 + 2 - c];
				FILE* f = NULL;
				if (!fopen_s(&f, (bldDir + "\\ext_lazy.png").c_str(), "wb") && f) {
					fwrite(bmp.data(), 1, bmp.size(), f);
					fclose(f);
				}
			}
			GLuint lazy = 0;
			glGenTextures(1, &lazy);
			glfn.glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, lazy);
			for (int level = 0, s = 8; s >= 1; ++level, s /= 2)
				glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, s, s, 0, GL_RGBA, GL_UNSIGNED_BYTE, orig[level].data());
			glBindTexture(GL_TEXTURE_2D, keep);
			glfn.glActiveTexture(GL_TEXTURE2);
			BldMaster r;
			const bool refOnly = makeBuildingRef("ext_lazy", orig[0].data(), 8, 8, r) && r.mips.empty();
			gBldMasters.assign(1, r);
			gBldDir = bldDir;
			names[0] = lazy;
			*(int*)(cache + 0x08) = 1;
			generation = 11;
			gMode = 5;
			tickBuildings();
			const bool queued = gBldSwaps.empty() && gBldPending.size() == 1 && gBldMasters[0].requested;
			for (int i = 0; i < 400 && gBldSwaps.empty(); ++i) {
				Sleep(5);
				tickBuildings();
			}
			levelOf(lazy, 0, w);
			check(refOnly && queued && gBldSwaps.size() == 1 && w == 32 && gBldPending.empty() && gBldMasters[0].layer >= 0 &&
				unitsKept() && glGetError() == GL_NO_ERROR, "Buildings: an undecoded master is decoded on demand, then swapped");

			const size_t budget = gBldBudget;
			gBldBudget = 0;
			evictBuildingMasters();
			const bool keptInUse = !gBldMasters[0].mips.empty();
			gMode = 0;
			tickBuildings(); // restores: no swap uses it any more
			evictBuildingMasters();
			check(keptInUse && gBldMasters[0].mips.empty() && gBldMasters[0].layer < 0 && !gBldFreeLayers.empty(),
				"Buildings: a decoded master is freed over budget only when no swap uses it");
			gBldBudget = budget;
			glDeleteTextures(1, &lazy);
			DeleteFileA((bldDir + "\\ext_lazy.png").c_str());
			RemoveDirectoryA(bldDir.c_str());
		}

		gMode = prevMode;
		gBldSurface = NULL;
		gBldSupported = false;
		gBldMasters.clear();
		gTexGeneration = (const volatile int*)0x006c7354;
		glfn.glActiveTexture(GL_TEXTURE0);
		glDeleteTextures(1, &tex);
		glDeleteTextures(1, &other);
		glDeleteTextures(1, &keep);
	}

	// FXAA: a shallow black/white edge drawn without anti-aliasing gets intermediate pixels along it; flat areas
	// and every GL state the pass touches stay as they were.
	{
		glfn.glUseProgram(0);
		glfn.glBindVertexArray(0);
		glViewport(0, 0, 128, 128);
		glMatrixMode(GL_PROJECTION); glLoadIdentity();
		glMatrixMode(GL_MODELVIEW); glLoadIdentity();
		glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_TEXTURE_2D); glDisable(GL_SCISSOR_TEST);
		glDisable(GL_LIGHTING); glDisable(GL_FOG); glDisable(GL_ALPHA_TEST); glDisable(GL_CULL_FACE);
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		glColor3f(1.0f, 1.0f, 1.0f);
		glBegin(GL_QUADS); // white below a line rising 0.3 across the width: long stair-steps
		glVertex2f(-1.0f, -1.0f); glVertex2f(1.0f, -1.0f); glVertex2f(1.0f, 0.13f); glVertex2f(-1.0f, -0.17f);
		glEnd();
		static uint8_t before[128 * 128 * 4], after[128 * 128 * 4];
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, before);
		auto mids = [](const uint8_t* px) {
			int n = 0;
			for (int i = 0; i < 128 * 128; ++i) n += px[i * 4] > 8 && px[i * 4] < 247;
			return n;
		};

		// Sentinel state the pass must restore.
		const GLuint sentinel = 0x5454FFF0u;
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D, sentinel);
		const uint8_t one[4] = { 1, 2, 3, 4 };
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, one);
		glfn.glActiveTexture(GL_TEXTURE3);
		glEnable(GL_BLEND); glEnable(GL_DEPTH_TEST); glEnable(GL_SCISSOR_TEST);
		glScissor(0, 0, 128, 128);
		glDepthMask(GL_TRUE);
		glfn.glUseProgram(gTerrainProg);
		while (glGetError() != GL_NO_ERROR) {}

		const float sharpenWas = gSharpen;
		gSharpen = 0.0f; // FXAA alone here; sharpening has its own check below
		applyFxaa(0, 0, 128, 128);
		gSharpen = sharpenWas;
		const GLenum err = glGetError();
		GLint prog = 0, act = 0, tex7 = 0, vp[4] = {}, depthMask = 0;
		glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
		glGetIntegerv(GL_ACTIVE_TEXTURE, &act);
		glGetIntegerv(GL_VIEWPORT, vp);
		glGetIntegerv(GL_DEPTH_WRITEMASK, &depthMask);
		glfn.glActiveTexture(GL_TEXTURE7);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex7);
		glfn.glActiveTexture(GL_TEXTURE0);
		const bool enables = glIsEnabled(GL_BLEND) && glIsEnabled(GL_DEPTH_TEST) && glIsEnabled(GL_SCISSOR_TEST);
		glfn.glUseProgram(0);
		glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_SCISSOR_TEST);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, after);

		printf("  FXAA edge pixels between black and white: before %d, after %d\n", mids(before), mids(after));
		check(gFxaaProg != 0 && err == GL_NO_ERROR, "FXAA: shader builds and the pass raises no GL error");
		check(mids(before) == 0 && mids(after) >= 64,
			"FXAA: the aliased edge gains intermediate pixels (none before)");
		check(after[(2 * 128 + 2) * 4] == 255 && after[(125 * 128 + 125) * 4] == 0 &&
			after[(2 * 128 + 125) * 4] == 255 && after[(125 * 128 + 2) * 4] == 0,
			"FXAA: flat areas away from the edge are unchanged");
		check(prog == (GLint)gTerrainProg && act == GL_TEXTURE3 && tex7 == (GLint)sentinel && enables && depthMask &&
			vp[0] == 0 && vp[2] == 128 && vp[3] == 128, "FXAA: program, texture unit, binding, enables and viewport restored");
		glDeleteTextures(1, &sentinel);

		// Sharpening: a faint one-pixel line (153 on 128) gains contrast on both sides; flat grey stays exact; strength 0
		// draws nothing. Then FXAA and sharpening together keep the edge's intermediate pixels and restore state.
		const bool fxaaWas = gFxaa;
		static uint8_t line[128 * 128 * 4];
		auto drawLine = [&]() {
			glClearColor(128.0f / 255.0f, 128.0f / 255.0f, 128.0f / 255.0f, 1.0f);
			glClear(GL_COLOR_BUFFER_BIT);
			glEnable(GL_SCISSOR_TEST);
			glScissor(64, 0, 1, 128);
			glClearColor(153.0f / 255.0f, 153.0f / 255.0f, 153.0f / 255.0f, 1.0f);
			glClear(GL_COLOR_BUFFER_BIT);
			glDisable(GL_SCISSOR_TEST);
		};
		gFxaa = false;
		gSharpen = 0.0f;
		drawLine();
		applyFxaa(0, 0, 128, 128);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, line);
		const int offLine = line[(64 * 128 + 64) * 4], offSide = line[(64 * 128 + 63) * 4];
		gSharpen = 0.5f;
		drawLine();
		applyFxaa(0, 0, 128, 128);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, line);
		const int onLine = line[(64 * 128 + 64) * 4], onLeft = line[(64 * 128 + 63) * 4], onRight = line[(64 * 128 + 65) * 4];
		const int onFlat = line[(64 * 128 + 20) * 4];
		printf("  sharpen 0.5: line %d (off %d), sides %d/%d (off %d), flat %d\n", onLine, offLine, onLeft, onRight, offSide, onFlat);
		check(offLine == 153 && offSide == 128 && onLine >= 160 && onLeft <= 124 && onRight <= 124 && onFlat == 128 &&
			glGetError() == GL_NO_ERROR, "Sharpen: faint detail gains contrast, flat areas exact, strength 0 unchanged");

		gFxaa = true;
		gSharpen = 0.3f;
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		glColor3f(1.0f, 1.0f, 1.0f);
		glBegin(GL_QUADS);
		glVertex2f(-1.0f, -1.0f); glVertex2f(1.0f, -1.0f); glVertex2f(1.0f, 0.13f); glVertex2f(-1.0f, -0.17f);
		glEnd();
		glfn.glActiveTexture(GL_TEXTURE3);
		glfn.glUseProgram(gTerrainProg);
		applyFxaa(0, 0, 128, 128);
		GLint prog2 = 0, act2 = 0;
		glGetIntegerv(GL_CURRENT_PROGRAM, &prog2);
		glGetIntegerv(GL_ACTIVE_TEXTURE, &act2);
		glfn.glUseProgram(0);
		glfn.glActiveTexture(GL_TEXTURE0);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, after);
		printf("  FXAA + sharpen 0.3: edge pixels between black and white %d\n", mids(after));
		check(gSharpProg != 0 && mids(after) >= 64 && after[(2 * 128 + 2) * 4] == 255 && after[(125 * 128 + 125) * 4] == 0 &&
			prog2 == (GLint)gTerrainProg && act2 == GL_TEXTURE3 && glGetError() == GL_NO_ERROR,
			"FXAA + sharpen: the edge stays smoothed, flat areas exact, program and texture unit restored");

		// Sky: the engine's sky writes depth as a sphere about 0.93 x visibleDistance away, and the cleared depth is 1.
		// The same aliased edge is smoothed on geometry 100 m away (left) and left exact on the sky sphere (middle) and
		// on cleared depth (right), with the view's projection taken as at the terrain pass; depth state is restored.
		{
			const float n = 0.5f, f = 2000.0f, vis = 600.0f;
			const float proj[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -(f + n) / (f - n), -1, 0, 0, -2 * f * n / (f - n), 0 };
			auto depthOf = [&](float dist) { return 0.5 * ((proj[10] * -dist + proj[14]) / dist + 1.0); };
			memcpy(gAoProj, proj, sizeof(proj));
			gAoVp[0] = 0; gAoVp[1] = 0; gAoVp[2] = 128; gAoVp[3] = 128;
			const float visWas = gLastTrsVisDist;
			gLastTrsVisDist = vis;
			glDepthMask(GL_TRUE);
			glClearDepth(1.0);
			glClear(GL_DEPTH_BUFFER_BIT);
			glEnable(GL_SCISSOR_TEST);
			glScissor(0, 0, 42, 128);
			glClearDepth(depthOf(100.0f));
			glClear(GL_DEPTH_BUFFER_BIT);
			glScissor(42, 0, 44, 128);
			glClearDepth(depthOf(0.93f * vis));
			glClear(GL_DEPTH_BUFFER_BIT);
			glClearDepth(1.0);
			glDisable(GL_SCISSOR_TEST);
			glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
			glClear(GL_COLOR_BUFFER_BIT);
			glColor3f(1.0f, 1.0f, 1.0f);
			glBegin(GL_QUADS);
			glVertex2f(-1.0f, -1.0f); glVertex2f(1.0f, -1.0f); glVertex2f(1.0f, 0.13f); glVertex2f(-1.0f, -0.17f);
			glEnd();
			glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, before);
			glDepthFunc(GL_LEQUAL);
			glEnable(GL_DEPTH_TEST);
			glfn.glActiveTexture(GL_TEXTURE5);
			GLint tex5 = 0;
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex5);
			glfn.glActiveTexture(GL_TEXTURE0);
			gAoProjValid = true;
			applyFxaa(0, 0, 128, 128);
			GLint func = 0, tex5After = 0;
			glGetIntegerv(GL_DEPTH_FUNC, &func);
			const bool depthOn = glIsEnabled(GL_DEPTH_TEST) != 0;
			glfn.glActiveTexture(GL_TEXTURE5);
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex5After);
			glfn.glActiveTexture(GL_TEXTURE0);
			glDisable(GL_DEPTH_TEST);
			glDepthFunc(GL_LESS);
			gLastTrsVisDist = visWas;
			glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, after);
			int geoMids = 0, sphereChanged = 0, clearedChanged = 0;
			for (int y = 0; y < 128; ++y)
				for (int x = 0; x < 128; ++x) {
					const int i = (y * 128 + x) * 4;
					const bool changed = memcmp(after + i, before + i, 3) != 0;
					if (x < 40) geoMids += after[i] > 8 && after[i] < 247;
					if (x > 43 && x < 84) sphereChanged += changed;
					if (x > 87) clearedChanged += changed;
				}
			printf("  FXAA + sharpen: geometry edge pixels %d; changed on the sky sphere %d, on cleared depth %d\n",
				geoMids, sphereChanged, clearedChanged);
			check(geoMids >= 16 && sphereChanged == 0 && clearedChanged == 0 && func == GL_LEQUAL && depthOn &&
				tex5After == tex5 && !gAoProjValid && glGetError() == GL_NO_ERROR,
				"FXAA + sharpen: geometry smoothed, sky sphere and cleared depth left exact, state restored");
		}

		// Bloom: a 4x4 glow patch (alpha 0, the building shader's mark) on grey spills its colour onto the grey around it.
		// A shape-like patch written with alpha 0.82 and a translucent quad blended over the grey (alpha 0.75) add
		// nothing; far grey stays exact; moving the patch by a pixel keeps the spilled light's total.
		const float bloomWas = gBloom;
		gFxaa = false;
		gSharpen = 0.0f;
		static uint8_t bl[128 * 128 * 4];
		GLint fieldSrcA = 0, fieldDstA = 0;
		uint8_t fieldPre[4] = {};
		auto bloomScene = [&](int gx) {
			auto rect = [](int x, int y, int w, int h, float r, float g, float b, float a) {
				glEnable(GL_SCISSOR_TEST);
				glScissor(x, y, w, h);
				glClearColor(r, g, b, a);
				glClear(GL_COLOR_BUFFER_BIT);
				glDisable(GL_SCISSOR_TEST);
			};
			rect(0, 0, 128, 128, 128.0f / 255.0f, 128.0f / 255.0f, 128.0f / 255.0f, 1.0f);
			rect(gx, 64, 4, 4, 0.1f, 0.4f, 1.0f, 0.0f);
			rect(100, 100, 8, 8, 0.9f, 0.9f, 0.9f, 0.82f);
			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			glColor4f(1.0f, 1.0f, 1.0f, 0.5f);
			glBegin(GL_QUADS); // pixels 100..119 x 20..39
			glVertex2f(100.0f / 64.0f - 1.0f, 20.0f / 64.0f - 1.0f); glVertex2f(120.0f / 64.0f - 1.0f, 20.0f / 64.0f - 1.0f);
			glVertex2f(120.0f / 64.0f - 1.0f, 40.0f / 64.0f - 1.0f); glVertex2f(100.0f / 64.0f - 1.0f, 40.0f / 64.0f - 1.0f);
			glEnd();
			// A force field: translucent like the quad above, but marked while it draws (pixels 20..39 x 90..109).
			FieldMarkState fm;
			const bool marked = beginFieldMark(fm);
			glColor4f(1.0f, 0.8f, 0.2f, 0.5f);
			glBegin(GL_QUADS);
			glVertex2f(20.0f / 64.0f - 1.0f, 90.0f / 64.0f - 1.0f); glVertex2f(40.0f / 64.0f - 1.0f, 90.0f / 64.0f - 1.0f);
			glVertex2f(40.0f / 64.0f - 1.0f, 110.0f / 64.0f - 1.0f); glVertex2f(20.0f / 64.0f - 1.0f, 110.0f / 64.0f - 1.0f);
			glEnd();
			if (marked) endFieldMark(fm);
			glGetIntegerv(GL_BLEND_SRC_ALPHA, &fieldSrcA);
			glGetIntegerv(GL_BLEND_DST_ALPHA, &fieldDstA);
			glReadPixels(30, 100, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, fieldPre);
			glDisable(GL_BLEND);
			glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
		};
		auto greenSum = [](const uint8_t* p) { long s = 0; for (int i = 0; i < 128 * 128; ++i) s += p[i * 4 + 1]; return s; };
		gBloom = 0.0f;
		bloomScene(40);
		const uint8_t fieldStock[4] = { fieldPre[0], fieldPre[1], fieldPre[2], fieldPre[3] };
		applyFxaa(0, 0, 128, 128);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, line);
		gBloom = 1.0f;
		bloomScene(40);
		const bool fieldRestored = fieldSrcA == GL_SRC_ALPHA && fieldDstA == GL_ONE_MINUS_SRC_ALPHA;
		const uint8_t fieldMarked[4] = { fieldPre[0], fieldPre[1], fieldPre[2], fieldPre[3] };
		applyFxaa(0, 0, 128, 128);
		GLint drawFbo = -1;
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, bl);
		auto at = [](const uint8_t* p, int x, int y, int c) { return (int)p[(y * 128 + x) * 4 + c]; };
		const int nearOff = at(line, 47, 65, 2), nearOn = at(bl, 47, 65, 2);
		const int shapeNear = at(bl, 104, 98, 0), shapeIn = at(bl, 104, 104, 0), blendIn = at(bl, 110, 30, 0);
		const int blendOff = at(line, 110, 30, 0), farOn = at(bl, 10, 10, 0);
		const long spill40 = greenSum(bl) - greenSum(line);
		bloomScene(41);
		applyFxaa(0, 0, 128, 128);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, bl);
		gBloom = 0.0f;
		bloomScene(41);
		applyFxaa(0, 0, 128, 128);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, line);
		const long spill41 = greenSum(bl) - greenSum(line);
		const int shapeOff = at(line, 104, 104, 0);
		const int fieldNearOff = at(line, 43, 100, 0), fieldNearOn = at(bl, 43, 100, 0);
		printf("  force field: pixel before the post pass %d,%d,%d alpha %d (unmarked %d,%d,%d alpha %d); 3 px outside "
			"%d (off %d); blend factors restored %d\n", fieldMarked[0], fieldMarked[1], fieldMarked[2], fieldMarked[3],
			fieldStock[0], fieldStock[1], fieldStock[2], fieldStock[3], fieldNearOn, fieldNearOff, fieldRestored);
		check(fieldMarked[3] == 0 && fieldStock[3] >= 180 && memcmp(fieldMarked, fieldStock, 3) == 0 &&
			fieldNearOn >= fieldNearOff + 8 && fieldRestored,
			"Force field: its draw marks alpha with its colour unchanged, spills light around it, blend factors restored");
		printf("  bloom 1: blue 4 px from the glow %d (off %d); shape patch %d, next to it %d; blended quad %d (off %d); "
			"far %d; spilled green %ld, moved a pixel %ld\n", nearOn, nearOff, shapeIn, shapeNear, blendIn, blendOff, farOn,
			spill40, spill41);
		check(nearOn >= nearOff + 8 && shapeNear == 128 && shapeIn == shapeOff && blendIn == blendOff && farOn == 128 &&
			spill40 > 0 && labs(spill41 - spill40) * 20 <= spill40 && drawFbo == 0 && glGetError() == GL_NO_ERROR,
			"Bloom: only marked glow spills, smoothly as it moves; shapes and translucent draws add nothing; draw FBO restored");

		// Effects mark by coverage: on grey (alpha 1) an additive beam at source alpha 0.5 leaves alpha 0.5 and its
		// colour as stock; a darkening effect is not marked; an unblended one marks fully and is unblended again after.
		auto fxQuad = [&](int x, bool cover, bool blend, GLenum s, GLenum d, float r, float g, float b, float a,
				uint8_t out[4], GLint after[5], float k = 1.0f) {
			if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
			glBlendFunc(s, d);
			FieldMarkState fm;
			const bool marked = cover && beginFieldMark(fm, true, k);
			glColor4f(r, g, b, a);
			glBegin(GL_QUADS);
			glVertex2f(x / 64.0f - 1.0f, 0.0f); glVertex2f((x + 8) / 64.0f - 1.0f, 0.0f);
			glVertex2f((x + 8) / 64.0f - 1.0f, 8.0f / 64.0f); glVertex2f(x / 64.0f - 1.0f, 8.0f / 64.0f);
			glEnd();
			if (marked) endFieldMark(fm);
			glReadPixels(x + 4, 68, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out);
			glGetIntegerv(GL_BLEND_SRC_RGB, &after[0]);
			glGetIntegerv(GL_BLEND_DST_RGB, &after[1]);
			glGetIntegerv(GL_BLEND_SRC_ALPHA, &after[2]);
			glGetIntegerv(GL_BLEND_DST_ALPHA, &after[3]);
			after[4] = glIsEnabled(GL_BLEND);
			glDisable(GL_BLEND);
			glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
		};
		gBloom = 1.0f;
		glClearColor(128.0f / 255.0f, 128.0f / 255.0f, 128.0f / 255.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		uint8_t beamOff[4], beamOn[4], darkOff[4], darkOn[4], solidOn[4];
		GLint beamAfter[5], darkAfter[5], solidAfter[5], skip[5];
		fxQuad(0, false, true, GL_SRC_ALPHA, GL_ONE, 0.4f, 0.3f, 0.1f, 0.5f, beamOff, skip);
		fxQuad(16, true, true, GL_SRC_ALPHA, GL_ONE, 0.4f, 0.3f, 0.1f, 0.5f, beamOn, beamAfter);
		fxQuad(32, false, true, GL_ZERO, GL_ONE_MINUS_SRC_COLOR, 0.5f, 0.5f, 0.5f, 0.5f, darkOff, skip);
		fxQuad(64, true, true, GL_ZERO, GL_ONE_MINUS_SRC_COLOR, 0.5f, 0.5f, 0.5f, 0.5f, darkOn, darkAfter);
		fxQuad(48, true, false, GL_ONE, GL_ZERO, 0.9f, 0.6f, 0.2f, 1.0f, solidOn, solidAfter);
		printf("  effects: beam %d,%d,%d alpha %d (unmarked %d,%d,%d alpha %d); darkening alpha %d (unmarked %d); "
			"unblended %d,%d,%d alpha %d, blend on after %d\n", beamOn[0], beamOn[1], beamOn[2], beamOn[3], beamOff[0],
			beamOff[1], beamOff[2], beamOff[3], darkOn[3], darkOff[3], solidOn[0], solidOn[1], solidOn[2], solidOn[3],
			solidAfter[4]);
		check(memcmp(beamOn, beamOff, 3) == 0 && beamOff[3] == 255 && abs(beamOn[3] - 128) <= 2 &&
			beamAfter[0] == GL_SRC_ALPHA && beamAfter[1] == GL_ONE && beamAfter[2] == GL_SRC_ALPHA &&
			beamAfter[3] == GL_ONE && beamAfter[4] == GL_TRUE && memcmp(darkOn, darkOff, 4) == 0 && darkAfter[2] == GL_ZERO &&
			solidOn[3] == 0 && abs(solidOn[0] - 230) <= 1 && solidAfter[0] == GL_ONE && solidAfter[3] == GL_ZERO &&
			solidAfter[4] == GL_FALSE && glGetError() == GL_NO_ERROR,
			"Effects: a beam marks bloom by its coverage with its colour as stock, darkening is unmarked, an unblended "
			"model marks fully; blend state restored");
		// Model screens: a swapped whole-screen master (layer 4, so its texels carry alpha 250) at bloom strength 0.5
		// leaves alpha 0.35 and its colour, blended or not (shapes draw blended); a texture that is not one is not marked.
		{
			BldMaster scr;
			scr.layer = 4; scr.glow = scr.glowWhole = true; scr.bloomDim = 50;
			gBldMasters.push_back(scr);
			BldSwap sw;
			sw.name = 0x4D534401u; sw.master = (int)gBldMasters.size() - 1;
			gBldSwaps.push_back(sw);
			auto screenQuad = [&](int x, GLuint tex, bool blend, uint8_t out[4], GLint after[2], GLfloat color[4]) {
				if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
				glBlendFunc(GL_ONE, GL_ZERO);
				glfn.glBlendColor(0.1f, 0.2f, 0.3f, 0.4f);
				ScreenMarkState sm;
				const bool marked = beginScreenMark(sm, tex) == SCREEN_MARKED;
				glColor4f(0.9f, 0.6f, 0.2f, 250.0f / 255.0f);
				glBegin(GL_QUADS);
				glVertex2f(x / 64.0f - 1.0f, 0.0f); glVertex2f((x + 8) / 64.0f - 1.0f, 0.0f);
				glVertex2f((x + 8) / 64.0f - 1.0f, 8.0f / 64.0f); glVertex2f(x / 64.0f - 1.0f, 8.0f / 64.0f);
				glEnd();
				if (marked) endScreenMark(sm);
				glReadPixels(x + 4, 68, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out);
				after[0] = glIsEnabled(GL_BLEND);
				glGetIntegerv(GL_BLEND_DST_ALPHA, &after[1]);
				glGetFloatv(GL_BLEND_COLOR, color);
				glDisable(GL_BLEND);
				glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
			};
			glClear(GL_COLOR_BUFFER_BIT);
			uint8_t on[4], other[4], blended[4];
			GLint onAfter[2], otherAfter[2], blendedAfter[2];
			GLfloat onColor[4], c2[4], c3[4];
			screenQuad(0, sw.name, false, on, onAfter, onColor);
			screenQuad(16, sw.name + 1, false, other, otherAfter, c2);
			screenQuad(32, sw.name, true, blended, blendedAfter, c3);
			printf("  screens: marked %d,%d,%d alpha %d (blend on after %d, colour alpha %.2f); other texture alpha %d; "
				"blended alpha %d\n", on[0], on[1], on[2], on[3], onAfter[0], onColor[3], other[3], blended[3]);
			check(abs(on[3] - 89) <= 2 && abs(on[0] - 230) <= 1 && abs(on[1] - 153) <= 1 && onAfter[0] == GL_FALSE &&
				onAfter[1] == GL_ZERO && fabsf(onColor[3] - 0.4f) < 0.01f && fabsf(onColor[0] - 0.1f) < 0.01f &&
				other[3] == 250 && abs(blended[3] - 89) <= 2 && blendedAfter[0] == GL_TRUE && glGetError() == GL_NO_ERROR,
				"Screens: a model screen marks bloom at its bloom.csv strength with its colour as stock, blended or not; "
				"other textures are not marked; blend state and colour restored");
			gBldSwaps.pop_back();
			gBldMasters.pop_back();
		}
		// bloom.csv strength 0.5: the beam leaves 0.5 * 0.35 + 0.5 (alpha 172), the unblended model 0.35 (89); 0 marks
		// nothing; the blend colour is put back.
		{
			glfn.glBlendColor(0.1f, 0.2f, 0.3f, 0.4f);
			uint8_t halfBeam[4], halfSolid[4], zeroSolid[4];
			GLint a1[5], a2[5], a3[5];
			fxQuad(80, true, true, GL_SRC_ALPHA, GL_ONE, 0.4f, 0.3f, 0.1f, 0.5f, halfBeam, a1, 0.5f);
			fxQuad(96, true, false, GL_ONE, GL_ZERO, 0.9f, 0.6f, 0.2f, 1.0f, halfSolid, a2, 0.5f);
			fxQuad(112, true, false, GL_ONE, GL_ZERO, 0.9f, 0.6f, 0.2f, 1.0f, zeroSolid, a3, 0.0f);
			GLfloat color[4];
			glGetFloatv(GL_BLEND_COLOR, color);
			gFxBloom = { {"lflame", 0.5f}, {"beam", 0.25f} };
			const char* base;
			size_t n;
			shapeBaseName("shapes\\LFlame.dts", base, n);
			printf("  effect strength 0.5: beam alpha %d (colour %d,%d,%d), unblended alpha %d; strength 0 alpha %d; "
				"blend colour alpha after %.2f\n", halfBeam[3], halfBeam[0], halfBeam[1], halfBeam[2], halfSolid[3],
				zeroSolid[3], color[3]);
			check(abs(halfBeam[3] - 172) <= 2 && memcmp(halfBeam, beamOff, 3) == 0 && abs(halfSolid[3] - 89) <= 2 &&
				zeroSolid[3] == 255 && a1[2] == GL_SRC_ALPHA && a2[4] == GL_FALSE && fabsf(color[3] - 0.4f) < 0.01f &&
				fxBloomStrength(base, n) == 0.5f && fxBloomStrength("beam", 4) == 0.25f &&
				fxBloomStrength("plasmabolt", 10) == 1.0f && glGetError() == GL_NO_ERROR,
				"Effects: bloom.csv strength scales an effect's mark by model or effect name; 0 marks nothing; "
				"blend state and colour restored");
			gFxBloom.clear();
		}
		check(glowShapeName("shapes\\lflame.dts") && glowShapeName("PlasmaEx.DTS") && glowShapeName("zap_5") &&
			!glowShapeName("smoke.dts") && !glowShapeName("flash") && !glowShapeName("grenade.dts"),
			"Effects: explosion, projectile and jet models glow by file name; smoke and shells do not");
		gBloom = bloomWas;
		gFxaa = fxaaWas;
		gSharpen = sharpenWas;
	}

	// Ambient occlusion: a floor 1 m below the eye, with a wall 2 m ahead across the left half of the view, in a 90
	// degree glFrustum view (as 1.40 sets it), over a cleared sky. The corner darkens on both sides; the open floor on
	// the right (seen at a grazing angle) and the sky are unchanged, as is alpha everywhere; at 0 the frame is untouched;
	// state is restored after.
	{
		const bool fxaaWas = gFxaa;
		const float sharpenWas = gSharpen, bloomWas = gBloom;
		gFxaa = false; gSharpen = 0.0f; gBloom = 0.0f;
		if (glfn.glUseProgram) glfn.glUseProgram(0);
		for (int u = 7; u >= 0; --u) { glfn.glActiveTexture(GL_TEXTURE0 + u); glDisable(GL_TEXTURE_2D); }
		glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST); glDisable(GL_FOG); glDisable(GL_ALPHA_TEST); glDisable(GL_CULL_FACE);
		glViewport(0, 0, 128, 128);
		auto scene = [&]() {
			glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-0.1, 0.1, -0.1, 0.1, 0.1, 100.0);
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			glClearColor(0.4f, 0.5f, 0.6f, 0.5f);
			glClearDepth(1.0);
			glDepthMask(GL_TRUE);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glEnable(GL_DEPTH_TEST);
			glDepthFunc(GL_LEQUAL);
			glColor4f(0.8f, 0.8f, 0.8f, 1.0f);
			glBegin(GL_QUADS);
			glVertex3f(-10.0f, -1.0f, -0.5f); glVertex3f(40.0f, -1.0f, -0.5f); glVertex3f(40.0f, -1.0f, -40.0f); glVertex3f(-10.0f, -1.0f, -40.0f);
			glVertex3f(-10.0f, -1.0f, -2.0f); glVertex3f(0.0f, -1.0f, -2.0f); glVertex3f(0.0f, 3.0f, -2.0f); glVertex3f(-10.0f, 3.0f, -2.0f);
			glEnd();
			captureAoView();
			glMatrixMode(GL_PROJECTION); glLoadIdentity();
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
		};
		static uint8_t off[128 * 128 * 4], on[128 * 128 * 4], dbg[128 * 128 * 4];
		gAo = 0.0f;
		scene();
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, off);
		applyFxaa(0, 0, 128, 128);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, on);
		const bool zeroSame = memcmp(off, on, sizeof(off)) == 0;
		gAo = 1.0f;
		scene();
		const GLuint sentinel = 0x5454FFF1u;
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D, sentinel);
		const uint8_t one[4] = { 1, 2, 3, 4 };
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, one);
		glfn.glActiveTexture(GL_TEXTURE3);
		glfn.glUseProgram(gTerrainProg);
		glEnable(GL_BLEND);
		while (glGetError() != GL_NO_ERROR) {}
		applyFxaa(0, 0, 128, 128);
		const GLenum err = glGetError();
		GLint prog = 0, act = 0, tex7 = 0, vp[4] = {}, drawFbo = -1;
		glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
		glGetIntegerv(GL_ACTIVE_TEXTURE, &act);
		glGetIntegerv(GL_VIEWPORT, vp);
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
		glfn.glActiveTexture(GL_TEXTURE7);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex7);
		glfn.glActiveTexture(GL_TEXTURE0);
		const bool enables = glIsEnabled(GL_BLEND) && glIsEnabled(GL_DEPTH_TEST);
		glfn.glUseProgram(0);
		glDisable(GL_BLEND);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, on);
		const bool usedOnce = !gAoProjValid; // a frame's projection is used once
		gAoDebug = 1;
		scene();
		applyFxaa(0, 0, 128, 128);
		glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, dbg);
		gAoDebug = 0;
		gAo = 0.0f;
		glDisable(GL_DEPTH_TEST);
		glDeleteTextures(1, &sentinel);
		// The corner is at window row 32 (ndc -1/2). At column 32, row 24 is the floor 0.4 m from it and row 40 the wall
		// 0.27 m above it. Column 120 rows 40 and 60 are open floor 2.5 m and more from the wall; row 100 there is sky.
		auto r = [](const uint8_t* px, int x, int y) { return (int)px[(y * 128 + x) * 4]; };
		bool alphaSame = true;
		for (int i = 0; i < 128 * 128; ++i) alphaSame = alphaSame && on[i * 4 + 3] == off[i * 4 + 3];
		const int floorNear = r(on, 32, 24), wallNear = r(on, 32, 40), floorFar = (std::min)(r(on, 120, 40), r(on, 120, 60));
		const int sky = r(on, 120, 100), stock = r(off, 32, 24), stockFar = (std::max)(r(off, 120, 40), r(off, 120, 60));
		printf("  ambient occlusion: floor by the wall %d, wall by the floor %d (stock %d); open floor %d (stock %d); sky %d "
			"(stock %d); debug view corner %d, open floor %d\n", floorNear, wallNear, stock, floorFar, stockFar, sky,
			r(off, 120, 100), r(dbg, 32, 30), (std::min)(r(dbg, 120, 40), r(dbg, 120, 60)));
		check(gAoProg != 0 && err == GL_NO_ERROR && zeroSame, "AO: shader builds, no GL error; at 0 the frame is unchanged");
		check(floorNear <= stock * 93 / 100 && wallNear <= stock * 93 / 100,
			"AO: the corner where floor meets wall darkens on both sides");
		check(floorFar >= stockFar - 3 && sky == r(off, 120, 100) && alphaSame,
			"AO: the open floor (grazing angle), the sky and alpha are unchanged");
		check(r(dbg, 32, 30) < 225 && (std::min)(r(dbg, 120, 40), r(dbg, 120, 60)) >= 252 && r(dbg, 120, 100) == 255,
			"AO debug view: the occlusion alone, white away from the corner");
		printf("  AO debug, column 32, rows 16..48: "); for (int y = 16; y <= 48; y += 2) printf("%d ", r(dbg, 32, y)); printf("\n");
		check(prog == (GLint)gTerrainProg && act == GL_TEXTURE3 && tex7 == (GLint)sentinel && enables && drawFbo == 0 &&
			vp[0] == 0 && vp[2] == 128 && vp[3] == 128 && usedOnce,
			"AO: program, texture unit, binding, enables, framebuffer and viewport restored; the projection used once");
		// Sun shadows: the same scene with the sun low behind the wall (toward it: up 0.5, away 1). The floor in front of
		// the wall falls in its shadow; the open floor beside it stays lit. No map sun, no shadow.
		static uint8_t sunOff[128 * 128 * 4], sunOn[128 * 128 * 4], noSun[128 * 128 * 4];
		static const float awayFromSun[3] = { 0.0f, -0.4472136f, 0.8944272f };
		static const char shadowsOn = 1;
		const float* dirWas = gPlanetShadowDir;
		const char* shadowsWas = gPlanetShadows;
		for (int i = 0; i < 9; ++i) gViewRot[i] = i % 4 == 0 ? 1.0f : 0.0f;
		gSunShadow = 0.5f;
		scene(); applyFxaa(0, 0, 128, 128); glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, noSun);
		gPlanetShadowDir = awayFromSun; gPlanetShadows = &shadowsOn;
		scene(); applyFxaa(0, 0, 128, 128); glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, sunOn);
		gSunShadow = 0.0f;
		scene(); glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, sunOff);
		gPlanetShadowDir = dirWas; gPlanetShadows = shadowsWas;
		glDisable(GL_DEPTH_TEST);
		// Column 32 rows 8 and 16: floor 0.8 and 0.5 m in front of the wall; column 120 row 40: open floor.
		printf("  sun shadows: floor before the wall %d %d (lit %d %d), open floor %d (lit %d), no map sun %d\n",
			r(sunOn, 32, 8), r(sunOn, 32, 16), r(sunOff, 32, 8), r(sunOff, 32, 16), r(sunOn, 120, 40), r(sunOff, 120, 40),
			r(noSun, 32, 16));
		check(r(sunOn, 32, 8) <= r(sunOff, 32, 8) * 60 / 100 && r(sunOn, 32, 16) <= r(sunOff, 32, 16) * 60 / 100,
			"Sun shadows: the floor in front of the wall, seen from the sun's far side, is shaded");
		check(r(sunOn, 120, 40) >= r(sunOff, 120, 40) - 3 && r(noSun, 32, 16) >= r(sunOff, 32, 16) - 3,
			"Sun shadows: the open floor stays lit; with no map sun nothing is shaded");
		gFxaa = fxaaWas; gSharpen = sharpenWas; gBloom = bloomWas;
	}

	// Colour grade: a dark and a bright half. The tone curve darkens the dark one and brightens the bright one with their
	// hue kept; an identity table changes nothing; an inverting table inverts, and at strength 0.5 lands half way. Alpha
	// and the units 6 and 7 bindings are kept; with the curve at 0 and no table the frame is untouched.
	{
		const bool fxaaWas = gFxaa;
		const float sharpenWas = gSharpen, bloomWas = gBloom;
		gFxaa = false; gSharpen = 0.0f; gBloom = 0.0f; gAo = 0.0f; gAoDebug = 0;
		if (glfn.glUseProgram) glfn.glUseProgram(0);
		glViewport(0, 0, 128, 128);
		glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST);
		auto scene = [&]() {
			glEnable(GL_SCISSOR_TEST);
			glScissor(0, 0, 64, 128); glClearColor(0.2f, 0.1f, 0.05f, 0.5f); glClear(GL_COLOR_BUFFER_BIT);
			glScissor(64, 0, 64, 128); glClearColor(0.8f, 0.6f, 0.5f, 1.0f); glClear(GL_COLOR_BUFFER_BIT);
			glDisable(GL_SCISSOR_TEST);
		};
		auto lutOf = [&](bool invert) {
			gLutN = 16;
			gLutRgba.assign(256 * 16 * 4, 255);
			for (int g = 0; g < 16; ++g)
				for (int b = 0; b < 16; ++b)
					for (int r = 0; r < 16; ++r) {
						uint8_t* px = &gLutRgba[((size_t)g * 256 + b * 16 + r) * 4];
						const int c[3] = { r * 17, g * 17, b * 17 };
						for (int k = 0; k < 3; ++k) px[k] = (uint8_t)(invert ? 255 - c[k] : c[k]);
					}
			gLutDirty = true;
		};
		static uint8_t base[128 * 128 * 4], px[128 * 128 * 4];
		auto run = [&](uint8_t* out) { scene(); applyFxaa(0, 0, 128, 128); glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, out); };
		auto at = [](const uint8_t* p, int x, int c) { return (int)p[(64 * 128 + x) * 4 + c]; };
		gToneCurve = 0.0f; gGrade = 0;
		run(base);
		run(px);
		const bool offSame = memcmp(base, px, sizeof(px)) == 0;
		gToneCurve = 1.0f;
		run(px);
		const int dk[3] = { at(px, 10, 0), at(px, 10, 1), at(px, 10, 2) }, br[3] = { at(px, 100, 0), at(px, 100, 1), at(px, 100, 2) };
		const bool curve = dk[0] < at(base, 10, 0) - 5 && br[0] > at(base, 100, 0) + 5 &&
			abs(dk[0] * at(base, 10, 1) - dk[1] * at(base, 10, 0)) <= 2 * (dk[0] + at(base, 10, 0)) &&
			abs(br[0] * at(base, 100, 1) - br[1] * at(base, 100, 0)) <= 2 * (br[0] + at(base, 100, 0));
		gToneCurve = 0.0f;
		gGrade = 1; gGradeStrength = 1.0f;
		lutOf(false);
		// sentinels on units 6 and 7
		const GLuint s6 = 0x5454FFF2u, s7 = 0x5454FFF3u;
		const uint8_t one[4] = { 1, 2, 3, 4 };
		glfn.glActiveTexture(GL_TEXTURE6); glBindTexture(GL_TEXTURE_2D, s6);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, one);
		glfn.glActiveTexture(GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D, s7);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, one);
		glfn.glActiveTexture(GL_TEXTURE2);
		while (glGetError() != GL_NO_ERROR) {}
		run(px);
		const GLenum err = glGetError();
		GLint act = 0, t6 = 0, t7 = 0;
		glGetIntegerv(GL_ACTIVE_TEXTURE, &act);
		glfn.glActiveTexture(GL_TEXTURE6); glGetIntegerv(GL_TEXTURE_BINDING_2D, &t6);
		glfn.glActiveTexture(GL_TEXTURE7); glGetIntegerv(GL_TEXTURE_BINDING_2D, &t7);
		glfn.glActiveTexture(GL_TEXTURE0);
		int idDiff = 0;
		bool alphaSame = true;
		for (int i = 0; i < 128 * 128 * 4; ++i)
			if (i % 4 == 3) alphaSame = alphaSame && px[i] == base[i];
			else idDiff = (std::max)(idDiff, abs((int)px[i] - (int)base[i]));
		lutOf(true);
		run(px);
		const int inv[2] = { at(px, 10, 0), at(px, 100, 1) };
		gGradeStrength = 0.5f;
		run(px);
		const int half[2] = { at(px, 10, 0), at(px, 100, 1) };
		gGrade = 0; gGradeStrength = 1.0f; gLutN = 0; gLutRgba.clear();
		glDeleteTextures(1, &s6); glDeleteTextures(1, &s7);
		printf("  grade: curve dark %d,%d,%d (was %d,%d,%d) bright %d,%d,%d (was %d,%d,%d); identity max change %d; inverted %d %d "
			"(was %d %d); half %d %d\n", dk[0], dk[1], dk[2], at(base, 10, 0), at(base, 10, 1), at(base, 10, 2), br[0], br[1], br[2],
			at(base, 100, 0), at(base, 100, 1), at(base, 100, 2), idDiff, inv[0], inv[1], at(base, 10, 0), at(base, 100, 1), half[0], half[1]);
		check(gGradeProg != 0 && err == GL_NO_ERROR && offSame, "Grade: shader builds, no GL error; with nothing on the frame is untouched");
		check(curve, "Grade: the tone curve darkens dark and brightens bright, hue kept");
		check(idDiff <= 2 && alphaSame, "Grade: an identity table changes nothing, alpha kept");
		check(abs(inv[0] - (255 - at(base, 10, 0))) <= 3 && abs(inv[1] - (255 - at(base, 100, 1))) <= 3 &&
			abs(half[0] - 128) <= 3 && abs(half[1] - 128) <= 3, "Grade: an inverting table inverts; strength 0.5 mixes half");
		check(act == GL_TEXTURE2 && t6 == (GLint)s6 && t7 == (GLint)s7, "Grade: active unit and units 6 and 7 bindings restored");
		gFxaa = fxaaWas; gSharpen = sharpenWas; gBloom = bloomWas;
	}

	// Terrain drop: ground rising through a building floor as at the Raindance bridge's south end (measured from the map:
	// up to 14 cm over a shallow patch), drawn the way 1.40 draws them (camera matrix loaded, terrain in grid coordinates
	// under a large transform, floor in local coordinates under its own; terrain first, both LEQUAL). The ground is a
	// ridge 14 cm above the floor along one grid line, falling to 14 cm below it one square away, its heights moving up to
	// 5 mm a frame as 1.40's level of detail moves them, while the view turns 0.02 degrees a frame at about the game's
	// pixel size. The old 1 cm drop still lets it through; the default never does. Matrices are restored after.
	{
		if (glfn.glUseProgram) glfn.glUseProgram(0);
		for (int u = 7; u >= 0; --u) { glfn.glActiveTexture(GL_TEXTURE0 + u); glDisable(GL_TEXTURE_2D); }
		glDisable(GL_BLEND); glDisable(GL_LIGHTING); glDisable(GL_FOG); glDisable(GL_CULL_FACE); glDisable(GL_ALPHA_TEST);
		glDisable(GL_POLYGON_OFFSET_FILL);
		glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE);
		glViewport(0, 0, 128, 128);
		const double eyeXY[2] = { -256.5011, 266.5118 }, ground = 69.85; // camera from the Raindance log, 1.81 m up
		const float terrainMat[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -2700, -2700, 0, 1 }; // grid = world + 2700
		const float objMat[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -250.25f, 262.75f, 60.0f, 1 };
		std::vector<uint8_t> img(128 * 128 * 4);
		// Pixels of ground showing through the floor: per frame at most, and how many change from frame to frame.
		auto shows = [&](double dist, double height, float dropBy, int& changed) {
			gTerrainDrop = dropBy;
			const double eye[3] = { eyeXY[0], eyeXY[1], ground + height };
			std::vector<uint8_t> last;
			int worst = 0;
			changed = 0;
			for (int f = 0; f < 30; ++f) {
				const double yaw = (40.0 + 0.02 * f) * 3.14159265358979 / 180.0;
				const double tx = eye[0] + dist * cos(yaw), ty = eye[1] + dist * sin(yaw);
				double fw[3] = { tx - eye[0], ty - eye[1], ground - eye[2] };
				const double fl = sqrt(fw[0] * fw[0] + fw[1] * fw[1] + fw[2] * fw[2]);
				for (double& c : fw) c /= fl;
				double rt[3] = { fw[1], -fw[0], 0 }; // forward x up(0,0,1)
				const double rl = sqrt(rt[0] * rt[0] + rt[1] * rt[1]);
				rt[0] /= rl; rt[1] /= rl;
				const double up[3] = { rt[1] * fw[2] - rt[2] * fw[1], rt[2] * fw[0] - rt[0] * fw[2], rt[0] * fw[1] - rt[1] * fw[0] };
				float view[16] = {};
				for (int i = 0; i < 3; ++i) { view[i * 4 + 0] = (float)rt[i]; view[i * 4 + 1] = (float)up[i]; view[i * 4 + 2] = (float)-fw[i]; }
				view[12] = (float)-(rt[0] * eye[0] + rt[1] * eye[1] + rt[2] * eye[2]);
				view[13] = (float)-(up[0] * eye[0] + up[1] * eye[1] + up[2] * eye[2]);
				view[14] = (float)(fw[0] * eye[0] + fw[1] * eye[1] + fw[2] * eye[2]);
				view[15] = 1.0f;
				glMatrixMode(GL_PROJECTION);
				glLoadIdentity();
				const double w = 0.1 * tan(3.0 * 3.14159265358979 / 180.0); // 6 degrees over 128 px: 1920 px over 90
				glFrustum(-w, w, -w, w, 0.1, 1273.03);
				glMatrixMode(GL_MODELVIEW);
				glLoadMatrixf(view);
				glClearColor(0, 0, 0, 1);
				glClearDepth(1.0);
				glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
				{
					TerrainDrop drop(true);
					glPushMatrix();
					glMultMatrixf(terrainMat);
					glColor3ub(255, 0, 0);
					const float gx = (float)(floor((tx + 2700.0) / 8.0) * 8.0), gy = (float)(floor((ty + 2700.0) / 8.0) * 8.0);
					glBegin(GL_TRIANGLES);
					// Ridge along the target's grid line: +14 cm there, -14 cm one square away, moving up to 5 mm a frame.
					auto hz = [&](int i, int j) {
						return (float)(ground + (i == 0 ? 0.14 : -0.14 * abs(i)) + 0.005 * sin(f * 1.7 + i * 0.3 + j * 0.7));
					};
					for (int i = -50; i < 50; ++i)
						for (int j = -50; j < 50; ++j) {
							const float x0 = gx + 8.0f * i, y0 = gy + 8.0f * j, x1 = x0 + 8.0f, y1 = y0 + 8.0f;
							const float z00 = hz(i, j), z10 = hz(i + 1, j), z11 = hz(i + 1, j + 1), z01 = hz(i, j + 1);
							glVertex3f(x0, y0, z00); glVertex3f(x1, y0, z10); glVertex3f(x1, y1, z11);
							glVertex3f(x0, y0, z00); glVertex3f(x1, y1, z11); glVertex3f(x0, y1, z01);
						}
					glEnd();
					glPopMatrix();
				}
				glPushMatrix();
				glMultMatrixf(objMat);
				glColor3ub(0, 255, 0);
				const float lx = (float)(tx + 250.25), ly = (float)(ty - 262.75), lz = (float)(ground - 60.0);
				glBegin(GL_TRIANGLES);
				for (int i = -25; i < 25; ++i) // 16 m squares, the size of the bridge deck's own polygons
					for (int j = -25; j < 25; ++j) {
						// Each corner from its own index, so neighbouring squares share exact vertices and leave no cracks.
						const float x0 = lx + 16.0f * i, y0 = ly + 16.0f * j, x1 = lx + 16.0f * (i + 1), y1 = ly + 16.0f * (j + 1);
						glVertex3f(x0, y0, lz); glVertex3f(x1, y0, lz); glVertex3f(x1, y1, lz);
						glVertex3f(x0, y0, lz); glVertex3f(x1, y1, lz); glVertex3f(x0, y1, lz);
					}
				glEnd();
				glPopMatrix();
				glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, img.data());
				int red = 0;
				for (int i = 0; i < 128 * 128; ++i) red += img[i * 4] > 128;
				worst = (std::max)(worst, red);
				if (!last.empty())
					for (int i = 0; i < 128 * 128; ++i) changed += (img[i * 4] > 128) != (last[i * 4] > 128);
				last = img;
			}
			return worst;
		};
		// On foot at the bridge end, then flying high over it, out to the map's visible distance.
		const double views[][2] = { { 1, 1.81 }, { 3, 1.81 }, { 10, 1.81 }, { 40, 1.81 }, { 120, 1.81 },
			{ 150, 80 }, { 300, 80 }, { 450, 150 } };
		int oldShows = 0, dropShows = 0;
		printf("  ground 14 cm through a floor, pixels showing through (most in a frame / changes over 30 frames):\n");
		for (const auto& vw : views) {
			int c0 = 0, c1 = 0, c2 = 0;
			const int s0 = shows(vw[0], vw[1], 0.0f, c0), s1 = shows(vw[0], vw[1], 0.01f, c1),
				s2 = shows(vw[0], vw[1], kTerrainDropDefault, c2);
			printf("    %3.0f m away, %3.0f m up: stock %5d / %6d, 1 cm %5d / %5d, default %5d / %5d\n",
				vw[0], vw[1], s0, c0, s1, c1, s2, c2);
			oldShows += s1;
			dropShows += s2 + c2;
		}
		gTerrainDrop = kTerrainDropDefault;
		GLint mode = 0;
		glGetIntegerv(GL_MATRIX_MODE, &mode);
		GLfloat before[16], after[16], factor = -1, units = -1;
		glPolygonOffset(0.5f, 2.0f);
		glGetFloatv(GL_MODELVIEW_MATRIX, before);
		{ TerrainDrop drop(true); }
		glGetFloatv(GL_MODELVIEW_MATRIX, after);
		glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &factor);
		glGetFloatv(GL_POLYGON_OFFSET_UNITS, &units);
		const bool restored = memcmp(before, after, sizeof(before)) == 0 && mode == GL_MODELVIEW &&
			!glIsEnabled(GL_POLYGON_OFFSET_FILL) && factor == 0.5f && units == 2.0f && gTerrainUnitsNow == 0.0f;
		glPolygonOffset(0.0f, 0.0f);
		glMatrixMode(GL_PROJECTION); glLoadIdentity(); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
		check(oldShows > 0 && dropShows == 0 && restored && glGetError() == GL_NO_ERROR,
			"Terrain drop: ground 14 cm through a building floor shows through at 1 cm, never at the default");
	}

	// Verify M10: ensureGLReady detects destroyed GL objects even when HGLRC handle value is unchanged
	{
		GLuint oldProg = gTerrainProg;
		glfn.glDeleteProgram(oldProg);
		check(ensureGLReady() && gTerrainProg != 0 && glfn.glIsProgram(gTerrainProg),
			"ensureGLReady rebuilds GL resources when handle is reused after context recreation (M10)");
	}

	// Verify H05: gGlFailed latches failure for the current context without retrying
	{
		releaseGLResources();
		gLastContext = wglGetCurrentContext();
		gGlFailed = true;
		check(!ensureGLReady() && !gGlReady && gGlFailed,
			"ensureGLReady latches failed context without retrying every frame (H05)");
		gGlFailed = false;
		gLastContext = NULL;
	}

	// Verify sky lighting from MarmaladeSkies: sunset dims and tints neutral terrain/buildings, night sky stays <= map
	// luminance, Dusk-to-Dawn night map doesn't double-darken or brighten under a day sky, sunDir keeps map's sun when
	// present (falls back to sky when absent), and indoor coloured lamps keep their hue.
	{
		check(ensureGLReady() && gLocSkySunMul >= 0 && gLocSkyAmbMul >= 0 &&
			gLocStructSkySunMul >= 0 && gLocStructSkyAmbMul >= 0,
			"sky lighting uniform locations present in terrain and building programs");

		SkyLightingInfo li = {};
		li.size = sizeof(li);
		li.active = 1;
		li.weight = 1.0f;
		li.hasMapLight = 1;
		li.sunDir[0] = 0.707f; li.sunDir[1] = 0.0f; li.sunDir[2] = 0.707f;
		li.sunColor[0] = 168.0f / 255.0f; li.sunColor[1] = 96.0f / 255.0f; li.sunColor[2] = 36.0f / 255.0f;
		li.ambientColor[0] = 42.0f / 255.0f; li.ambientColor[1] = 22.0f / 255.0f; li.ambientColor[2] = 14.0f / 255.0f;
		li.mapSunColor[0] = li.mapSunColor[1] = li.mapSunColor[2] = 0.69f;
		li.mapAmbientColor[0] = li.mapAmbientColor[1] = li.mapAmbientColor[2] = 0.20f;
		applySkyLightingInfo(li, true);
		const float sunMLum = 0.299f * gSkyLightSunMul[0] + 0.587f * gSkyLightSunMul[1] + 0.114f * gSkyLightSunMul[2];
		const float ambMLum = 0.299f * gSkyLightAmbMul[0] + 0.587f * gSkyLightAmbMul[1] + 0.114f * gSkyLightAmbMul[2];
		check(gSkyLightActive && gSkyLightSunMul[0] > gSkyLightSunMul[2] * 3.0f &&
			sunMLum >= 0.80f - 1e-3f && sunMLum < 1.0f && ambMLum >= 0.80f - 1e-3f && ambMLum < 1.0f,
			"sunset sky warms and dims bright day map luminance (80%-100%)");

		// Night map with bright day sky must never brighten past 1.0 luminance.
		li.sunColor[0] = 184.0f / 255.0f; li.sunColor[1] = 179.0f / 255.0f; li.sunColor[2] = 170.0f / 255.0f;
		li.ambientColor[0] = 54.0f / 255.0f; li.ambientColor[1] = 67.0f / 255.0f; li.ambientColor[2] = 71.0f / 255.0f;
		li.mapSunColor[0] = li.mapSunColor[1] = li.mapSunColor[2] = 0.20f;
		li.mapAmbientColor[0] = li.mapAmbientColor[1] = li.mapAmbientColor[2] = 0.10f;
		applySkyLightingInfo(li, true);
		const float sLum = 0.299f * gSkyLightSunMul[0] + 0.587f * gSkyLightSunMul[1] + 0.114f * gSkyLightSunMul[2];
		const float aLum = 0.299f * gSkyLightAmbMul[0] + 0.587f * gSkyLightAmbMul[1] + 0.114f * gSkyLightAmbMul[2];
		check(sLum <= 1.0001f && aLum <= 1.0001f && sLum >= 0.99f,
			"day sky on night map stays capped at map luminance without double-darkening");

		// Sun direction fallback: map's Planet sun wins; sky sun used when no Planet sun; SetSunDir overrides both.
		static float testPlanet[3] = { 0.0f, -1.0f, 0.0f };
		static char testHasPlanet = 1;
		const float* prevPD = gPlanetShadowDir;
		const char* prevPS = gPlanetShadows;
		gPlanetShadowDir = testPlanet; gPlanetShadows = &testHasPlanet;
		gCustomSunDirSet = false;
		float eff[3]; bool real = false;
		pickEffectiveSunDir(eff, real);
		check(real && fabsf(eff[1] - 1.0f) < 1e-4f, "effective sun keeps map Planet sun when present");
		testHasPlanet = 0;
		pickEffectiveSunDir(eff, real);
		check(!real && fabsf(eff[0] - 0.707f) < 1e-3f, "effective sun falls back to sky sun without Planet sun");
		const char* sdArgs[] = { "SetSunDir", "0", "0", "1" };
		cmdSetSunDir(NULL, 0, 4, sdArgs);
		pickEffectiveSunDir(eff, real);
		check(!real && fabsf(eff[2] - 1.0f) < 1e-4f, "explicit SetSunDir overrides both map and sky sun");
		const char* sdReset[] = { "SetSunDir", "map" };
		cmdSetSunDir(NULL, 0, 2, sdReset);
		gPlanetShadowDir = prevPD; gPlanetShadows = prevPS;

		// Building shader smoke: unswapped white wall under sunset multiplier turns warm, while saturated cyan lamp stays close.
		li.sunColor[0] = 168.0f / 255.0f; li.sunColor[1] = 96.0f / 255.0f; li.sunColor[2] = 36.0f / 255.0f;
		li.ambientColor[0] = 42.0f / 255.0f; li.ambientColor[1] = 22.0f / 255.0f; li.ambientColor[2] = 14.0f / 255.0f;
		li.mapSunColor[0] = li.mapSunColor[1] = li.mapSunColor[2] = 0.69f;
		li.mapAmbientColor[0] = li.mapAmbientColor[1] = li.mapAmbientColor[2] = 0.20f;
		applySkyLightingInfo(li, true);
		char surf[0x40] = {};
		float* fog = (float*)(surf + 0x28);
		fog[0] = 1000.0f; fog[1] = 2000.0f; fog[2] = 0.5f; fog[3] = 0.5f; fog[4] = 0.5f;
		const unsigned char white[4] = { 255, 255, 255, 255 };
		const unsigned char cyan[4] = { 20, 230, 255, 255 };
		GLuint tBase = 0, tLight = 0;
		glGenTextures(1, &tBase); glGenTextures(1, &tLight);
		glfn.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, tBase);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glfn.glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, tLight);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
		glViewport(0, 0, 64, 64);
		glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, 64, 0, 64, -1, 1);
		glMatrixMode(GL_MODELVIEW); glLoadIdentity();
		auto renderWall = [&](unsigned char pxOut[3]) {
			glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
			StructFogState st;
			const bool ok = beginStructureFog(surf, st, false, false);
			if (ok) {
				glBegin(GL_QUADS);
				glTexCoord2f(0, 0); glVertex3f(0, 0, 0);
				glTexCoord2f(1, 0); glVertex3f(64, 0, 0);
				glTexCoord2f(1, 1); glVertex3f(64, 64, 0);
				glTexCoord2f(0, 1); glVertex3f(0, 64, 0);
				glEnd();
				endStructureFog(st);
			}
			unsigned char rgba[4] = {};
			glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
			pxOut[0] = rgba[0]; pxOut[1] = rgba[1]; pxOut[2] = rgba[2];
			return ok;
		};
		unsigned char sunPx[3] = {}, lampPx[3] = {}, mapPx[3] = {};
		const bool okSun = renderWall(sunPx);
		glfn.glActiveTexture(GL_TEXTURE1);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, cyan);
		const bool okLamp = renderWall(lampPx);
		applySkyLightingInfo(SkyLightingInfo{}, false);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
		const bool okOff = renderWall(mapPx);
		applySkyLightingInfo(li, true);
		glfn.glActiveTexture(GL_TEXTURE0); glDeleteTextures(1, &tBase); glDeleteTextures(1, &tLight);
		check(okSun && okLamp && !okOff && sunPx[0] > sunPx[2] * 3 && lampPx[2] > 170,
			"building shader takes sunset tint on neutral walls, keeps saturated cyan lamp, and skips when inactive");

		// Review check 1: night sky multiplier stays within 80%-100% of map luminance (alienight & lushsky_night & nitesky).
		{
			li.mapSunColor[0] = li.mapSunColor[1] = li.mapSunColor[2] = 0.69f;
			li.mapAmbientColor[0] = li.mapAmbientColor[1] = li.mapAmbientColor[2] = 0.20f;
			li.sunColor[0] = 64.0f / 255.0f; li.sunColor[1] = 60.0f / 255.0f; li.sunColor[2] = 54.0f / 255.0f;
			li.ambientColor[0] = 24.0f / 255.0f; li.ambientColor[1] = 26.0f / 255.0f; li.ambientColor[2] = 30.0f / 255.0f;
			applySkyLightingInfo(li, true);
			const float anSLum = 0.299f * gSkyLightSunMul[0] + 0.587f * gSkyLightSunMul[1] + 0.114f * gSkyLightSunMul[2];
			const float anALum = 0.299f * gSkyLightAmbMul[0] + 0.587f * gSkyLightAmbMul[1] + 0.114f * gSkyLightAmbMul[2];
			li.sunColor[0] = 189.0f / 255.0f; li.sunColor[1] = 76.0f / 255.0f; li.sunColor[2] = 51.0f / 255.0f;
			li.ambientColor[0] = 38.0f / 255.0f; li.ambientColor[1] = 14.0f / 255.0f; li.ambientColor[2] = 10.0f / 255.0f;
			applySkyLightingInfo(li, true);
			const float nsSLum = 0.299f * gSkyLightSunMul[0] + 0.587f * gSkyLightSunMul[1] + 0.114f * gSkyLightSunMul[2];
			const float nsALum = 0.299f * gSkyLightAmbMul[0] + 0.587f * gSkyLightAmbMul[1] + 0.114f * gSkyLightAmbMul[2];
			printf("  night mul lum: alienight sun=%.3f amb=%.3f | nitesky sun=%.3f amb=%.3f\n",
				anSLum, anALum, nsSLum, nsALum);
			check(anSLum >= 0.80f - 1e-3f && anSLum <= 1.0f + 1e-3f &&
				anALum >= 0.80f - 1e-3f && anALum <= 1.0f + 1e-3f &&
				nsSLum >= 0.80f - 1e-3f && nsSLum <= 1.0f + 1e-3f &&
				nsALum >= 0.80f - 1e-3f && nsALum <= 1.0f + 1e-3f,
				"night sky multipliers stay within 80%-100% of map luminance");
		}

		// Review check 2: indoor neutral lightmap under night skies keeps brightness ~1.0 (tint only).
		{
			li.mapSunColor[0] = li.mapSunColor[1] = li.mapSunColor[2] = 0.69f;
			li.mapAmbientColor[0] = li.mapAmbientColor[1] = li.mapAmbientColor[2] = 0.20f;
			li.sunColor[0] = 64.0f / 255.0f; li.sunColor[1] = 60.0f / 255.0f; li.sunColor[2] = 54.0f / 255.0f;
			li.ambientColor[0] = 24.0f / 255.0f; li.ambientColor[1] = 26.0f / 255.0f; li.ambientColor[2] = 30.0f / 255.0f;
			applySkyLightingInfo(li, true);
			const unsigned char midGrey[4] = { 128, 128, 128, 255 };
			const unsigned char fullWhite[4] = { 255, 255, 255, 255 };
			GLuint tb = 0, tl = 0;
			glGenTextures(1, &tb); glGenTextures(1, &tl);
			glfn.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, tb);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, midGrey);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glfn.glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, tl);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, fullWhite);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			unsigned char anPx[3] = {}, lnPx[3] = {};
			renderWall(anPx);
			li.sunColor[0] = 168.0f / 255.0f; li.sunColor[1] = 96.0f / 255.0f; li.sunColor[2] = 36.0f / 255.0f;
			li.ambientColor[0] = 42.0f / 255.0f; li.ambientColor[1] = 22.0f / 255.0f; li.ambientColor[2] = 14.0f / 255.0f;
			applySkyLightingInfo(li, true);
			renderWall(lnPx);
			glfn.glActiveTexture(GL_TEXTURE0); glDeleteTextures(1, &tb); glDeleteTextures(1, &tl);
			const float anLum = (0.299f * anPx[0] + 0.587f * anPx[1] + 0.114f * anPx[2]) / 128.0f;
			const float lnLum = (0.299f * lnPx[0] + 0.587f * lnPx[1] + 0.114f * lnPx[2]) / 128.0f;
			printf("  indoor tint-only lum ratio: alienight=%.3f (%u,%u,%u) lushsky_night=%.3f (%u,%u,%u)\n",
				anLum, anPx[0], anPx[1], anPx[2], lnLum, lnPx[0], lnPx[1], lnPx[2]);
			check(anLum >= 0.96f && anLum <= 1.04f && lnLum >= 0.96f && lnLum <= 1.04f,
				"building shader applies sky tint only without dimming indoor white lamps");
		}
		applySkyLightingInfo(SkyLightingInfo{}, false);
	}

	// Verify height-grid hill shadows: ridge casts shadow on leeward side, wraps across border, clears overhead,
	// builds quickly, and shader uniforms exist.
	{
		check(ensureGLReady() && gLocHillShadowTex >= 0 && gLocHasHillShadow >= 0 && gLocHillShadow >= 0,
			"hill shadow uniform locations present in terrain program");
		std::vector<float> h(257 * 257, 0.0f);
		for (int y = 0; y < 257; ++y)
			for (int x = 120; x <= 128; ++x)
				h[y * 257 + x] = 100.0f;
		std::vector<uint8_t> sh;
		const float sunPosX[3] = { 0.894427f, 0.0f, 0.447214f }; // slope 0.5 -> 100 m ridge casts ~200 m (25 sq at 8 m)
		const float sunNegX[3] = { -0.894427f, 0.0f, 0.447214f };
		const float sunTop[3] = { 0.0f, 0.0f, 1.0f };
		LARGE_INTEGER t0, t1, fq;
		QueryPerformanceFrequency(&fq);
		QueryPerformanceCounter(&t0);
		buildHillShadows(h.data(), 8.0f, true, sunPosX, sh);
		QueryPerformanceCounter(&t1);
		const double ms = fq.QuadPart > 0 ? (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)fq.QuadPart : 0.0;
		// 512x512 samples at grid (sx * 0.5): x=140->sx=280 (sunward), x=110->sx=220 (10 sq leeward), x=40->sx=80 (far lit)
		const uint8_t vLitPos = sh[256 * kHillShadowSize + 280];
		const uint8_t vShadPos = sh[256 * kHillShadowSize + 220];
		const uint8_t vFarPos = sh[256 * kHillShadowSize + 80];
		buildHillShadows(h.data(), 8.0f, true, sunNegX, sh);
		const uint8_t vShadNeg = sh[256 * kHillShadowSize + 280];
		const uint8_t vLitNeg = sh[256 * kHillShadowSize + 220];
		buildHillShadows(h.data(), 8.0f, true, sunTop, sh);
		const uint8_t vTop = sh[256 * kHillShadowSize + 220];
		// Wrap test: ridge at x=2..6 casts shadow onto x=250 (sx=500) with sun from +X.
		std::fill(h.begin(), h.end(), 0.0f);
		for (int y = 0; y < 257; ++y)
			for (int x = 2; x <= 6; ++x)
				h[y * 257 + x] = 100.0f;
		buildHillShadows(h.data(), 8.0f, true, sunPosX, sh);
		const uint8_t vWrap = sh[256 * kHillShadowSize + 500];
		printf("  hill shadows: build=%.1fms | +X lit=%u shad=%u far=%u | -X lit=%u shad=%u | top=%u | wrap=%u\n",
			ms, vLitPos, vShadPos, vFarPos, vLitNeg, vShadNeg, vTop, vWrap);
		check(vLitPos > 240 && vShadPos < 30 && vFarPos > 240 && vLitNeg > 240 && vShadNeg < 30 &&
			vTop == 255 && vWrap < 30,
			"hill shadows match sun direction, clear when overhead, and wrap across map border");

		// Review check 4: hill shadows default to 0.3 (and reset to 0.3), and only rebuild on map/sq/SetSunDir change.
		{
			resetToDefaults();
			const float defHs = gHillShadow;
			const bool defaultVal = (fabsf(defHs - 0.3f) <= 1e-4f);
			// Simulate built shadow map on current epoch/block/sq; sky-driven sun drift must NOT trigger a rebuild.
			const void* fakeBlock = (const void*)0x1234;
			const void* otherBlock = (const void*)0x5678;
			gHillShadowEpoch = gCacheEpoch;
			gHillShadowBlock = fakeBlock;
			gHillShadowSq = 8;
			gHillShadowSun[0] = 0.0f; gHillShadowSun[1] = 0.0f; gHillShadowSun[2] = 1.0f;
			gHillShadowSunDirty = false;
			const bool noRebuildOnDrift = !hillShadowNeedsRebuild(fakeBlock, 8);
			const bool rebuildOnMap = hillShadowNeedsRebuild(otherBlock, 8);
			const bool rebuildOnSq = hillShadowNeedsRebuild(fakeBlock, 16);
			const char* sdArgs[] = { "SetSunDir", "0", "1", "0" };
			cmdSetSunDir(NULL, 0, 4, sdArgs);
			const bool rebuildOnSunCmd = hillShadowNeedsRebuild(fakeBlock, 8);
			const char* sdReset[] = { "SetSunDir", "map" };
			cmdSetSunDir(NULL, 0, 2, sdReset);
			gHillShadowSunDirty = false;
			gHillShadowEpoch = 0; gHillShadowBlock = NULL; gHillShadowSq = 0;
			printf("  hill shadow default=%.2f noDrift=%d map=%d sq=%d cmd=%d\n",
				defHs, (int)noRebuildOnDrift, (int)rebuildOnMap, (int)rebuildOnSq, (int)rebuildOnSunCmd);
			check(defaultVal && noRebuildOnDrift && rebuildOnMap && rebuildOnSq && rebuildOnSunCmd,
				"hill shadows default to 0.3 and rebuild only on map, square size, or SetSunDir change");
		}
	}

	// Item 3 checks: per-pixel point light mid-triangle, luminance-neutral sky fill, rim default off (and works on),
	// and SetShapeLight(0) / lightMode=2 stock vertex parity.
	{
		check(ensureGLReady() && gLocShapeLightMode >= 0 && gLocShapeLightMask >= 0 &&
			gLocShapeSkyFill >= 0 && gLocShapeSkyAmbTint >= 0 && gLocShapeSpec >= 0 &&
			gLocShapeSkyRefl >= 0 && gLocShapeRim >= 0,
			"GL ready and per-pixel shape light uniforms present");
		glViewport(0, 0, 128, 128);
		glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(-10, 10, -10, 10, -10, 10);
		glMatrixMode(GL_MODELVIEW); glLoadIdentity();
		glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_FOG);
		GLuint tW = 0;
		glGenTextures(1, &tW);
		const unsigned char white[4] = { 255, 255, 255, 255 };
		glfn.glActiveTexture(GL_TEXTURE0); glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, tW);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		glfn.glActiveTexture(GL_TEXTURE1); glDisable(GL_TEXTURE_2D);
		glfn.glActiveTexture(GL_TEXTURE0);
		glEnable(GL_LIGHTING); glEnable(GL_COLOR_MATERIAL);
		glColorMaterial(GL_FRONT, GL_AMBIENT_AND_DIFFUSE);
		glDisable(GL_LIGHT0); glEnable(GL_LIGHT1);
		const GLfloat amb0[4] = { 0.1f, 0.1f, 0.1f, 1.0f };
		glLightModelfv(GL_LIGHT_MODEL_AMBIENT, amb0);
		const GLfloat pPos[4] = { 0.0f, 0.0f, 1.5f, 1.0f };
		const GLfloat pDiff[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
		const GLfloat pAmb[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		glLightfv(GL_LIGHT1, GL_POSITION, pPos);
		glLightfv(GL_LIGHT1, GL_DIFFUSE, pDiff);
		glLightfv(GL_LIGHT1, GL_AMBIENT, pAmb);
		glLightf(GL_LIGHT1, GL_CONSTANT_ATTENUATION, 1.0f);
		glLightf(GL_LIGHT1, GL_LINEAR_ATTENUATION, 0.0f);
		glLightf(GL_LIGHT1, GL_QUADRATIC_ATTENUATION, 0.25f);
		glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
		char surf[0x300] = {};
		float* fog = (float*)(surf + 0x28);
		fog[0] = 1000.0f; fog[1] = 2000.0f; fog[2] = 0.5f; fog[3] = 0.5f; fog[4] = 0.5f;
		*(int*)(surf + 0x23c) = 8;
		*(int*)(surf + 0x284 + 4) = 1;
		// Keep gViewRot = identity (eye up = +Z) and fresh gViewTick.
		memset(gViewRot, 0, sizeof(gViewRot));
		gViewRot[0] = gViewRot[4] = gViewRot[8] = 1.0f;
		QueryPerformanceFrequency(&gSkySnapFreq);
		QueryPerformanceCounter(&gViewTick);

		auto drawQuadAt = [&](int mode, int mask, float nx, float ny, float nz, unsigned char pxC[3], unsigned char pxE[3]) {
			glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
			StructFogState st;
			const bool ok = beginStructureFog(surf, st, false, false, true, false, mode, mask);
			glBegin(GL_QUADS);
			glNormal3f(nx, ny, nz); glTexCoord2f(0, 0); glVertex3f(-10, -10, 0);
			glNormal3f(nx, ny, nz); glTexCoord2f(1, 0); glVertex3f( 10, -10, 0);
			glNormal3f(nx, ny, nz); glTexCoord2f(1, 1); glVertex3f( 10,  10, 0);
			glNormal3f(nx, ny, nz); glTexCoord2f(0, 1); glVertex3f(-10,  10, 0);
			glEnd();
			if (ok) endStructureFog(st);
			unsigned char rgba[4] = {};
			glReadPixels(64, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
			pxC[0] = rgba[0]; pxC[1] = rgba[1]; pxC[2] = rgba[2];
			glReadPixels(2, 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
			pxE[0] = rgba[0]; pxE[1] = rgba[1]; pxE[2] = rgba[2];
			return ok;
		};

		unsigned char pxC[3] = {}, pxE[3] = {}, pxVc[3] = {}, pxVe[3] = {};
		const bool specDefOk = fabsf(gShapeSpec - 1.0f) < 1e-3f;
		gShapeSpec = 0.0f;
		const bool ok = drawQuadAt(1, 2, 0, 0, 1, pxC, pxE);
		drawQuadAt(2, 2, 0, 0, 1, pxVc, pxVe);
		printf("  shape point light mid-quad: ok=%d perPixel=(%u vs corner %u, d=%d) vertex=(%u vs %u)\n",
			(int)ok, pxC[0], pxE[0], (int)pxC[0] - (int)pxE[0], pxVc[0], pxVe[0]);
		check(ok && (int)pxC[0] > (int)pxE[0] + 100 && abs((int)pxVc[0] - (int)pxVe[0]) <= 2,
			"Shape per-pixel light: close point light illuminates mid-triangle far brighter than corners");

		// Specular/metallic sheen: silver plate facing sun+view gains crisp highlight, dark undersuit stays matte,
		// and back-facing surface in shadow gets zero specular.
		{
			glDisable(GL_LIGHT1); glEnable(GL_LIGHT0);
			const GLfloat ambSp[4] = { 0.15f, 0.15f, 0.15f, 1.0f };
			const GLfloat dPos[4] = { 0.0f, 0.0f, 1.0f, 0.0f };
			const GLfloat dDiff[4] = { 0.70f, 0.70f, 0.70f, 1.0f };
			const GLfloat dAmb[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
			glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambSp);
			glLightfv(GL_LIGHT0, GL_POSITION, dPos);
			glLightfv(GL_LIGHT0, GL_DIFFUSE, dDiff);
			glLightfv(GL_LIGHT0, GL_AMBIENT, dAmb);
			glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-1, 1, -1, 1, 1, 100);
			glMatrixMode(GL_MODELVIEW); glLoadIdentity(); glTranslatef(0, 0, -5);
			const unsigned char silver[4] = { 160, 160, 160, 255 };
			const unsigned char redPaint[4] = { 140, 20, 20, 255 };
			const unsigned char dark[4] = { 15, 15, 15, 255 };
			unsigned char s0[3] = {}, s0e[3] = {}, s1[3] = {}, s1e[3] = {};
			unsigned char r0[3] = {}, r0e[3] = {}, r1[3] = {}, r1e[3] = {};
			unsigned char b0[3] = {}, b0e[3] = {}, b1[3] = {}, b1e[3] = {};
			unsigned char d0[3] = {}, d0e[3] = {}, d1[3] = {}, d1e[3] = {};
			glfn.glActiveTexture(GL_TEXTURE0);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, silver);
			gShapeSkyFill = 0.0f; gShapeRim = 0.0f;
			gShapeSpec = 0.0f; drawQuadAt(1, 1, 0, 0, 1, s0, s0e); drawQuadAt(1, 1, 0, 0, -1, b0, b0e);
			gShapeSpec = 1.0f; drawQuadAt(1, 1, 0, 0, 1, s1, s1e); drawQuadAt(1, 1, 0, 0, -1, b1, b1e);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, redPaint);
			gShapeSpec = 0.0f; drawQuadAt(1, 1, 0, 0, 1, r0, r0e);
			gShapeSpec = 1.0f; drawQuadAt(1, 1, 0, 0, 1, r1, r1e);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, dark);
			gShapeSpec = 0.0f; drawQuadAt(1, 1, 0, 0, 1, d0, d0e);
			gShapeSpec = 1.0f; drawQuadAt(1, 1, 0, 0, 1, d1, d1e);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
			glDisable(GL_LIGHT0);
			glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(-10, 10, -10, 10, -10, 10);
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			gShapeSkyFill = 1.0f; gShapeSpec = 1.0f;
			printf("  shape spec (def=%d): silver %u->%u (d=%d) red=(%u,%u,%u)->(%u,%u,%u) back=%u->%u dark=%u->%u\n",
				(int)specDefOk, s0[0], s1[0], (int)s1[0] - (int)s0[0],
				r0[0], r0[1], r0[2], r1[0], r1[1], r1[2], b0[0], b1[0], d0[0], d1[0]);
			check(specDefOk && (int)s1[0] > (int)s0[0] + 50 && (int)r1[0] > (int)r0[0] + 40 &&
				(int)r1[0] > (int)r1[1] + 40 && b1[0] == b0[0] && d1[0] == d0[0],
				"Shape specular: defaults to 1.0, gleams on silver and painted red armor, leaves back and dark undersuit matte");
		}

		// Sky fill luminance neutrality & hemisphere tinting under pure ambient (cool blue sky tint).
		{
			glDisable(GL_LIGHT1);
			const GLfloat ambSky[4] = { 0.40f, 0.40f, 0.40f, 1.0f };
			glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambSky);
			gViewRot[6] = 0.0f; gViewRot[7] = 1.0f; gViewRot[8] = 0.0f; // eye up = +Y
			SkyLightingInfo li = {};
			li.size = sizeof(li); li.active = 1; li.weight = 1.0f; li.hasMapLight = 1;
			li.sunDir[2] = 1.0f;
			li.sunColor[0] = li.sunColor[1] = li.sunColor[2] = 0.7f;
			li.ambientColor[0] = 0.10f; li.ambientColor[1] = 0.25f; li.ambientColor[2] = 0.45f;
			li.mapSunColor[0] = li.mapSunColor[1] = li.mapSunColor[2] = 0.7f;
			li.mapAmbientColor[0] = li.mapAmbientColor[1] = li.mapAmbientColor[2] = 0.25f;
			applySkyLightingInfo(li, true);
			gShapeSkyFill = 1.0f; gShapeSpec = 0.0f; gShapeRim = 0.0f;
			unsigned char upC[3] = {}, upE[3] = {}, dnC[3] = {}, dnE[3] = {}, stC[3] = {}, stE[3] = {};
			unsigned char up2[3] = {}, dn2[3] = {};
			drawQuadAt(1, 0, 0, 1, 0, upC, upE);
			drawQuadAt(1, 0, 0, -1, 0, dnC, dnE);
			drawQuadAt(2, 0, 0, 1, 0, stC, stE);
			gShapeSkyFill = 2.0f;
			drawQuadAt(1, 0, 0, 1, 0, up2, upE);
			drawQuadAt(1, 0, 0, -1, 0, dn2, dnE);
			gShapeSkyFill = 1.0f;
			auto lumOf = [](const unsigned char p[3]) { return 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]; };
			const float lUp = lumOf(upC), lDn = lumOf(dnC), lStock = lumOf(stC);
			const float lMean = 0.5f * (lUp + lDn);
			const float lUp2 = lumOf(up2), lDn2 = lumOf(dn2), lMean2 = 0.5f * (lUp2 + lDn2);
			printf("  shape sky fill: f1 up=(%u,%u,%u %.1f) dn=(%u,%u,%u %.1f) mean=%.1f | f2 up=%.1f dn=%.1f mean=%.1f stock=%.1f\n",
				upC[0], upC[1], upC[2], lUp, dnC[0], dnC[1], dnC[2], lDn, lMean, lUp2, lDn2, lMean2, lStock);
			check(lUp > lDn + 15.0f && upC[2] > upC[0] && fabsf(lMean - lStock) <= 2.5f &&
				(lUp2 - lDn2) > (lUp - lDn) + 15.0f && fabsf(lMean2 - lStock) <= 2.5f,
				"Shape sky fill: top gets sky tint, stronger fill widens contrast while mean luminance matches stock");
			applySkyLightingInfo(SkyLightingInfo{}, false);
		}

		// Rim light: default off (0.0), and brightens grazing normal when turned on.
		{
			resetToDefaults();
			const bool defOff = (gShapeRim == 0.0f && gShapeLight && fabsf(gShapeSkyFill - 1.0f) < 1e-4f);
			gViewRot[6] = 0.0f; gViewRot[7] = 1.0f; gViewRot[8] = 0.0f;
			const GLfloat ambRim[4] = { 0.30f, 0.30f, 0.30f, 1.0f };
			glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambRim);
			unsigned char r0[3] = {}, r0e[3] = {}, r1[3] = {}, r1e[3] = {};
			glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-1, 1, -1, 1, 1, 100);
			glMatrixMode(GL_MODELVIEW); glLoadIdentity(); glTranslatef(0, 0, -5);
			gShapeRim = 0.0f;
			drawQuadAt(1, 0, 1, 0, 0.05f, r0, r0e); // grazing normal perpendicular to view -Z
			gShapeRim = 1.0f;
			drawQuadAt(1, 0, 1, 0, 0.05f, r1, r1e);
			gShapeRim = 0.0f;
			printf("  shape rim: defaultOff=%d off=%u on=%u\n", (int)defOff, r0[0], r1[0]);
			check(defOff && (int)r1[0] > (int)r0[0] + 25 && glGetError() == GL_NO_ERROR,
				"Shape rim light: off by default and brightens grazing edges when enabled");
		}
		glDisable(GL_LIGHT1); glDisable(GL_COLOR_MATERIAL); glDisable(GL_LIGHTING);
		glDeleteTextures(1, &tW);
		gViewTick.QuadPart = 0;
	}

	// Soft particles: alpha-blended smoke & additive blasts fade smoothly into a sloped floor,
	// leave open-air particles untouched, skip opaque depth-write draws, and restore GL state.
	{
		check(gSoftFxProg != 0 && gLocSoftDepth >= 0 && gLocSoftProjZ >= 0 && gLocSoftDist >= 0 &&
			fabsf(gSoftParticles - 0.75f) < 1e-4f,
			"Soft particles shader linked, uniforms present, defaults to 0.75 m");
		glViewport(0, 0, 128, 128);
		glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-1, 1, -1, 1, 1, 100);
		glMatrixMode(GL_MODELVIEW); glLoadIdentity();
		GLuint tWhite = 0;
		glGenTextures(1, &tWhite);
		glfn.glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, tWhite);
		const unsigned char pxWhite[4] = { 255, 255, 255, 255 };
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, pxWhite);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glEnable(GL_TEXTURE_2D);
		glEnable(GL_DEPTH_TEST);
		glDepthFunc(GL_LESS);
		glDisable(GL_LIGHTING);
		glDisable(GL_FOG);
		glDisable(GL_ALPHA_TEST);

		// Draw a dark blue-gray wall sloping from z=-4 (bottom y=-2) to z=-7 (top y=+2), covering full view.
		auto drawScene = [&]() {
			glClearColor(0.05f, 0.05f, 0.10f, 1.0f);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glDisable(GL_BLEND);
			glDepthMask(GL_TRUE);
			glColor4f(0.15f, 0.15f, 0.25f, 1.0f);
			glBegin(GL_QUADS);
			glTexCoord2f(0, 0); glVertex3f(-10, -5, -4.0f);
			glTexCoord2f(1, 0); glVertex3f( 10, -5, -4.0f);
			glTexCoord2f(1, 1); glVertex3f( 10,  5, -7.0f);
			glTexCoord2f(0, 1); glVertex3f(-10,  5, -7.0f);
			glEnd();
		};
		// Flat vertical smoke/blast billboard at z=-5.0 (intersects the sloped wall at y = -1.667,
		// so just above intersection dScene-dFrag is tiny, higher up dScene-dFrag > 1.0 m).
		auto drawBillboard = [&](bool soft, GLenum srcB, GLenum dstB, bool keepDepthWrite, unsigned char out[3][3]) {
			drawScene();
			glEnable(GL_BLEND);
			glBlendFunc(srcB, dstB);
			glDepthMask(keepDepthWrite ? GL_TRUE : GL_FALSE);
			gFxDepthValid = false;
			glfn.glActiveTexture(GL_TEXTURE6);
			GLuint dummyTex = tWhite;
			glBindTexture(GL_TEXTURE_2D, dummyTex);
			glfn.glActiveTexture(GL_TEXTURE0);
			SoftFxState st;
			const bool on = soft && beginSoftFx(st);
			glColor4f(0.9f, 0.9f, 0.9f, 0.8f);
			glBegin(GL_QUADS);
			glTexCoord2f(0, 0); glVertex3f(-10, -5, -5.0f);
			glTexCoord2f(1, 0); glVertex3f( 10, -5, -5.0f);
			glTexCoord2f(1, 1); glVertex3f( 10,  5, -5.0f);
			glTexCoord2f(0, 1); glVertex3f(-10,  5, -5.0f);
			glEnd();
			GLint actAfter = 0, tex6After = 0, progAfter = 0;
			if (on) {
				endSoftFx(st);
				glGetIntegerv(GL_ACTIVE_TEXTURE, &actAfter);
				glGetIntegerv(GL_CURRENT_PROGRAM, &progAfter);
				glfn.glActiveTexture(GL_TEXTURE6);
				glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex6After);
				glfn.glActiveTexture(GL_TEXTURE0);
			}
			glDepthMask(GL_TRUE);
			glDisable(GL_BLEND);
			// Read 3 vertical samples: near intersection, mid, far from wall (wall depth ~ -5.05, -5.5, -6.5).
			// At z=-5.0, screen y_ndc = y / 5: intersection y=-1.667 -> y_ndc=-0.333 -> py=42.7.
			// So py=44 (tiny gap ~0.1m), py=52 (~0.6m), py=80 (~2m).
			glReadPixels(64, 44, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, out[0]);
			glReadPixels(64, 52, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, out[1]);
			glReadPixels(64, 80, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, out[2]);
			return !on || (actAfter == GL_TEXTURE0 && progAfter == 0 && (GLuint)tex6After == dummyTex);
		};

		gSoftParticles = 0.75f;
		unsigned char aOff[3][3] = {}, aOn[3][3] = {};
		drawBillboard(false, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, false, aOff);
		const bool restoredAlpha = drawBillboard(true, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, false, aOn);
		unsigned char add1Off[3][3] = {}, add1On[3][3] = {};
		drawBillboard(false, GL_ONE, GL_ONE, false, add1Off);
		drawBillboard(true, GL_ONE, GL_ONE, false, add1On);
		unsigned char addSOff[3][3] = {}, addSOn[3][3] = {};
		drawBillboard(false, GL_SRC_ALPHA, GL_ONE, false, addSOff);
		drawBillboard(true, GL_SRC_ALPHA, GL_ONE, false, addSOn);
		unsigned char dwOn[3][3] = {};
		drawBillboard(true, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, true, dwOn);

		printf("  soft fx alpha: off=(%u,%u,%u) on=(%u,%u,%u) restored=%d\n",
			aOff[0][0], aOff[1][0], aOff[2][0], aOn[0][0], aOn[1][0], aOn[2][0], (int)restoredAlpha);
		printf("  soft fx add(1,1): off=(%u,%u,%u) on=(%u,%u,%u) | add(a,1): off=(%u,%u,%u) on=(%u,%u,%u) | dw=%u\n",
			add1Off[0][0], add1Off[1][0], add1Off[2][0], add1On[0][0], add1On[1][0], add1On[2][0],
			addSOff[0][0], addSOff[1][0], addSOff[2][0], addSOn[0][0], addSOn[1][0], addSOn[2][0], dwOn[0][0]);
		check(restoredAlpha &&
			(int)aOn[0][0] < (int)aOff[0][0] - 80 && (int)aOn[0][0] < (int)aOn[1][0] &&
			(int)aOn[1][0] < (int)aOn[2][0] && abs((int)aOn[2][0] - (int)aOff[2][0]) <= 2,
			"Soft particles alpha: fades smoothly at floor intersection, matches stock in open air, restores GL state");
		check((int)add1On[0][0] < (int)add1Off[0][0] - 80 && abs((int)add1On[2][0] - (int)add1Off[2][0]) <= 2 &&
			(int)addSOn[0][0] < (int)addSOff[0][0] - 80 && abs((int)addSOn[2][0] - (int)addSOff[2][0]) <= 2 &&
			dwOn[0][0] == aOff[0][0] && glGetError() == GL_NO_ERROR,
			"Soft particles additive: fades RGB without dark halo, skips opaque depth-write draws");
		glDeleteTextures(1, &tWhite);
		glfn.glActiveTexture(GL_TEXTURE6); glBindTexture(GL_TEXTURE_2D, 0);
		glfn.glActiveTexture(GL_TEXTURE0);
		gFxDepthValid = false;
	}

	// Sun shafts: default 0.25, off/sunless/behind/offscreen skip cleanly with zero delta,
	// sky vs occluder masking (0.85*visDist cutoff), warm sunset vs day vs dim overcast tint,
	// close-surface fade, bloom-mark alpha preservation, and full GL state restore.
	{
		const char* getArgs[2] = { "Get", "sunshafts" };
		check(fabsf(gSunShafts - 0.25f) < 1e-4f && strcmp(cmdGet(NULL, 0, 2, getArgs), "0.25") == 0,
			"Sun shafts default to 0.25 and Get(sunshafts) reports 0.25");
		{
			std::map<std::string, std::string> kv;
			kv["SunShafts"] = "0.60";
			applyPrefEntries(kv);
			check(fabsf(gSunShafts - 0.60f) < 1e-4f, "SunShafts ini key loads and clamps cleanly");
			resetToDefaults();
			check(fabsf(gSunShafts - 0.25f) < 1e-4f, "resetToDefaults restores SunShafts to 0.25");
		}
		const int W = 128, H = 128;
		GLuint fbo = 0, colTex = 0, depTex = 0, dummy5 = 0, dummy7 = 0;
		glfn.glGenFramebuffers(1, &fbo);
		glGenTextures(1, &colTex); glGenTextures(1, &depTex);
		glGenTextures(1, &dummy5); glGenTextures(1, &dummy7);
		glBindTexture(GL_TEXTURE_2D, colTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glBindTexture(GL_TEXTURE_2D, depTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, W, H, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		GLint prevFbo = 0;
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFbo);
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		const GLenum kDepthAttachment = 0x8D00;
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colTex, 0);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, kDepthAttachment, GL_TEXTURE_2D, depTex, 0);

		const bool oldFxaa = gFxaa, oldCustomSun = gCustomSunDirSet, oldHasHaze = gHasFrameStockHaze, oldHasSkyAvg = gHasSkyAvg;
		const float oldSharp = gSharpen, oldBloom = gBloom, oldAo = gAo, oldShadow = gSunShadow, oldTone = gToneCurve;
		const int oldGrade = gGrade;
		const float oldVis = gLastTrsVisDist;
		const char* oldPlanetShadows = gPlanetShadows;
		const float* oldPlanetShadowDir = gPlanetShadowDir;
		const float oldHaze[3] = { gFrameStockHaze[0], gFrameStockHaze[1], gFrameStockHaze[2] };
		const float oldSkyAvg[3] = { gSkyHorizAvg[0], gSkyHorizAvg[1], gSkyHorizAvg[2] };
		gFxaa = false; gSharpen = 0.0f; gBloom = 0.0f; gAo = 0.0f; gSunShadow = 0.0f; gToneCurve = 0.0f; gGrade = 0;
		gCustomSunDirSet = false;
		gLastTrsVisDist = 300.0f;
		// Projection: 90 deg vertical/horizontal FOV, near=1, far=500 -> perspective matrix.
		float testProj[16] = {};
		const float zn = 1.0f, zf = 500.0f;
		testProj[0] = 1.0f; testProj[5] = 1.0f;
		testProj[10] = -(zf + zn) / (zf - zn); testProj[11] = -1.0f;
		testProj[14] = -2.0f * zf * zn / (zf - zn);
		const GLint testVp[4] = { 0, 0, W, H };
		// Camera looking along world +Y (eye -Z = world +Y, eye +X = world +X, eye +Y = world +Z).
		gViewRot[0] = 1.0f; gViewRot[1] = 0.0f; gViewRot[2] = 0.0f;
		gViewRot[3] = 0.0f; gViewRot[4] = 0.0f; gViewRot[5] = -1.0f;
		gViewRot[6] = 0.0f; gViewRot[7] = 1.0f; gViewRot[8] = 0.0f;
		QueryPerformanceCounter(&gViewTick);

		const char shadowsOn = 1, shadowsOff = 0;
		// Planet::shadowDirection points AWAY from the sun; so sun at world +Y is (0, -1, 0).
		float dirAhead[3] = { 0.0f, -1.0f, 0.0f };
		float dirBehind[3] = { 0.0f, 1.0f, 0.0f };
		float dirOffscreen[3] = { -0.94f, -0.34f, 0.0f }; // ndcX ~= 2.76 >= 2.3
		auto setSky = [&](float sr, float sg, float sb, float hr, float hg, float hb) {
			SkyLightingInfo li = {};
			li.size = sizeof(li); li.active = 1; li.weight = 1.0f; li.hasMapLight = 1;
			li.sunDir[1] = 1.0f;
			li.sunColor[0] = sr; li.sunColor[1] = sg; li.sunColor[2] = sb;
			li.ambientColor[0] = sr * 0.3f; li.ambientColor[1] = sg * 0.3f; li.ambientColor[2] = sb * 0.3f;
			li.mapSunColor[0] = li.mapSunColor[1] = li.mapSunColor[2] = 0.70f;
			li.mapAmbientColor[0] = li.mapAmbientColor[1] = li.mapAmbientColor[2] = 0.20f;
			applySkyLightingInfo(li, true);
			gSkyHorizAvg[0] = hr; gSkyHorizAvg[1] = hg; gSkyHorizAvg[2] = hb; gHasSkyAvg = true;
			gFrameStockHaze[0] = hr; gFrameStockHaze[1] = hg; gFrameStockHaze[2] = hb; gHasFrameStockHaze = true;
		};
		auto drawScene = [&](bool farWallOnly, bool occRightHalf, bool nearLeftStrip) {
			glViewport(0, 0, W, H);
			glMatrixMode(GL_PROJECTION); glLoadMatrixf(testProj);
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			glClearColor(0.25f, 0.25f, 0.25f, 120.0f / 255.0f); // alpha=120 simulates a bloom mark
			glClearDepth(1.0);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glDisable(GL_LIGHTING); glDisable(GL_TEXTURE_2D); glDisable(GL_BLEND);
			glEnable(GL_DEPTH_TEST); glDepthFunc(GL_ALWAYS); glDepthMask(GL_TRUE);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			// Optional wall beyond 0.85 * visDist (at z=-270m, past 255m cutoff).
			if (farWallOnly) {
				glColor4f(0.25f, 0.25f, 0.25f, 120.0f / 255.0f);
				glBegin(GL_QUADS);
				glVertex3f(-270.0f, -270.0f, -270.0f);
				glVertex3f(270.0f, -270.0f, -270.0f);
				glVertex3f(270.0f, 270.0f, -270.0f);
				glVertex3f(-270.0f, 270.0f, -270.0f);
				glEnd();
			}
			// Solid occluder on the right half at z=-20m (well inside 0.85*visDist).
			if (occRightHalf) {
				glColor4f(0.10f, 0.10f, 0.10f, 120.0f / 255.0f);
				glBegin(GL_QUADS);
				glVertex3f(0.0f, -20.0f, -20.0f);
				glVertex3f(20.0f, -20.0f, -20.0f);
				glVertex3f(20.0f, 20.0f, -20.0f);
				glVertex3f(0.0f, 20.0f, -20.0f);
				glEnd();
			}
			// Close wall strip at left-top corner (z=-1.5m) vs distant wall at mid-left (z=-25m).
			if (nearLeftStrip) {
				glColor4f(0.10f, 0.10f, 0.10f, 120.0f / 255.0f);
				glBegin(GL_QUADS);
				glVertex3f(-1.5f, 0.2f, -1.5f);
				glVertex3f(-0.3f, 0.2f, -1.5f);
				glVertex3f(-0.3f, 1.0f, -1.5f);
				glVertex3f(-1.5f, 1.0f, -1.5f);
				glEnd();
				glBegin(GL_QUADS);
				glVertex3f(-25.0f, -16.7f, -25.0f);
				glVertex3f(-5.0f, -16.7f, -25.0f);
				glVertex3f(-5.0f, -3.3f, -25.0f);
				glVertex3f(-25.0f, -3.3f, -25.0f);
				glEnd();
			}
			glDepthMask(GL_FALSE); glDisable(GL_DEPTH_TEST);
		};
		auto runShafts = [&](float strength, bool realSun, const float dir[3], std::vector<unsigned char>& outRgba, bool* stateOk = NULL) {
			gSunShafts = strength;
			gPlanetShadows = realSun ? &shadowsOn : &shadowsOff;
			gPlanetShadowDir = dir;
			memcpy(gAoProj, testProj, sizeof(testProj));
			memcpy(gAoVp, testVp, sizeof(testVp));
			gAoProjValid = true;
			// Dirty GL state beforehand to verify full restore.
			glfn.glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_2D, dummy5);
			glfn.glActiveTexture(GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D, dummy7);
			glfn.glActiveTexture(GL_TEXTURE2);
			glfn.glUseProgram(gShapeProg);
			glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			glColorMask(GL_TRUE, GL_FALSE, GL_TRUE, GL_TRUE);
			applyFxaa(0, 0, W, H);
			if (stateOk) {
				GLint act = 0, prog = 0, tex5 = 0, tex7 = 0, dfbo = 0;
				GLboolean cm[4] = {};
				glGetIntegerv(GL_ACTIVE_TEXTURE, &act);
				glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
				glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &dfbo);
				glGetBooleanv(GL_COLOR_WRITEMASK, cm);
				const GLboolean bl = glIsEnabled(GL_BLEND);
				glfn.glActiveTexture(GL_TEXTURE5); glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex5);
				glfn.glActiveTexture(GL_TEXTURE7); glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex7);
				*stateOk = (act == GL_TEXTURE2 && (GLuint)prog == gShapeProg && (GLuint)dfbo == fbo &&
					bl == GL_TRUE && cm[0] && !cm[1] && cm[2] && cm[3] &&
					(GLuint)tex5 == dummy5 && (GLuint)tex7 == dummy7);
			}
			glfn.glUseProgram(0); glDisable(GL_BLEND); glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			outRgba.resize((size_t)W * H * 4);
			glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, outRgba.data());
		};
		auto pxAt = [&](const std::vector<unsigned char>& b, int x, int y) { return &b[(size_t)(y * W + x) * 4]; };

		std::vector<unsigned char> baseBuf, offBuf, noSunBuf, behindBuf, offscrBuf, dayBuf, farBuf, occBuf, sunsetBuf, nightBuf, nearBuf;
		setSky(184.0f / 255.0f, 179.0f / 255.0f, 170.0f / 255.0f, 192.0f / 255.0f, 214.0f / 255.0f, 212.0f / 255.0f);
		drawScene(false, false, false);
		runShafts(0.0f, true, dirAhead, offBuf);
		const bool offRan = gShaftsLastRan;
		drawScene(false, false, false);
		runShafts(0.25f, false, dirAhead, noSunBuf);
		const bool noSunRan = gShaftsLastRan;
		drawScene(false, false, false);
		runShafts(0.25f, true, dirBehind, behindBuf);
		const bool behindRan = gShaftsLastRan;
		drawScene(false, false, false);
		runShafts(0.25f, true, dirOffscreen, offscrBuf);
		const bool offscrRan = gShaftsLastRan;

		bool stateOk = false;
		drawScene(false, false, false);
		baseBuf.resize((size_t)W * H * 4);
		glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, baseBuf.data());
		runShafts(0.25f, true, dirAhead, dayBuf, &stateOk);
		const bool dayRan = gShaftsLastRan;

		// Far geometry past 0.85 * visDist (270m > 255m) must still read as sky and produce the same shafts.
		drawScene(true, false, false);
		runShafts(0.25f, true, dirAhead, farBuf);
		// Solid right-half occluder at 20m must block rays relative to open left sky.
		drawScene(false, true, false);
		runShafts(0.25f, true, dirAhead, occBuf);
		// Warm sunset sky (stock_lushsky_night) vs dim overcast (stock_alienight).
		setSky(168.0f / 255.0f, 96.0f / 255.0f, 36.0f / 255.0f, 62.0f / 255.0f, 17.0f / 255.0f, 2.0f / 255.0f);
		drawScene(false, false, false);
		runShafts(0.25f, true, dirAhead, sunsetBuf);
		setSky(64.0f / 255.0f, 60.0f / 255.0f, 54.0f / 255.0f, 28.0f / 255.0f, 25.0f / 255.0f, 23.0f / 255.0f);
		drawScene(false, false, false);
		runShafts(0.25f, true, dirAhead, nightBuf);
		// Close wall (1.5m) vs mid wall (25m) fade.
		setSky(184.0f / 255.0f, 179.0f / 255.0f, 170.0f / 255.0f, 192.0f / 255.0f, 214.0f / 255.0f, 212.0f / 255.0f);
		drawScene(false, false, true);
		runShafts(0.60f, true, dirAhead, nearBuf);

		const int dayAdd = (int)pxAt(dayBuf, 64, 64)[0] - (int)pxAt(baseBuf, 64, 64)[0];
		const int farAdd = (int)pxAt(farBuf, 64, 64)[0] - (int)pxAt(baseBuf, 64, 64)[0];
		const int occLeft = (int)pxAt(occBuf, 40, 64)[0] - (int)pxAt(baseBuf, 40, 64)[0];
		const int occRight = (int)pxAt(occBuf, 108, 64)[0] - 26;
		const int sunR = (int)pxAt(sunsetBuf, 64, 64)[0] - (int)pxAt(baseBuf, 64, 64)[0];
		const int sunB = (int)pxAt(sunsetBuf, 64, 64)[2] - (int)pxAt(baseBuf, 64, 64)[2];
		const int nightAdd = (int)pxAt(nightBuf, 64, 64)[0] - (int)pxAt(baseBuf, 64, 64)[0];
		const int nearAdd = (int)pxAt(nearBuf, 40, 96)[0] - 26;
		const int midAdd = (int)pxAt(nearBuf, 40, 32)[0] - 26;
		printf("  sun shafts: day+%d far+%d | occ L+%d R+%d | sunset+(%d,..,%d) night+%d | near+%d mid+%d | alpha=%u state=%d\n",
			dayAdd, farAdd, occLeft, occRight, sunR, sunB, nightAdd, nearAdd, midAdd,
			pxAt(dayBuf, 64, 64)[3], (int)stateOk);
		check(!offRan && !noSunRan && !behindRan && !offscrRan && dayRan &&
			offBuf == baseBuf && noSunBuf == baseBuf && behindBuf == baseBuf && offscrBuf == baseBuf,
			"Sun shafts skip with zero pixel delta when off, sunless, behind camera, or far off-screen");
		check(dayAdd >= 8 && dayAdd <= 24 && abs(farAdd - dayAdd) <= 2,
			"Sun shafts are subtle at default 0.25 and treat geometry past 0.85*visDist as sky");
		check(occLeft > occRight + 4 && occRight <= 2,
			"Sun shafts occlude behind solid foreground geometry while open sky radiates");
		check(sunR > sunB && nightAdd <= dayAdd / 2 && nightAdd >= 1,
			"Sun shafts tint warm under sunset skies and stay dim under dark overcast skies");
		check(nearAdd <= 1 && midAdd > nearAdd + 4,
			"Sun shafts fade out on close surfaces (<2m) to keep weapons and indoor walls clean");
		check(stateOk && pxAt(dayBuf, 64, 64)[3] == 120 && glGetError() == GL_NO_ERROR,
			"Sun shafts restore GL state (active tex, program, FBO, blend, writemask, samplers) and preserve alpha");

		// Restore globals & delete test GL objects.
		gFxaa = oldFxaa; gSharpen = oldSharp; gBloom = oldBloom; gAo = oldAo; gSunShadow = oldShadow;
		gToneCurve = oldTone; gGrade = oldGrade; gSunShafts = 0.25f; gCustomSunDirSet = oldCustomSun;
		gLastTrsVisDist = oldVis; gPlanetShadows = oldPlanetShadows; gPlanetShadowDir = oldPlanetShadowDir;
		gHasFrameStockHaze = oldHasHaze; gHasSkyAvg = oldHasSkyAvg;
		memcpy(gFrameStockHaze, oldHaze, sizeof(oldHaze));
		memcpy(gSkyHorizAvg, oldSkyAvg, sizeof(oldSkyAvg));
		applySkyLightingInfo(SkyLightingInfo{}, false);
		gAoProjValid = false;
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
		glfn.glDeleteFramebuffers(1, &fbo);
		glDeleteTextures(1, &colTex); glDeleteTextures(1, &depTex);
		glDeleteTextures(1, &dummy5); glDeleteTextures(1, &dummy7);
	}

	// Alt-Tab regression: AO, grade, and LUT handles must reset on context recreation (reused HGLRC),
	// otherwise applyFxaa draws dead gAoProg/gAoFbo/gGradeProg and unallocated TEX_ID_LUT -> black screen.
	{
		check(ensureGLReady(), "Alt-Tab test GL ready");
		const int W = 64, H = 64;
		GLuint fbo = 0, colTex = 0, depTex = 0;
		glfn.glGenFramebuffers(1, &fbo);
		glGenTextures(1, &colTex); glGenTextures(1, &depTex);
		glBindTexture(GL_TEXTURE_2D, colTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glBindTexture(GL_TEXTURE_2D, depTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, W, H, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		GLint prevFbo = 0;
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFbo);
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colTex, 0);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00 /* GL_DEPTH_ATTACHMENT */, GL_TEXTURE_2D, depTex, 0);

		const float oldAo = gAo, oldShadow = gSunShadow, oldTone = gToneCurve, oldGradeStr = gGradeStrength;
		const int oldGrade = gGrade, oldLutN = gLutN;
		const bool oldLutDirty = gLutDirty, oldFxaa = gFxaa;
		const float oldSharp = gSharpen, oldBloom = gBloom, oldShafts = gSunShafts;
		const std::vector<uint8_t> oldLutRgba = gLutRgba;
		const std::vector<std::string> oldLutNames = gLutNames;
		gAo = 0.6f; gSunShadow = 0.4f; gToneCurve = 0.2f; gGrade = 1; gGradeStrength = 0.25f;
		gLutNames = { "id" };
		gLutN = 2;
		gLutRgba.assign((size_t)4 * 2 * 4, 0);
		for (int g = 0; g < 2; ++g)
			for (int b = 0; b < 2; ++b)
				for (int r = 0; r < 2; ++r) {
					size_t idx = ((size_t)g * 4 + (b * 2 + r)) * 4;
					gLutRgba[idx + 0] = (uint8_t)(r * 255);
					gLutRgba[idx + 1] = (uint8_t)(g * 255);
					gLutRgba[idx + 2] = (uint8_t)(b * 255);
					gLutRgba[idx + 3] = 255;
				}
		gLutDirty = true;
		gFxaa = true; gSharpen = 0.3f; gBloom = 1.0f; gSunShafts = 0.25f;

		float proj[16] = {};
		proj[0] = 1.0f; proj[5] = 1.0f; proj[10] = -1.004f; proj[11] = -1.0f; proj[14] = -2.004f;
		const GLint vp[4] = { 0, 0, W, H };
		auto drawPost = [&](unsigned char pxOut[3]) {
			glViewport(0, 0, W, H);
			glClearColor(0.5f, 0.5f, 0.5f, 1.0f);
			glClearDepth(1.0);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			memcpy(gAoProj, proj, sizeof(proj));
			memcpy(gAoVp, vp, sizeof(vp));
			gAoProjValid = true;
			applyFxaa(0, 0, W, H);
			unsigned char rgba[4] = {};
			glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
			pxOut[0] = rgba[0]; pxOut[1] = rgba[1]; pxOut[2] = rgba[2];
		};

		unsigned char before[3] = {}, after[3] = {};
		drawPost(before);

		// Simulate Alt-Tab context wipe while HGLRC handle stays identical.
		if (gTerrainProg) glfn.glDeleteProgram(gTerrainProg);
		if (gAoProg) glfn.glDeleteProgram(gAoProg);
		if (gAoFbo) glfn.glDeleteFramebuffers(1, &gAoFbo);
		if (gGradeProg) glfn.glDeleteProgram(gGradeProg);
		if (gFxaaProg) glfn.glDeleteProgram(gFxaaProg);
		if (gSharpProg) glfn.glDeleteProgram(gSharpProg);
		if (gBloomProg) glfn.glDeleteProgram(gBloomProg);
		if (gBloomFbo) glfn.glDeleteFramebuffers(1, &gBloomFbo);
		if (gShaftsProg) glfn.glDeleteProgram(gShaftsProg);
		if (gShaftsFbo) glfn.glDeleteFramebuffers(1, &gShaftsFbo);
		const GLuint oldTexs[7] = { TEX_ID_AO_DEPTH, TEX_ID_AO_A, TEX_ID_AO_B, TEX_ID_BLOOM_A, TEX_ID_BLOOM_B, TEX_ID_FXAA, TEX_ID_LUT };
		glDeleteTextures(7, oldTexs);

		check(ensureGLReady() && gAoProg == 0 && gAoFbo == 0 && gAoW == 0 && gAoH == 0 &&
			gGradeProg == 0 && gLutDirty && !gAoProjValid,
			"Alt-Tab rebuilds context and clears stale AO, grade, and LUT handles");
		drawPost(after);
		const bool aoOk = gAoProg != 0 && glfn.glIsProgram(gAoProg);
		const bool gradeOk = gGradeProg != 0 && glfn.glIsProgram(gGradeProg);
		printf("  alt-tab post: before=(%u,%u,%u) after=(%u,%u,%u) aoOk=%d gradeOk=%d lutDirty=%d\n",
			before[0], before[1], before[2], after[0], after[1], after[2], (int)aoOk, (int)gradeOk, (int)gLutDirty);
		check(aoOk && gradeOk && !gLutDirty &&
			abs((int)after[0] - (int)before[0]) <= 2 && after[0] > 80 && glGetError() == GL_NO_ERROR,
			"Alt-Tab context recreation rebuilds AO, grade, and LUT instead of rendering black");

		gAo = oldAo; gSunShadow = oldShadow; gToneCurve = oldTone; gGrade = oldGrade; gGradeStrength = oldGradeStr;
		gLutN = oldLutN; gLutRgba = oldLutRgba; gLutNames = oldLutNames; gLutDirty = oldLutDirty;
		gFxaa = oldFxaa; gSharpen = oldSharp; gBloom = oldBloom; gSunShafts = oldShafts;
		gAoProjValid = false;
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
		glfn.glDeleteFramebuffers(1, &fbo);
		glDeleteTextures(1, &colTex); glDeleteTextures(1, &depTex);
	}

	releaseGLResources();
	wglMakeCurrent(NULL, NULL);
	wglDeleteContext(hglrc);
	ReleaseDC(hwnd, hdc);
	DestroyWindow(hwnd);
}

int main() {
	testLogic();
	testOpenGL();
	if (gFailures > 0) {
		fprintf(stderr, "FAILED (%d failures)\n", gFailures);
		return 1;
	}
	printf("ALL TANGERINETREES SMOKE TESTS PASSED\n");
	return 0;
}
