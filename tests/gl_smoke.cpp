// Hidden OpenGL smoke test for TangerineTrees:
//  - Verifies GLSL 330 compatibility shaders compile & link on this GPU driver
//  - Verifies classifyTileName, emitLevel0Square, emitSubdividedSquare, RGB444 lightmap decode
//  - Verifies Modes 1..4 (Diagnostic) AND Mode 5 (Texture2DArray + textureGrad + lightmap + 8 orientations)
//  - Verifies zero GL errors and exact per-quadrant pixel readbacks

#define TANGERINE_TEST
#include "../TangerineTrees.cpp"
#include <fstream>
#include <iterator>

static int gFailures = 0;

static void check(bool cond, const char* msg) {
	if (!cond) {
		fprintf(stderr, "FAIL: %s\n", msg);
		gFailures++;
	} else {
		printf("PASS: %s\n", msg);
	}
}

static int gStubTerrainCalls = 0;
static PFNGLUNIFORM1IPROC realUniform1i;
static bool contactSamplersClear;
static bool samplerPairIs(GLuint depth, GLuint scene, GLenum first = GL_TEXTURE5) {
	GLint active, a, b;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
	glfn.glActiveTexture(first);
	glGetIntegerv(GL_SAMPLER_BINDING, &a);
	glfn.glActiveTexture(first + 1);
	glGetIntegerv(GL_SAMPLER_BINDING, &b);
	glfn.glActiveTexture(active);
	return (GLuint)a == depth && (GLuint)b == scene;
}
static void APIENTRY inspectContactMode(GLint location, GLint value) {
	if (location == gLocAoMode && value == 5)
		contactSamplersClear = samplerPairIs(0, 0) && samplerPairIs(0, 0, GL_TEXTURE3);
	realUniform1i(location, value);
}
static void __fastcall stubTerrainRender(void*, void*, void*) { ++gStubTerrainCalls; }
static void APIENTRY noFramebuffers(GLsizei n, GLuint* names) { while (n-- > 0) *names++ = 0; }
static GLenum APIENTRY incompleteTarget(GLenum) { return 0x8CD6; } // GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT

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

	// Pixels in a bank come back unchanged and take address space only while it is open
	{
		const std::vector<std::vector<uint8_t>> levels = { std::vector<uint8_t>(32u << 20, 7), { 1, 2, 3 } };
		auto freeMb = []() {
			MEMORYSTATUSEX ms = { sizeof(ms) };
			GlobalMemoryStatusEx(&ms);
			return (int)(ms.ullAvailVirtual >> 20);
		};
		const int before = freeMb();
		const PixelBank bank = bankPixels(levels);
		const int closed = freeMb();
		std::shared_ptr<const uint8_t> view = openBank(bank);
		const int open = freeMb();
		const bool same = view && !memcmp(view.get(), levels[0].data(), levels[0].size()) &&
			!memcmp(view.get() + levels[0].size(), levels[1].data(), 3);
		view.reset();
		check(same && bank.bytes == (32u << 20) + 3 && before - closed < 2 && closed - open >= 32 && freeMb() - open >= 32 &&
			!openBank(PixelBank()) && !bankPixels({}).section, "Pixel bank: bytes kept, no address space while closed");
	}

	// The fingerprint never hides a match: over pictures 0.95 to 1.00 alike, whatever reaches 0.99 is reported exactly
	{
		uint32_t seed = 3;
		auto noise = [&]() { return (int)((seed = seed * 1664525u + 1013904223u) >> 24); };
		bool exact = true;
		int matches = 0, others = 0, skipped = 0;
		for (int size : { 4, 16, 48, 64 })
			for (int blur = 0; blur < 2; ++blur) // fine noise, and large shapes that the fingerprint sees
				for (int step = 0; step <= 60; ++step) {
					std::vector<uint8_t> a((size_t)size * size * 4, 255), b;
					for (int y = 0; y < size; ++y)
						for (int x = 0; x < size; ++x)
							a[((size_t)y * size + x) * 4 + 1] = (uint8_t)(blur ? 40 + 60 * (x * 3 / size) + 30 * (y * 2 / size) : noise());
					b = a;
					for (size_t i = 1; i < b.size(); i += 4) b[i] = (uint8_t)(std::max)(0, (std::min)(255, b[i] + (noise() - 128) * step / 100));
					BldMaster m;
					std::vector<float> ga, gb;
					float print[BLD_PRINT * BLD_PRINT], full = 0.0f;
					exact = exact && makeBuildingRef("a", a.data(), size, size, m) && greyUnit(b.data(), (size_t)size * size, gb) &&
						greyUnit(a.data(), (size_t)size * size, ga);
					for (size_t i = 0; i < ga.size(); ++i) full += gb[i] * ga[i];
					greyPrint(gb, size, size, print);
					const float fast = correlateRef(gb, print, m.refs[0]);
					(full >= 0.99f ? matches : others)++;
					skipped += fast == 0.0f;
					exact = exact && (full >= 0.99f ? fast == full : fast < 0.99f);
				}
		check(exact && matches > 100 && others > 50 && skipped > 0, "Buildings: the fingerprint finds exactly the matches of the full comparison");
	}

	// Verify all visual presets have live sky-fog sync enabled (zero white-fog regression)
	{
		bool allSynced = (kPresetCount == 9);
		for (int i = 0; i < kPresetCount; ++i) {
			if (!kPresets[i].worldHaze || kPresets[i].skyBlend < 0.60f) allSynced = false;
		}
		check(allSynced && kPresets[5].polyGrid >= 0.99f && kPresets[5].facets > 0.3f &&
			kPresets[6].picmip >= 4.0f && kPresets[6].saturation < 0.7f &&
			kPresets[6].shadowLift > 0.2f && kPresets[6].polyGrid == 0.0f,
			"all 9 built-in presets sync distant fog with live sky, preset 6=hyper grid, preset 7=picmip faded");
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
		gBldPack = true;
		gSkyClamp = true;
		gAoBias = 0.35f; // AO bias persists like the other AO knobs (L3)
		const std::string iniPath = "Release\\test_tangerine_prefs.ini";
		check(savePrefsToFile(iniPath), "savePrefsToFile writes clean .ini");

		resetToDefaults();
		check(gMode == 5 && gCurrentPreset == 0 && fabsf(gPicmip) < 1e-4f && fabsf(gAtmoFog - 1.0f) < 1e-3f,
			"resetToDefaults restores balanced");
		check(gBldEnabled && fabsf(gBldShine - 0.2f) < 1e-3f && gBldDetailRange == 6.0f && gBldLamps && gBldPack < 0 && !gSkyClamp,
			"resetToDefaults restores the building and horizon settings");

		check(loadPrefsFromFile(iniPath), "loadPrefsFromFile reads saved .ini");
		check(gMode == 5 && gCurrentPreset == 6 && fabsf(gPicmip - 4.5f) < 1e-3f &&
			fabsf(gSkyBlend - 0.62f) < 1e-3f && fabsf(gAtmoFog - 1.25f) < 1e-3f && fabsf(gSaturation - 0.52f) < 1e-3f,
			"ini round-trip restores preset and fine-tune override");
		check(!gBldEnabled && fabsf(gBldShine - 0.75f) < 1e-3f && gBldDetailRange == 12.0f && !gBldLamps && gBldPack == 1 && gSkyClamp,
			"ini round-trip restores the building and horizon settings");
		{
			const char* getArgs[2] = { "Get", "aobias" };
			check(fabsf(gAoBias - 0.35f) < 1e-3f && strcmp(cmdGet(NULL, 0, 2, getArgs), "0.35") == 0,
				"ini round-trip restores AoBias and Get(aobias) reports it");
		}

		// Verify switching preset in .ini clears stale knobs cleanly
		std::map<std::string, std::string> nextEntries;
		nextEntries["Preset"] = "hyper";
		nextEntries["Enabled"] = "false";
		check(applyPrefEntries(nextEntries), "applyPrefEntries applies preset+enabled");
		check(gMode == 0 && gCurrentPreset == 5 && fabsf(gPolyGridStrength - 1.0f) < 1e-3f &&
			fabsf(gPicmip) < 1e-3f,
			"switching preset in .ini does not leak stale picmip");

		resetToDefaults();
		gAo = 0.15f;
		gBounce = 0.25f;
		gSoftParticles = 0.5f;
		gBldEnabled = false;
		applyPresetInternal(resolvePresetIndex("quality"), false, true);
		check(resolvePresetIndex("8") == 7 && gCurrentPreset == 7 && gAniso == 16 && gPicmip == 0 &&
			gAo == 0.60f && gSunShadow == 0.40f && gHillShadow == 0.40f && gBldEnabled &&
			gBldRelief == 1.10f && gShapeLight && gFxaa && gSoftParticles == 0.5f,
			"Quality by name or number enables full detail and shadows without changing smoke");
		check(gBounce == 1.0f && gReflect == 0.75f, "Quality turns on the light bounce and reflections");
		applyPresetInternal(7, false, true);
		cmdNextPreset(NULL, 0, 0, NULL);
		check(gCurrentPreset == 8 && resolvePresetIndex("fast") == 8 && gAniso == 4 && gDetailStrength == 0 && gBldEnabled && gShapeLight &&
			gAo + gSunShadow + gHillShadow + gToneCurve + gBounce + gReflect + gSharpen + gBloom + gSunShafts + gSoftParticles + gWeather == 0 &&
			!gFxaa && !gAntiTile && packing(), "Fast turns the screen effects off, keeps the textures and packs them");
		cmdNextPreset(NULL, 0, 0, NULL);
		check(gCurrentPreset == 0 && gAo == 0.15f && !gBldEnabled && gSunShadow == 0 && gBounce == 0.25f && gReflect == 0 &&
			gFxaa && gAntiTile && gBloom == 1.0f && gSoftParticles == 0.5f && gWeather == 0.5f && gBldPack < 0,
			"cycling past Quality and Fast restores the session's shared settings");
		{ // a file saved before Quality had them names neither: on. Saved again untouched, it still names neither.
			resetToDefaults();
			applyPrefEntries({ { "Preset", "quality" } });
			const bool on = gBounce == 1.0f && gReflect == 0.75f;
			const bool saved = savePrefsToFile(iniPath);
			std::ifstream f(iniPath);
			const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
			check(on && saved && text.find("Preset=quality") != std::string::npos &&
				text.find("Bounce=") == std::string::npos && text.find("Reflect=") == std::string::npos,
				"a saved Quality without them loads them on, and saves only what differs");
			resetToDefaults();
			gSoftParticles = 0.5f;
		}
		{ // Fast likewise, with one setting of the player's own on top
			applyPresetInternal(8, false, true);
			gFxaa = true;
			const bool saved = savePrefsToFile(iniPath);
			std::ifstream f(iniPath);
			const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
			const bool lean = text.find("Fxaa=true") != std::string::npos && text.find("Bloom=") == std::string::npos &&
				text.find("TexturePacking=") == std::string::npos && text.find("AntiTile=") == std::string::npos;
			resetToDefaults();
			check(saved && lean && loadPrefsFromFile(iniPath) && gCurrentPreset == 8 && gFxaa && packing() && gBloom == 0 && !gAntiTile,
				"a saved Fast keeps what the player changed, and saves only that");
			resetToDefaults();
			gSoftParticles = 0.5f;
		}
		{ // Packing: by the card's memory, until the player decides. Only that is saved, and it wins on any card.
			auto again = [&]() { // saves, forgets and loads the settings; whether the file names the packing
				const bool saved = savePrefsToFile(iniPath);
				std::ifstream f(iniPath);
				const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
				resetToDefaults();
				return saved && loadPrefsFromFile(iniPath) && text.find("TexturePacking=") != std::string::npos;
			};
			resetToDefaults();
			bool byCard = !packing(), byPlayer = true; // no card known yet
			for (int mb : { 512, 4096, 6144, 16368 }) {
				gCardMb = mb;
				for (int preset : { 7, 8, 0 }) {
					const bool want = mb <= 4096 || preset == 8;
					applyPresetInternal(preset, false, false);
					byCard = byCard && packing() == want && !again() && packing() == want;
				}
				for (const char* word : { "0", "1" }) {
					const char* args[2] = { "SetTexturePacking", word };
					const bool want = word[0] == '1';
					cmdSetTexturePacking(NULL, 0, 2, args);
					byPlayer = byPlayer && packing() == want && again() && packing() == want;
					applyPresetInternal(8, false, false);
					byPlayer = byPlayer && packing();
					applyPresetInternal(0, false, false);
					byPlayer = byPlayer && packing() == want;
				}
				resetToDefaults();
			}
			gCardMb = 0;
			check(byCard, "textures are packed by themselves on a card with 4 GB or less, and no such setting is saved");
			check(byPlayer, "the player's own word on packing wins on any card, is saved and survives the Fast preset");
			check(sameCard("AMD Radeon RX 7800 XT", "AMD Radeon RX 7800 XT") && sameCard("NVIDIA GeForce GTX 1650", "NVIDIA GeForce GTX 1650/PCIe/SSE2") &&
				sameCard("NVIDIA GeForce GTX 960", "GeForce GTX 960/PCIe/SSE2") && !sameCard("Intel(R) UHD Graphics 630", "GeForce GTX 960/PCIe/SSE2") &&
				!sameCard("NVIDIA GeForce GTX 960", ""), "Windows' and OpenGL's names for a graphics card are matched");
			gSoftParticles = 0.5f;
		}
		applyPresetInternal(7, false, true);
		gAo = gSunShadow = gToneCurve = gBounce = gReflect = 0;
		gHillShadow = 0.3f;
		gBldRelief = 1.0f;
		gFxaa = false;
		check(savePrefsToFile(iniPath), "save Quality with explicit overrides");
		resetToDefaults();
		check(gCurrentPreset == 0 && gAo == 0 && gBldEnabled && gFxaa &&
			loadPrefsFromFile(iniPath) && gCurrentPreset == 7 && gAniso == 16 &&
			gAo == 0 && gSunShadow == 0 && gToneCurve == 0 && gBounce == 0 && gReflect == 0 && gHillShadow == 0.3f &&
			gBldRelief == 1.0f && gBldShine == 0.3f && !gFxaa && gSoftParticles == 0.5f,
			"Quality reset and reload preserve zero and default-valued overrides");

		struct Control {
			const char* key;
			decltype(&cmdSetHillShadow) set;
			const char* maximum;
			const char* initial;
			const char* custom;
			bool clamp;
		};
		const Control controls[] = {
			{"hillshadow", cmdSetHillShadow, "1", "0.3", "0.3005", false},
			{"shapelight", cmdSetShapeLight, "1", "1", "0", false},
			{"shapeskyfill", cmdSetShapeSkyFill, "3", "1", "1.0005", true},
			{"shapespec", cmdSetShapeSpec, "3", "1", "0.9995", true},
			{"shaperim", cmdSetShapeRim, "1", "0", "0.0005", true},
			{"softparticles", cmdSetSoftParticles, "3", "0.75", "0.7505", true},
			{"sunshafts", cmdSetSunShafts, "1", "0.25", "0.2505", true},
			{"weather", cmdSetWeather, "2", "0.5", "0.5005", true},
			{"aobias", cmdSetAoBias, "0.9", "0.5", "0.5005", false},
			{"bounce", cmdSetBounce, "2", "0", "0.5005", false},
			{"reflect", cmdSetReflect, "2", "0", "0.5005", false},
		};
		resetToDefaults();
		for (const auto& c : controls) {
			auto matches = [&](const char* value) {
				const char* args[] = {"Get", c.key};
				return !strcmp(cmdGet(NULL, 0, 2, args), value);
			};
			auto set = [&](const char* value) {
				const char* args[] = {c.key, value};
				return !strcmp(c.set(NULL, 0, 2, args), "True");
			};
			const bool bounds = matches(c.initial) && !set("nan") && !set("inf") && matches(c.initial) &&
				set("-1") == c.clamp && matches(c.clamp ? "0" : c.initial) &&
				set("0") && matches("0") && set("4") == c.clamp && matches(c.clamp ? c.maximum : "0") &&
				set(c.maximum) && matches(c.maximum) && set(c.custom) && matches(c.custom);
			check(bounds, (std::string("L3 setter bounds and Get for ") + c.key).c_str());
		}
		check(savePrefsToFile(iniPath), "L3 save custom controls to test INI");
		resetToDefaults();
		check(loadPrefsFromFile(iniPath), "L3 reload custom controls from test INI");
		for (const auto& c : controls) {
			const char* args[] = {"Get", c.key};
			check(!strcmp(cmdGet(NULL, 0, 2, args), c.custom),
				(std::string("L3 round-trip for ") + c.key).c_str());
		}
		DeleteFileA(iniPath.c_str());
		resetToDefaults();
	}

	// A broken install says what is wrong: which picture folders are empty, and on an unknown exe (this test is one) why
	// the plugin did not start. The update ZIP brings only buildings.
	{
		char tmp[MAX_PATH];
		GetTempPathA(MAX_PATH, tmp);
		const std::string root = std::string(tmp) + "tt_smoke_install", note = root + "\\note.txt";
		CreateDirectoryA(root.c_str(), NULL);
		std::vector<std::string> seen;
		for (const char* sub : { "buildings", "textures", "detail" }) {
			const std::string dir = root + "\\" + sub;
			CreateDirectoryA(dir.c_str(), NULL);
			seen.push_back(emptyPictureFolders(root)); // a folder without a PNG counts as empty
			std::ofstream(dir + "\\a.png") << "x";
		}
		seen.push_back(emptyPictureFolders(root));
		check(seen == std::vector<std::string>{ "textures, detail, buildings", "textures, detail", "detail", "" },
			"Install: the picture folders without a PNG are named, and a full install names none");

		std::string text;
		if (!isSupportedTribesExe()) {
			writeWrongExeNote(note);
			std::ifstream in(note, std::ios::binary);
			text.assign(std::istreambuf_iterator<char>(in), {});
		}
		check(text.find("did not start") != std::string::npos && text.find("gl_smoke") != std::string::npos &&
			text.find("AfterHope 1.41") != std::string::npos,
			"Install: on an unknown exe a note says why the plugin did not start, which exe it is and which it needs");

		for (const char* sub : { "buildings", "textures", "detail" }) {
			DeleteFileA((root + "\\" + sub + "\\a.png").c_str());
			RemoveDirectoryA((root + "\\" + sub).c_str());
		}
		DeleteFileA(note.c_str());
		RemoveDirectoryA(root.c_str());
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

// Weather straight down on a view from above, with a roof over its left half; the cover map is left bound to unit 10.
static void halfRoofed() {
	gWx.rain = gWx.cover = true;
	gWx.seen = false;
	gWxSeen = 60;
	memset(gViewRot, 0, sizeof(gViewRot));
	memset(gViewPos, 0, sizeof(gViewPos));
	memset(gWx.axis, 0, sizeof(gWx.axis));
	for (int i = 0; i < 3; ++i) gViewRot[i * 4] = gWx.axis[i][i] = 1.0f;
	gWx.axis[2][2] = -1.0f;
	gWx.origin[0] = gWx.origin[1] = 32.0f;
	gWx.origin[2] = 0.0f;
	std::vector<float> roof(64 * 64, 1.0f);
	for (int i = 0; i < 64 * 64; ++i) if (i % 64 < 32) roof[i] = 0.49f; // 6 m above
	glfn.glActiveTexture(GL_TEXTURE0 + 10);
	glBindTexture(GL_TEXTURE_2D, TEX_ID_COVER);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 64, 64, 0, GL_DEPTH_COMPONENT, GL_FLOAT, roof.data());
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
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
	printf("  graphics card's own memory: %d MB\n", gCardMb);
	check(gCardMb > 0 && !cardMemory("no such card"), "the graphics card's memory is found in Windows' list, and only this card's");
	gCardMb = 0; // the tests below expect textures as a large card gets them

	// M7/L1: the default framebuffer may be complete when creation returned no name.
	if (gGlReady && glfn.hasFboBlit) {
		const auto gen = glfn.glGenFramebuffers;
		const auto status = glfn.glCheckFramebufferStatus;
		glfn.glGenFramebuffers = noFramebuffers;
		const bool noName = ensureSceneTarget();
		glfn.glGenFramebuffers = gen;
		const GLenum err = glGetError();
		const bool leakedName = glIsTexture(TEX_ID_SCENE) != 0;
		glfn.glCheckFramebufferStatus = incompleteTarget;
		const bool incomplete = ensureSceneTarget();
		glfn.glCheckFramebufferStatus = status;
		const bool leakedTarget = gSceneFbo || glIsTexture(TEX_ID_SCENE);
		const bool retry = ensureSceneTarget() && gSceneFbo && glIsTexture(TEX_ID_SCENE);
		printf("  M7 target: noName=%d err=0x%x leaks=%d/%d retry=%d\n",
			(int)noName, err, (int)leakedName, (int)leakedTarget, (int)retry);
		check(!noName && !err && !leakedName && !incomplete && !leakedTarget && retry && !glGetError(),
			"M7 failed target creation releases partial resources and permits retry");
	}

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

	// The terrain's relief pictures take graphics memory only once a setting draws them.
	{
		static const unsigned char png[] = { // 4x4, flat relief
			0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00,
			0x04, 0x00, 0x00, 0x00, 0x04, 0x08, 0x02, 0x00, 0x00, 0x00, 0x26, 0x93, 0x09, 0x29, 0x00, 0x00, 0x00, 0x10, 0x49,
			0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0x68, 0x68, 0xf8, 0x0f, 0x47, 0x0c, 0xc4, 0x71, 0x00, 0x36, 0xd1, 0x1f, 0xf1,
			0x02, 0xd7, 0x21, 0x2b, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82 };
		char tmp[MAX_PATH];
		GetTempPathA(MAX_PATH, tmp);
		const std::string dir = std::string(tmp) + "tt_smoke_relief", file = dir + "\\lcccc_nrm.png";
		CreateDirectoryA(dir.c_str(), NULL);
		FILE* f = NULL;
		if (!fopen_s(&f, file.c_str(), "wb") && f) {
			fwrite(png, 1, sizeof(png), f);
			fclose(f);
		}
		const float normalWas = gNormalStrength, lightWas = gLightingStrength;
		auto loaded = [&](float normal, float light, bool anew) { // 1: there, 0: not there, -1: something is wrong
			gNormalStrength = normal;
			gLightingStrength = light;
			gForceReupload = anew;
			syncMaterialTextures(fakeBlock, matMap.data(), fakeMatList, &dir);
			return gHasTileArray && gHasNormalArray == (glIsTexture(gNormalArrayTex) == GL_TRUE) ? (int)gHasNormalArray : -1;
		};
		const bool without = loaded(0, 0, true) == 0 && loaded(0, 0, false) == 0, wanted = loaded(1, 0, false) == 1;
		const bool kept = loaded(0, 0, false) == 1, dropped = loaded(0, 0, true) == 0, lit = loaded(0, 1, false) == 1;
		check(without && wanted && kept && dropped && lit, "terrain relief pictures are loaded once a setting draws them, and only then");
		DeleteFileA(file.c_str());
		RemoveDirectoryA(dir.c_str());
		gNormalStrength = normalWas;
		gLightingStrength = lightWas;
		gForceReupload = true;
		syncMaterialTextures(fakeBlock, matMap.data(), fakeMatList, &emptyDir);
	}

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

			{ // The depth and the stencil mark that the engine's terrain would have left, laid down by the pass itself: the same
				// to the last bit, without colour; the ground then covers every pixel of it.
				const DiagVert hill[4] = { { -31.3f, -17.7f, -3.1f, 1, 0, 0, 0, 0, 1, 1 }, { 23.9f, -29.4f, 7.7f, 1, 0, 0, 0, 0, 1, 1 },
					{ 37.1f, 33.3f, -9.2f, 1, 0, 0, 0, 0, 1, 1 }, { -19.6f, 41.8f, 12.4f, 1, 0, 0, 0, 0, 1, 1 } };
				const uint16_t corners[6] = { 0, 1, 2, 0, 2, 3 };
				glPushAttrib(GL_ALL_ATTRIB_BITS);
				glfn.glBufferData(GL_ARRAY_BUFFER, sizeof(hill), hill, GL_STREAM_DRAW);
				glfn.glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(corners), corners, GL_STREAM_DRAW);
				glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity(); glFrustum(-0.1, 0.1, -0.1, 0.1, 0.1, 500.0);
				glMatrixMode(GL_MODELVIEW); glPushMatrix(); glLoadIdentity();
				glTranslatef(0.7f, -3.3f, -38.9f); glRotatef(-71.3f, 1, 0, 0); glRotatef(23.7f, 0, 0, 1);
				glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glEnable(GL_POLYGON_OFFSET_FILL);
				glStencilFunc(GL_ALWAYS, 0x80, 0x80); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
				glClearColor(0.0f, 0.0f, 1.0f, 1.0f);
				gTerrainUnitsNow = 8.0f;
				static float depth[2][128 * 128];
				static unsigned char mark[2][128 * 128], laid[128 * 128 * 4], ground[128 * 128 * 4];
				bool stateKept = true;
				for (int ours = 0; ours < 2; ++ours) {
					glDepthMask(GL_TRUE);
					glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
					if (ours) {
						glDepthMask(GL_FALSE);
						layTerrainDepth(6, true, true);
						GLint program = 0; GLboolean colours[4] = {}, writes = GL_TRUE; GLfloat units = 0.0f;
						glGetIntegerv(GL_CURRENT_PROGRAM, &program);
						glGetBooleanv(GL_COLOR_WRITEMASK, colours);
						glGetBooleanv(GL_DEPTH_WRITEMASK, &writes);
						glGetFloatv(GL_POLYGON_OFFSET_UNITS, &units);
						stateKept = program == (GLint)gTerrainProg && colours[0] && colours[1] && colours[2] && colours[3] && !writes &&
							units == 7.0f && !glIsEnabled(GL_STENCIL_TEST);
					} else { // as the engine draws
						glfn.glUseProgram(0);
						glPolygonOffset(0.0f, 8.0f);
						glEnable(GL_STENCIL_TEST);
						glBegin(GL_TRIANGLES);
						for (uint16_t c : corners) glVertex3fv(&hill[c].x);
						glEnd();
						glDisable(GL_STENCIL_TEST);
						glfn.glUseProgram(gTerrainProg);
					}
					glReadPixels(0, 0, 128, 128, GL_DEPTH_COMPONENT, GL_FLOAT, depth[ours]);
					glReadPixels(0, 0, 128, 128, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, mark[ours]);
				}
				glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, laid);
				glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, NULL);
				glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, ground);
				int marked = 0, tinted = 0, bare = 0;
				for (int i = 0; i < 128 * 128; ++i) {
					const bool blue[2] = { laid[i * 4] == 0 && laid[i * 4 + 2] == 255, ground[i * 4] == 0 && ground[i * 4 + 2] == 255 };
					marked += mark[1][i] == 0x80;
					tinted += !blue[0];
					bare += blue[1] != (mark[1][i] == 0);
				}
				printf("  terrain depth without the engine's: %d pixels, %d tinted, %d not covered by the ground\n", marked, tinted, bare);
				check(stateKept && marked > 2000 && tinted == 0 && bare == 0 && memcmp(depth[0], depth[1], sizeof(depth[0])) == 0 &&
					memcmp(mark[0], mark[1], sizeof(mark[0])) == 0 && glGetError() == GL_NO_ERROR,
					"Terrain depth: the pass leaves the depth and the mark that the engine's own terrain leaves, and covers them");
				gTerrainUnitsNow = 0.0f;
				glMatrixMode(GL_PROJECTION); glPopMatrix();
				glMatrixMode(GL_MODELVIEW); glPopMatrix();
				glfn.glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STREAM_DRAW);
				glPopAttrib();
			}
			{ // Rain and snow on it: darker and whiter in the open, untouched under a roof (the map's left half).
				const Weather wxWas = gWx;
				const float wetWas = gWet;
				float rotWas[9], posWas[3];
				memcpy(rotWas, gViewRot, sizeof(rotWas)); memcpy(posWas, gViewPos, sizeof(posWas));
				halfRoofed();
				const GLuint other = TEX_ID_LIGHT;
				glBindTexture(GL_TEXTURE_2D, other);
				gMode = 5;
				auto draw = [&](bool rain, unsigned char* out) {
					gWx.rain = rain;
					gCacheEpoch += 1000; // a new map: no waiting, but it wants a new cover map
					moveWet();
					const bool waited = !gWx.cover && gWet == 0.0f;
					gWx.cover = true;
					moveWet();
					WetGround w; w.begin(gWetTerrain, gViewRot, gViewPos);
					glDrawArrays(GL_TRIANGLES, 0, 6);
					const bool on = w.on != NULL;
					w.end();
					GLint back = 0;
					glfn.glActiveTexture(GL_TEXTURE0 + 10);
					glGetIntegerv(GL_TEXTURE_BINDING_2D, &back);
					glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, out);
					return waited && on && gWet == (rain ? 1.0f : -1.0f) && back == (GLint)other;
				};
				static unsigned char rained[128 * 128 * 4], snowed[128 * 128 * 4];
				glfn.glUniform3f(gLocHazeColor, 0, 0, 0); // no sky in it here: only how dark it gets
				const bool kept = draw(true, rained);
				glfn.glUniform3f(gLocHazeColor, 0.5f, 0.5f, 0.5f);
				const bool keptToo = draw(false, snowed);
				auto lum = [](const unsigned char* p, int x) { int n = 0; for (int y = 40; y < 88; ++y) n += p[(y * 128 + x) * 4 + 1]; return n / 48; };
				printf("  wet ground, green: under the roof %d (dry %d), in the open %d (dry %d)\n", lum(rained, 40), lum(px, 40), lum(rained, 88), lum(px, 88));
				check(kept && keptToo && glGetError() == GL_NO_ERROR, "Wet ground: at once on a new map, unit 10 put back");
				printf("  snow on it: under the roof %d, in the open %d\n", lum(snowed, 40), lum(snowed, 88));
				check(lum(snowed, 40) == lum(px, 40) && lum(snowed, 88) > lum(px, 88) + 8, "Snow on the ground: in the open, not under a roof");
				check(lum(rained, 40) == lum(px, 40) && lum(rained, 88) < lum(px, 88) - 8, "Wet ground: darker in the open, dry under a roof");
				gWx.origin[2] = -40.0f; // the same roof, 46 m above
				glfn.glUniform3f(gLocHazeColor, 0, 0, 0);
				const bool high = draw(true, rained);
				glfn.glUniform3f(gLocHazeColor, 0.5f, 0.5f, 0.5f);
				gWx.origin[2] = 0.0f;
				check(high && lum(rained, 40) < lum(px, 40) - 8, "Wet ground: rain drifts in under a platform high above");
				const bool lay = gWet == 1.0f;
				Sleep(1100); // the next map loads, and shows no terrain that would tell
				postBeforeHud(NULL); // every view ends there
				const bool gone = gWet == 0.0f && !gWx.cover;
				gWx.cover = true; // the same map after all, back from the command map: the weather has drawn it again
				postBeforeHud(NULL);
				check(lay && gone && gWet == 1.0f, "Wet ground: gone after a second without a view, and at once back with the weather");
				glBindTexture(GL_TEXTURE_2D, 0);
				glDeleteTextures(1, &TEX_ID_COVER);
				gWx = wxWas; gWet = wetWas; gWxSeen = 0;
				memcpy(gViewRot, rotWas, sizeof(rotWas)); memcpy(gViewPos, posWas, sizeof(posWas));
			}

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

		{ // Rain and snow on a floor: darker and whiter in the open, untouched under a roof (the left half).
			const Weather wxWas = gWx;
			const float wetWas = gWet;
			float rotWas[9], posWas[3];
			memcpy(rotWas, gViewRot, sizeof(rotWas)); memcpy(posWas, gViewPos, sizeof(posWas));
			halfRoofed();
			gWx.origin[2] = 50.0f; // the floor is 50 m down
			memcpy(gBldRot, gViewRot, sizeof(gBldRot)); memcpy(gBldPos, gViewPos, sizeof(gBldPos));
			glBindTexture(GL_TEXTURE_2D, 0);
			glfn.glActiveTexture(GL_TEXTURE1);
			auto blue = [&](int x) { int n = 0; for (int y = 16; y < 112; ++y) n += px[(y * 128 + x) * 4 + 2]; return n / 96; };
			auto alpha = [&]() { for (int i = 3; i < 128 * 128 * 4; i += 4) if (px[i] != ref[i]) return false; return true; };
			int got[2][2] = {};
			bool same = true;
			for (int i = 0; i < 2; ++i) {
				gWet = i ? -1.0f : 1.0f;
				same = draw(1000.0f, 2000.0f) && alpha() && same;
				got[i][0] = blue(32); got[i][1] = blue(96);
			}
			gWet = 0.0f;
			same = draw(1000.0f, 2000.0f) && maxDiff(ref) <= 1 && same;
			const int dry = ref[(64 * 128 + 96) * 4 + 2];
			printf("  a floor, blue %d: rain under the roof %d, in the open %d; snow %d, %d\n", dry, got[0][0], got[0][1], got[1][0], got[1][1]);
			check(same && abs(got[0][0] - dry) <= 1 && abs(got[1][0] - dry) <= 1 && got[0][1] < dry - 5 && got[1][1] > dry + 30 &&
				glGetError() == GL_NO_ERROR, "Weather on buildings: wet or white in the open, dry under a roof, alpha kept");

			{ // A red wall 40 m ahead over a wet floor: its mirror image stays where it is when the view before was another one.
				const float ahead[9] = { 1, 0, 0, 0, 0, -1, 0, 1, 0 }; // looking along the world's y, laid out like gViewRot
				const float ca = cosf(0.14f), sa = sinf(0.14f); // that one: 8 degrees turned, and moved
				const float turned[9] = { ca, 0, sa, sa, 0, -ca, 0, 1, 0 }, still[3] = {}, moved[3] = { 1.5f, -1.0f, 0.5f };
				auto look = [&](const float* r, const float* p) {
					float m[16] = {};
					for (int k = 0; k < 3; ++k)
						for (int c = 0; c < 3; ++c) { m[c * 4 + k] = r[c * 3 + k]; m[12 + k] -= r[c * 3 + k] * p[c]; }
					m[15] = 1.0f;
					glMatrixMode(GL_MODELVIEW);
					glLoadMatrixf(m);
				};
				glMatrixMode(GL_PROJECTION);
				glPushMatrix();
				glLoadIdentity();
				glFrustum(-0.5, 0.5, -0.5, 0.5, 0.5, 500.0);
				glGetFloatv(GL_PROJECTION_MATRIX, gWx.seenProj);
				const float floor3[4][4] = { { -60, 2, -3, 9 }, { 60, 2, -3, 9 }, { 60, 100, -3, 9 }, { -60, 100, -3, 9 } };
				memcpy(gViewRot, ahead, sizeof(gViewRot)); memcpy(gBldRot, ahead, sizeof(gBldRot));
				memset(gWx.origin, 0, sizeof(gWx.origin));
				glfn.glActiveTexture(GL_TEXTURE0 + 10);
				glBindTexture(GL_TEXTURE_2D, TEX_ID_COVER);
				glClearColor(0, 0, 0, 1);
				const float clear = 1.0f;
				glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 1, 1, 0, GL_DEPTH_COMPONENT, GL_FLOAT, &clear);
				static unsigned char plain[128 * 128 * 4], shown[2][128 * 128 * 4];
				gWet = 1.0f;
				gWx.seen = false;
				glVertexPointer(3, GL_FLOAT, 16, floor3);
				glfn.glActiveTexture(GL_TEXTURE1);
				look(ahead, still);
				bool drawn = draw(1000.0f, 2000.0f);
				memcpy(plain, px, sizeof(plain));
				for (int i = 0; i < 2; ++i) {
					const float* const r = i ? turned : ahead, * const p = i ? moved : still;
					look(r, p);
					glPushAttrib(GL_ALL_ATTRIB_BITS);
					for (GLenum unit : { GL_TEXTURE1, GL_TEXTURE0 }) { glfn.glActiveTexture(unit); glDisable(GL_TEXTURE_2D); }
					glEnable(GL_DEPTH_TEST);
					glDepthMask(GL_TRUE);
					glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
					glColor3f(1, 0, 0);
					glBegin(GL_QUADS);
					glVertex3f(-10, 40, -3); glVertex3f(10, 40, -3); glVertex3f(10, 40, 20); glVertex3f(-10, 40, 20);
					glEnd();
					for (GLuint id : { TEX_ID_FXAA, TEX_ID_AO_DEPTH }) {
						glBindTexture(GL_TEXTURE_2D, id);
						glCopyTexImage2D(GL_TEXTURE_2D, 0, id == TEX_ID_FXAA ? GL_RGBA8 : GL_DEPTH_COMPONENT24, 0, 0, 128, 128, 0);
						glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
						glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
					}
					glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
					glPopAttrib();
					glfn.glActiveTexture(GL_TEXTURE0);
					glBindTexture(GL_TEXTURE_2D, tex[0]);
					glfn.glActiveTexture(GL_TEXTURE1);
					memcpy(gWx.seenRot, r, sizeof(gWx.seenRot)); memcpy(gWx.seenPos, p, sizeof(gWx.seenPos));
					const float whole[4] = { 1, 1, 0, 0 };
					memcpy(gWx.seenVp, whole, sizeof(whole));
					gWx.seenDist[0] = 2.0f / gWx.seenProj[14];
					gWx.seenDist[1] = (gWx.seenProj[10] - 1.0f) / gWx.seenProj[14];
					gWx.seen = true;
					look(ahead, still);
					drawn = draw(1000.0f, 2000.0f) && drawn;
					memcpy(shown[i], px, sizeof(px));
				}
				int one = 0, both = 0, either = 0, beside = 0;
				for (int y = 0; y < 128; ++y)
					for (int x = 0; x < 128; ++x) {
						bool red[2];
						const int at = (y * 128 + x) * 4;
						for (int i = 0; i < 2; ++i) red[i] = shown[i][at] > plain[at] + 8 && shown[i][at + 2] < plain[at + 2];
						one += red[0]; both += red[0] && red[1]; either += red[0] || red[1];
						beside += (red[0] || red[1]) && (x < 46 || x > 81 || y >= 64); // the wall spans 48 to 80
					}
				printf("  mirrored wall: %d pixels, the same %d of %d after turning, beside it %d\n", one, both, either, beside);
				check(drawn && one > 60 && both * 10 > either * 8 && beside == 0 && glGetError() == GL_NO_ERROR,
					"Weather on buildings: a puddle mirrors the wall behind it, also when the camera turns and moves");
				glMatrixMode(GL_PROJECTION);
				glPopMatrix();
				glMatrixMode(GL_MODELVIEW);
				glLoadIdentity();
				glVertexPointer(3, GL_FLOAT, 16, verts);
				glDeleteTextures(1, &TEX_ID_FXAA);
				glDeleteTextures(1, &TEX_ID_AO_DEPTH);
				gFxaaTexW = gFxaaTexH = gSkyDepthW = gSkyDepthH = 0;
				gWet = 0.0f;
			}
			glDeleteTextures(1, &TEX_ID_COVER);
			gWx = wxWas; gWet = wetWas; gWxSeen = 0;
			memcpy(gViewRot, rotWas, sizeof(rotWas)); memcpy(gViewPos, posWas, sizeof(posWas));
		}

		gLastSkyBlitTick.QuadPart -= gSkySnapFreq.QuadPart;
		check(!beginStructureFog(surf, st), "Structure fog: stale sky snapshot falls back to stock");
		fog[1] = fog[0];
		QueryPerformanceCounter(&gLastSkyBlitTick);
		check(!beginStructureFog(surf, st), "Structure fog: invalid haze range falls back to stock");

		// Building relief: runs without a sky snapshot, leaves the engine's own textures (a batch without a master) exactly
		// as fixed-function draws them, shades a swapped texture and restores unit 7. The first relief comes as a decoded
		// master brings it, without a mask: what stands in its other two bytes (255 would be all glow) must not show.
		GLuint keep7 = 0;
		glGenTextures(1, &keep7);
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D, keep7);
		glfn.glActiveTexture(GL_TEXTURE1);
		gBldMasters.assign(1, BldMaster());
		gBldMasters[0].relief.assign((size_t)BLD_RELIEF * BLD_RELIEF * 4, 255); // steepest slope towards the light: x1.5
		addReliefMips(gBldMasters[0]);
		uploadBuildingRelief(0, gBldMasters[0].relief);
		// The later ones are one texel each, in this master.
		const unsigned char slope[4] = { 255, 255, 0, 0 };
		BldMaster remaster;
		glGenTextures(1, &remaster.reliefTex);
		auto reliefTexel = [&](const unsigned char* texel) {
			glfn.glActiveTexture(GL_TEXTURE7);
			glBindTexture(GL_TEXTURE_2D, remaster.reliefTex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glBindTexture(GL_TEXTURE_2D, keep7);
			glfn.glActiveTexture(GL_TEXTURE1);
		};
		auto material = [&](int code) { // materials.csv: metal * 16 + roughness; + 256 * bloom.csv's dimming, + 65536 for glass
			remaster.mat = (uint8_t)(code & 255);
			remaster.bloomDim = (uint8_t)(code >> 8 & 255);
			remaster.glass = code >= 65536;
		};
		const BldMaster* drawn = NULL; // the next batches' master
		gLastSkyBlitTick.QuadPart -= gSkySnapFreq.QuadPart; // stale: relief alone must bind the program
		auto drawRelief = [&]() {
			fog[0] = 1000.0f; fog[1] = 2000.0f;
			const bool ok = beginStructureFog(surf, st, true, true);
			if (ok) { setBatchMaster(drawn, false); glDrawArrays(GL_QUADS, 0, 4); endStructureFog(st); }
			glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, px);
			return ok;
		};
		check(drawRelief() && maxDiff(ref) <= 1, "Building relief: engine textures draw exactly as stock");
		const unsigned char swapped[4] = { 200, 100, 60, 255 };
		glfn.glActiveTexture(GL_TEXTURE0);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, swapped);
		glfn.glActiveTexture(GL_TEXTURE1);
		drawn = &gBldMasters[0];
		bool lit = drawRelief();
		for (int c = 0; c < 3 && lit; ++c) lit = abs((int)px[(64 * 128 + 32) * 4 + c] - (int)(ref[(64 * 128 + 32) * 4 + c] * 1.5f)) <= 2;
		GLint tex7 = -1;
		glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
		glfn.glActiveTexture(GL_TEXTURE7);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex7);
		glfn.glActiveTexture((GLenum)active);
		check(lit && active == GL_TEXTURE1 && (GLuint)tex7 == keep7 && glGetError() == GL_NO_ERROR,
			"Building relief: swapped texture shaded x1.5 at full slope, unit 7 restored");
		glDeleteTextures(1, &gBldMasters[0].reliefTex);
		gBldMasters.clear();
		drawn = &remaster;
		// Glow core, flat relief, no halo, under a dim blue-ish lightmap (64, 96, 128): the texel keeps the
		// lightmap's colour at full brightness, base * (0.5, 0.75, 1.0), instead of base * lightmap.
		const unsigned char core[4] = { 128, 128, 0, 255 }, dim[4] = { 64, 96, 128, 255 };
		reliefTexel(core);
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
		material(15 * 16 + 15 + 256 * 70);
		drawRelief();
		const int markDim = px[(64 * 128 + 32) * 4 + 3];
		const bool dimRgb = memcmp(px + (64 * 128 + 32) * 4, fullRgb, 3) == 0;
		material(0);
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
			if (ok) { updateStructBloomMark(); setBatchMaster(drawn, false); glDrawArrays(GL_QUADS, 0, 4); endStructureFog(st); }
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
		// Metal (materials.csv, metal 1, roughness 6/15) marks 235 + 6, only with reflections on and only as an unblended
		// batch, at the same colour; a glow core keeps its bloom mark; painted steel (metal 0) marks nothing.
		{
			const float bloomNow = gBloom;
			auto alphaOf = [&](int code, float bloom, float reflect, bool blend, uint8_t* rgb) {
				material(code);
				gBloom = bloom; gReflect = reflect;
				const int a = drawBatch(false, blend);
				memcpy(rgb, &px[(64 * 128 + 32) * 4], 3);
				return a;
			};
			uint8_t offRgb[3], onRgb[3], rgb[3];
			const int metalOff = alphaOf(246, 0.0f, 0.0f, false, offRgb), metalOn = alphaOf(246, 0.0f, 1.0f, false, onRgb);
			const int metalBlend = alphaOf(246, 0.0f, 1.0f, true, rgb), paint = alphaOf(6, 0.0f, 1.0f, false, rgb);
			const int glowCore = alphaOf(246, 1.0f, 1.0f, false, rgb);
			alphaOf(0, bloomNow, 0.0f, false, rgb);
			printf("  metal mark alpha: off %d, on %d, blended %d, painted %d, glow core %d\n", metalOff, metalOn, metalBlend, paint, glowCore);
			check(metalOff == 255 && metalOn == 241 && metalBlend == 255 && paint == 255 && glowCore <= 1 &&
				memcmp(offRgb, onRgb, 3) == 0, "Metal mark: only with reflections on, only unblended metal, colour unchanged, bloom's mark kept");
			// Glass (65536 above the material code: relief B is its mask, not a halo) marks 251 where the mask is white, over
			// metal 1 in the frame too; where it is black the frame's own row holds. It neither glows nor blooms.
			auto relief = [&](uint8_t b, uint8_t a) {
				const unsigned char texel[4] = { 128, 128, b, a };
				reliefTexel(texel);
			};
			uint8_t plainRgb[3], glassRgb[3], haloRgb[3];
			relief(0, 0);
			const int frame = alphaOf(65536, 1.0f, 1.0f, false, plainRgb), metalFrame = alphaOf(65536 + 246, 1.0f, 1.0f, false, rgb);
			relief(255, 0);
			const int glass = alphaOf(65536, 1.0f, 1.0f, false, glassRgb), glassMetal = alphaOf(65536 + 246, 1.0f, 1.0f, false, rgb);
			const int glassOff = alphaOf(65536, 1.0f, 0.0f, false, rgb), glassBlend = alphaOf(65536, 1.0f, 1.0f, true, rgb);
			const int halo = alphaOf(0, 1.0f, 1.0f, false, haloRgb);
			alphaOf(0, bloomNow, 0.0f, false, rgb);
			relief(0, 255);
			printf("  glass mark alpha: glass %d, over metal %d, frame %d, metal frame %d, off %d, blended %d, a halo %d\n",
				glass, glassMetal, frame, metalFrame, glassOff, glassBlend, halo);
			check(glass == 251 && glassMetal == 251 && frame == 255 && metalFrame == 241 && glassOff == 255 && glassBlend == 255 &&
				halo == 255 && memcmp(plainRgb, glassRgb, 3) == 0 && memcmp(plainRgb, haloRgb, 3) != 0,
				"Glass mark: only where the mask is white, the frame keeps its own row, no glow and no bloom");
		}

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
			reliefTexel(uphillU);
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
				setBatchMaster(drawn, shape);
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
			reliefTexel(uphillV);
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
			reliefTexel(flat);
			int plainRed = -1, metalRed = -1, fallbackRed = -1;
			auto drawFront = [&](int& red, bool shape = false, bool fogSync = true) {
				QueryPerformanceCounter(&gViewTick);
				fog[0] = 1000.0f; fog[1] = 2000.0f;
				if (!beginStructureFog(surf, st, fogSync, true, shape)) return;
				setBatchMaster(drawn, shape);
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
			material(15 * 16 + 15); // metal 1, roughness 1
			drawFront(metalRed);
			int shapePlain = -1, shapeMetal = -1;
			drawFront(shapeMetal, true);
			material(0);
			drawFront(shapePlain, true);
			material(15 * 16 + 15);
			printf("  elevator shine: red unlisted %d, metal %d\n", shapePlain, shapeMetal);
			check(abs(shapePlain - 200) <= 1 && shapeMetal >= 245 && glGetError() == GL_NO_ERROR,
				"Elevator shine: a listed metal catches the map's sun; unlisted, unchanged");
			testShadows = 0;
			drawFront(fallbackRed);
			// Sky on smooth metal with the fog not synced, as before the first terrain: a fresh sky picture shows, a
			// stale one does not.
			material(15 * 16); // metal 1, roughness 0
			int skyStale = -1, skyFresh = -1, staleSum = 0, freshSum = 0;
			const LARGE_INTEGER blitWas = gLastSkyBlitTick;
			drawFront(skyStale, false, false);
			for (int c = 0; c < 3; ++c) staleSum += px[(64 * 128 + 32) * 4 + c];
			QueryPerformanceCounter(&gLastSkyBlitTick);
			drawFront(skyFresh, false, false);
			for (int c = 0; c < 3; ++c) freshSum += px[(64 * 128 + 32) * 4 + c];
			gLastSkyBlitTick = blitWas;
			material(15 * 16 + 15);
			printf("  sky on metal without fog sync: red %d stale, %d fresh; sum %d and %d\n", skyStale, skyFresh, staleSum, freshSum);
			check(abs(skyStale - 200) <= 1 && freshSum >= staleSum + 10 && glGetError() == GL_NO_ERROR,
				"Building shine: metal reflects a fresh sky before any terrain was drawn, and none when it is stale");
			// Lamps: no map sun (indoors), the same metal wall under a lightmap that brightens across it (4 texels,
			// 60..180 along u) catches a highlight from the lamp it points to; under an even lightmap of the same
			// mean brightness, or with SetBuildingLamps(0), none. Read in debug view 3 (the shine alone).
			typedef void(APIENTRY * ClientActiveTexture)(GLenum);
			const ClientActiveTexture clientActiveTexture =
				(ClientActiveTexture)wglGetProcAddress("glClientActiveTexture");
			GLuint lampTex = 0;
			GLint keepLight = 0;
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &keepLight); // unit 1 is active here
			glGenTextures(1, &lampTex);
			// texels, first, last: the wall covers this part of a wider sheet, drawn as the engine does, from arrays.
			auto lampGlint = [&](const unsigned char* lightmap, int texels = 4, float first = 0.0f, float last = 1.0f,
				bool box = true) {
				glBindTexture(GL_TEXTURE_2D, lampTex);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, texels, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, lightmap);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
				gBldDebug = 3;
				int best = -1;
				QueryPerformanceCounter(&gViewTick);
				fog[0] = 1000.0f; fog[1] = 2000.0f;
				if (clientActiveTexture && beginStructureFog(surf, st, true, true)) {
					setBatchMaster(drawn, false);
					float light[8][2];
					for (int i = 0; i < 8; ++i) { // a second wall elsewhere in the sheet must not widen the first's part
						light[i][0] = i < 4 ? first + (last - first) * verts[i][0] / 64.0f : i / 8.0f;
						light[i][1] = 0.5f;
					}
					int tris[12] = { 0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7 };
					const int idx[5] = { 12, 12, 0, 0, (int)tris }, vtx[5] = { 8 };
					const int uvs[10] = { 8, 8, 0, 0, 0, 8, 8, 0, 0, (int)light };
					float base[4][2];
					for (int i = 0; i < 4; ++i) {
						base[i][0] = verts[i][0] / 64.0f;
						base[i][1] = verts[i][1] / 64.0f;
					}
					glPushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
					glVertexPointer(3, GL_FLOAT, 16, verts);
					clientActiveTexture(GL_TEXTURE0);
					glEnableClientState(GL_TEXTURE_COORD_ARRAY);
					glTexCoordPointer(2, GL_FLOAT, 0, base);
					clientActiveTexture(GL_TEXTURE1);
					glEnableClientState(GL_TEXTURE_COORD_ARRAY);
					glTexCoordPointer(2, GL_FLOAT, 0, light);
					const bool boxed = box && beginLightBox(4, idx, vtx, uvs);
					glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, tris);
					if (boxed) endLightBox();
					glPopClientAttrib();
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
			// The engine packs walls' lightmaps side by side. A wall (texels 2 to 5, centre to centre) between a bright and
			// a dark one shines exactly as it does alone; without its own edges given, the neighbours read as lamps.
			auto packedRow = [&](const unsigned char* wall, bool box, int* row) {
				unsigned char sheet[32];
				memset(sheet, 240, 8);
				memcpy(sheet + 8, wall, 16);
				memset(sheet + 24, 20, 8);
				const int best = lampGlint(sheet, 8, 2.5f / 8.0f, 5.5f / 8.0f, box);
				for (int x = 0; x < 128; ++x) row[x] = px[(64 * 128 + x) * 4];
				return best;
			};
			int row[128], packedOff = 0;
			const int evenLoose = packedRow(even, false, row), evenPacked = packedRow(even, true, row);
			for (const unsigned char* wall : { peak, ramp }) {
				packedRow(wall, true, row);
				lampGlint(wall, 4, 0.5f / 4.0f, 3.5f / 4.0f);
				for (int x = 0; x < 128; ++x) packedOff = (std::max)(packedOff, abs(row[x] - px[(64 * 128 + x) * 4]));
			}
			GLint boxOn = 1;
			typedef void(APIENTRY * GetVertexAttribiv)(GLuint, GLenum, GLint*);
			((GetVertexAttribiv)wglGetProcAddress("glGetVertexAttribiv"))(7, 0x8622 /* ARRAY_ENABLED */, &boxOn);
			printf("  lamp shine packed between other walls: even %d (edges not given %d), peak and ramp off by %d\n",
				evenPacked, evenLoose, packedOff);
			check(evenLoose >= 20 && evenPacked <= 1 && packedOff <= 1 && !boxOn,
				"Building lamps: a wall's highlight ignores the next wall's lightmap, and the array is switched off again");
			glBindTexture(GL_TEXTURE_2D, (GLuint)keepLight);
			glDeleteTextures(1, &lampTex);
			printf("  lamp shine (debug view, brightest red in a row): sloped lightmap %d, even %d, lamps off %d\n", lampRamp,
				lampEven, lampOff);
			check(lampRamp >= 20 && lampEven <= 1 && lampOff <= 1 && glGetError() == GL_NO_ERROR,
				"Building lamps: indoors a listed metal catches a highlight from the lamp its lightmap brightens towards");
			testShadows = 1;
			gBldShine = shineWas;
			material(0);
			gViewTick.QuadPart = 0; // the tests after this one light relief from the top left
			printf("  shine: red unlisted %d, metal %d, fallback sun %d\n", plainRed, metalRed, fallbackRed);
			check(abs(plainRed - 200) <= 1 && metalRed >= 245 && abs(fallbackRed - 200) <= 1 && glGetError() == GL_NO_ERROR,
				"Building shine: a listed metal catches the map's sun; unlisted, or with the fallback sun, unchanged");
		}

		// Anti-tiling: a 2x2 swapped texture repeated 4x4 times over the quad, listed with its lines locked both ways
		// and every turn allowed, turns some repeats; switched off it draws exactly as before.
		{
			const unsigned char flat[4] = { 128, 128, 0, 0 }, quad2[16] = { 250, 0, 0, 255, 0, 250, 0, 255, 0, 0, 250, 255, 250, 250, 250, 255 };
			const float uvs[4][2] = { { 0, 0 }, { 4, 0 }, { 4, 4 }, { 0, 4 } };
			reliefTexel(flat);
			glfn.glActiveTexture(GL_TEXTURE0);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, quad2);
			glfn.glActiveTexture(GL_TEXTURE1);
			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			glTexCoordPointer(2, GL_FLOAT, 0, uvs);
			unsigned char plain[128 * 128 * 4] = {};
			drawRelief();
			memcpy(plain, px, sizeof(plain));
			const float locked[5] = { 0, 0, 1, 1, 255 };
			memcpy(remaster.at, locked, sizeof(locked));
			remaster.antiTile = true;
			const bool turned = drawRelief() && maxDiff(plain) > 100;
			gAntiTile = false;
			const bool off = drawRelief() && maxDiff(plain) == 0;
			gAntiTile = true;
			// Plain stone (blend path) at Tribes-sized world and texture coordinates, the camera moved 1/2000 of a
			// unit: no patch may move. Narrow perspective views, as about 2000 px across a 90 degree view would show
			// them: an oblique wall (the first port scaled its noise by rounding-prone derivatives and flickered all
			// over) and a floor seen almost edge-on (scaling the noise by octaves still flickered there).
			const float blend[4] = { 0, 0, 0, 1 };
			memcpy(remaster.at, blend, sizeof(blend));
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
			remaster.antiTile = false;
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			check(turned && off && glGetError() == GL_NO_ERROR,
				"Building anti-tiling: a listed texture's repeats turn; SetAntiTile(0) draws exactly as before");
			check(jumps <= 2, "Building anti-tiling: plain stone holds still when the camera moves a hair at Tribes coordinates");
		}

		// Elevator (shape) batches: GL-lit base MODULATE plus the engine's DECAL haze layer on unit 1. The shape
		// program keeps fixed-function vertex lighting, so an engine texture matches stock; a swapped one gets relief.
		reliefTexel(slope);
		drawn = NULL;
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
			if (ok) { setBatchMaster(drawn, true); glDrawArrays(GL_QUADS, 0, 4); endStructureFog(st); }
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
		drawn = &remaster;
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
		glDeleteTextures(1, &remaster.reliefTex);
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
	// Only the building texture gets a picture, colour-scaled to the engine's level 0, and the flush hook has the engine
	// draw with it; the engine's own textures stay as they are.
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
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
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

		// Ticks until every texture in the cache is compared and every picture ordered is on the graphics card.
		auto settle = [&]() {
			for (int i = 0; i < 2000; ++i) {
				tickBuildings();
				bool busy = gBldScanned < *(int*)(cache + 0x08) || !gBldReads.empty() || gBldDecode || gBldUpload;
				for (const BldSwap& s : gBldSwaps) busy |= !s.ready;
				if (!busy) return;
				glFlush(); // in the game, each frame's end does it
				Sleep(1);
			}
		};
		auto pictureOf = [](GLuint t) { const BldSwap* s = swapOf(t); return s ? s->tex : 0u; };
		auto newMaster = [&](const BldMaster& n) { dropBuildingSwaps(false); gBldMasters.assign(1, n); };

		settle();
		const GLuint picture = pictureOf(tex), relief0 = gBldMasters[0].reliefTex;
		int w = 0, wo = 0;
		const std::vector<unsigned char> l2 = levelOf(picture, 2, w); // 8x8 level of the 32x32 picture
		levelOf(picture, 0, wo);
		int maxDiff = 0;
		for (size_t i = 0; i < l2.size() && w == 8; ++i) maxDiff = (std::max)(maxDiff, abs((int)l2[i] - (int)orig[0][i]));
		check(gBldSwaps.size() == 1 && picture && !pictureOf(other) && w == 8 && wo == 32 && maxDiff <= 1 && unitsKept() &&
			glGetError() == GL_NO_ERROR, "Buildings: only the matching texture gets a picture, colour-scaled to the engine's, units restored");
		// The engine draws a model's texture with its alpha into the picture, where bloom reads a low one as glow.
		bool opaque = true;
		for (int level = 0; level < 6; ++level) {
			const std::vector<unsigned char> texels = levelOf(picture, level, w);
			for (size_t i = 3; i < texels.size(); i += 4) opaque = opaque && texels[i] == 255;
		}
		check(opaque, "Buildings: a picture is opaque in every size, so nothing glows by it");
		check(!gBldUpload && !gBldDecode && glIsTexture(relief0), "Buildings: a picture's pixels and relief are on the graphics card only");

		auto paramsOf = [&](GLuint t) {
			const GLenum which[4] = { GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_MAG_FILTER, GL_TEXTURE_MIN_FILTER };
			std::array<GLint, 4> p = {};
			glfn.glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, t);
			for (int i = 0; i < 4; ++i) glGetTexParameteriv(GL_TEXTURE_2D, which[i], &p[i]);
			glBindTexture(GL_TEXTURE_2D, keep);
			glfn.glActiveTexture(GL_TEXTURE2);
			return p;
		};
		bool untouched = paramsOf(tex) == std::array<GLint, 4>{ GL_CLAMP_TO_EDGE, GL_REPEAT, GL_NEAREST, GL_LINEAR_MIPMAP_NEAREST };
		for (int level = 0; level < 4; ++level) untouched = untouched && levelOf(tex, level, w) == orig[level];
		levelOf(tex, 4, w);
		check(untouched && w == 0 && paramsOf(picture) == std::array<GLint, 4>{ GL_CLAMP_TO_EDGE, GL_REPEAT, GL_NEAREST, GL_LINEAR_MIPMAP_LINEAR },
			"Buildings: the engine's texture stays as it was, byte for byte, and the picture has its edges and filter");

		// The engine binds the base texture from +0x244 of its surface: the hook puts the picture's name there for the
		// length of the draw.
		static GLuint drawnWith = 0;
		struct Flush {
			static void __fastcall look(void* s, void*, int, int*, int*, int*, int*, int*, int*, int) {
				drawnWith = *(const GLuint*)((const char*)s + 0x244);
			}
		};
		void* const flushWas = gOrigSurfaceFlush;
		gOrigSurfaceFlush = (void*)&Flush::look;
		auto drawn = [&](GLuint t) { // the texture the engine draws with when t is its own, 0 if the hook loses t
			int none[20] = {}, uvs[20] = { 1 };
			*(GLuint*)(surface + 0x244) = t;
			drawnWith = 0;
			hookSurfaceFlush(surface, NULL, 0, none, none, none, uvs, none, none, 0);
			return *(const GLuint*)(surface + 0x244) == t ? drawnWith : 0u;
		};
		{
			const bool on = drawn(tex) == picture && drawn(other) == other;
			gMode = 0;
			tickBuildings();
			const bool off = drawn(tex) == tex;
			gMode = 5;
			const bool back = drawn(tex) == picture;
			gBldSwaps.front().ready = gBldSwaps.front().seen = false;
			const bool early = drawn(tex) == tex && gBldSwaps.front().seen;
			gBldSwaps.front().ready = true;
			generation = 8; // the engine flushed its cache: before the next tick its names may be other textures'
			const bool flushed = drawn(tex) == tex;
			check(on && off && back && early && flushed && glGetError() == GL_NO_ERROR, "Buildings: the engine draws with the "
				"picture once it is ready, with its own texture in Mode 0 and after a flush, and keeps its own name");
		}

		// The next map has the same texture: its picture is still on the card. The map after it has not, and lets it go.
		{
			gBldMasters[0].mips.clear(); // no pixels and no file: it cannot be decoded again
			settle();
			const bool again = drawn(tex) == picture && gBldSwaps.size() == 1 && gBldMasters[0].reliefTex == relief0;
			names[1] = other;
			generation = 9;
			settle();
			const bool kept = gBldSwaps.size() == 1 && !gBldSwaps.front().used && glIsTexture(picture) && drawn(tex) == tex;
			gBldFlushed = (GetTickCount() - 61000) | 1;
			tickBuildings();
			check(again && kept && gBldSwaps.empty() && !glIsTexture(picture) && !glIsTexture(relief0) && !gBldMasters[0].reliefTex,
				"Buildings: a flush keeps the pictures for the next map; one that map does not use goes after a minute, with its relief");
			names[1] = tex;
		}

		// A texture that the master's first reference does not match (Broadside's bright cold_32b): stock until it is
		// added as an extra reference.
		{
			BldMaster m2;
			const bool built = makeBuildingMaster("ext_test2", look.data(), 8, 8, mas.data(), 32, 32, m2);
			names[0] = tex;
			*(int*)(cache + 0x08) = 1;
			newMaster(m2);
			settle();
			const bool without = gBldSwaps.empty();
			const bool added = addBuildingRef(gBldMasters[0], orig[0].data(), 8, 8) &&
				!addBuildingRef(gBldMasters[0], orig[1].data(), 4, 4);
			generation = 10;
			settle();
			check(built && without && added && gBldSwaps.size() == 1 && pictureOf(tex) && unitsKept() &&
				glGetError() == GL_NO_ERROR, "Buildings: a texture matching only an extra reference gets the picture");
		}

		// A see-through effect frame (alpha below 255, junk colour under its clear pixels) beside an opaque texture of the
		// same colours: the clear master matches only the frame, keeps its own alpha and gets no relief.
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
			newMaster(mf);
			settle();
			const std::vector<unsigned char> f2 = levelOf(pictureOf(fxTex), 2, w); // 8x8 level of the 32x32 picture
			int alphaDiff = 255, colourDiff = 255;
			if (w == 8) {
				alphaDiff = colourDiff = 0;
				for (int i = 0; i < 64; ++i) {
					alphaDiff = (std::max)(alphaDiff, abs((int)f2[i * 4 + 3] - (int)fx[i * 4 + 3]));
					if (fx[i * 4 + 3] >= 128) // the colour fit, weighted by alpha, scales the 1.5x master back
						for (int c = 0; c < 3; ++c) colourDiff = (std::max)(colourDiff, abs((int)f2[i * 4 + c] - (int)fx[i * 4 + c]));
				}
			}
			check(built && gBldSwaps.size() == 1 && !pictureOf(solidTex) && alphaDiff <= 1 && colourDiff <= 2 &&
				!gBldMasters[0].reliefTex && unitsKept() && glGetError() == GL_NO_ERROR,
				"Buildings: a see-through effect frame gets a picture with its own alpha; its opaque look-alike stays stock");
			glDeleteTextures(1, &fxTex);
			glDeleteTextures(1, &solidTex);
		}

		// Object lights: blink frames are separate textures. The scan finds each stock frame, orders no picture, and gives
		// it a strength from its brightness where it covers: the bright frame near 1, the dim one less, the clear "off"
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
			dropBuildingSwaps(false);
			gBldMasters.clear();
			settle();
			const float kb = lightBloom(tex[0]), kd = lightBloom(tex[1]), ko = lightBloom(tex[2]), kx = lightBloom(tex[3]);
			printf("  lights: bright %.2f dim %.2f off %.2f other %.2f\n", kb, kd, ko, kx);
			check(fabsf(kb - 250.0f / 255.0f) < 0.01f && fabsf(kd - 95.0f / 255.0f) < 0.01f && ko == 0.0f && kx == 0.0f &&
				gBldSwaps.empty() && unitsKept() && glGetError() == GL_NO_ERROR,
				"Lights: each blink frame is found with its own bloom strength; the off frame and another colour get none");
			{
				const float bloomWas = gBloom;
				gBloom = 1.0f;
				const unsigned before = gLightDraws;
				drawn(tex[0]);
				const unsigned lit = gLightDraws;
				gMode = 0;
				drawn(tex[0]);
				gMode = 5;
				check(lit == before + 1 && gLightDraws == lit, "Lights: marked for bloom in Mode 5, not in stock");
				gBloom = bloomWas;
			}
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
			dropBuildingSwaps(false);
			gBldLights.clear();
			glDeleteTextures(4, tex);
		}

		// Only the reference is loaded: the first match orders the master's decode. Two copies of the texture share one
		// picture; one half as bright, as another map's palette makes it, gets its own. Switched off, buildings leave the
		// graphics card, and on again they are decoded anew.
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
			std::vector<unsigned char> dim = orig[0];
			for (size_t i = 0; i < dim.size(); ++i) if (i % 4 < 3) dim[i] /= 2;
			GLuint lazy[3] = {};
			glGenTextures(3, lazy);
			glfn.glActiveTexture(GL_TEXTURE0);
			for (int i = 0; i < 3; ++i) {
				glBindTexture(GL_TEXTURE_2D, lazy[i]);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, (i == 2 ? dim : orig[0]).data());
				names[i] = lazy[i];
			}
			glBindTexture(GL_TEXTURE_2D, keep);
			glfn.glActiveTexture(GL_TEXTURE2);
			BldMaster r;
			const bool refOnly = makeBuildingRef("ext_lazy", orig[0].data(), 8, 8, r) && r.mips.empty();
			gBldDir = bldDir;
			*(int*)(cache + 0x08) = *(int*)(cache + 0x0c) = 3;
			newMaster(r);
			settle();
			auto off8 = [&](GLuint t, const std::vector<unsigned char>& want) { // how far its 8x8 level is from want
				const std::vector<unsigned char> got = levelOf(pictureOf(t), 2, w);
				int most = w == 8 ? 0 : 255;
				for (size_t i = 0; i < got.size() && w == 8; ++i) most = (std::max)(most, abs((int)got[i] - (int)want[i]));
				return most;
			};
			const int offBright = off8(lazy[0], orig[0]), offDim = off8(lazy[2], dim);
			const std::vector<unsigned char> first = levelOf(pictureOf(lazy[0]), 0, w);
			const GLuint relief = gBldMasters[0].reliefTex;
			printf("  shared pictures: %d for 3 textures, colours off by %d and %d\n", (int)gBldSwaps.size(), offBright, offDim);
			check(refOnly && gBldSwaps.size() == 2 && w == 32 && pictureOf(lazy[0]) == pictureOf(lazy[1]) &&
				pictureOf(lazy[0]) != pictureOf(lazy[2]) && offBright <= 1 && offDim <= 1 && relief && !gBldDecode && !gBldUpload &&
				unitsKept() && glGetError() == GL_NO_ERROR,
				"Buildings: a master is decoded on demand; copies share a picture, one in other colours gets its own");

			gBldEnabled = false;
			tickBuildings();
			const bool gone = gBldSwaps.empty() && !glIsTexture(relief) && drawn(lazy[0]) == lazy[0];
			gBldEnabled = true;
			settle();
			check(gone && gBldSwaps.size() == 2 && levelOf(pictureOf(lazy[0]), 0, w) == first && gBldMasters[0].reliefTex &&
				glGetError() == GL_NO_ERROR, "Buildings: switched off they leave the graphics card, on again they look the same");

			// The Fast preset: a picture over its limit comes without its largest size and without the relief nothing draws.
			// Shine asked for afterwards brings the relief, and the next preset the whole picture. Packing is another check's.
			{
				const std::vector<unsigned char> half = levelOf(pictureOf(lazy[0]), 1, w);
				const int presetWas = gCurrentPreset, mostWas = gBldMost;
				int across = 0;
				gBldMost = 16;
				applyPresetInternal(8, false, false);
				gBldPack = false;
				settle(); // the first tick drops the old ones
				settle();
				const bool lean = gBldSwaps.size() == 2 && levelOf(pictureOf(lazy[0]), 0, across) == half && across == 16 && !gBldMasters[0].reliefTex;
				gBldShine = 0.2f;
				settle();
				settle();
				const bool relit = gBldMasters[0].reliefTex && levelOf(pictureOf(lazy[0]), 0, across) == half && across == 16;
				gBldPack = true; // what the preset had set
				applyPresetInternal(presetWas, false, false);
				settle();
				settle();
				const bool whole = levelOf(pictureOf(lazy[0]), 0, across) == first && across == 32 && gBldMasters[0].reliefTex;
				gBldMost = mostWas;
				printf("  Fast preset: smaller pictures without relief %d, relief when wanted %d, whole again %d\n", lean, relit, whole);
				check(lean && relit && whole && !packing() && glGetError() == GL_NO_ERROR,
					"Buildings: the Fast preset leaves out the largest size and unused reliefs, other settings bring them back");
			}

			// On a card with 4 GB or less the pictures come packed, on a larger or unknown one they do not. Each change loads them anew.
			if (glfn.glCompressedTexImage2D) {
				bool right = true;
				for (int mb : { 4096, 6144, 2048, 0 }) {
					gCardMb = mb;
					settle(); // the first tick drops the old ones
					settle();
					const GLuint picture = pictureOf(lazy[0]);
					GLint packed = -1;
					glfn.glActiveTexture(GL_TEXTURE0);
					glBindTexture(GL_TEXTURE_2D, picture);
					glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, 0x86A1 /* GL_TEXTURE_COMPRESSED */, &packed);
					glBindTexture(GL_TEXTURE_2D, keep);
					glfn.glActiveTexture(GL_TEXTURE2);
					printf("  card with %d MB: picture %s\n", mb, !picture ? "missing" : packed == 1 ? "packed" : "not packed");
					right = right && picture && packed == (mb == 4096 || mb == 2048);
				}
				check(right && glGetError() == GL_NO_ERROR, "Buildings: a card with 4 GB or less gets packed pictures, any other the full ones");
			}

			// Of two pictures to decode, the one whose texture is being drawn goes first. One that cannot be decoded is given
			// up: its texture stays stock and is not asked for again on this map.
			newMaster(m);
			gBldSwaps.push_back({ 0 });
			gBldSwaps.push_back({ 0 });
			gBldSwaps.back().seen = true;
			pumpBuildingDecode();
			const bool order = gBldDecode && gBldDecode->swap == &gBldSwaps.back();
			r.name = "ext_missing";
			newMaster(r);
			settle();
			check(order && gBldMasters[0].failed && gBldSwaps.empty() && gSwapOf.empty() && drawn(lazy[0]) == lazy[0] && unitsKept() &&
				glGetError() == GL_NO_ERROR, "Buildings: a texture on the screen is decoded first; a missing master leaves its texture stock");
			dropBuildingSwaps(false);

			// Brings a master's pixels to the card as the tick does. The number of pieces, 0 if it is shown before the last.
			auto bring = [&](const BldMaster& n) {
				newMaster(BldMaster());
				gBldSwaps.push_back({ 0, {}, { GL_REPEAT, GL_REPEAT, GL_LINEAR } });
				gBldUpload = new BldDecode();
				gBldUpload->swap = &gBldSwaps.back();
				gBldUpload->out = n;
				glfn.glActiveTexture(GL_TEXTURE0);
				int pieces = 0;
				bool early = false;
				for (; pieces < 100 && gBldUpload; ++pieces) {
					early |= gBldSwaps.back().ready;
					uploadBuildingPiece();
				}
				return gBldSwaps.size() == 1 && gBldSwaps.back().ready && !early ? pieces : 0;
			};
			{
				std::vector<unsigned char> noise(1024 * 1024 * 4);
				uint32_t seed = 3;
				for (unsigned char& b : noise) b = (unsigned char)((seed = seed * 1664525u + 1013904223u) >> 24);
				BldMaster big;
				big.rw = big.rh = 8;
				const bool built = buildMasterPixels(noise, 1024, 1024, big, false);
				const int pieces = bring(big);
				bool same = pieces > 0;
				glfn.glActiveTexture(GL_TEXTURE2);
				for (int level = 0; same && level < 11; ++level) same = levelOf(gBldSwaps.back().tex, level, w) == big.mips[level];
				glfn.glActiveTexture(GL_TEXTURE0);
				check(built && same && pieces == 14 && glGetError() == GL_NO_ERROR,
					"Buildings: a 1024x1024 picture arrives unchanged in 4 pieces and 10 smaller sizes, and is shown after the last");
			}

			// Reliefs of noise, one without a mask, one with: all four bytes of the second and the slope's two of the first
			// reach the card in every size, and the sizes are the relief's averages.
			{
				uint32_t seed = 1;
				dropBuildingSwaps(false);
				gBldMasters.assign(2, BldMaster());
				gBldMasters[1].glow = true;
				bool same = true;
				int off = 0;
				for (int k = 0; k < 2; ++k) {
					BldMaster& n = gBldMasters[k];
					const int bytes = k ? 4 : 2;
					n.relief.resize((size_t)BLD_RELIEF * BLD_RELIEF * 4);
					for (unsigned char& b : n.relief) b = (unsigned char)((seed = seed * 1664525u + 1013904223u) >> 24);
					const std::vector<unsigned char> full = n.relief;
					std::vector<unsigned char> exact(full.size()), got(full.size());
					addReliefMips(n);
					glfn.glActiveTexture(GL_TEXTURE0);
					uploadBuildingRelief(k, n.relief);
					GLint was = 0;
					glGetIntegerv(GL_TEXTURE_BINDING_2D, &was);
					glBindTexture(GL_TEXTURE_2D, n.reliefTex);
					size_t at = 0;
					for (int level = 0, s = BLD_RELIEF; s; ++level, s /= 2) {
						glGetTexImage(GL_TEXTURE_2D, level, k ? GL_RGBA : GL_RG, GL_UNSIGNED_BYTE, got.data());
						same = same && !memcmp(got.data(), &n.relief[at], (size_t)s * s * bytes);
						boxDownRgba(full.data(), BLD_RELIEF, BLD_RELIEF / s, BLD_RELIEF / s, exact.data(), s, s);
						for (size_t i = 0; i < (size_t)s * s * bytes; ++i)
							off = (std::max)(off, abs((int)n.relief[at++] - (int)exact[i / bytes * 4 + i % bytes]));
					}
					same = same && at == n.relief.size();
					glBindTexture(GL_TEXTURE_2D, (GLuint)was);
					glDeleteTextures(1, &n.reliefTex);
				}
				glfn.glActiveTexture(GL_TEXTURE2);
				check(same && glGetError() == GL_NO_ERROR, "Buildings: a relief reaches the graphics card unchanged, two bytes a texel without a mask");
				printf("  relief sizes: %d of 255 from the exact average at most\n", off);
				check(off <= 2, "Buildings: the relief's smaller sizes are its averages");
			}

			// Packed, a picture of soft shades and hard edges comes back from the card's own decoder with 42 dB or more,
			// 30 dB in its smaller sizes, in a quarter of the bytes, and opaque in every size. Noise stays unpacked.
			if (!glfn.glCompressedTexImage2D) {
				printf("  no BC7 on this graphics card: packing not checked\n");
			} else {
				std::vector<unsigned char> pic(256 * 256 * 4), noise(pic.size());
				uint32_t seed = 7;
				for (size_t i = 0; i < pic.size(); i += 4) {
					const int x = (int)(i / 4) % 256, y = (int)(i / 4) / 256, bolt = (x % 64 - 32) * (x % 64 - 32) + (y % 64 - 32) * (y % 64 - 32) < 150 ? 60 : 0;
					pic[i] = (unsigned char)(90 + x / 4 + bolt);
					pic[i + 1] = (unsigned char)(80 + y / 4 + bolt);
					pic[i + 2] = (unsigned char)(y % 64 < 3 ? 30 : 70 + (x + y) / 8 + bolt / 2);
					for (int c = 0; c < 3; ++c) noise[i + c] = (unsigned char)((seed = seed * 1664525u + 1013904223u) >> 24);
					pic[i + 3] = noise[i + 3] = 255;
				}
				BldMaster p, q;
				p.rw = p.rh = q.rw = q.rh = 64;
				bool built = buildMasterPixels(pic, 256, 256, p, false) && buildMasterPixels(noise, 256, 256, q, false);
				fitBuildingPixels(p, p.sum);
				fitBuildingPixels(q, q.sum);
				const std::vector<std::vector<uint8_t>> want = p.mips, wantNoise = q.mips;
				packBuildingPixels(p);
				packBuildingPixels(q);
				built = built && p.packed && p.mips[0].size() * 4 == want[0].size() && bring(p) == (int)want.size();
				if (built) glBindTexture(GL_TEXTURE_2D, gBldSwaps.back().tex);
				double lowest[2] = { 99.0, 99.0 }; // of the full size, of the next three
				bool alpha = built;
				for (size_t level = 0; built && level < want.size(); ++level) {
					std::vector<uint8_t> got(want[level].size() + 64); // AMD writes 16 bytes and more for sizes under 4 x 4
					glGetTexImage(GL_TEXTURE_2D, (GLint)level, GL_RGBA, GL_UNSIGNED_BYTE, got.data());
					double sq = 0.0;
					for (size_t i = 0; i < want[level].size(); i += 4) {
						alpha = alpha && got[i + 3] == 255;
						for (int c = 0; c < 3; ++c) sq += ((double)got[i + c] - want[level][i + c]) * ((double)got[i + c] - want[level][i + c]);
					}
					double& low = lowest[level > 0];
					if (level < 4) low = (std::min)(low, 10.0 * log10(255.0 * 255.0 / (std::max)(1e-6, sq / (want[level].size() / 4 * 3))));
				}
				printf("  packed textures: %.1f dB, smaller sizes %.1f dB at least\n", lowest[0], lowest[1]);
				check(built && alpha && lowest[0] >= 42.0 && lowest[1] >= 30.0 && glGetError() == GL_NO_ERROR,
					"Buildings: packed for the card, a texture keeps its look in a quarter of the memory");
				check(!q.packed && q.mips == wantNoise, "Buildings: a texture that packing would spoil stays as it is");
			}
			glBindTexture(GL_TEXTURE_2D, 0);
			glDeleteTextures(3, lazy);
			DeleteFileA((bldDir + "\\ext_lazy.png").c_str());
			RemoveDirectoryA(bldDir.c_str());
		}

		dropBuildingSwaps(false);
		gOrigSurfaceFlush = flushWas;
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

		// L4: a view whose size is not a multiple of 4 must still bloom marks in its last columns and rows. The
		// quarter targets round up to 32x32 for a 127x127 view and the composite maps by the real view size; a
		// mark at x/y 124..126 sits past the last full 4x4 block of a truncated 31-wide target and would be lost.
		{
			const float shaftsWas = gSunShafts, toneWas = gToneCurve, gradeStrWas = gGradeStrength;
			const int gradeWas = gGrade, bloomDbgWas = gBloomDebug, aoDbgWas = gAoDebug;
			const float aoWas = gAo;
			gSunShafts = 0.0f; gToneCurve = 0.0f; gGrade = 0; gGradeStrength = 0.0f;
			gBloomDebug = 0; gAoDebug = 0; gAo = 0.0f;
			auto edgeScene = [&]() {
				glClearColor(128.0f / 255.0f, 128.0f / 255.0f, 128.0f / 255.0f, 1.0f);
				glClear(GL_COLOR_BUFFER_BIT);
				glEnable(GL_SCISSOR_TEST);
				glScissor(124, 120, 3, 7);
				glClearColor(0.1f, 0.4f, 1.0f, 0.0f);
				glClear(GL_COLOR_BUFFER_BIT);
				glDisable(GL_SCISSOR_TEST);
				gGlowSeen = true;
			};
			auto blueSpill = [](const uint8_t* on, const uint8_t* off) {
				long s = 0;
				for (int y = 114; y <= 119; ++y)
					for (int x = 114; x <= 123; ++x) {
						const int i = (y * 127 + x) * 4;
						s += (int)on[i + 2] - (int)off[i + 2];
					}
				return s;
			};
			gBloom = 0.0f;
			edgeScene();
			applyFxaa(0, 0, 127, 127);
			glReadPixels(0, 0, 127, 127, GL_RGBA, GL_UNSIGNED_BYTE, line);
			gBloom = 1.0f;
			edgeScene();
			applyFxaa(0, 0, 127, 127);
			glReadPixels(0, 0, 127, 127, GL_RGBA, GL_UNSIGNED_BYTE, bl);
			const long spillEdge = blueSpill(bl, line);
			const bool used = !gGlowSeen; // each view needs its own
			edgeScene();
			gGlowSeen = false;
			applyFxaa(0, 0, 127, 127);
			glReadPixels(0, 0, 127, 127, GL_RGBA, GL_UNSIGNED_BYTE, bl);
			const bool idle = memcmp(bl, line, 127 * 127 * 4) == 0;
			printf("  bloom odd size: glow mark at 124..126 x 120..126, spilled blue beside it %ld (targets %d x %d)\n",
				spillEdge, (int)gBloomW, (int)gBloomH);
			check(used && idle, "Bloom: no pass at all in a view where nothing marked its glow");
			gSunShafts = shaftsWas; gToneCurve = toneWas; gGrade = gradeWas; gGradeStrength = gradeStrWas;
			gBloomDebug = bloomDbgWas; gAoDebug = aoDbgWas; gAo = aoWas;
			check(spillEdge > 100 && gBloomW == 32 && gBloomH == 32 && glGetError() == GL_NO_ERROR,
				"Bloom: a 127x127 view still spills glow marks in its last columns and rows (L4)");
		}

		{ // A force field's strength: 0.5 leaves alpha 0.7 * 0.5 whatever the field's own alpha; 0 does not mark
			gBloom = 1.0f;
			auto field = [&](float srcAlpha, float k) {
				glClearColor(0.5f, 0.5f, 0.5f, 1.0f);
				glClear(GL_COLOR_BUFFER_BIT);
				glEnable(GL_BLEND);
				glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
				FieldMarkState fm;
				const bool marked = beginFieldMark(fm, false, k);
				glColor4f(0.2f, 0.4f, 1.0f, srcAlpha);
				glRectf(-1.0f, -1.0f, 1.0f, 1.0f);
				if (marked) endFieldMark(fm);
				glDisable(GL_BLEND);
				glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
				uint8_t px[4] = {};
				glReadPixels(60, 60, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
				return marked ? (int)px[3] : -1;
			};
			const int half = field(0.5f, 0.5f), halfOpaque = field(1.0f, 0.5f), full = field(0.5f, 1.0f), none = field(0.5f, 0.0f);
			printf("  force field strength: 0.5 alpha %d (opaque %d), 1 alpha %d, 0 %d\n", half, halfOpaque, full, none);
			check(abs(half - 89) <= 2 && abs(halfOpaque - 89) <= 2 && full == 0 && none == -1 && glGetError() == GL_NO_ERROR,
				"Force field: its bloom strength sets the mark, whatever its own alpha; 0 leaves it unmarked");
			check(wallBloomMost("miragelt") == 0.0f && wallBloomMost("Raindance") == 1.0f && wallBloomMost("") == 1.0f &&
				wallBloomMost(NULL) == 1.0f, "Force field walls: off on MirageLT only");
		}
		{ // A partly lit lamp: the second draw marks only where the mask is white, and changes no colour, depth or state
			char self[0x248] = {};
			GLuint own = 0, was2d = 0;
			glfn.glActiveTexture(GL_TEXTURE0);
			glGetIntegerv(GL_TEXTURE_BINDING_2D, (GLint*)&was2d);
			glGenTextures(1, &own);
			const uint8_t white[4] = { 200, 100, 50, 255 };
			glBindTexture(GL_TEXTURE_2D, own);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
			gBldLights.assign(1, BldLight());
			BldLight& l = gBldLights[0];
			l.name = "lamp"; l.w = 4; l.h = 1;
			for (int i = 0; i < 4; ++i) { // a dark half, a lit half
				const uint8_t v = i < 2 ? 40 : 204;
				l.rgba.insert(l.rgba.end(), { v, v, 0, 255 });
				l.mask.push_back(i < 2 ? 0 : 255);
			}
			l.bright = lightBrightness(l);
			uploadLampMask(0);
			gLightTex.assign(1, { own, 0 });
			*(GLuint*)(self + 0x244) = own;
			const GLuint mask = TEX_ID_LAMP_MASKS;
			const float k = lightBloom(own);
			const bool found = lightOf(own) == &gBldLights[0] && !lightOf(own + 1);
			void* const flushWas = gOrigSurfaceFlush;
			struct Fake {
				static void __fastcall flush(void* s, void*, int, int*, int*, int*, int*, int*, int*, int) {
					glBindTexture(GL_TEXTURE_2D, *(const GLuint*)((const char*)s + 0x244));
					glBegin(GL_QUADS);
					glTexCoord2f(0, 0); glVertex3f(-1, -1, 0.5f); glTexCoord2f(1, 0); glVertex3f(1, -1, 0.5f);
					glTexCoord2f(1, 1); glVertex3f(1, 1, 0.5f); glTexCoord2f(0, 1); glVertex3f(-1, 1, 0.5f);
					glEnd();
				}
			};
			gOrigSurfaceFlush = (void*)&Fake::flush;
			glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glEnable(GL_TEXTURE_2D);
			glEnable(GL_DEPTH_TEST);
			glDepthFunc(GL_LESS);
			glDepthMask(GL_TRUE);
			glDisable(GL_BLEND);
			glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
			Fake::flush(self, NULL, 0, 0, 0, 0, 0, 0, 0, 0);
			const bool drew = drawLampMark(self, mask, 0.5f, 0, 0, 0, 0, 0, 0, 0, 0);
			uint8_t darkPx[4], litPx[4];
			glReadPixels(20, 60, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, darkPx);
			glReadPixels(108, 60, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, litPx);
			GLint func = 0;
			glGetIntegerv(GL_DEPTH_FUNC, &func);
			const bool state = func == GL_LESS && !glIsEnabled(GL_BLEND) && !glIsEnabled(GL_POLYGON_OFFSET_FILL) &&
				*(GLuint*)(self + 0x244) == own;
			printf("  lamp mask: strength %.2f, dark half alpha %d, lit half alpha %d, colours %d,%d,%d and %d,%d,%d\n", k,
				darkPx[3], litPx[3], darkPx[0], darkPx[1], darkPx[2], litPx[0], litPx[1], litPx[2]);
			check(drew && fabsf(k - 0.8f) < 0.01f && found && darkPx[3] == 255 && abs(litPx[3] - 89) <= 2 &&
				memcmp(darkPx, white, 3) == 0 && memcmp(litPx, white, 3) == 0 && state && glGetError() == GL_NO_ERROR,
				"Lamp mask: only the lit part is marked, at its strength; colours, depth test and the engine's texture stay");
			gOrigSurfaceFlush = flushWas;
			gLightTex.clear();
			gBldLights.clear();
			glDisable(GL_DEPTH_TEST);
			glDisable(GL_TEXTURE_2D);
			glDepthFunc(GL_LEQUAL);
			glBindTexture(GL_TEXTURE_2D, was2d);
			glDeleteTextures(1, &own);
			const GLuint maskTex = TEX_ID_LAMP_MASKS;
			glDeleteTextures(1, &maskTex);
		}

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
		// Model screens: a swapped whole-screen master at bloom strength 0.5 leaves alpha 0.35 and its colour, blended or
		// not (shapes draw blended); a texture that is not one is not marked.
		{
			BldMaster scr;
			scr.glow = scr.glowWhole = true; scr.bloomDim = 50;
			auto screenQuad = [&](int x, const BldMaster* m, bool blend, uint8_t out[4], GLint after[2], GLfloat color[4]) {
				if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
				glBlendFunc(GL_ONE, GL_ZERO);
				glfn.glBlendColor(0.1f, 0.2f, 0.3f, 0.4f);
				ScreenMarkState sm;
				const bool marked = beginScreenMark(sm, m) == SCREEN_MARKED;
				glColor4f(0.9f, 0.6f, 0.2f, 1.0f);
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
			screenQuad(0, &scr, false, on, onAfter, onColor);
			screenQuad(16, NULL, false, other, otherAfter, c2);
			screenQuad(32, &scr, true, blended, blendedAfter, c3);
			printf("  screens: marked %d,%d,%d alpha %d (blend on after %d, colour alpha %.2f); other texture alpha %d; "
				"blended alpha %d\n", on[0], on[1], on[2], on[3], onAfter[0], onColor[3], other[3], blended[3]);
			check(abs(on[3] - 89) <= 2 && abs(on[0] - 230) <= 1 && abs(on[1] - 153) <= 1 && onAfter[0] == GL_FALSE &&
				onAfter[1] == GL_ZERO && fabsf(onColor[3] - 0.4f) < 0.01f && fabsf(onColor[0] - 0.1f) < 0.01f &&
				other[3] == 255 && abs(blended[3] - 89) <= 2 && blendedAfter[0] == GL_TRUE && glGetError() == GL_NO_ERROR,
				"Screens: a model screen marks bloom at its bloom.csv strength with its colour as stock, blended or not; "
				"other textures are not marked; blend state and colour restored");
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
		auto scene = [&](bool indoor = false) {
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
			indoor ? captureAoIndoor() : captureAoView();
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
		// Deep inside a base only a building tells where the camera looks (captureCamera in its hook).
		glMatrixMode(GL_MODELVIEW);
		glLoadIdentity();
		glRotatef(-90.0f, 1.0f, 0.0f, 0.0f); // Tribes: Z up, looking along +Y
		glTranslatef(-3.0f, -5.0f, -7.0f);
		gViewTick.QuadPart = gSkySnapFreq.QuadPart = 0; // as when a map starts there: no terrain has set the clock's rate
		captureCamera();
		glLoadIdentity();
		check(gViewTick.QuadPart != 0 && gSkySnapFreq.QuadPart > 0 && fabsf(gViewPos[0] - 3) + fabsf(gViewPos[1] - 5) + fabsf(gViewPos[2] - 7) < 1e-4f &&
			fabsf(gViewRot[5] + 1) < 1e-4f && fabsf(gViewRot[7] - 1) < 1e-4f, // world +Y is ahead, world up is up
			"Camera: its place and direction come from the world view matrix, at a building as at terrain");
		gViewPos[0] = gViewPos[1] = gViewPos[2] = 0.0f; // the shape shadow tests below stand at the origin
		gViewTick.QuadPart = 0;
		for (int i = 0; i < 9; ++i) gViewRot[i] = i % 4 == 0 ? 1.0f : 0.0f;
		gSunShadow = 0.5f;
		scene(); applyFxaa(0, 0, 128, 128); glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, noSun);
		gPlanetShadowDir = awayFromSun; gPlanetShadows = &shadowsOn;
		// Deep inside a base only buildings are drawn: the same occlusion as with terrain in view, and no sun shadow.
		{
			static uint8_t in[128 * 128 * 4];
			gAo = 1.0f;
			scene(true); applyFxaa(0, 0, 128, 128); glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, in);
			const bool sameAsOutside = memcmp(in, on, sizeof(in)) == 0 && !gAoIndoor && !gAoProjValid;
			applyFxaa(0, 0, 128, 128); glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, dbg);
			const bool once = memcmp(in, dbg, sizeof(in)) == 0;
			scene(true); // terrain after the building takes over; a building after terrain leaves its view and drop alone
			const bool first = gAoIndoor && !gAoProjValid;
			gAoProjValid = true; gAoIndoor = false; gGroundDrop = 0.3f;
			captureAoIndoor();
			const bool terrainKept = !gAoIndoor && gAoProjValid && gGroundDrop == 0.3f;
			gAoIndoor = true;
			discardPostView();
			const bool discarded = !gAoIndoor && !gAoProjValid;
			gAo = 0.0f;
			scene(true); applyFxaa(0, 0, 128, 128); glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, in);
			glDisable(GL_DEPTH_TEST);
			printf("  occlusion with no terrain drawn: same as with it %d, used once %d, terrain's view kept %d, discarded %d, "
				"at 0 untouched %d\n", sameAsOutside, once, first && terrainKept, discarded, memcmp(in, off, sizeof(in)) == 0);
			check(sameAsOutside && once && first && terrainKept && discarded && memcmp(in, off, sizeof(in)) == 0 &&
				glGetError() == GL_NO_ERROR,
				"AO: with only buildings drawn, the same occlusion and no sun shadow; terrain's own view wins");
		}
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

	// Light bounce: a grey floor 1 m below the eye with a red wall 2 m ahead across the left half, no terrain hook (a
	// sealed room). The floor by the wall turns redder at the same brightness; the open floor, the sky and alpha stay.
	// A blue card 0.5 m in front of the wall, facing the camera, leaves no blue halo on it. Green smoke drawn after the
	// solid view gives no light. At 0 nothing is drawn or made; state is restored after.
	{
		const bool fxaaWas = gFxaa;
		const float sharpenWas = gSharpen, bloomWas = gBloom, visWas = gLastTrsVisDist;
		gFxaa = false; gSharpen = 0.0f; gBloom = 0.0f; gAo = 0.0f; gLastTrsVisDist = 0.0f;
		glfn.glUseProgram(0);
		for (int u = 7; u >= 0; --u) { glfn.glActiveTexture(GL_TEXTURE0 + u); glDisable(GL_TEXTURE_2D); }
		glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST); glDisable(GL_FOG); glDisable(GL_ALPHA_TEST); glDisable(GL_CULL_FACE);
		glViewport(0, 0, 128, 128);
		auto quad = [](float x0, float y0, float z0, float x1, float y1, float z1) { // upright, or flat when y0 == y1
			glBegin(GL_QUADS);
			glVertex3f(x0, y0, z0); glVertex3f(x1, y0, y0 == y1 ? z0 : z1); glVertex3f(x1, y1, z1); glVertex3f(x0, y1, y0 == y1 ? z1 : z0);
			glEnd();
		};
		char solidImage[8] = {}, clearImage[8] = {};
		clearImage[4] = 1;
		bool late = false; // the card is drawn after the first see-through image, as a gun or a sorted player might be
		auto scene = [&](float light, bool card, bool smoke, bool noted) {
			glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-0.1, 0.1, -0.1, 0.1, 0.1, 100.0);
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			glClearColor(0.4f, 0.5f, 0.6f, 0.5f);
			glClearDepth(1.0);
			glDepthMask(GL_TRUE);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glEnable(GL_DEPTH_TEST);
			glDepthFunc(GL_LEQUAL);
			captureBounceView("test");
			glColor4f(0.5f * light, 0.5f * light, 0.5f * light, 1.0f);
			quad(-10.0f, -1.0f, -0.5f, 40.0f, -1.0f, -40.0f);
			glColor4f(0.9f * light, 0.15f * light, 0.15f * light, 1.0f);
			quad(-10.0f, -1.0f, -2.0f, 0.0f, 3.0f, -2.0f);
			auto figure = [&] { glColor4f(0.1f, 0.1f, 1.0f, 1.0f); quad(-1.0f, -1.0f, -1.5f, -0.5f, 0.6f, -1.5f); };
			if (card && !late) figure();
			noteSeeThrough(solidImage);
			if (late) {
				noteSeeThrough(clearImage);
				figure();
			}
			if (smoke) {
				if (noted) noteSeeThrough(clearImage);
				glDepthMask(GL_FALSE); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
				glColor4f(0.0f, 1.0f, 0.0f, 0.8f);
				quad(-10.0f, -0.95f, -1.9f, 0.0f, 3.0f, -1.9f);
				glDisable(GL_BLEND); glDepthMask(GL_TRUE);
			}
			glMatrixMode(GL_PROJECTION); glLoadIdentity();
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
		};
		static uint8_t off[128 * 128 * 4], on[128 * 128 * 4], dbg[128 * 128 * 4], other[128 * 128 * 4];
		auto grab = [](uint8_t* px) { glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, px); };
		auto run = [&](uint8_t* px, float light, bool card, bool smoke, bool noted) {
			scene(light, card, smoke, noted); applyFxaa(0, 0, 128, 128); grab(px);
		};
		auto at = [](const uint8_t* px, int x, int y, int c) { return (int)px[(y * 128 + x) * 4 + c]; };
		auto luma = [&](const uint8_t* px, int i) { return 0.2126f * px[i * 4] + 0.7152f * px[i * 4 + 1] + 0.0722f * px[i * 4 + 2]; };
		auto brighter = [&](const uint8_t* a, const uint8_t* b) { // the largest change of any pixel's brightness
			float most = 0.0f;
			for (int i = 0; i < 128 * 128; ++i) most = (std::max)(most, fabsf(luma(a, i) - luma(b, i)));
			return most;
		};
		gBounce = 0.0f; gBounceDebug = 0;
		scene(1.0f, false, true, true);
		const bool idle = !gBounceView && !gBounceClean && !gBounceCleanW;
		grab(off); applyFxaa(0, 0, 128, 128); grab(on);
		check(idle && !gBounceProg && !gBounceW && memcmp(off, on, sizeof(off)) == 0,
			"Light bounce at 0: nothing captured, made or drawn; the frame is unchanged");
		scene(1.0f, false, false, false); grab(off);
		gBounce = 1.0f;
		scene(1.0f, false, false, false);
		const GLuint sentinels[5] = { 0x5454FFF3u, 0x5454FFF4u, 0x5454FFF5u, 0x5454FFF6u, 0x5454FFF7u };
		GLuint sampler[5] = {};
		const uint8_t one[4] = { 1, 2, 3, 4 };
		auto genSamplers = (void(APIENTRY*)(GLsizei, GLuint*))wglGetProcAddress("glGenSamplers");
		auto delSamplers = (void(APIENTRY*)(GLsizei, const GLuint*))wglGetProcAddress("glDeleteSamplers");
		if (glfn.hasSamplers) genSamplers(5, sampler);
		for (int i = 0; i < 5; ++i) {
			glfn.glActiveTexture(GL_TEXTURE3 + i);
			glBindTexture(GL_TEXTURE_2D, sentinels[i]);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, one);
			if (glfn.hasSamplers) glfn.glBindSampler(3 + i, sampler[i]);
		}
		glfn.glActiveTexture(GL_TEXTURE3);
		glfn.glUseProgram(gTerrainProg);
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_SRC_COLOR);
		while (glGetError() != GL_NO_ERROR) {}
		applyFxaa(0, 0, 128, 128);
		const GLenum err = glGetError();
		GLint prog = 0, act = 0, vp[4] = {}, drawFbo = -1, readFbo = -1, blend = 0;
		GLboolean mask[4] = {}, depthMask = GL_FALSE;
		glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
		glGetIntegerv(GL_ACTIVE_TEXTURE, &act);
		glGetIntegerv(GL_VIEWPORT, vp);
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
		glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
		glGetIntegerv(GL_BLEND_DST, &blend);
		glGetBooleanv(GL_COLOR_WRITEMASK, mask);
		glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
		bool units = true;
		for (int i = 0; i < 5; ++i) {
			GLint tex = 0, smp = 0;
			glfn.glActiveTexture(GL_TEXTURE3 + i);
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
			if (glfn.hasSamplers) glGetIntegerv(GL_SAMPLER_BINDING, &smp);
			units = units && tex == (GLint)sentinels[i] && smp == (GLint)sampler[i];
			if (glfn.hasSamplers) glfn.glBindSampler(3 + i, 0);
		}
		if (glfn.hasSamplers) delSamplers(5, sampler);
		glDeleteTextures(5, sentinels);
		check(err == GL_NO_ERROR && prog == (GLint)gTerrainProg && act == GL_TEXTURE3 && units && drawFbo == 0 && readFbo == 0 &&
			vp[0] == 0 && vp[2] == 128 && vp[3] == 128 && blend == GL_SRC_COLOR && glIsEnabled(GL_BLEND) &&
			glIsEnabled(GL_DEPTH_TEST) && mask[0] && mask[3] && depthMask && !gBounceView,
			"Light bounce: program, units 3 to 7 with their samplers, blend, masks, framebuffers and viewport restored; the view used once");
		glfn.glActiveTexture(GL_TEXTURE0);
		glfn.glUseProgram(0);
		glDisable(GL_BLEND);
		grab(on);
		bool alphaSame = true;
		for (int i = 0; i < 128 * 128; ++i) alphaSame = alphaSame && on[i * 4 + 3] == off[i * 4 + 3];
		// Row 24 of column 32 is the floor 0.4 m before the wall; column 120 has no wall behind it; row 100 there is sky.
		const int red = at(on, 32, 24, 0) - at(on, 32, 24, 1);
		printf("  light bounce: floor by the red wall %d,%d,%d (stock %d,%d,%d), open floor %d,%d,%d, most brightness change %.1f\n",
			at(on, 32, 24, 0), at(on, 32, 24, 1), at(on, 32, 24, 2), at(off, 32, 24, 0), at(off, 32, 24, 1), at(off, 32, 24, 2),
			at(on, 120, 20, 0), at(on, 120, 20, 1), at(on, 120, 20, 2), brighter(on, off));
		check(gBounceProg && red >= 12, "Light bounce: without any terrain drawn, the floor by the red wall turns redder");
		check(brighter(on, off) <= 1.5f && alphaSame, "Light bounce: no pixel's brightness changes, nor its alpha");
		check(abs(at(on, 120, 20, 0) - at(on, 120, 20, 1)) <= 1 && memcmp(&on[(100 * 128 + 120) * 4], &off[(100 * 128 + 120) * 4], 4) == 0,
			"Light bounce: the open floor and the sky are unchanged");
		run(other, 0.06f, false, false, false);
		scene(0.06f, false, false, false); grab(dbg);
		check(brighter(other, dbg) <= 1.5f, "Light bounce: a dark room gets no brighter");
		run(other, 1.0f, true, false, false);
		int halo = 0; // the card covers columns 21..42, rows 21..89; the wall beside and above it
		for (int y = 50; y < 96; ++y)
			for (int x = 10; x < 54; ++x)
				if (at(other, x, y, 2) < 200) halo = (std::max)(halo, at(other, x, y, 2) - at(on, x, y, 2));
		const int lit = at(other, 32, 15, 2) - at(on, 32, 15, 2); // the floor 0.2 m in front of the card
		printf("  light bounce: most blue around the card %d, on the floor before it %d\n", halo, lit);
		check(halo <= 2, "Light bounce: no halo on the wall around a figure in front of it");
		check(lit >= 8, "Light bounce: a figure tints the floor at its feet");
		late = true;
		run(dbg, 1.0f, true, false, false);
		late = false;
		int apart = 0;
		for (size_t i = 0; i < sizeof(dbg); ++i) apart = (std::max)(apart, abs((int)dbg[i] - (int)other[i]));
		printf("  light bounce: a figure drawn after the clean copy differs by %d\n", apart);
		check(apart <= 1, "Light bounce: a figure drawn after a see-through image gives and takes light like any other");
		run(other, 1.0f, false, true, true);
		run(dbg, 1.0f, false, true, false);
		const int kept = at(other, 32, 24, 1) - at(on, 32, 24, 1), smeared = at(dbg, 32, 24, 1) - at(on, 32, 24, 1);
		scene(1.0f, false, true, false); grab(dbg);
		printf("  light bounce: green from the smoke %d (without the clean copy %d)\n", kept, smeared);
		check(abs(kept) <= 1 && smeared >= 3 && memcmp(&other[(60 * 128 + 32) * 4], &dbg[(60 * 128 + 32) * 4], 4) == 0,
			"Light bounce: smoke gives no light and is not tinted by the wall behind it");
		int hud[0x200 / sizeof(int)] = {};
		hud[0x1f8 / sizeof(int)] = hud[0x1fc / sizeof(int)] = 128;
		scene(1.0f, false, false, false);
		postBeforeHud(hud);
		grab(dbg);
		check(memcmp(dbg, on, sizeof(on)) == 0, "Light bounce: the HUD hook runs it with no terrain drawn and all else off");
		scene(1.0f, false, false, false);
		const GLuint held = 0x5454FFF8u;
		glfn.glActiveTexture(GL_TEXTURE7);
		glBindTexture(GL_TEXTURE_2D, held);
		glfn.glActiveTexture(GL_TEXTURE2);
		noteSeeThrough(clearImage);
		glGetIntegerv(GL_ACTIVE_TEXTURE, &act);
		GLint kept7 = 0;
		glfn.glActiveTexture(GL_TEXTURE7);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &kept7);
		glBindTexture(GL_TEXTURE_2D, 0);
		glDeleteTextures(1, &held);
		glfn.glActiveTexture(GL_TEXTURE0);
		check(gBounceClean && act == GL_TEXTURE2 && kept7 == (GLint)held && glGetError() == GL_NO_ERROR,
			"Light bounce: the clean copy restores the active unit and unit 7");
		discardPostView();
		auto both = [&](uint8_t* px, float bounce, bool smooth) { // with ambient occlusion and FXAA, as in the Quality preset
			gBounce = bounce; gAo = 0.6f; gFxaa = smooth;
			scene(1.0f, false, false, false);
			glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-0.1, 0.1, -0.1, 0.1, 0.1, 100.0);
			captureAoView();
			glLoadIdentity(); glMatrixMode(GL_MODELVIEW);
			applyFxaa(0, 0, 128, 128);
			grab(px);
			gBounce = 1.0f; gAo = 0.0f; gFxaa = false;
		};
		both(other, 0.0f, false); // FXAA picks edges by a brightness of its own, so the brightness is compared without it
		both(dbg, 1.0f, false);
		const float aoMoved = brighter(dbg, other);
		both(other, 0.0f, true);
		both(dbg, 1.0f, true);
		printf("  light bounce with AO and FXAA: floor %d,%d,%d from %d,%d,%d, most brightness change %.1f\n", at(dbg, 32, 24, 0),
			at(dbg, 32, 24, 1), at(dbg, 32, 24, 2), at(other, 32, 24, 0), at(other, 32, 24, 1), at(other, 32, 24, 2), aoMoved);
		check(at(other, 32, 24, 0) < 128 && at(dbg, 32, 24, 0) - at(dbg, 32, 24, 1) >= 10 && aoMoved <= 1.5f &&
			glGetError() == GL_NO_ERROR, "Light bounce with ambient occlusion and FXAA: both show, occlusion unchanged");
		gBounceDebug = 1;
		run(dbg, 1.0f, false, false, false);
		gBounceDebug = 0;
		check(at(dbg, 32, 24, 0) - at(dbg, 32, 24, 1) >= 12 && at(dbg, 120, 100, 0) == 128 && abs(at(dbg, 120, 20, 0) - 128) <= 1,
			"Light bounce debug view: the tint alone, plain grey elsewhere");
		gBounceDebug = 1;
		gBloom = 1.0f;
		both(other, 1.0f, true);
		gBloom = 0.0f;
		gBounceDebug = 0;
		check(memcmp(other, dbg, sizeof(dbg)) == 0, "Light bounce debug view: ambient occlusion, FXAA and bloom stay out of it");
		// At game size, a red figure with thin legs on a brown floor: the tint in front of it must be one soft patch. Few
		// samples per pixel once printed copies of each leg on the ground, as streaks that ran along with the player.
		{
			const int FW = 960, FH = 540;
			GLuint fbo = 0, tex[2] = {};
			glGenTextures(2, tex);
			for (int i = 0; i < 2; ++i) {
				glBindTexture(GL_TEXTURE_2D, tex[i]);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				glTexImage2D(GL_TEXTURE_2D, 0, i ? GL_DEPTH_COMPONENT24 : GL_RGBA8, FW, FH, 0, i ? GL_DEPTH_COMPONENT : GL_RGBA,
					i ? GL_UNSIGNED_INT : GL_UNSIGNED_BYTE, NULL);
			}
			glBindTexture(GL_TEXTURE_2D, 0);
			glfn.glGenFramebuffers(1, &fbo);
			glfn.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
			glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[0], 0);
			glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00 /* GL_DEPTH_ATTACHMENT */, GL_TEXTURE_2D, tex[1], 0);
			glViewport(0, 0, FW, FH);
			glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-0.1, 0.1, -0.05625, 0.05625, 0.1, 300.0);
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			for (float strength : { 1.0f, 2.0f }) { // the menu's 100% and its most
			glClearColor(0.5f, 0.6f, 0.7f, 1.0f);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glEnable(GL_DEPTH_TEST);
			captureBounceView("test");
			glColor4f(0.55f, 0.42f, 0.33f, 1.0f);
			quad(-60.0f, -1.8f, -0.5f, 60.0f, -1.8f, -100.0f);
			glColor4f(0.6f, 0.08f, 0.08f, 1.0f);
			for (float x : { -0.28f, 0.12f }) quad(x, -1.8f, -4.0f, x + 0.16f, -0.9f, -4.0f);
			quad(-0.3f, -0.9f, -4.0f, 0.3f, 0.0f, -4.0f);
			gBounce = strength; gBounceDebug = 1;
			applyFxaa(0, 0, FW, FH);
			gBounceDebug = 0;
			std::vector<uint8_t> px((size_t)FW * FH * 4);
			glReadPixels(0, 0, FW, FH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
			auto redAt = [&](int x, int y) { return (int)px[((size_t)y * FW + x) * 4] - px[((size_t)y * FW + x) * 4 + 1]; };
			int peak = 0, patches = 0; // patches: the most separate rises and falls of 2 or more along a row before the feet
			for (int y = 4; y < 50; ++y) {
				int low = 0, high = 0, count = 0;
				bool rising = false;
				for (int x = 180; x < 780; ++x) {
					const int v = redAt(x, y);
					peak = (std::max)(peak, v);
					if (rising) high = (std::max)(high, v); else low = (std::min)(low, v);
					if (!rising && v >= low + 2) { rising = true; high = v; ++count; }
					else if (rising && v <= high - 2) { rising = false; low = v; }
				}
				patches = (std::max)(patches, count);
			}
			printf("  light bounce before a figure's feet at %.0f%%: tint up to %d, %d patches\n", strength * 100.0f, peak, patches);
			check(peak >= 4 && peak <= 20 * strength && patches <= 2, "Light bounce: a figure's tint on the ground is faint and soft, one patch a leg");
			}
			glfn.glBindFramebuffer(GL_FRAMEBUFFER, 0);
			glfn.glDeleteFramebuffers(1, &fbo);
			glDeleteTextures(2, tex);
			glViewport(0, 0, 128, 128);
			glMatrixMode(GL_PROJECTION); glLoadIdentity();
		}
		gBounce = 0.0f;
		// Reflections: a metal floor (marked as the building shader does) before a red wall across the left half, no terrain
		// hook. The floor mirrors the wall and a blue card; the wall, open floor, sky and alpha stay; smoke is not mirrored
		// and hides what is under it; a metal-looking alpha on a shape or with no building mark does nothing.
		{
			const float sunWas = gSunShadow;
			const int contactWas = gContactMask;
			gSunShadow = 0.0f; gContactMask = 0;
			enum { CARD = 1, SMOKE = 2, SHAPE = 4, DIM = 8, GOLD = 16, GLASS = 32, COVER = 64 };
			auto room = [&](int with) {
				const float light = with & DIM ? 0.06f : 1.0f;
				glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-0.1, 0.1, -0.1, 0.1, 0.1, 100.0);
				glMatrixMode(GL_MODELVIEW); glLoadIdentity();
				glClearColor(0.4f, 0.5f, 0.6f, 1.0f);
				glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
				glEnable(GL_DEPTH_TEST);
				captureBounceView("test");
				{
					BldStencil mark(!(with & SHAPE));
					glColor4f(0.4f * light, 0.4f * light, 0.4f * light, 240.0f / 255.0f);
					if (with & GOLD) glColor4f(0.52f, 0.36f, 0.19f, 240.0f / 255.0f);
					if (with & GLASS) glColor4f(0.03f, 0.03f, 0.03f, 251.0f / 255.0f);
					quad(-10.0f, -1.0f, -0.5f, 40.0f, -1.0f, -40.0f);
					glColor4f(0.9f * light, 0.15f * light, 0.15f * light, 1.0f);
					if (with & GOLD) glColor4f(0.52f, 0.36f, 0.19f, 1.0f);
					quad(-10.0f, -1.0f, -4.0f, 0.0f, 3.0f, -4.0f);
				}
				if (with & CARD) {
					BldStencil shape(false);
					glColor4f(0.1f, 0.1f, 1.0f, 1.0f);
					quad(-1.6f, -1.0f, -3.0f, -0.6f, 0.4f, -3.0f);
				}
				if (with & COVER) { // smoke right before the camera, over the floor too
					noteSeeThrough(clearImage);
					glDepthMask(GL_FALSE); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
					glColor4f(0.0f, 1.0f, 0.0f, 0.8f);
					quad(-3.0f, -3.0f, -1.0f, 3.0f, 3.0f, -1.0f);
					glDisable(GL_BLEND); glDepthMask(GL_TRUE);
				}
				if (with & SMOKE) {
					noteSeeThrough(clearImage);
					glDepthMask(GL_FALSE); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
					glColor4f(0.0f, 1.0f, 0.0f, 0.8f);
					quad(-10.0f, -0.5f, -3.9f, 0.0f, 3.0f, -3.9f);
					glDisable(GL_BLEND); glDepthMask(GL_TRUE);
				}
				glMatrixMode(GL_PROJECTION); glLoadIdentity();
				glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			};
			auto shot = [&](uint8_t* px, int with, float reflect) {
				gReflect = reflect;
				room(with); applyFxaa(0, 0, 128, 128); grab(px);
			};
			const GLint maskW = gBldMaskW;
			gReflect = 0.0f; gReflectDebug = 0;
			room(CARD | SMOKE);
			const bool untouched = !gBounceView && !gBounceClean && !gBldMaskFrame;
			grab(off); applyFxaa(0, 0, 128, 128); grab(on);
			check(untouched && gBldMaskW == maskW && memcmp(off, on, sizeof(off)) == 0,
				"Reflections at 0: nothing marked, captured or drawn; the frame is unchanged");
			gReflect = 1.0f;
			ensureBounce();
			room(0); grab(off);
			// Every unit the passes use holds a texture and a sampler of its own, and a building is marked in the stencil.
			GLuint held2[6] = { 0x5454FFE2u, 0x5454FFE3u, 0x5454FFE4u, 0x5454FFE5u, 0x5454FFE6u, 0x5454FFE7u }, smp2[6] = {};
			if (glfn.hasSamplers) genSamplers(6, smp2);
			for (int i = 0; i < 6; ++i) {
				glfn.glActiveTexture(GL_TEXTURE2 + i);
				glBindTexture(GL_TEXTURE_2D, held2[i]);
				if (glfn.hasSamplers) glfn.glBindSampler(2 + i, smp2[i]);
			}
			glfn.glActiveTexture(GL_TEXTURE4);
			glfn.glUseProgram(gTerrainProg);
			glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_SRC_COLOR);
			glEnable(GL_STENCIL_TEST); glStencilFunc(GL_LESS, 3, 0x7f); glStencilMask(0x55);
			while (glGetError() != GL_NO_ERROR) {}
			applyFxaa(0, 0, 128, 128);
			const GLenum err2 = glGetError();
			GLint prog2 = 0, act2 = 0, vp2[4] = {}, draw2 = -1, read2 = -1, dst2 = 0, func2 = 0, smask2 = 0;
			glGetIntegerv(GL_CURRENT_PROGRAM, &prog2); glGetIntegerv(GL_ACTIVE_TEXTURE, &act2);
			glGetIntegerv(GL_VIEWPORT, vp2); glGetIntegerv(GL_BLEND_DST, &dst2);
			glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw2); glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read2);
			glGetIntegerv(GL_STENCIL_FUNC, &func2); glGetIntegerv(GL_STENCIL_WRITEMASK, &smask2);
			glGetBooleanv(GL_COLOR_WRITEMASK, mask); glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
			bool same2 = true;
			for (int i = 0; i < 6; ++i) {
				GLint tex = 0, smp = 0;
				glfn.glActiveTexture(GL_TEXTURE2 + i);
				glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
				if (glfn.hasSamplers) { glGetIntegerv(GL_SAMPLER_BINDING, &smp); glfn.glBindSampler(2 + i, 0); }
				same2 = same2 && tex == (GLint)held2[i] && smp == (GLint)smp2[i];
				glBindTexture(GL_TEXTURE_2D, 0);
			}
			if (glfn.hasSamplers) delSamplers(6, smp2);
			glDeleteTextures(6, held2);
			check(err2 == GL_NO_ERROR && prog2 == (GLint)gTerrainProg && act2 == GL_TEXTURE4 && same2 && draw2 == 0 && read2 == 0 &&
				vp2[0] == 0 && vp2[2] == 128 && vp2[3] == 128 && dst2 == GL_SRC_COLOR && glIsEnabled(GL_BLEND) && func2 == GL_LESS &&
				(smask2 & 0xff) == 0x55 && glIsEnabled(GL_STENCIL_TEST) && glIsEnabled(GL_DEPTH_TEST) && mask[0] && mask[3] && depthMask,
				"Reflections: program, units 2 to 7 with their samplers, blend, stencil, masks, framebuffers and viewport restored");
			glfn.glActiveTexture(GL_TEXTURE0);
			glfn.glUseProgram(0);
			glDisable(GL_BLEND); glDisable(GL_STENCIL_TEST); glStencilMask(~0u);
			grab(on);
			bool alphaKept = true;
			for (int i = 0; i < 128 * 128; ++i) alphaKept = alphaKept && on[i * 4 + 3] == off[i * 4 + 3];
			auto lean = [&](const uint8_t* px, int x, int y, int c) { return at(px, x, y, c) - at(px, x, y, 1); }; // over green
			// The wall meets the floor at row 48; row 36 of column 40 is the floor 2.3 m away, mirroring the wall's lower part.
			printf("  reflections: floor before the red wall %d,%d,%d (stock %d,%d,%d), open floor %d,%d,%d\n", at(on, 40, 36, 0),
				at(on, 40, 36, 1), at(on, 40, 36, 2), at(off, 40, 36, 0), at(off, 40, 36, 1), at(off, 40, 36, 2),
				at(on, 120, 30, 0), at(on, 120, 30, 1), at(on, 120, 30, 2));
			check(lean(on, 40, 36, 0) >= 20 && alphaKept, "Reflections: without any terrain drawn, metal before a red wall mirrors it; alpha kept");
			check(memcmp(&on[(30 * 128 + 120) * 4], &off[(30 * 128 + 120) * 4], 4) == 0 && memcmp(&on[(100 * 128 + 120) * 4],
				&off[(100 * 128 + 120) * 4], 4) == 0 && memcmp(&on[(70 * 128 + 30) * 4], &off[(70 * 128 + 30) * 4], 4) == 0,
				"Reflections: metal with nothing to mirror, the sky and the wall are unchanged");
			shot(other, CARD, 1.0f);
			printf("  reflections: blue on the floor before the card %d (without it %d)\n", lean(other, 42, 36, 2), lean(on, 42, 36, 2));
			check(lean(other, 42, 36, 2) >= 20, "Reflections: a figure shows in the floor before it");
			room(SMOKE); applyFxaa(0, 0, 128, 128); grab(dbg);
			int smoky = 0;
			for (int y = 20; y < 44; ++y) for (int x = 8; x < 60; ++x) smoky = (std::max)(smoky, at(dbg, x, y, 1) - at(on, x, y, 1));
			printf("  reflections: green from the smoke %d\n", smoky);
			check(smoky <= 2, "Reflections: smoke in front of the wall is not mirrored");
			shot(dbg, SHAPE, 1.0f);
			room(SHAPE); grab(other); discardPostView();
			check(memcmp(dbg, other, sizeof(dbg)) == 0, "Reflections: the same alpha on a shape, not a building, reflects nothing");
			shot(dbg, DIM, 2.0f);
			room(DIM); grab(other); discardPostView();
			float most = 0.0f;
			for (int i = 0; i < 128 * 128; ++i) most = (std::max)(most, luma(dbg, i) - 1.4f * luma(other, i));
			printf("  reflections: in a dark room, at most %.1f above 1.4 times a pixel's brightness\n", most);
			check(most <= 1.0f, "Reflections: at full strength a dark room stays dark");
			// Glass, a near-black pane: it mirrors the wall untinted and past metal's 1.4, but adds next to nothing in the dark.
			shot(dbg, GLASS, 1.0f);
			const int paneRed = at(dbg, 40, 36, 0), paneGreen = at(dbg, 40, 36, 1), paneOpen = at(dbg, 120, 30, 0);
			shot(dbg, GLASS | DIM, 1.0f);
			const int paneDim = at(dbg, 40, 36, 0);
			shot(dbg, GLASS | SHAPE, 1.0f);
			printf("  reflections: glass before the red wall %d,%d (stock 8), nothing to mirror %d, in a dark room %d, on a shape %d\n",
				paneRed, paneGreen, paneOpen, paneDim, at(dbg, 40, 36, 0));
			check(paneRed >= 30 && paneGreen <= paneRed / 3 && abs(paneOpen - 8) <= 1 && paneDim <= 12 && abs(at(dbg, 40, 36, 0) - 8) <= 1,
				"Reflections: dark glass mirrors the wall, stays dark in a dark room, and only on a building");
			shot(dbg, GLASS | COVER, 1.0f);
			const int coveredRed = at(dbg, 40, 36, 0);
			room(GLASS | COVER); grab(other); discardPostView();
			printf("  reflections: glass behind smoke, red %d (without reflections %d)\n", coveredRed, at(other, 40, 36, 0));
			check(abs(coveredRed - at(other, 40, 36, 0)) <= 1, "Reflections: a pane behind smoke does not shine through it");
			// Gold beside gold stays that gold: multiplying the two colours once turned the corners of a gold room orange.
			float worst[3] = {};
			for (int i = 0; i < 3; ++i) {
				gBounce = i == 1 ? 0.0f : 2.0f;
				shot(dbg, GOLD, i == 0 ? 0.0f : 1.0f);
				for (int y = 20; y < 60; ++y) for (int x = 8; x < 60; ++x)
					worst[i] = (std::max)(worst[i], (float)at(dbg, x, y, 0) / (float)(std::max)(1, at(dbg, x, y, 2)));
			}
			gBounce = 0.0f;
			printf("  gold corner, most red over blue: light bounce %.2f, reflections %.2f, both %.2f (stock %.2f)\n", worst[0], worst[1], worst[2], 0.52f / 0.19f);
			check(worst[0] < 3.0f && worst[1] < 3.0f && worst[2] < 3.0f, "Light bounce and reflections: a gold corner stays gold, not orange");
			shot(other, 0, 1.0f);
			gReflectDebug = 1;
			shot(dbg, 0, 1.0f);
			gReflectDebug = 0;
			check(lean(dbg, 40, 36, 0) >= 20 && at(dbg, 120, 100, 0) == 0 && at(dbg, 120, 30, 1) == 0 && at(dbg, 30, 70, 0) == 0,
				"Reflections debug view: what they change alone, black elsewhere");
			gBounce = 1.0f;
			shot(dbg, 0, 1.0f);
			gBounce = 0.0f;
			check(lean(dbg, 40, 36, 0) >= 20 && glGetError() == GL_NO_ERROR, "Reflections with the light bounce: both run");
			int panel[0x200 / sizeof(int)] = {};
			panel[0x1f8 / sizeof(int)] = panel[0x1fc / sizeof(int)] = 128;
			gReflect = 1.0f;
			room(0); postBeforeHud(panel); grab(dbg);
			check(memcmp(dbg, other, sizeof(dbg)) == 0 && !gBldMaskFrame, "Reflections: the HUD hook runs them with all else off");
			// Turning, at game size: a hall with a metal floor, a red wall, a white door and a thin blue figure. The camera pans
			// a quarter of a degree a frame until all of them have left the screen. Points fixed on the floor are followed:
			// what each reflects may drift, but never jump from one frame to the next.
			{
				const int FW = 960, FH = 540;
				GLuint fbo = 0, tex[2] = {};
				glGenTextures(2, tex);
				for (int i = 0; i < 2; ++i) {
					glBindTexture(GL_TEXTURE_2D, tex[i]);
					glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
					glTexImage2D(GL_TEXTURE_2D, 0, i ? GL_DEPTH24_STENCIL8 : GL_RGBA8, FW, FH, 0, i ? GL_DEPTH_STENCIL : GL_RGBA,
						i ? GL_UNSIGNED_INT_24_8 : GL_UNSIGNED_BYTE, NULL);
				}
				glBindTexture(GL_TEXTURE_2D, 0);
				glfn.glGenFramebuffers(1, &fbo);
				glfn.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
				glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[0], 0);
				glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x821A /* GL_DEPTH_STENCIL_ATTACHMENT */, GL_TEXTURE_2D, tex[1], 0);
				glViewport(0, 0, FW, FH);
				std::vector<uint8_t> frame((size_t)FW * FH * 4);
				auto hall = [&](float yaw, bool glass) {
					glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-0.1, 0.1, -0.05625, 0.05625, 0.1, 300.0);
					glMatrixMode(GL_MODELVIEW); glLoadIdentity(); glRotatef(yaw, 0.0f, 1.0f, 0.0f);
					glClearColor(0.4f, 0.5f, 0.6f, 1.0f);
					glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
					glEnable(GL_DEPTH_TEST);
					captureBounceView("test");
					{
						BldStencil mark(true);
						glColor4f(0.4f, 0.4f, 0.4f, 240.0f / 255.0f);
						if (glass) glColor4f(0.03f, 0.03f, 0.03f, 251.0f / 255.0f);
						quad(-30.0f, -1.8f, 20.0f, 30.0f, -1.8f, -10.0f);
						glColor4f(0.6f, 0.15f, 0.15f, 1.0f);
						quad(-30.0f, -1.8f, -10.0f, 30.0f, 4.0f, -10.0f);
						glColor4f(0.9f, 0.9f, 0.9f, 1.0f);
						quad(-1.0f, -1.8f, -9.95f, 1.0f, 1.0f, -9.95f);
					}
					BldStencil shape(false);
					glColor4f(0.15f, 0.2f, 0.8f, 1.0f);
					quad(1.8f, -1.8f, -7.0f, 2.3f, 0.2f, -7.0f);
				};
				gReflect = 1.0f;
				const int POINTS = 48;
				uint8_t before[POINTS][3] = {};
				bool seen[POINTS] = {};
				for (bool glass : { false, true }) {
				int jump = 0, followed = 0, moved = 0;
				memset(seen, 0, sizeof(seen));
				for (int f = 0; f <= 240; ++f) {
					const float yaw = f * 0.25f;
					hall(yaw, glass);
					applyFxaa(0, 0, FW, FH);
					glReadPixels(0, 0, FW, FH, GL_RGBA, GL_UNSIGNED_BYTE, frame.data());
					const float a = yaw * 3.14159265f / 180.0f;
					for (int i = 0; i < POINTS; ++i) { // on the floor from 4 to 8 m ahead, 3 m to either side
						const float wx = -3.0f + 6.0f * (float)(i % 12) / 11.0f, wz = -4.0f - 4.0f * (float)(i / 12) / 3.0f;
						const float ex = cosf(a) * wx + sinf(a) * wz, ez = -sinf(a) * wx + cosf(a) * wz;
						const int sx = ez < -0.5f ? (int)((ex / -ez * 0.5f + 0.5f) * FW) : -1;
						const int sy = ez < -0.5f ? (int)((-1.8f / -ez / 0.5625f * 0.5f + 0.5f) * FH) : -1;
						const bool in = sx >= 2 && sx < FW - 2 && sy >= 2 && sy < FH - 2;
						if (in) {
							const uint8_t* c = &frame[((size_t)sy * FW + sx) * 4];
							const bool floor = c[0] < 200 || c[2] < 200;
							int step = 0;
							if (seen[i]) for (int k = 0; k < 3; ++k) step = (std::max)(step, abs((int)c[k] - before[i][k]));
							if (seen[i] && floor) { ++followed; jump = (std::max)(jump, step); moved += step > 0; }
							memcpy(before[i], c, 3);
						}
						seen[i] = in;
					}
				}
				// 13 now; 23 with the surfaces' facing kept in 8 bits, which made mirrored edges wobble.
				printf("  reflections while turning, %s: %d steps followed, %d changed, largest change %d\n", glass ? "glass" : "metal",
					followed, moved, jump);
				check(followed > 2000 && moved > 200 && jump <= 16, glass ? "Reflections while turning: glass does not pop either" :
					"Reflections while turning: what a point on the floor mirrors drifts, it does not pop");
				}
				glfn.glBindFramebuffer(GL_FRAMEBUFFER, 0);
				glfn.glDeleteFramebuffers(1, &fbo);
				glDeleteTextures(2, tex);
				glViewport(0, 0, 128, 128);
				glMatrixMode(GL_PROJECTION); glLoadIdentity();
				glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			}
			gReflect = 0.0f;
			gSunShadow = sunWas; gContactMask = contactWas;
		}
		glDisable(GL_DEPTH_TEST);
		glfn.glActiveTexture(GL_TEXTURE0);
		gFxaa = fxaaWas; gSharpen = sharpenWas; gBloom = bloomWas; gLastTrsVisDist = visWas;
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

		gNextMsProbeMs = GetTickCount64() + 2000;
		refreshSkyLighting();
		check(!gSkyLightActive && gSkyLightWeight == 0 && gSkyLightSunMul[2] == 1 && gSkyLightAmbMul[0] == 1,
			"H7 missing provider clears stale sky lighting even during probe cooldown");
		gNextMsProbeMs = 0;

		{ // M9: Mode 0 still draws the stock terrain but skips the provider probe and post matrix capture.
			const int modeWas = gMode;
			const float aoWas = gAo;
			void* origWas = gOrigTerrainRender;
			gOrigTerrainRender = (void*)stubTerrainRender;
			gAo = 0.6f;
			glMatrixMode(GL_PROJECTION);
			glPushMatrix();
			glLoadIdentity();
			glFrustum(-1.0, 1.0, -1.0, 1.0, 1.0, 100.0);
			glMatrixMode(GL_MODELVIEW);
			auto run = [&](int mode, bool& probed, bool& captured) {
				gMode = mode;
				gNextMsProbeMs = 0;
				gAoProjValid = false;
				gStubTerrainCalls = 0;
				hookTerrainRender(NULL, NULL, NULL);
				probed = gNextMsProbeMs != 0; // no provider here, so a probe arms the cooldown
				captured = gAoProjValid;
			};
			bool probed0, captured0, probed5, captured5;
			run(0, probed0, captured0);
			const int calls0 = gStubTerrainCalls;
			run(5, probed5, captured5);
			const int calls5 = gStubTerrainCalls;
			glMatrixMode(GL_PROJECTION);
			glPopMatrix();
			glMatrixMode(GL_MODELVIEW);
			gOrigTerrainRender = origWas;
			gMode = modeWas;
			gAo = aoWas;
			gAoProjValid = false;
			gNextMsProbeMs = 0;
			printf("  M9 mode0 probed=%d captured=%d calls=%d; mode5 probed=%d captured=%d calls=%d\n",
				probed0, captured0, calls0, probed5, captured5, calls5);
			check(calls0 == 1 && !probed0 && !captured0 && calls5 == 1 && probed5 && captured5 && glGetError() == GL_NO_ERROR,
				"M9 Mode 0 draws stock terrain without probing the sky provider or capturing post matrices");
		}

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

		// Oblique ray from (250,252) crosses both seams and reaches (6,2)
		// after 12 squares east and 6 north. Neither axis alone reaches the ridge.
		std::fill(h.begin(), h.end(), 0.0f);
		for (int y = 1; y <= 3; ++y)
			for (int x = 5; x <= 7; ++x)
				h[y * 257 + x] = 80.0f;
		const float oblique[3] = { 2, 1, 1 };
		buildHillShadows(h.data(), 8.0f, true, oblique, sh);
		auto hillAt = [&](int x, int y) { return sh[2 * y * kHillShadowSize + 2 * x]; };
		check(hillAt(250, 252) < 30 && hillAt(250, 246) > 240 && hillAt(250, 2) > 240,
			"M1 oblique hill shadow crosses both seams and leaves adjacent rays lit");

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
			const float sunZ[3] = { 0.0f, 0.0f, 1.0f };
			const float sunDrift[3] = { 0.3f, 0.0f, 0.954f };
			const float sunTiny[3] = { 0.01f, 0.0f, 0.99995f };
			const float sunMoved[3] = { 0.7071f, 0.0f, 0.7071f };
			gHillShadowSun[0] = 0.0f; gHillShadowSun[1] = 0.0f; gHillShadowSun[2] = 1.0f;
			gHillShadowSunDirty = false;
			gHillShadowSunReal = false;
			const bool noRebuildOnDrift = !hillShadowNeedsRebuild(fakeBlock, 8, sunDrift, false);
			const bool rebuildOnRealTransition = hillShadowNeedsRebuild(fakeBlock, 8, sunZ, true);
			gHillShadowSunReal = true;
			const bool noRebuildOnTinyReal = !hillShadowNeedsRebuild(fakeBlock, 8, sunTiny, true);
			const bool rebuildOnRealMove = hillShadowNeedsRebuild(fakeBlock, 8, sunMoved, true);
			const bool rebuildOnMap = hillShadowNeedsRebuild(otherBlock, 8, sunZ, true);
			const bool rebuildOnSq = hillShadowNeedsRebuild(fakeBlock, 16, sunZ, true);
			const auto savedShadows = gPlanetShadows;
			const char noMap = 0;
			gPlanetShadows = &noMap;
			applySkyLightingInfo(SkyLightingInfo{}, false);
			float fallback[3], selected[3];
			bool real = false;
			pickEffectiveSunDir(fallback, real);
			const char* sdArgs[] = { "SetSunDir", "0", "1", "0" };
			cmdSetSunDir(NULL, 0, 4, sdArgs);
			const bool rebuildOnSunCmd = hillShadowNeedsRebuild(fakeBlock, 8, sunZ, true);
			const char* sdReset[] = { "SetSunDir", "map" };
			cmdSetSunDir(NULL, 0, 2, sdReset);
			pickEffectiveSunDir(selected, real);
			check(!real && !memcmp(selected, fallback, sizeof(fallback)),
				"M1 clearing custom sun restores the original fallback on sunless maps");
			gHillShadowSunDirty = false;
			gHillShadowSunReal = false;
			SkyLightingInfo sky = {};
			sky.active = 1; sky.weight = 1; sky.sunDir[0] = 1;
			applySkyLightingInfo(sky, true);
			pickEffectiveSunDir(selected, real);
			check(!real && selected[0] == 1 && hillShadowNeedsRebuild(fakeBlock, 8, selected, real),
				"M1 late sky direction invalidates fallback hills without a map sun");
			gHillShadowFromSky = true;
			check(!hillShadowNeedsRebuild(fakeBlock, 8, sunDrift, false),
				"M1 stable sky source tolerates animated direction drift");
			sky.sunDir[0] = 0;
			applySkyLightingInfo(sky, true);
			pickEffectiveSunDir(selected, real);
			check(!real && !memcmp(selected, fallback, sizeof(fallback)) &&
				hillShadowNeedsRebuild(fakeBlock, 8, selected, real),
				"M1 missing provider direction cannot reuse an earlier sky sun");
			gHillShadowFromSky = false;
			applySkyLightingInfo(SkyLightingInfo{}, false);
			gPlanetShadows = savedShadows;
			gHillShadowEpoch = 0; gHillShadowBlock = NULL; gHillShadowSq = 0;
			printf("  hill shadow default=%.2f noDrift=%d realTrans=%d tiny=%d realMove=%d map=%d sq=%d cmd=%d\n",
				defHs, (int)noRebuildOnDrift, (int)rebuildOnRealTransition, (int)noRebuildOnTinyReal,
				(int)rebuildOnRealMove, (int)rebuildOnMap, (int)rebuildOnSq, (int)rebuildOnSunCmd);
			check(defaultVal && noRebuildOnDrift && rebuildOnRealTransition && noRebuildOnTinyReal &&
				rebuildOnRealMove && rebuildOnMap && rebuildOnSq && rebuildOnSunCmd,
				"hill shadows default to 0.3 and rebuild on map, sq, SetSunDir, real-sun transition, or material sun move");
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
		// Keep gViewRot = identity (eye up = +Z), and gViewTick fresh for all these tests: a busy PC takes longer than its 250 ms.
		memset(gViewRot, 0, sizeof(gViewRot));
		gViewRot[0] = gViewRot[4] = gViewRot[8] = 1.0f;
		QueryPerformanceFrequency(&gSkySnapFreq);
		QueryPerformanceCounter(&gViewTick);
		gViewTick.QuadPart += 3600 * gSkySnapFreq.QuadPart;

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

		// An object's batches keep the shader on between them: each must look as if it had been switched on for that batch
		// alone, a batch the shader does not draw must find the stock pipeline, and the end leaves everything as it was.
		{
			static GLint program;
			static std::array<unsigned char, 4> seen;
			struct Flush {
				static void __fastcall quad(void*, void*, int, int*, int*, int*, int*, int*, int*, int) {
					glGetIntegerv(GL_CURRENT_PROGRAM, &program);
					glClear(GL_COLOR_BUFFER_BIT);
					glBegin(GL_QUADS);
					glNormal3f(0, 0, 1);
					glVertex3f(-10, -10, 0); glVertex3f(10, -10, 0); glVertex3f(10, 10, 0); glVertex3f(-10, 10, 0);
					glEnd();
					glReadPixels(64, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, seen.data());
				}
			};
			void* const flushWas = gOrigSurfaceFlush;
			const int modeWas = gMode;
			gOrigSurfaceFlush = (void*)&Flush::quad;
			gMode = 0; // hookShapeRender's checks are not run here
			gInShapeBase = true;
			const GLfloat side[4] = { 0.0f, 1.0f, 1.0f, 0.0f }, red[4] = { 0.4f, 0.1f, 0.1f, 1.0f };
			glLightfv(GL_LIGHT0, GL_POSITION, side);
			glLightfv(GL_LIGHT0, GL_DIFFUSE, red);
			glLightfv(GL_LIGHT0, GL_AMBIENT, pAmb);
			glEnable(GL_LIGHT0);
			GLuint own = 0, mist = 0;
			const unsigned char half[4] = { 10, 90, 200, 128 };
			glGenTextures(1, &own);
			glGenTextures(1, &mist);
			glfn.glActiveTexture(GL_TEXTURE6); glBindTexture(GL_TEXTURE_2D, own);
			glfn.glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, mist);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, half);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glfn.glActiveTexture(GL_TEXTURE0);
			*(GLuint*)(surf + 0x244) = tW;
			*(int*)(surf + 0x264) = 1; // MODULATE
			*(int*)(surf + 0x170) = 2; // texture units
			float thick = 0.5f;
			int none[20] = {}, normals[20] = { 1 }, uvs[20] = { 1 }, haze[5] = { 1, 1, 0, 0, (int)(intptr_t)&thick };
			struct Batch { int lights; bool hazed, stock; } const batches[] = { { 2, false, false }, { 1, false, false }, { 3, true, false },
				{ 3, false, true }, { 3, false, false }, { 2, false, false } };
			std::vector<std::array<unsigned char, 4>> look[2];
			bool right = true;
			for (int alone = 0; alone < 2; ++alone)
				for (const Batch& b : batches) {
					*(int*)(surf + 0x218) = b.stock ? 0 : 4; // lit by the engine's lights
					for (int i = 0; i < 8; ++i) *(int*)(surf + 0x284 + i * 4) = b.lights >> i & 1;
					hookSurfaceFlush(surf, NULL, 0, none, none, normals, uvs, none, b.hazed ? haze : none, 0);
					right = right && program == (b.stock ? 0 : (GLint)gShapeProg);
					look[alone].push_back(seen);
					if (alone) releaseShape();
					GLint now = 0;
					glGetIntegerv(GL_CURRENT_PROGRAM, &now);
					right = right && now == (alone || b.stock ? 0 : (GLint)gShapeProg);
				}
			releaseShape();
			GLint now = 0, active = 0, bound = 0;
			glGetIntegerv(GL_CURRENT_PROGRAM, &now);
			glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
			glfn.glActiveTexture(GL_TEXTURE6);
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
			glBindTexture(GL_TEXTURE_2D, 0);
			glfn.glActiveTexture(GL_TEXTURE1);
			glBindTexture(GL_TEXTURE_2D, 0);
			glfn.glActiveTexture(GL_TEXTURE0);
			const std::vector<std::array<unsigned char, 4>>& l = look[0];
			printf("  one object's batches: %u %u %u %u %u %u\n", l[0][0], l[1][0], l[2][0], l[3][0], l[4][0], l[5][0]);
			check(right && look[0] == look[1] && l[0] != l[1] && l[1] != l[2] && l[2] != l[4] && l[0] == l[5] && now == 0 &&
				active == GL_TEXTURE0 && bound == (GLint)own && glGetError() == GL_NO_ERROR,
				"Shape per-pixel light: kept on through an object's batches, each looks as it does alone, all restored after");
			glDeleteTextures(1, &own);
			glDeleteTextures(1, &mist);
			glDisable(GL_LIGHT0);
			gInShapeBase = false;
			gMode = modeWas;
			gOrigSurfaceFlush = flushWas;
			memset(surf + 0x284, 0, 32);
			*(int*)(surf + 0x284 + 4) = 1;
		}

		// Body parts kept on the graphics card (HeldPart): from any side they look as they do the engine's way, which draws
		// only the faces towards the camera. Half of this cube's faces list their corners the other way round.
		{
			static GLint buffer;
			static int picks, drawn; // how often the engine chose the faces itself, and the corners it was given to draw
			struct Engine {
				static int __fastcall pick(void*, void*, int faces, const float* v, const int* c, const int* uc,
					const float* planes, const float* eye, int* kept, int* uvKept) {
					int n = 0;
					++picks;
					for (int f = 0; f < faces; ++f) {
						const float *p = v + 4 * c[f * 3], *q = planes + 4 * f;
						if ((p[0] - eye[0]) * q[0] + (p[1] - eye[1]) * q[1] + (p[2] - eye[2]) * q[2] > 0.0f) continue;
						for (int k = 0; k < 3; ++k, ++n) { kept[n] = c[f * 3 + k]; uvKept[n] = uc[f * 3 + k]; }
					}
					return n;
				}
				static void __fastcall draw(void*, void*, int, int*, int* v, int* n, int* uv, int*, int*, int) {
					glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
					drawn = v[0];
					glEnableClientState(GL_VERTEX_ARRAY); glVertexPointer(3, GL_FLOAT, 16, (const void*)(intptr_t)v[4]);
					glEnableClientState(GL_NORMAL_ARRAY); glNormalPointer(GL_FLOAT, 16, (const void*)(intptr_t)n[4]);
					glEnableClientState(GL_TEXTURE_COORD_ARRAY); glTexCoordPointer(2, GL_FLOAT, 8, (const void*)(intptr_t)uv[4]);
					glDrawArrays(GL_TRIANGLES, 0, drawn);
					glDisableClientState(GL_VERTEX_ARRAY); glDisableClientState(GL_NORMAL_ARRAY); glDisableClientState(GL_TEXTURE_COORD_ARRAY);
				}
			};
			void *const flushWas = gOrigSurfaceFlush, *const cullWas = gOrigCullFaces;
			const volatile int* const texGenerationWas = gTexGeneration;
			const int modeWas = gMode;
			volatile int generation = gBldGeneration + 1; // no remastered pictures here
			gOrigSurfaceFlush = (void*)&Engine::draw;
			gOrigCullFaces = (void*)&Engine::pick;
			gTexGeneration = &generation;
			gMode = 5;
			gParts.clear();

			float verts[36 * 4] = {}, away[36 * 4] = {}, coords[36 * 2] = {}, planes[12 * 4] = {};
			int corners[36], kept[36], uvKept[36];
			for (int i = 0; i < 36; ++i) {
				const int f = i / 3, axis = f / 4, side = f / 2 % 2 ? 1 : -1, at = i % 3 + (f % 2 && i % 3); // of a square's 4 corners
				const float u = at == 1 || at == 2 ? 1.0f : -1.0f, v = at >= 2 ? 1.0f : -1.0f;
				corners[i] = i;
				verts[i * 4 + axis] = 5.0f * side;
				verts[i * 4 + (axis + 1) % 3] = 5.0f * u;
				verts[i * 4 + (axis + 2) % 3] = 5.0f * v;
				for (int c = 0; c < 3; ++c) away[i * 4 + c] = verts[i * 4 + c] / 8.66f;
				coords[i * 2] = 0.3f * u + 0.07f * f;
				coords[i * 2 + 1] = 0.3f * v + 0.05f * f;
				planes[f * 4 + axis] = (float)side;
			}
			unsigned char picture[16 * 16 * 4];
			for (int i = 0; i < 16 * 16; ++i) {
				const unsigned char c[4] = { (unsigned char)(i % 16 * 16), (unsigned char)(i / 16 * 16), (unsigned char)((i % 16 ^ i / 16) * 16), 255 };
				memcpy(picture + i * 4, c, 4);
			}
			GLuint skin = 0;
			glGenTextures(1, &skin);
			glBindTexture(GL_TEXTURE_2D, skin);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, picture);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			*(GLuint*)(surf + 0x244) = skin;
			*(int*)(surf + 0x264) = 1; // MODULATE
			*(int*)(surf + 0x170) = 2; // texture units
			*(int*)(surf + 0x218) = 4; // lit by the engine's lights
			const GLfloat fromSide[4] = { 0.5f, 0.3f, 0.8f, 0.0f };
			glLightfv(GL_LIGHT1, GL_POSITION, fromSide);
			glMatrixMode(GL_PROJECTION); glPushMatrix();
			glMatrixMode(GL_MODELVIEW); glPushMatrix();

			bool clean = true; // everything as the engine left it
			int most = 0, lit = 0; // of the last comparison: the largest difference, and how much there was to see
			int cubeFaces = 12;
			auto look = [&](int view, bool hold) {
				gHoldParts = hold;
				glFrontFace(view & 2 ? GL_CW : GL_CCW); // clockwise in the game, whose engine sets that at its start
				resetSoftFxView(); // as at the start of a view
				glMatrixMode(GL_PROJECTION);
				glLoadIdentity();
				if (view & 1) glScalef(-1.0f, 1.0f, 1.0f); // seen in a mirror
				glFrustum(-4, 4, -4, 4, 10, 60);
				glMatrixMode(GL_MODELVIEW);
				glLoadIdentity();
				glTranslatef(0, 0, -30);
				glRotatef(35.0f + 50.0f * view, 0.4f, 1.0f, 0.1f * view);
				float m[16], eye[3];
				glGetFloatv(GL_MODELVIEW_MATRIX, m);
				for (int c = 0; c < 3; ++c) eye[c] = -(m[c * 4] * m[12] + m[c * 4 + 1] * m[13] + m[c * 4 + 2] * m[14]);
				const int n = hookCullFaces(NULL, NULL, cubeFaces, verts, corners, corners, planes, eye, kept, uvKept);
				std::vector<float> pos(n * 4), nrm(n * 4), uv(n * 2), mist(n, 1.0f);
				for (int i = 0; i < n; ++i) {
					memcpy(&pos[i * 4], verts + kept[i] * 4, 16);
					memcpy(&nrm[i * 4], away + kept[i] * 4, 16);
					memcpy(&uv[i * 2], coords + uvKept[i] * 2, 8);
				}
				int none[20] = {}, v[5] = { n, n, 0, 0, (int)(intptr_t)pos.data() }, nr[5] = { n, n, 0, 0, (int)(intptr_t)nrm.data() },
					uvs[20] = { n, n, 0, 0, (int)(intptr_t)uv.data() }, haze[5] = { n, n, 0, 0, (int)(intptr_t)mist.data() };
				const int before[] = { v[0], v[4], nr[0], nr[4], uvs[0], uvs[4], uvs[5], none[0], haze[0] };
				glClearColor(0, 0, 0, 1);
				glClear(GL_COLOR_BUFFER_BIT);
				hookSurfaceFlush(surf, NULL, 0, none, v, nr, uvs, none, haze, 1);
				releaseShape();
				const int after[] = { v[0], v[4], nr[0], nr[4], uvs[0], uvs[4], uvs[5], none[0], haze[0] };
				GLint side = 0, bound = 0;
				glGetIntegerv(GL_CULL_FACE_MODE, &side);
				glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &bound);
				clean = clean && !memcmp(before, after, sizeof(before)) && side == GL_BACK && !bound && glGetError() == GL_NO_ERROR;
				std::vector<unsigned char> px(128 * 128 * 4);
				glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
				return px;
			};
			auto alike = [&](const std::vector<unsigned char>& a, const std::vector<unsigned char>& b) {
				most = lit = 0;
				for (size_t i = 0; i < a.size(); ++i) {
					most = (std::max)(most, abs((int)a[i] - (int)b[i]));
					lit += i % 4 != 3 && a[i] > 40;
				}
				return most <= 2 && lit > 500;
			};
			auto byCard = [&]() { return drawn == 36 && buffer && buffer == (GLint)gPartVbo; };

			bool same = true, onCard = true;
			for (int view = 0; view < 8; ++view) {
				gInShapeBase = view >= 4; // with our lighting too
				const std::vector<unsigned char> own = look(view, false);
				onCard = onCard && drawn < 36 && !buffer;
				const int picked = picks, faces = drawn / 3;
				same = alike(own, look(view, true)) && same;
				onCard = onCard && byCard() && picks == picked;
				printf("  held part, view %d: %d of 12 faces the engine's way, %d from %s, off by %d of 255 at most, %d bright values\n",
					view, faces, drawn / 3, buffer ? "the graphics card" : "memory", most, lit);
			}
			gInShapeBase = false;
			check(same && onCard && clean && gParts.size() == 1 && gPartEnd == 36 * PART_CORNER && !glIsEnabled(GL_CULL_FACE),
				"Held parts: from every side the engine's picture, drawn from the graphics card, everything put back");

			*(int*)(surf + 0x180) = (int)skin; // an environment map: the engine reads the corners itself
			const std::vector<unsigned char> shiny = look(2, false);
			const bool fromMemory = alike(shiny, look(2, true)) && drawn == 36 && !buffer;
			*(int*)(surf + 0x180) = 0;
			for (float& c : coords) c += 0.4f; // the same part with another picture
			const std::vector<unsigned char> moved = look(2, false);
			look(2, true);
			const bool newCoords = alike(moved, look(2, true)) && byCard();
			for (float& v : verts) v *= 0.8f; // another shape where the first one was
			const std::vector<unsigned char> smaller = look(2, false);
			const bool newShape = !alike(moved, smaller) && alike(smaller, look(2, true)) && byCard();
			++generation; // another map
			const bool newMap = alike(smaller, look(2, true)) && byCard() && gParts.size() == 1 && gPartEnd == 36 * PART_CORNER;
			printf("  held part: environment map %d, new coordinates %d, new shape %d, new map %d, state kept %d\n",
				fromMemory, newCoords, newShape, newMap, clean);
			check(fromMemory && newCoords && newShape && newMap && clean,
				"Held parts: right for environment maps, new coordinates, another shape in the same place and another map");

			auto engines = [&](bool hold) { const int picked = picks; return alike(smaller, look(2, hold)) && picks == picked + 1 && !buffer; };
			fog[0] = 20.0f;
			const bool hazed = engines(true);
			fog[0] = 1000.0f;
			gParts.clear();
			gPartEnd = PART_ROOM - 40;
			const bool full = engines(true) && gPartEnd == 0 && alike(smaller, look(2, true)) && byCard();
			gMode = 0;
			const bool stock = engines(true);
			gMode = 5;
			for (int i = 0; i < 5; ++i) {
				for (float& c : coords) c += 0.1f;
				look(2, true);
				look(2, true);
			}
			const int picked = picks;
			look(2, true);
			const bool restless = picks == picked + 1 && !buffer;
			gParts.clear();
			glEnable(GL_CULL_FACE); // somebody else's
			look(2, true);
			const bool foreign = picks == picked + 2 && !buffer && glIsEnabled(GL_CULL_FACE);
			glDisable(GL_CULL_FACE);

			// What the sun's shadow map is to draw (noteCaster): copied while the engine picks the faces and at a part's first
			// draw, then the held corners. One face fewer first, so that the second part would start at an odd place.
			const auto shadowsWas = gPlanetShadows;
			const float sunWas = gSunShadow;
			const char shadowsOn = 1;
			gPlanetShadows = &shadowsOn;
			gSunShadow = 0.4f;
			glEnable(GL_DEPTH_TEST);
			gCasters.clear();
			gCasterVerts.clear();
			look(2, false);
			cubeFaces = 11;
			look(2, true);
			cubeFaces = 12;
			look(2, true);
			const bool copied = gCasters.size() == 3 && !gCasters[2].vbo && gCasters[2].count == 36 && gCasterVerts.size() == (36 + 33 + 36) * 3;
			look(2, true);
			const bool inPlace = gCasters.size() == 4 && gCasters[3].vbo == gPartVbo && gCasters[3].count == 36 && byCard() &&
				gCasters[3].first * 16 == gParts[planes].at && gCasterVerts.size() == (36 + 33 + 36) * 3;
			const bool dropped = emptyParts() && gCasters.size() == 3; // the buffer is empty now
			printf("  held part's shadow: copied %d, from the held corners %d, dropped with them %d\n", copied, inPlace, dropped);
			check(copied && inPlace && dropped && clean, "Held parts: the sun's shadow map draws them from the graphics card too");
			endSunView();
			glDisable(GL_DEPTH_TEST);
			gPlanetShadows = shadowsWas;
			gSunShadow = sunWas;
			printf("  held part, the engine's way: hazed %d, full %d, mode 0 %d, restless %d, foreign culling %d, state kept %d\n",
				hazed, full, stock, restless, foreign, clean);
			check(hazed && full && stock && restless && foreign && clean,
				"Held parts: the engine's way in the haze, in mode 0, once when full, for parts that keep changing, beside foreign culling");

			glFrontFace(GL_CCW);
			glMatrixMode(GL_PROJECTION); glPopMatrix();
			glMatrixMode(GL_MODELVIEW); glPopMatrix();
			glLightfv(GL_LIGHT1, GL_POSITION, pPos);
			glDeleteTextures(1, &skin);
			glBindTexture(GL_TEXTURE_2D, tW);
			*(GLuint*)(surf + 0x244) = tW;
			gHoldParts = true;
			gParts.clear();
			gPart = NULL;
			gMode = modeWas;
			gTexGeneration = texGenerationWas;
			gOrigCullFaces = cullWas;
			gOrigSurfaceFlush = flushWas;
		}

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
		// Source alpha is 0.8. Accept it before softening, even when the fade puts it below 0.5.
		unsigned char accepted[3][3] = {}, rejected[3][3] = {};
		glEnable(GL_ALPHA_TEST);
		glAlphaFunc(GL_GREATER, 0.5f);
		drawBillboard(true, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, false, accepted);
		GLfloat restoredRef = 0;
		glGetFloatv(GL_ALPHA_TEST_REF, &restoredRef);
		const bool testRestored = glIsEnabled(GL_ALPHA_TEST) && fabsf(restoredRef - 0.5f) < 0.001f;
		glAlphaFunc(GL_GREATER, 0.9f);
		drawBillboard(true, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, false, rejected);
		glDisable(GL_ALPHA_TEST);
		printf("  M5 alpha cutoff: untested=%u accepted=%u rejected=%u restored=%d\n",
			aOn[1][0], accepted[1][0], rejected[1][0], (int)testRestored);
		check(testRestored && abs((int)accepted[1][0] - aOn[1][0]) <= 1 &&
			rejected[1][0] + 10 < accepted[1][0] && rejected[2][0] + 80 < accepted[2][0],
			"M5 tests source alpha once before softening and restores GL_ALPHA_TEST");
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
		// M5: premultiplied alpha fades RGB; unsupported blend and non-GREATER alpha test are rejected;
		// projection change with the same viewport refreshes depth copy.
		unsigned char pmOff[3][3] = {}, pmOn[3][3] = {};
		drawBillboard(false, GL_ONE, GL_ONE_MINUS_SRC_ALPHA, false, pmOff);
		drawBillboard(true, GL_ONE, GL_ONE_MINUS_SRC_ALPHA, false, pmOn);
		glEnable(GL_BLEND);
		glDepthMask(GL_FALSE);
		glBlendFunc(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA);
		SoftFxState stRej = {};
		const bool badBlendRejected = !beginSoftFx(stRej);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glEnable(GL_ALPHA_TEST);
		glAlphaFunc(GL_LESS, 0.5f);
		const bool badAlphaTestRejected = !beginSoftFx(stRej);
		glDisable(GL_ALPHA_TEST);
		glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-1.5, 1.5, -1.5, 1.5, 1, 100);
		glMatrixMode(GL_MODELVIEW);
		const bool projTriggered = beginSoftFx(stRej);
		if (projTriggered) endSoftFx(stRej);
		const bool projUpdated = projTriggered && fabsf(gFxProj[0] - (1.0f / 1.5f)) < 1e-4f;
		auto trySoft = [&]() {
			SoftFxState state;
			if (!beginSoftFx(state)) return false;
			endSoftFx(state);
			return true;
		};
		const HGLRC savedContext = gLastContext;
		gLastContext = NULL;
		const bool wrongContext = trySoft();
		gLastContext = savedContext;
		// With separate targets the current read depth belongs to another view.
		GLuint colorOnly = 0, fxColor = 0;
		glfn.glGenFramebuffers(1, &colorOnly);
		glGenTextures(1, &fxColor);
		glBindTexture(GL_TEXTURE_2D, fxColor);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 128, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glBindTexture(GL_TEXTURE_2D, tWhite);
		glfn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, colorOnly);
		glfn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fxColor, 0);
		const bool splitSource = trySoft();
		glfn.glBindFramebuffer(GL_READ_FRAMEBUFFER, colorOnly);
		const bool noDepth = trySoft();
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glfn.glDeleteFramebuffers(1, &colorOnly);
		glDeleteTextures(1, &fxColor);
		const bool recovered = trySoft();
		printf("  M5 depth: wrongContext=%d split=%d noDepth=%d recovered=%d\n",
			(int)wrongContext, (int)splitSource, (int)noDepth, (int)recovered);
		check(!wrongContext && !splitSource && !noDepth && recovered && glGetError() == GL_NO_ERROR,
			"M5 rejects foreign contexts and mismatched or missing depth, then resumes on the original target");
		// A building may have drawn the backdrop before terrain in the new camera.
		const int backdropWas = gBackdrop;
		void* terrainWas = gOrigTerrainRender;
		gOrigTerrainRender = (void*)stubTerrainRender;
		gBackdrop = BackdropDone;
		hookTerrainRender(NULL, NULL, NULL);
		const bool invalidated = !gFxDepthValid && trySoft();
		gFxDepthValid = false;
		gFxDepthFailed = true;
		const bool stopped = !trySoft();
		hookTerrainRender(NULL, NULL, NULL);
		check(invalidated && stopped && trySoft(),
			"M5 new terrain view drops cached depth and retries after a failed view even with backdrop drawn");
		{ // The engine's terrain under ours only picks its squares; when our pass then does not run, it draws after all
			static char state[0x5900], surface[0x2e8];
			static int draws, prepared;
			struct Engine { // as 0x00578700: once all squares are picked, a draw for one further off, then the two lists of near ones
				static void __fastcall draw(void*, void*, int, int*, int*, int*, int*, int*, int*, int) { ++draws; }
				static void __fastcall terrain(void*, void*, void*) {
					int none[20] = {};
					*(int*)(state + 0x5860) = 3;
					*(int*)(state + 0x5874) = 2;
					hookSurfaceFlush(surface, NULL, 0, none, none, none, none, none, none, 0);
					for (int list : { 0x5860, 0x5874 })
						for (int i = 0, n = *(int*)(state + list); i < n; ++i, ++prepared)
							hookSurfaceFlush(surface, NULL, 0, none, none, none, none, none, none, 0);
				}
			};
			const int modeWas = gMode;
			const bool buildingsWas = gBldEnabled;
			void* const flushWas = gOrigSurfaceFlush;
			void** const stateWas = TERRAIN_RENDER_STATE_PTR;
			void* fake = state;
			TERRAIN_RENDER_STATE_PTR = &fake;
			gOrigTerrainRender = (void*)&Engine::terrain;
			gOrigSurfaceFlush = (void*)&Engine::draw;
			gBldEnabled = false;
			// Whether the pass is told that nothing was drawn, with the engine's lists whole again.
			auto terrain = [&](int mode, bool coveredLast, bool coversNow, int& drawn, int& copied) {
				gMode = mode;
				gTerrainCovered = coveredLast;
				draws = prepared = 0;
				bool unseen = false, whole = false;
				{
					HiddenTerrain hidden(NULL, NULL);
					unseen = gTerrainUnseen;
					whole = *(int*)(state + 0x5860) == 3 && *(int*)(state + 0x5874) == 2 && draws == (unseen ? 0 : 6);
					gTerrainCovered = coversNow;
				}
				drawn = draws;
				copied = prepared;
				return whole ? (int)unseen : -1;
			};
			int drawn[4] = {}, copied[4] = {};
			const int unseen[4] = { terrain(5, true, true, drawn[0], copied[0]), terrain(5, true, false, drawn[1], copied[1]),
				terrain(5, false, true, drawn[2], copied[2]), terrain(0, true, false, drawn[3], copied[3]) };
			printf("  engine terrain, draws (near squares copied): covered %d (%d), pass missing %d (%d), first frame %d (%d), stock %d (%d)\n",
				drawn[0], copied[0], drawn[1], copied[1], drawn[2], copied[2], drawn[3], copied[3]);
			check(unseen[0] == 1 && drawn[0] == 0 && copied[0] == 0 && unseen[1] == 1 && drawn[1] == 6 && unseen[2] == 0 && drawn[2] == 6 &&
				unseen[3] == 0 && drawn[3] == 6 && !gDropTerrain && !gTerrainUnseen && glGetError() == GL_NO_ERROR,
				"Engine terrain: only picked, not prepared or drawn, where our pass covers it; drawn otherwise and in stock mode");
			TERRAIN_RENDER_STATE_PTR = stateWas;
			gOrigSurfaceFlush = flushWas;
			gBldEnabled = buildingsWas;
			gMode = modeWas;
			gTerrainCovered = false;
		}
		gOrigTerrainRender = terrainWas;
		gBackdrop = backdropWas;
		gAoProjValid = false;
		glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-1, 1, -1, 1, 1, 100);
		glMatrixMode(GL_MODELVIEW);
		glDepthMask(GL_TRUE);
		glDisable(GL_BLEND);
		printf("  M5 soft fx: pmOff=%u pmOn=%u badBlendRej=%d badAlphaRej=%d projRefresh=%d\n",
			pmOff[0][0], pmOn[0][0], (int)badBlendRejected, (int)badAlphaTestRejected, (int)projUpdated);
		check((int)pmOn[0][0] < (int)pmOff[0][0] - 80 && abs((int)pmOn[2][0] - (int)pmOff[2][0]) <= 2 &&
			badBlendRejected && badAlphaTestRejected && projUpdated,
			"M5 soft particles: premul fades RGB, rejects unsupported blend/alpha-test, refreshes on projection change");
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
		auto drawScene = [&](bool farWallOnly, bool occRightHalf, bool nearLeftStrip, bool roof = false, float sky = 0.25f) {
			glViewport(0, 0, W, H);
			glMatrixMode(GL_PROJECTION); glLoadMatrixf(testProj);
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			glClearColor(sky, sky, sky, 120.0f / 255.0f); // alpha=120 simulates a bloom mark
			glClearDepth(1.0);
			glDepthMask(GL_TRUE); // the last scene left it off, which would keep its depth through the clear
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glDisable(GL_LIGHTING); glDisable(GL_TEXTURE_2D); glDisable(GL_BLEND);
			glEnable(GL_DEPTH_TEST); glDepthFunc(GL_ALWAYS);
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
			// M4: a roof 3 m away covering only the sun's place on screen, open sky all round it.
			if (roof) {
				glColor4f(0.10f, 0.10f, 0.10f, 120.0f / 255.0f);
				glBegin(GL_QUADS);
				glVertex3f(-0.6f, -0.6f, -3.0f);
				glVertex3f(0.6f, -0.6f, -3.0f);
				glVertex3f(0.6f, 0.6f, -3.0f);
				glVertex3f(-0.6f, 0.6f, -3.0f);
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
		{ // a new program, and a view with the sun behind it
			glfn.glDeleteProgram(gShaftsProg);
			glfn.glDeleteFramebuffers(1, &gShaftsFbo);
			gShaftsProg = gShaftsFbo = 0;
			std::vector<unsigned char> first, second;
			drawScene(false, false, false);
			runShafts(0.25f, true, dirBehind, first);
			const bool once = gShaftsLastRan;
			drawScene(false, false, false);
			runShafts(0.25f, true, dirBehind, second);
			check(once && !gShaftsLastRan && first == offBuf && second == offBuf,
				"Sun shafts: the first view draws them once, unseen, so that nothing is left to prepare when the sun comes into view");
		}
		drawScene(false, false, false);
		runShafts(0.25f, false, dirAhead, noSunBuf);
		const bool noSunRan = gShaftsLastRan;
		drawScene(false, false, false);
		runShafts(0.25f, true, dirBehind, behindBuf);
		const bool behindRan = gShaftsLastRan;
		drawScene(false, false, false);
		runShafts(0.25f, true, dirOffscreen, offscrBuf);
		const bool offscrRan = gShaftsLastRan;
		// M3: missing visibility range must skip shafts rather than using 1e30 as the sky cutoff.
		{
			const float savedVis = gLastTrsVisDist;
			const float savedHaze = gLastTrsHazeDist;
			const int savedMode = gMode;
			void* savedTerrain = gOrigTerrainRender;
			gLastTrsHazeDist = 75;
			gMode = 5;
			gOrigTerrainRender = (void*)stubTerrainRender;
			glMatrixMode(GL_PROJECTION); glLoadMatrixf(testProj);
			glMatrixMode(GL_MODELVIEW);
			hookTerrainRender(NULL, NULL, NULL); // new projection, no usable terrain state
			const bool staleCleared = gAoProjValid && !gLastTrsVisDist && !gLastTrsHazeDist;
			gOrigTerrainRender = savedTerrain;
			gMode = savedMode;
			std::vector<uint8_t> noVisBuf;
			drawScene(false, false, false);
			runShafts(0.25f, true, dirAhead, noVisBuf);
			const bool noVisSkipped = !gShaftsLastRan && strcmp(gShaftsLastSkip, "no vis range") == 0;
			gLastTrsVisDist = savedVis;
			gLastTrsHazeDist = savedHaze;
			setSky(184.0f / 255.0f, 179.0f / 255.0f, 170.0f / 255.0f, 192.0f / 255.0f, 214.0f / 255.0f, 212.0f / 255.0f);
			check(staleCleared && noVisSkipped && noVisBuf == offBuf,
				"M3 sun shafts skip when a new view has no visibility range after valid terrain");
		}
		// M7: failed flag must take precedence over a nonzero program handle.
		{
			const bool savedBF = gBloomFailed, savedSF = gShaftsFailed;
			const GLuint savedBP = gBloomProg, savedSP = gShaftsProg;
			gBloomProg = 1; gBloomFailed = true;
			gShaftsProg = 1; gShaftsFailed = true;
			const bool failClosed = !ensureBloom() && !ensureSunShafts();
			gBloomProg = savedBP; gBloomFailed = savedBF;
			gShaftsProg = savedSP; gShaftsFailed = savedSF;
			check(failClosed, "M7 ensureBloom and ensureSunShafts check failure flag before nonzero program");
		}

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
		std::vector<unsigned char> occBase, nearBase;
		drawScene(false, true, false);
		runShafts(0, true, dirAhead, occBase);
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
		runShafts(0, true, dirAhead, nearBase);
		drawScene(false, false, true);
		runShafts(0.60f, true, dirAhead, nearBuf);
		// M4: a black sky gives no rays; a close roof over the sun stops rays through the open sky beside it.
		std::vector<unsigned char> darkBase, darkBuf, roofBase, roofBuf, openBuf;
		drawScene(false, false, false);
		runShafts(0.60f, true, dirAhead, openBuf);
		drawScene(false, false, false, false, 0.0f);
		darkBase.resize((size_t)W * H * 4);
		glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, darkBase.data());
		runShafts(0.60f, true, dirAhead, darkBuf);
		drawScene(false, false, false, true);
		roofBase.resize((size_t)W * H * 4);
		glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, roofBase.data());
		runShafts(0.60f, true, dirAhead, roofBuf);
		int darkMax = 0, roofAdd = 0;
		for (size_t p = 0; p < darkBuf.size(); p += 4)
			for (int ch = 0; ch < 3; ++ch) darkMax = (std::max)(darkMax, (int)darkBuf[p + ch] - (int)darkBase[p + ch]);
		for (int x = 8; x <= 40; x += 8) roofAdd = (std::max)(roofAdd, (int)pxAt(roofBuf, x, 64)[0] - (int)pxAt(roofBase, x, 64)[0]);
		const int openAdd = (int)pxAt(openBuf, 32, 64)[0] - (int)pxAt(baseBuf, 32, 64)[0];
		int openMax = 0, mx = 0, my = 0;
		for (int yy = 0; yy < H; ++yy)
			for (int xx = 0; xx < W; ++xx) {
				const int d = (int)pxAt(openBuf, xx, yy)[0] - (int)pxAt(baseBuf, xx, yy)[0];
				if (d > openMax) { openMax = d; mx = xx; my = yy; }
			}
		// The open frame after the roof one must radiate again: each frame's depth is its own.
		std::vector<unsigned char> reopenBuf;
		drawScene(false, false, false);
		runShafts(0.60f, true, dirAhead, reopenBuf);
		const int reopenAdd = (int)pxAt(reopenBuf, 32, 64)[0] - (int)pxAt(baseBuf, 32, 64)[0];
		printf("  M4 shafts: black sky max+%d | roof over sun, open sky beside it +%d (no roof +%d, after roof +%d; max +%d at %d,%d)\n",
			darkMax, roofAdd, openAdd, reopenAdd, openMax, mx, my);
		check(darkMax <= 1 && roofAdd <= 1 && openAdd >= 4 && abs(reopenAdd - openAdd) <= 1,
			"M4 sun shafts: none from a black sky or through open sky beside a close roof over the sun");
		// DX LT lushsky_night: black around the projected sun, bright clouds elsewhere, no roof.
		drawScene(false, false, false);
		glEnable(GL_SCISSOR_TEST);
		glScissor(W / 4, H / 4, W / 2, H / 2);
		glClearColor(0, 0, 0, 120.0f / 255.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		glDisable(GL_SCISSOR_TEST);
		glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, darkBase.data());
		runShafts(1.0f, true, dirAhead, darkBuf);
		check(gShaftsLastRan && darkBuf == darkBase,
			"M4 bright clouds cannot light shafts from a dark patch of sky at the sun");

		const int dayAdd = (int)pxAt(dayBuf, 64, 64)[0] - (int)pxAt(baseBuf, 64, 64)[0];
		const int farAdd = (int)pxAt(farBuf, 64, 64)[0] - (int)pxAt(baseBuf, 64, 64)[0];
		const int occLeft = (int)pxAt(occBuf, 40, 64)[0] - pxAt(occBase, 40, 64)[0];
		const int occRight = (int)pxAt(occBuf, 108, 64)[0] - pxAt(occBase, 108, 64)[0];
		const int sunR = (int)pxAt(sunsetBuf, 64, 64)[0] - (int)pxAt(baseBuf, 64, 64)[0];
		const int sunB = (int)pxAt(sunsetBuf, 64, 64)[2] - (int)pxAt(baseBuf, 64, 64)[2];
		const int nightAdd = (int)pxAt(nightBuf, 64, 64)[0] - (int)pxAt(baseBuf, 64, 64)[0];
		const int nearAdd = (int)pxAt(nearBuf, 40, 96)[0] - pxAt(nearBase, 40, 96)[0];
		const int midAdd = (int)pxAt(nearBuf, 40, 32)[0] - pxAt(nearBase, 40, 32)[0];
		printf("  sun shafts: day+%d far+%d | occ L+%d R+%d | sunset+(%d,..,%d) night+%d | near+%d mid+%d | alpha=%u state=%d\n",
			dayAdd, farAdd, occLeft, occRight, sunR, sunB, nightAdd, nearAdd, midAdd,
			pxAt(dayBuf, 64, 64)[3], (int)stateOk);
		check(!offRan && !noSunRan && !behindRan && !offscrRan && dayRan &&
			offBuf == baseBuf && noSunBuf == baseBuf && behindBuf == baseBuf && offscrBuf == baseBuf,
			"Sun shafts skip with zero pixel delta when off, sunless, behind camera, or far off-screen");
		check(dayAdd >= 8 && dayAdd <= 24 && abs(farAdd - dayAdd) <= 2,
			"Sun shafts are subtle at default 0.25 and treat geometry past 0.85*visDist as sky");
		check(occLeft > occRight + 4 && abs(occRight) <= 2,
			"Sun shafts occlude behind solid foreground geometry while open sky radiates");
		check(sunR > sunB && nightAdd <= dayAdd / 2 && nightAdd >= 1,
			"Sun shafts tint warm under sunset skies and stay dim under dark overcast skies");
		check(abs(nearAdd) <= 1 && midAdd > nearAdd + 4,
			"Sun shafts fade out on close surfaces (<2m) to keep weapons and indoor walls clean");
		check(stateOk && pxAt(dayBuf, 64, 64)[3] == 120 && glGetError() == GL_NO_ERROR,
			"Sun shafts restore GL state (active tex, program, FBO, blend, writemask, samplers) and preserve alpha");

		// H1/M7: move the bright half of the far wall between consecutive frames.
		// Compare against matching shafts-off frames with the same remaining passes.
		{
			using GenSamplers = void (APIENTRY*)(GLsizei, GLuint*);
			using DeleteSamplers = void (APIENTRY*)(GLsizei, const GLuint*);
			auto gen = (GenSamplers)validGLProc(wglGetProcAddress("glGenSamplers"));
			auto del = (DeleteSamplers)validGLProc(wglGetProcAddress("glDeleteSamplers"));
			GLuint samplers[3] = {};
			if (glfn.hasSamplers && gen && del) {
				gen(3, samplers);
				for (int i = 0; i < 3; ++i) glfn.glBindSampler(5 + i, samplers[i]);
			}
			gAo = 0.6f; gSunShadow = 0.4f; gFxaa = true; gSharpen = 0.3f; gBloom = 0.1f;
			for (int tone = 0; tone < 2; ++tone) {
				gToneCurve = tone ? 0.2f : 0.0f;
				std::vector<uint8_t> frames[2][2];
				bool valid = true;
				for (int on = 0; on < 2; ++on) for (int side = 0; side < 2; ++side) {
					drawScene(true, false, false);
					glEnable(GL_SCISSOR_TEST);
					for (int half = 0; half < 2; ++half) {
						const float v = half == side ? 0.55f : 0.0f;
						glScissor(half * W / 2, 0, W / 2, H);
						glClearColor(v, v, v, (half == side ? 40.0f : 120.0f) / 255.0f);
						glClear(GL_COLOR_BUFFER_BIT);
					}
					glDisable(GL_SCISSOR_TEST);
					auto& pixels = frames[on][side];
					runShafts(on ? 0.6f : 0.0f, true, dirAhead, pixels);
					valid &= gShaftsLastRan == (on != 0);
					for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
						valid &= pxAt(pixels, x, y)[3] == (x / (W / 2) == side ? 40 : 120);
					if (samplers[0]) for (int i = 0; i < 3; ++i) {
						GLint bound = 0;
						glfn.glActiveTexture(GL_TEXTURE5 + i);
						glGetIntegerv(GL_SAMPLER_BINDING, &bound);
						valid &= (GLuint)bound == samplers[i];
					}
					glfn.glActiveTexture(GL_TEXTURE0);
				}
				for (int side = 0; side < 2; ++side) {
					auto delta = [&](int x) {
						return (int)pxAt(frames[1][side], x, 64)[0] - pxAt(frames[0][side], x, 64)[0];
					};
					const int bright = delta(side ? 96 : 32), dark = delta(side ? 32 : 96);
					printf("  H1 combined tone=%d side=%d bright=%d dark=%d samplers=%d state=%d\n",
						tone, side, bright, dark, (int)(samplers[0] != 0), (int)valid);
					valid &= bright > 5 && abs(dark) <= 2;
				}
				check(valid && glGetError() == GL_NO_ERROR,
					"H1 moving sky drives shafts immediately with AO, FXAA, sharpening and bloom, preserving alpha and samplers");
			}
			if (samplers[0]) del(3, samplers);
		}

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

	// H1 regression: after ambient occlusion, the FXAA / sharpen scene copy must land in TEX_ID_FXAA (not the AO
	// scratch texture left bound on unit 7), so bloom and sun shafts read this frame's colour and glow marks.
	{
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
		glBindTexture(GL_TEXTURE_2D, 0);
		GLint prevFbo = 0;
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFbo);
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colTex, 0);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00 /* GL_DEPTH_ATTACHMENT */, GL_TEXTURE_2D, depTex, 0);

		const float oldAo = gAo, oldShadow = gSunShadow, oldTone = gToneCurve, oldGradeStr = gGradeStrength;
		const float oldSharp = gSharpen, oldBloom = gBloom, oldShafts = gSunShafts;
		const int oldGrade = gGrade, oldBloomDbg = gBloomDebug, oldAoDbg = gAoDebug;
		const bool oldFxaa = gFxaa;
		gAo = 0.6f; gSunShadow = 0.0f; gAoDebug = 0; gSunShafts = 0.0f; gGrade = 0;
		gBloom = 1.0f; gBloomDebug = 1; // the bloom input's glow marks, white on black, in place of the view
		float proj[16] = {};
		proj[0] = 1.0f; proj[5] = 1.0f; proj[10] = -1.004f; proj[11] = -1.0f; proj[14] = -2.004f;
		const GLint vp[4] = { 0, 0, W, H };
		// One frame: background colour everywhere, a full glow mark (alpha 0; unmarked is 1) on the left or right half only.
		auto frame = [&](float r, float g, float b, bool markRight) {
			glDisable(GL_SCISSOR_TEST);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			glViewport(0, 0, W, H);
			glClearColor(r, g, b, 1.0f);
			glClearDepth(1.0);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glEnable(GL_SCISSOR_TEST);
			glScissor(markRight ? W / 2 : 0, 0, W / 2, H);
			glClearColor(r, g, b, 0.0f);
			glClear(GL_COLOR_BUFFER_BIT);
			glDisable(GL_SCISSOR_TEST);
			memcpy(gAoProj, proj, sizeof(proj));
			memcpy(gAoVp, vp, sizeof(vp));
			gAoProjValid = true;
			applyFxaa(0, 0, W, H);
		};
		auto px = [&](int x, int y, unsigned char out[4]) { glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out); };
		auto sceneTexCenter = [&](unsigned char out[4]) {
			std::vector<unsigned char> buf((size_t)W * H * 4);
			glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA);
			glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf.data());
			glBindTexture(GL_TEXTURE_2D, 0);
			memcpy(out, &buf[((size_t)(H / 2) * W + W / 4) * 4], 4);
		};
		struct Variant { const char* name; bool fxaa; float sharpen; float tone; };
		const Variant variants[] = {
			{ "fxaa", true, 0.0f, 0.0f }, { "sharpen", false, 0.3f, 0.0f }, { "fxaa+sharpen", true, 0.3f, 0.0f },
			{ "fxaa+sharpen+grade", true, 0.3f, 0.2f },
		};
		for (const Variant& v : variants) {
			gFxaa = v.fxaa; gSharpen = v.sharpen; gToneCurve = v.tone; gGradeStrength = 0.0f;
			frame(0.0f, 1.0f, 0.0f, true); // allocates TEX_ID_FXAA at this size
			{ // sentinel: a stale texture would read back green with a glow mark everywhere
				std::vector<unsigned char> green((size_t)W * H * 4);
				for (size_t i = 0; i < green.size(); i += 4) { green[i] = 0; green[i + 1] = 255; green[i + 2] = 0; green[i + 3] = 0; }
				glBindTexture(GL_TEXTURE_2D, TEX_ID_FXAA);
				glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, green.data());
				glBindTexture(GL_TEXTURE_2D, 0);
			}
			unsigned char aL[4], aR[4], bL[4], bR[4], texA[4] = {}, texB[4] = {};
			frame(1.0f, 0.0f, 0.0f, false); // red, glow on the left
			px(W / 4, H / 2, aL); px(3 * W / 4, H / 2, aR);
			if (v.tone <= 0.0f) sceneTexCenter(texA);
			frame(0.0f, 0.0f, 1.0f, true); // blue, glow moved to the right
			px(W / 4, H / 2, bL); px(3 * W / 4, H / 2, bR);
			if (v.tone <= 0.0f) sceneTexCenter(texB);
			const GLenum err = glGetError();
			printf("  H1 %s: frameA marks L=%u R=%u, frameB marks L=%u R=%u, scene tex A=(%u,%u,%u) B=(%u,%u,%u) err=0x%x\n",
				v.name, aL[0], aR[0], bL[0], bR[0], texA[0], texA[1], texA[2], texB[0], texB[1], texB[2], err);
			char msg[160];
			snprintf(msg, sizeof(msg), "H1 %s with AO: bloom reads this frame's glow marks (old mark gone at once)", v.name);
			check(aL[0] > 200 && aR[0] < 40 && bL[0] < 40 && bR[0] > 200 && err == GL_NO_ERROR, msg);
			if (v.tone <= 0.0f) {
				snprintf(msg, sizeof(msg), "H1 %s with AO: TEX_ID_FXAA holds this frame's colour and glow alpha", v.name);
				check(texA[0] > 200 && texA[1] < 40 && texA[2] < 40 && texA[3] < 40 &&
					texB[0] < 40 && texB[1] < 40 && texB[2] > 200 && texB[3] > 200, msg);
			}
		}
		gAo = oldAo; gSunShadow = oldShadow; gToneCurve = oldTone; gGradeStrength = oldGradeStr;
		gSharpen = oldSharp; gBloom = oldBloom; gSunShafts = oldShafts; gGrade = oldGrade;
		gBloomDebug = oldBloomDbg; gAoDebug = oldAoDbg; gFxaa = oldFxaa;
		gAoProjValid = false;
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
		glfn.glDeleteFramebuffers(1, &fbo);
		glDeleteTextures(1, &colTex); glDeleteTextures(1, &depTex);
	}

	// H2 regression: the depth copy shared by AO and the sun shafts has one size. AO at one size, then an FXAA-only frame
	// at another (which copies no depth), then AO back at the first size: the returning AO frame must match the first
	// one, with the depth texture at the view's size and no GL error. Both directions.
	{
		const int S = 64;
		GLuint fbo = 0, colTex = 0, depTex = 0;
		glfn.glGenFramebuffers(1, &fbo);
		glGenTextures(1, &colTex); glGenTextures(1, &depTex);
		glBindTexture(GL_TEXTURE_2D, colTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, S, S, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glBindTexture(GL_TEXTURE_2D, depTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, S, S, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glBindTexture(GL_TEXTURE_2D, 0);
		GLint prevFbo = 0;
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFbo);
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colTex, 0);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00 /* GL_DEPTH_ATTACHMENT */, GL_TEXTURE_2D, depTex, 0);

		const float oldAo = gAo, oldShadow = gSunShadow, oldTone = gToneCurve, oldGradeStr = gGradeStrength;
		const float oldSharp = gSharpen, oldBloom = gBloom, oldShafts = gSunShafts;
		const int oldGrade = gGrade, oldAoDbg = gAoDebug;
		const bool oldFxaa = gFxaa;
		gSunShadow = 0.0f; gAoDebug = 0; gSunShafts = 0.0f; gGrade = 0; gToneCurve = 0.0f; gGradeStrength = 0.0f;
		gBloom = 0.0f; gSharpen = 0.0f;
		if (glfn.glUseProgram) glfn.glUseProgram(0);
		for (int u = 7; u >= 0; --u) { glfn.glActiveTexture(GL_TEXTURE0 + u); glDisable(GL_TEXTURE_2D); }
		glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST); glDisable(GL_FOG); glDisable(GL_ALPHA_TEST); glDisable(GL_CULL_FACE);
		// The AO test's floor and wall, in a view s x s at the window origin; AO alone or FXAA alone after it.
		auto frame = [&](int s, bool ao, std::vector<uint8_t>& out, bool process = true) {
			gAo = ao ? 1.0f : 0.0f;
			gFxaa = !ao;
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			glViewport(0, 0, S, S);
			glClearColor(0.4f, 0.5f, 0.6f, 0.5f);
			glClearDepth(1.0);
			glDepthMask(GL_TRUE);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glViewport(0, 0, s, s);
			glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-0.1, 0.1, -0.1, 0.1, 0.1, 100.0);
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			glEnable(GL_DEPTH_TEST);
			glDepthFunc(GL_LEQUAL);
			glColor4f(0.8f, 0.8f, 0.8f, 1.0f);
			glBegin(GL_QUADS);
			glVertex3f(-10.0f, -1.0f, -0.5f); glVertex3f(40.0f, -1.0f, -0.5f); glVertex3f(40.0f, -1.0f, -40.0f); glVertex3f(-10.0f, -1.0f, -40.0f);
			glVertex3f(-10.0f, -1.0f, -2.0f); glVertex3f(0.0f, -1.0f, -2.0f); glVertex3f(0.0f, 3.0f, -2.0f); glVertex3f(-10.0f, 3.0f, -2.0f);
			glEnd();
			glDisable(GL_DEPTH_TEST);
			captureAoView();
			glMatrixMode(GL_PROJECTION); glLoadIdentity();
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			if (process) applyFxaa(0, 0, s, s);
			out.resize((size_t)s * s * 4);
			glReadPixels(0, 0, s, s, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
		};
		auto depthSize = [&](GLint& w, GLint& h) {
			glBindTexture(GL_TEXTURE_2D, TEX_ID_AO_DEPTH);
			glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
			glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
			glBindTexture(GL_TEXTURE_2D, 0);
		};
		const int sizes[2][2] = { { 64, 48 }, { 48, 64 } };
		for (const auto& sz : sizes) {
			const int a = sz[0], b = sz[1];
			std::vector<uint8_t> raw, ref, mid, ret;
			while (glGetError() != GL_NO_ERROR) {}
			frame(a, true, raw, false);
			frame(a, true, ref);
			const GLenum errRef = glGetError();
			frame(b, false, mid);
			GLint midW = 0, midH = 0;
			depthSize(midW, midH);
			frame(a, true, ret);
			const GLenum errRet = glGetError();
			GLint retW = 0, retH = 0;
			depthSize(retW, retH);
			int maxDiff = 0, darkened = 0;
			for (size_t i = 0; i < ref.size(); ++i) maxDiff = (std::max)(maxDiff, abs((int)ref[i] - (int)ret[i]));
			for (int i = 0; i < a * a; ++i) darkened += ref[i * 4] + 8 < raw[i * 4];
			printf("  H2 AO %d -> FXAA %d -> AO %d: depth after FXAA %dx%d, after AO %dx%d, max diff %d, AO pixels %d, "
				"err 0x%x/0x%x\n", a, b, a, midW, midH, retW, retH, maxDiff, darkened, errRef, errRet);
			char msg[160];
			snprintf(msg, sizeof(msg), "H2 AO %d after an FXAA-only %d frame: that one copies no depth, AO matches, no GL error", a, b);
			check(midW == a && midH == a && retW == a && retH == a && maxDiff <= 1 && darkened > 0 &&
				errRef == GL_NO_ERROR && errRet == GL_NO_ERROR, msg);
		}
		// The last AO frame left valid 48x48 corner depth. A color-only view at the
		// same size must not inherit that shadow or issue an invalid depth copy.
		std::vector<uint8_t> refDepth, rawColor, missingDepth, restoredDepth;
		frame(48, true, refDepth);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00 /* GL_DEPTH_ATTACHMENT */, GL_TEXTURE_2D, 0, 0);
		frame(48, true, rawColor, false);
		frame(48, true, missingDepth);
		const GLenum noAoDepth = glGetError();
		int ghosts = 0;
		for (int i = 0; i < 48 * 48; ++i) ghosts += missingDepth[i * 4] < rawColor[i * 4];
		std::vector<uint8_t> filtered;
		frame(48, false, filtered);
		const GLenum noSkyDepth = glGetError();
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00, GL_TEXTURE_2D, depTex, 0);
		frame(48, true, restoredDepth);
		printf("  H2 depthless: dark=%d AO=0x%x FXAA=0x%x recovered=%d\n",
			ghosts, noAoDepth, noSkyDepth, (int)(refDepth == restoredDepth));
		check(rawColor == missingDepth && !noAoDepth && !noSkyDepth && refDepth == restoredDepth && glGetError() == GL_NO_ERROR,
			"H2 color-only views skip stale depth and resume AO on reattachment");
		gAo = oldAo; gSunShadow = oldShadow; gToneCurve = oldTone; gGradeStrength = oldGradeStr;
		gSharpen = oldSharp; gBloom = oldBloom; gSunShafts = oldShafts; gGrade = oldGrade;
		gAoDebug = oldAoDbg; gFxaa = oldFxaa;
		gAoProjValid = false;
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
		glfn.glDeleteFramebuffers(1, &fbo);
		glDeleteTextures(1, &colTex); glDeleteTextures(1, &depTex);
	}

	// H4 AO normal reconstruction: near edge over far flat plane, sky gap above, and screen borders.
	// Unchecked border clamping and sky/discontinuous neighbors can produce NaN or tilted normals and dark marks.
	{
		check(ensureGLReady(), "H4 AO normal guard GL ready");
		const int S = 64;
		GLuint fbo = 0, colTex = 0, depTex = 0;
		glfn.glGenFramebuffers(1, &fbo);
		glGenTextures(1, &colTex); glGenTextures(1, &depTex);
		glBindTexture(GL_TEXTURE_2D, colTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, S, S, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glBindTexture(GL_TEXTURE_2D, depTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, S, S, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glBindTexture(GL_TEXTURE_2D, 0);
		GLint prevFbo = 0;
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFbo);
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colTex, 0);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00 /* GL_DEPTH_ATTACHMENT */, GL_TEXTURE_2D, depTex, 0);

		const float oldAo = gAo, oldShadow = gSunShadow, oldTone = gToneCurve, oldGradeStr = gGradeStrength;
		const float oldSharp = gSharpen, oldBloom = gBloom, oldShafts = gSunShafts;
		const int oldGrade = gGrade, oldAoDbg = gAoDebug;
		const bool oldFxaa = gFxaa;
		gAo = 1.0f; gSunShadow = 0.0f; gSunShafts = 0.0f; gGrade = 0; gToneCurve = 0.0f; gGradeStrength = 0.0f;
		gBloom = 0.0f; gSharpen = 0.0f; gFxaa = false;
		if (glfn.glUseProgram) glfn.glUseProgram(0);
		for (int u = 7; u >= 0; --u) { glfn.glActiveTexture(GL_TEXTURE0 + u); glDisable(GL_TEXTURE_2D); }
		glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST); glDisable(GL_FOG); glDisable(GL_ALPHA_TEST); glDisable(GL_CULL_FACE);

		auto drawScene = [&](int dbg, std::vector<uint8_t>& out, float blocker = 0.0f,
			float drop = 0, bool laterFloor = false, bool capture = true, bool stock = false, bool dark = false) {
			gAoDebug = dbg;
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			glViewport(0, 0, S, S);
			glClearColor(0.5f, 0.6f, 0.8f, 1.0f);
			glClearDepth(1.0);
			glDepthMask(GL_TRUE);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-0.1, 0.1, -0.1, 0.1, 0.1, 200.0);
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			glEnable(GL_DEPTH_TEST);
			glDepthFunc(GL_LEQUAL);
			glColor4f(0.8f, 0.8f, 0.8f, 1.0f);
			glBegin(GL_QUADS);
			// Far flat plane facing camera across bottom 3/4 (top 1/4 stays sky, depth = 1.0)
			glVertex3f(-40.0f, -40.0f, -20.0f); glVertex3f(40.0f, -40.0f, -20.0f);
			glVertex3f(40.0f, 10.0f, -20.0f); glVertex3f(-40.0f, 10.0f, -20.0f);
			// Slightly tilted strip on the right half so right-border clamping beats the valid left neighbor
			glVertex3f(0.0f, -40.0f, -15.0f); glVertex3f(40.0f, -40.0f, -19.0f);
			glVertex3f(40.0f, -2.0f, -19.0f); glVertex3f(0.0f, -2.0f, -15.0f);
			// Near floating bar creating a sharp depth jump over the far plane
			glVertex3f(-2.0f, -0.5f, -4.0f); glVertex3f(2.0f, -0.5f, -4.0f);
			glVertex3f(2.0f, 0.5f, -4.0f); glVertex3f(-2.0f, 0.5f, -4.0f);
			if (blocker > 0 || stock) {
				// Test above the original bar. Ray rises 0.2 m per metre to the right.
				glEnd();
				captureAoView();
				if (laterFloor) captureGroundDepth(drop);
				glBegin(GL_QUADS);
				glVertex3f(-7, 1, -6-drop); glVertex3f(7, 1, -6-drop);
				glVertex3f(7, 6, -6-drop); glVertex3f(-7, 6, -6-drop);
				if (dark) {
					glColor4f(.32f, .32f, .32f, 1);
					glVertex3f(-5, 1, -6-drop); glVertex3f(-.8f, 1, -6-drop);
					glVertex3f(-.8f, 5, -6-drop); glVertex3f(-5, 5, -6-drop);
					glColor4f(.8f, .8f, .8f, 1);
				}
				glEnd();
				if (capture && !laterFloor) captureGroundDepth(drop);
				glBegin(GL_QUADS);
				if (blocker > 0) {
					glVertex3f(0, 1, -blocker); glVertex3f(1, 1, -blocker);
					glVertex3f(1, 4, -blocker); glVertex3f(0, 4, -blocker);
				}
			}
			glEnd();
			if (stock) {
				// A translucent dark card just in front of the floor: darkens the receiver's colour like a
				// stock shadow without touching depth, normals or the contact march.
				glDepthMask(GL_FALSE);
				glEnable(GL_BLEND);
				glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
				glColor4f(0.0f, 0.0f, 0.0f, 0.6f);
				glBegin(GL_QUADS);
				glVertex3f(-5.0f, 1.0f, -5.95f); glVertex3f(-0.8f, 1.0f, -5.95f);
				glVertex3f(-0.8f, 5.0f, -5.95f); glVertex3f(-5.0f, 5.0f, -5.95f);
				glEnd();
				glDisable(GL_BLEND);
				glDepthMask(GL_TRUE);
			}
			glDisable(GL_DEPTH_TEST);
			if (blocker <= 0) captureAoView();
			glMatrixMode(GL_PROJECTION); glLoadIdentity();
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			applyFxaa(0, 0, S, S);
			out.resize((size_t)S * S * 4);
			glReadPixels(0, 0, S, S, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
		};

		std::vector<uint8_t> aoImg, normImg;
		drawScene(1, aoImg);
		drawScene(2, normImg);
		int darkFar = 0, badBorderNorm = 0, badSkyEdgeNorm = 0;
		// Check far plane rows below sky (y in [0..42]) and away from the bar silhouette
		for (int y = 0; y < 44; ++y) {
			for (int x = 0; x < S; ++x) {
				if (y >= 26 && y <= 37 && x >= 12 && x <= 51) continue; // near bar area
				const uint8_t v = aoImg[(y * S + x) * 4];
				if (v < 250) darkFar++;
			}
		}
		// Left (x=0) and right (x=S-1) borders on the far/tilted plane must have valid +Z normals (B >= 200)
		for (int y = 0; y < 43; ++y) {
			const uint8_t bL = normImg[(y * S + 0) * 4 + 2];
			const uint8_t bR = normImg[(y * S + (S - 1)) * 4 + 2];
			if (bL < 200 || bR < 200) badBorderNorm++;
		}
		// Top row of the far plane directly below sky (y in [44..47]) — check no NaN/tilted normal (B >= 245)
		for (int y = 44; y < 48; ++y) {
			for (int x = 0; x < S; ++x) {
				const uint8_t r = normImg[(y * S + x) * 4 + 0];
				const uint8_t g = normImg[(y * S + x) * 4 + 1];
				const uint8_t b = normImg[(y * S + x) * 4 + 2];
				if (b < 245 || r < 110 || g < 110) badSkyEdgeNorm++;
			}
		}
		printf("  H4 AO normal guard: darkFar=%d badBorderNorm=%d badSkyEdgeNorm=%d\n",
			darkFar, badBorderNorm, badSkyEdgeNorm);
		check(darkFar == 0 && badBorderNorm == 0 && badSkyEdgeNorm == 0,
			"H4 AO normal reconstruction: no dark marks on far plane or bad border/sky-edge normals");

		const char enabled = 1;
		const float dir[] = {-0.98f, 0, -0.2f};
		const auto savedDir = gPlanetShadowDir;
		const auto savedFlag = gPlanetShadows;
		float savedRot[9];
		memcpy(savedRot, gViewRot, sizeof(savedRot));
		for (int i = 0; i < 9; ++i) gViewRot[i] = i % 4 == 0 ? 1.0f : 0.0f;
		gPlanetShadowDir = dir; gPlanetShadows = &enabled;
		gAo = 0; gSunShadow = 0.4f;
		drawScene(1, aoImg, 4.5f);
		drawScene(1, normImg, 5.6f);
		const int sample = (46 * S + 27) * 4;
		printf("  H4 contact: separated=%d close=%d\n", aoImg[sample], normImg[sample]);
		check(aoImg[sample] >= 250 && normImg[sample] < 210,
			"H4 contact rejects a detached foreground silhouette and retains close contact");
		const auto original = normImg;
		std::vector<uint8_t> uncorrected;
		drawScene(1, uncorrected, 5.6f, 0.30f, false, false);
		drawScene(1, aoImg, 5.6f, 0.30f);
		drawScene(1, normImg, 5.6f, 0.30f, true);
		int before = 0, after = 0, floorDiff = 0;
		for (int y = 42; y < 50; ++y) for (int x = 12; x < 32; ++x) {
			const int i = (y * S + x) * 4;
			before += abs(uncorrected[i] - original[i]);
			after += abs(aoImg[i] - original[i]);
			floorDiff += abs(normImg[i] - uncorrected[i]);
		}
		printf("  M2 contact: error before=%d after=%d later floor delta=%d\n", before, after, floorDiff);
		check(before > 500 && after < before / 4 && floorDiff == 0,
			"M2 contact follows the original receiver only for dropped terrain");

		// Stock-aware contact combine (AO mode 5): the dark same-depth patch stands in for a receiver the
		// stock shadow already darkened. Contact must yield there but still shade lit receivers.
		std::vector<uint8_t> litOnly, litContact, stockOnly, bothShadow;
		drawScene(0, litOnly, 0.0f);
		const float tinyDrop = 0.001f; // enable terrain capture without shifting the contact footprint
		drawScene(0, litContact, 5.6f, tinyDrop);
		drawScene(0, stockOnly, 0.0f, tinyDrop, false, true, true);
		drawScene(0, bothShadow, 5.6f, tinyDrop, false, true, true);
		// px25 sits inside the dark card where the blocker shadow lands; px30 is lit floor under the same shadow.
		const int iA = (42 * S + 25) * 4, iB = (42 * S + 30) * 4, iC = (45 * S + 25) * 4, iD = (45 * S + 30) * 4;
		printf("  stock combine: shadowed stock=%d both=%d | lit contact=%d both=%d litOnly=%d\n",
			stockOnly[iA], bothShadow[iA], litContact[iB], bothShadow[iB], litOnly[iB]);
		printf("    row45: stock=%d both=%d | lit contact=%d both=%d\n",
			stockOnly[iC], bothShadow[iC], litContact[iD], bothShadow[iD]);
		check(abs(bothShadow[iA] - stockOnly[iA]) <= 14 && abs(bothShadow[iC] - stockOnly[iC]) <= 14,
			"contact shadow yields where the stock shadow already darkened the receiver");
		check(abs(bothShadow[iB] - litContact[iB]) <= 14 && abs(bothShadow[iD] - litContact[iD]) <= 14 &&
			litOnly[iB] - litContact[iB] > 20 && litOnly[iD] - litContact[iD] > 20,
			"contact shadow still shades receivers the stock shadow missed");
		std::vector<uint8_t> darkFloor, noCapture, later;
		drawScene(0, darkFloor, 5.6f, tinyDrop, false, true, false, true);
		drawScene(0, noCapture, 5.6f, tinyDrop, false, false, true);
		drawScene(0, later, 5.6f, tinyDrop, true, true, true);
		printf("  H4 material=%d missing=%d later=%d stock=%d\n",
			darkFloor[iA], noCapture[iA], later[iA], stockOnly[iA]);
		check(darkFloor[iA] + 15 < stockOnly[iA] && abs(darkFloor[iA] - noCapture[iA]) <= 2 &&
			abs(later[iA] - noCapture[iA]) <= 2,
			"H4 dark terrain, missing capture and replaced receivers retain contact shading");
		if (glfn.hasSamplers) {
			using SamplerGen = void (APIENTRY*)(GLsizei, GLuint*);
			using SamplerDelete = void (APIENTRY*)(GLsizei, const GLuint*);
			auto gen = (SamplerGen)validGLProc(wglGetProcAddress("glGenSamplers"));
			auto del = (SamplerDelete)validGLProc(wglGetProcAddress("glDeleteSamplers"));
			check(gen && del, "contact sampler test entry points available");
			if (gen && del) {
				GLuint samplers[4] = {};
				gen(4, samplers);
				for (int i = 0; i < 4; ++i) glfn.glBindSampler(3 + i, samplers[i]);
				contactSamplersClear = false;
				realUniform1i = glfn.glUniform1i;
				glfn.glUniform1i = inspectContactMode;
				std::vector<uint8_t> sampled;
				drawScene(0, sampled, 5.6f, tinyDrop, false, true, true);
				glfn.glUniform1i = realUniform1i;
				check(contactSamplersClear && samplerPairIs(samplers[0], samplers[1], GL_TEXTURE3) &&
					samplerPairIs(samplers[2], samplers[3]) &&
					sampled == bothShadow, "contact combine isolates and restores depth and scene samplers");
				del(4, samplers);
			}
		}
		gGroundDrop = 0;
		// A same-size texture can still contain the previous view when the copy fails.
		glMatrixMode(GL_PROJECTION); glPushMatrix();
		glFrustum(-0.1, 0.1, -0.1, 0.1, 0.1, 200.0);
		captureAoView();
		glPopMatrix(); glMatrixMode(GL_MODELVIEW);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00 /* GL_DEPTH_ATTACHMENT */, GL_TEXTURE_2D, 0, 0);
		captureGroundDepth(0.30f);
		const float missing = gGroundDrop;
		const GLenum missingError = glGetError();
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00, GL_TEXTURE_2D, depTex, 0);
		captureGroundDepth(0.30f);
		printf("  M2 depth unavailable: lift=%g err=0x%x recovered=%g\n", missing, missingError, gGroundDrop);
		check(missing == 0 && missingError == GL_NO_ERROR && gGroundDrop == 0.30f && glGetError() == GL_NO_ERROR,
			"M2 skips stale receiver depth and recovers after depth reattachment");
		gGroundDrop = 0;
		memcpy(gViewRot, savedRot, sizeof(savedRot));
		gPlanetShadowDir = savedDir; gPlanetShadows = savedFlag;

		gAo = oldAo; gSunShadow = oldShadow; gToneCurve = oldTone; gGradeStrength = oldGradeStr;
		gSharpen = oldSharp; gBloom = oldBloom; gSunShafts = oldShafts; gGrade = oldGrade;
		gAoDebug = oldAoDbg; gFxaa = oldFxaa;
		gAoProjValid = false;
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
		glfn.glDeleteFramebuffers(1, &fbo);
		glDeleteTextures(1, &colTex); glDeleteTextures(1, &depTex);
	}

	// Contact building mask: a building (stencil bit 0x80, BldStencil) never occludes the contact march, as a wall's
	// outline on terrain or as walls and ceilings in a sealed room. It still receives a shape's shadow, and a shape drawn
	// over it clears the mark. The stencil-less H4 target above keeps every occluder.
	{
		check(ensureGLReady() && ensureAo(), "Contact mask GL ready");
		const int S = 64;
		GLuint fbo = 0, colTex = 0, dsTex = 0;
		glfn.glGenFramebuffers(1, &fbo);
		glGenTextures(1, &colTex); glGenTextures(1, &dsTex);
		glBindTexture(GL_TEXTURE_2D, colTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, S, S, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glBindTexture(GL_TEXTURE_2D, dsTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, S, S, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glBindTexture(GL_TEXTURE_2D, 0);
		GLint prevFbo = 0;
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFbo);
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colTex, 0);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x821A /* GL_DEPTH_STENCIL_ATTACHMENT */, GL_TEXTURE_2D, dsTex, 0);
		GLint stencilBits = 0;
		glGetIntegerv(GL_STENCIL_BITS, &stencilBits);

		const float oldAo = gAo, oldShadow = gSunShadow, oldTone = gToneCurve, oldGradeStr = gGradeStrength;
		const float oldSharp = gSharpen, oldBloom = gBloom, oldShafts = gSunShafts;
		const int oldGrade = gGrade, oldAoDbg = gAoDebug;
		const bool oldFxaa = gFxaa;
		gAo = 0.0f; gSunShadow = 0.4f; gSunShafts = 0.0f; gGrade = 0; gToneCurve = 0.0f; gGradeStrength = 0.0f;
		gBloom = 0.0f; gSharpen = 0.0f; gFxaa = false; gAoDebug = 1;
		const char enabled = 1;
		const float dir[] = {-0.98f, 0, -0.2f};
		const auto savedDir = gPlanetShadowDir;
		const auto savedFlag = gPlanetShadows;
		float savedRot[9];
		memcpy(savedRot, gViewRot, sizeof(savedRot));
		for (int i = 0; i < 9; ++i) gViewRot[i] = i % 4 == 0 ? 1.0f : 0.0f;
		gPlanetShadowDir = dir; gPlanetShadows = &enabled;
		if (glfn.glUseProgram) glfn.glUseProgram(0);
		for (int u = 7; u >= 0; --u) { glfn.glActiveTexture(GL_TEXTURE0 + u); glDisable(GL_TEXTURE_2D); }
		glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST); glDisable(GL_FOG); glDisable(GL_ALPHA_TEST); glDisable(GL_CULL_FACE);

		check(gShapeShadow == 1, "Shape shadow: on by default");
		gShapeShadow = 0; // the march first, which SetShapeShadow(0) and unsupported systems still use
		bool stateKept = true;
		int frameState = 0; // gBldMaskFrame before applyFxaa
		bool looseRules = true; // looseBatchClearsMask: never inside another draw's scope or without depth writes
		bool mapRules = true;   // noteCaster and drawSunMaps: what may cast, and all state put back
		// Buildings in ITRGeometry's layout: the floor of the scene, with a link (no wall) hanging above it, and roofs. Each
		// in an InteriorShape, listed by its number in the object manager of the terrain.
		struct TestBuilding {
			char geometry[0xd4] = {}, surfaces[2 * 0x14] = {}, instance[0xb4] = {}, object[0x2c8] = {};
			uint16_t vertices[8][2] = {};
			float points[8][3] = {};
			TestBuilding(float x0, float y0, float x1, float y1, float z, float linkZ) {
				static const float inPlace[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
				memcpy(object + 0xa4, inPlace, sizeof(inPlace));
				*(int*)(object + 0x50) = 4; *(char**)(object + 0x2c4) = instance;
				*(void* const**)(object + 0x270) = INTERIOR_RENDER_SLOT - 1;
				*(char**)(instance + 0xb0) = geometry;
				for (int i = 0; i < 8; ++i) {
					const int c = i % 4;
					const float p[3] = { c == 1 || c == 2 ? x1 : x0, c >= 2 ? y1 : y0, i < 4 ? z : linkZ };
					memcpy(points[i], p, sizeof(p));
					vertices[i][0] = (uint16_t)i;
				}
				for (int i = 0; i < 2; ++i) {
					surfaces[i * 0x14] = (char)i;
					*(int*)(surfaces + i * 0x14 + 8) = i * 4;
					surfaces[i * 0x14 + 0x10] = 4;
				}
				*(int*)(geometry + 0x08) = 2; *(char**)(geometry + 0x18) = surfaces;
				*(int*)(geometry + 0x6c) = 8; *(void**)(geometry + 0x7c) = vertices;
				*(int*)(geometry + 0x80) = 8; *(void**)(geometry + 0x90) = points;
				const float box[6] = { x0, y0, z, x1, y1, linkZ };
				memcpy(geometry + 0xbc, box, sizeof(box));
			}
		};
		static TestBuilding floorBuilding(-7, 1, 7, 6, -6, -5.5f), roofBuilding(3.5f, 0, 7, 5, -5, -4.5f),
			roofOverhead(17, -3, 23, 3, -8, -7.5f), // turned and moved to 2 m above the eye, off screen: the view looks down
			farBuilding(-3, 200, 3, 206, 2, 2.5f),  // beside the map
			notABuilding(-7, -7, 7, 7, 2, 2.5f);    // over everything, but of another class
		{
			static const float turned[12] = { 0, 1, 0, -1, 0, 0, 0, 0, 1, 0, -20, 10 };
			memcpy(roofOverhead.object + 0xa4, turned, sizeof(turned));
			*(void**)(notABuilding.object + 0x270) = NULL;
		}
		static char manager[0xc4 + 4096 * 4] = {}, simTerrain[0x50] = {};
		*(char**)(simTerrain + 0x4c) = *(char**)(manager + 0x4c) = manager;
		auto listBuildings = [&](std::initializer_list<TestBuilding*> list) {
			char** next = (char**)(manager + 0xc4 + 4095 * 4);
			for (TestBuilding* b : list) { *next = b->object; next = (char**)(b->object + 0x0c); }
			*next = NULL;
			gSunWorld = simTerrain;
		};
		// Terrain of 2 m squares: flat at the floor's height, with a ridge 3 m high along x = 8 for 16 (and 17, whose ridge
		// squares are holes). The view is over the next copy of the terrain, which repeats every 256 squares.
		std::vector<float> ground(257 * 257, -6.0f);
		std::vector<uint8_t> squares(256 * 256 * 2, 0);
		auto drawTerrain = [&](int blocker) {
			for (int y = 0; y < 257; ++y) ground[y * 257 + 132] = blocker == 18 ? -6.0f : -3.0f;
			for (int y = 0; y < 256; ++y) squares[(y * 256 + 131) * 2] = squares[(y * 256 + 132) * 2] = blocker == 17 ? 8 : 0;
			glPushMatrix();
			glTranslatef(-256.0f - 512.0f, -256.0f, 0.0f);
			static int map = 0;
			noteTerrain(&map, ground.data(), squares.data(), 2, ++gCacheEpoch);
			glPopMatrix();
		};
		// A shape as hookCullFaces and hookSurfaceFlush see it: two triangles, of which the engine keeps and draws only
		// the second (the first faces away). It runs before the terrain pass, like shapes in front of a building.
		// 6 a wide shape, 7 one outside the view whose shadow falls inside it, 8 the first-person weapon, 9 a flyer 12 m
		// up the sun's ray, 10 the same over a roof. Under a steep sun: 11 the player's own body behind the eye, 12 the
		// same shape when the body could not be drawn, 13 something 4 m above the weapon, 14 a shape that close to a camera
		// outside the player, 15 the body under a roof. 16 to 18 the flyer over terrain (drawTerrain).
		bool heldShape = false; // its corners lie on the graphics card, as a body part's do (HeldPart)
		auto castShape = [&](int blocker) {
			const float boxes[8][5] = { { -1, 1, 4, 4.5f, -5.6f }, { 6.3f, 1, 7.5f, 4, -5.6f },
				{ 0.0f, 0.4f, 0.4f, 1.2f, -1.9f }, { 11, 1, 13, 4, -3.6f }, { 11, 1, 13, 4, -3.6f },
				{ -0.6f, -0.6f, 1, 0.6f, 0.3f }, { -0.6f, -0.6f, 1, 0.6f, 0.3f }, { -0.6f, -0.6f, 2, 0.6f, 3.2f } };
			const float* b = boxes[blocker >= 16 ? 3 : blocker >= 14 ? 5 : blocker - 6];
			gOwnDraw = blocker == 11 || blocker == 13 || blocker == 15;
			gSunStats.hidden = blocker == 8 || (blocker >= 11 && blocker != 14 && blocker < 16); // hookShapeRender's count
			const float verts[4][4] = { { b[0], b[1], b[4] }, { b[2], b[1], b[4] }, { b[2], b[3], b[4] }, { b[0], b[3], b[4] } };
			static const int corners[6] = { 0, 1, 2, 2, 3, 0 };
			float kept[3][4];
			for (int i = 0; i < 3; ++i) memcpy(kept[i], verts[corners[3 + i]], sizeof(kept[i]));
			const int flushed[5] = { 3, 3, 0, 0, (int)(intptr_t)kept }, other[5] = { 3, 3, 0, 0, (int)(intptr_t)verts };
			SunMesh mesh = { 2, verts[0], corners, 3, corners[3] };
			if (heldShape) {
				float lie[5 + 6][4] = {}; // behind other parts' corners
				for (int i = 0; i < 6; ++i) memcpy(lie[5 + i], verts[corners[i]], sizeof(lie[0]));
				if (!gPartVbo) glfn.glGenBuffers(1, &gPartVbo);
				glfn.glBindBuffer(GL_ARRAY_BUFFER, gPartVbo);
				glfn.glBufferData(GL_ARRAY_BUFFER, sizeof(lie), lie, GL_STATIC_DRAW);
				glfn.glBindBuffer(GL_ARRAY_BUFFER, 0);
				mesh.held = 5 + 1;
			}
			auto note = [&](const int* batch) { gSunMesh = mesh; noteCaster(batch); };
			glDepthMask(GL_FALSE); note(flushed); glDepthMask(GL_TRUE); // an effect
			{ BldStencil wall(true); note(flushed); }                   // a building
			note(other);                                                // some other batch than the mesh's own
			noteCaster(flushed);                                        // and one with no mesh pending
			glMatrixMode(GL_PROJECTION); glPushMatrix(); glTranslatef(0, 0, -1);
			note(flushed);                                              // the engine's own shadow bitmap
			mapRules = mapRules && gCasters.empty() && gSunStats.unmatched == (gShapeShadow ? 2u : 0u);
			glLoadIdentity(); glFrustum(-0.2, 0.2, -0.1, 0.1, 0.1, 200.0);
			note(flushed);                                              // another 3D view: dropped when the maps are drawn
			glPopMatrix(); glMatrixMode(GL_MODELVIEW);
			note(flushed);
			if (blocker == 10) listBuildings({ &notABuilding, &floorBuilding, &farBuilding, &roofBuilding });
			else if (blocker == 15) listBuildings({ &notABuilding, &floorBuilding, &farBuilding, &roofOverhead });
			else listBuildings({ &notABuilding, &floorBuilding, &farBuilding });
			if (blocker == 15) { // the engine's own way to place that roof
				BldDrawn drawn = { roofOverhead.object, {} };
				glPushMatrix(); glTranslatef(0, -20, 10); glRotatef(90, 0, 0, 1);
				glGetFloatv(GL_MODELVIEW_MATRIX, drawn.modelview);
				glPopMatrix();
				gBldDrawn.push_back(drawn);
			}
			if (blocker >= 16) drawTerrain(blocker);
			SunMesh bad = mesh; // an engine pointer that is not readable must not be followed
			bad.corners = (const int*)16;
			bad.held = 0;
			gSunMesh = bad;
			noteCaster(flushed);
			mapRules = mapRules && gCasters.size() == (gShapeShadow ? 2u : 0u) && gSunStats.own == (gOwnDraw ? 2u : 0u);
			mapRules = mapRules && gCasterVerts.empty() == (heldShape || !gShapeShadow);
			gOwnDraw = false;
		};
		// floorBld: the receiver is a building. blocker: 1 a building, 2 a shape drawn after everything else, 3 a batch
		// outside every render hook (a mounted weapon), as hookSurfaceFlush draws it, 6 to 10 castShape's.
		// pressed: 11 to 15 with that ground 0.6 m from the eye, in the middle 64 pixels of a 1080p screen.
		bool pressed = false;
		auto drawScene = [&](bool floorBld, int blocker, std::vector<uint8_t>& out) {
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			glViewport(0, 0, S, S);
			glClearColor(0.5f, 0.6f, 0.8f, 1.0f);
			glClearDepth(1.0);
			glClearStencil(0xff); // stale marks everywhere: the frame's first building must clear them
			glDepthMask(GL_TRUE);
			glStencilMask(0xff);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
			glClearStencil(0);
			const double half = pressed ? 0.1 * S / 1920 : 0.1;
			glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-half, half, -half, half, 0.1, 200.0);
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			glEnable(GL_DEPTH_TEST);
			glDepthFunc(GL_LEQUAL);
			glColor4f(0.8f, 0.8f, 0.8f, 1.0f);
			auto quad = [](float x0, float y0, float x1, float y1, float z) {
				glBegin(GL_QUADS);
				glVertex3f(x0, y0, z); glVertex3f(x1, y0, z); glVertex3f(x1, y1, z); glVertex3f(x0, y1, z);
				glEnd();
			};
			if (blocker >= 6) castShape(blocker);
			{ BldStencil terrain(false); quad(-40, -40, 40, 10, -20); }
			captureAoView();
			{ BldStencil floor(floorBld); quad(-7, 1, 7, 6, -6); }
			if (blocker == 1) { BldStencil wall(true); quad(0, 1, 1, 4, -5.6f); }
			if (blocker == 2) { BldStencil shape(false); quad(0, 1, 1, 4, -5.6f); }
			if (blocker == 3) {
				{ BldStencil wall(true); looseRules = looseRules && !looseBatchClearsMask(); }
				glDepthMask(GL_FALSE);
				looseRules = looseRules && !looseBatchClearsMask();
				glDepthMask(GL_TRUE);
				looseRules = looseRules && looseBatchClearsMask();
				BldStencil weapon(false, looseBatchClearsMask());
				quad(0, 1, 1, 4, -5.6f);
			}
			// The same batch closer than 2 m, as the first-person weapon (4), and just past it (5), over a floor 0.4 m behind.
			if (blocker == 8) { BldStencil nearFloor(true); quad(-3.0f, 0.2f, 3.0f, 3.0f, -2.3f); }
			if (blocker == 10) { BldStencil roof(true); quad(3.5f, 0, 7, 5, -5); }
			if (blocker >= 11 && blocker < 16) { // the ground at the player's feet, and the weapon in front of the eye
				{ BldStencil feet(true); quad(-3, -3, 3, 3, pressed ? -0.6f : -1.5f); }
				BldStencil weapon(false, looseBatchClearsMask());
				quad(0, 0, 0.3f, 0.3f, -0.8f);
			}
			if (blocker >= 6 && gShapeShadow) {
				glEnable(GL_CULL_FACE); glCullFace(GL_FRONT_AND_BACK);
				GLint was[13], now[13];
				float matWas[33], matNow[33];
				auto state = [](GLint* s, float* p) {
					glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, s); glGetIntegerv(GL_VIEWPORT, s + 1);
					glGetIntegerv(GL_MATRIX_MODE, s + 5); glGetIntegerv(GL_DEPTH_FUNC, s + 6);
					s[7] = glIsEnabled(GL_CULL_FACE) + 2 * glIsEnabled(GL_CLIP_PLANE0) + 4 * glIsEnabled(GL_DEPTH_TEST);
					glGetIntegerv(GL_VERTEX_ARRAY_BINDING, s + 8); glGetIntegerv(GL_ARRAY_BUFFER_BINDING, s + 9);
					glGetIntegerv(GL_CURRENT_PROGRAM, s + 10); glGetIntegerv(GL_ACTIVE_TEXTURE, s + 11);
					glGetIntegerv(GL_TEXTURE_BINDING_2D, s + 12);
					glGetFloatv(GL_PROJECTION_MATRIX, p); glGetFloatv(GL_MODELVIEW_MATRIX, p + 16);
					glGetFloatv(GL_DEPTH_CLEAR_VALUE, p + 32);
				};
				state(was, matWas);
				mapRules = mapRules && drawSunMaps() && gCasters.size() == 1 && gSunStats.otherProj == 1; // applyFxaa draws them again
				mapRules = mapRules && gBlockers.size() == (blocker == 10 || blocker == 15 ? 2u : 1u);
				state(now, matNow);
				mapRules = mapRules && memcmp(was, now, sizeof(was)) == 0 && memcmp(matWas, matNow, sizeof(matWas)) == 0;
				glDisable(GL_CULL_FACE); glCullFace(GL_BACK);
			}
			if (blocker == 4 || blocker == 5) {
				const float z = blocker == 4 ? -1.9f : -2.2f;
				{ BldStencil nearFloor(true); quad(-3.0f, 0.2f, 3.0f, 3.0f, z - 0.4f); }
				BldStencil weapon(false, looseBatchClearsMask());
				quad(0.0f, 0.4f, 0.4f, 1.2f, z);
			}
			GLint mask = 0;
			glGetIntegerv(GL_STENCIL_WRITEMASK, &mask);
			stateKept = stateKept && !glIsEnabled(GL_STENCIL_TEST) && (mask & 0xff) == 0xff;
			frameState = gBldMaskFrame;
			glDisable(GL_DEPTH_TEST);
			glMatrixMode(GL_PROJECTION); glLoadIdentity();
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			applyFxaa(0, 0, S, S);
			stateKept = stateKept && gBldMaskFrame == 0;
			mapRules = mapRules && gCasters.empty() && gBlockers.empty() && gCasterVerts.empty();
			discardPostView(); // the HUD hook and the end of the frame both do this: Info must keep the view's counts
			mapRules = mapRules && gSunLast.casters == (blocker >= 6 && gShapeShadow ? 2u : 0u);
			out.resize((size_t)S * S * 4);
			glReadPixels(0, 0, S, S, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
		};
		std::vector<uint8_t> ref, wallOnTerrain, sealed, shapeOnBld, unmasked;
		drawScene(false, 2, ref);            // a shape over terrain: the accepted contact shadow
		drawScene(false, 1, wallOnTerrain);  // a building wall over terrain (Stonehenge outline)
		drawScene(true, 1, sealed);          // building on building (Broadside sealed corridor)
		drawScene(true, 2, shapeOnBld);      // a shape on a building floor, drawn after it
		std::vector<uint8_t> weaponOnBld;
		drawScene(true, 3, weaponOnBld);     // a mounted weapon over a marked receiver (Ridge A disc launcher)
		check(weaponOnBld == ref && looseRules && !gBldStencilScope,
			"Contact mask: a mounted weapon's batch still casts; marked draws and draws without depth writes do not clear");
		std::vector<uint8_t> heldWeapon, pastHeld;
		drawScene(true, 4, heldWeapon);
		drawScene(true, 5, pastHeld);
		auto shaded = [](const std::vector<uint8_t>& px) {
			int n = 0;
			for (size_t i = 0; i < px.size(); i += 4) n += px[i] < 230;
			return n;
		};
		printf("  contact first person: shaded px held=%d past 2 m=%d\n", shaded(heldWeapon), shaded(pastHeld));
		check(shaded(heldWeapon) == 0 && shaded(pastHeld) > 20,
			"Contact: the first-person weapon (closer than 2 m) casts nothing; the same shape past 2 m does");
		// The floor pixel a shadow lands on: the caster's x less 1.96 m (0.4 m off the floor, sun slope 0.98 to 0.2).
		auto at = [&](const std::vector<uint8_t>& px, float x, float y) {
			return (int)px[((int)((y / 6 * 0.5f + 0.5f) * S) * S + (int)((x / 6 * 0.5f + 0.5f) * S)) * 4];
		};
		std::vector<uint8_t> mapShape, mapOutside, mapHeld, mapFar, mapRoof, marchOutside;
		gShapeShadow = 1;
		{ // units 0 and 1 hold the maps during the pass: what the engine had there comes back
			GLuint tex[2] = {}, now[2] = {};
			glGenTextures(2, tex);
			for (int i = 0; i < 2; ++i) { glfn.glActiveTexture(GL_TEXTURE0 + i); glBindTexture(GL_TEXTURE_2D, tex[i]); }
			drawScene(true, 6, mapShape);
			for (int i = 0; i < 2; ++i) {
				glfn.glActiveTexture(GL_TEXTURE0 + i);
				glGetIntegerv(GL_TEXTURE_BINDING_2D, (GLint*)&now[i]);
				glBindTexture(GL_TEXTURE_2D, 0);
			}
			glfn.glActiveTexture(GL_TEXTURE0);
			glDeleteTextures(2, tex);
			check(now[0] == tex[0] && now[1] == tex[1], "Shape shadow: the texture units it uses are put back");
		}
		std::vector<uint8_t> mapFromCard;
		heldShape = true;
		drawScene(true, 6, mapFromCard);
		heldShape = false;
		check(mapFromCard == mapShape, "Shape shadow: a body part held on the graphics card casts the same shadow from there");
		drawScene(true, 7, mapOutside);
		drawScene(true, 8, mapHeld);
		drawScene(true, 9, mapFar);
		drawScene(true, 10, mapRoof);
		const bool twoBuildings = gBldMeshes.size() == 2;
		std::vector<uint8_t> ridge, holes, flat;
		drawScene(true, 16, ridge);
		drawScene(true, 17, holes);
		drawScene(true, 18, flat);
		printf("  terrain: flyer behind a ridge %d, through its holes %d, over flat ground %d\n",
			at(ridge, 0.24f, 2.5f), at(holes, 0.24f, 2.5f), at(flat, 0.24f, 2.5f));
		check(at(ridge, 0.24f, 2.5f) >= 250, "Shape shadow: a hill between the flyer and the ground takes the shadow");
		check(at(holes, 0.24f, 2.5f) < 210 && at(flat, 0.24f, 2.5f) < 210,
			"Shape shadow: holes in the terrain let it through, and the ground it falls on does not hide it");
		gShapeShadow = 0;
		drawScene(true, 7, marchOutside);
		const int onRoof = at(mapRoof, 4.5f * 6 / 5, 2.5f * 6 / 5); // the roof is 5 m away, the floor 6 m
		printf("  shape shadow: kept half %d, dropped half %d (lit %d, %d) | outside the view %d, march %d | held px=%d | "
			"flyer on floor %d, under a roof %d, on the roof %d\n",
			at(mapShape, -2.0f, 3.8f), at(mapShape, 1.0f, 1.9f), at(mapShape, 4.0f, 2.5f), at(mapShape, -1.0f, 5.6f),
			at(mapOutside, 4.94f, 2.5f), at(marchOutside, 4.94f, 2.5f), shaded(mapHeld), at(mapFar, 0.24f, 2.5f),
			at(mapRoof, 0.24f, 2.5f), onRoof);
		check(at(mapShape, -2.0f, 3.8f) < 210 && at(mapShape, 1.0f, 1.9f) < 210 && at(mapShape, 4.0f, 2.5f) >= 250 &&
			at(mapShape, -1.0f, 5.6f) >= 250,
			"Shape shadow: the whole shape shades the floor, with the faces the engine dropped, and only where the sun puts it");
		check(at(mapOutside, 4.94f, 2.5f) < 210 && at(marchOutside, 4.94f, 2.5f) >= 250,
			"Shape shadow: a caster the camera cannot see still shades the floor in view; the march misses it");
		check(shaded(mapHeld) == 0, "Shape shadow: the first-person weapon casts nothing");
		check(at(mapFar, 0.24f, 2.5f) < 210 && at(mapRoof, 0.24f, 2.5f) >= 250 && onRoof < 210,
			"Shape shadow: a flyer shades the ground 12 m below; a roof between takes the shadow and the floor under it stays lit");
		check(mapRules && twoBuildings && gBldMeshes[0].count == 6 && glGetError() == GL_NO_ERROR,
			"Shape shadow: only the view's own opaque meshes cast, links are not walls, all state restored");
		{ // first person: the player's own body
			static const float steep[] = { -0.3f, 0, -0.95f };
			std::vector<uint8_t> body, noBody, above, outside, indoors;
			gPlanetShadowDir = steep;
			gShapeShadow = 1;
			drawScene(true, 11, body);
			drawScene(true, 12, noBody);
			drawScene(true, 13, above);
			drawScene(true, 14, outside);
			drawScene(true, 15, indoors);
			std::vector<uint8_t> close, closeNoBody;
			pressed = true;
			drawScene(true, 11, close);
			drawScene(true, 12, closeNoBody);
			pressed = false;
			printf("  own body: on a surface 0.6 m away %d of %d px, without a body %d\n", shaded(close), S * S, shaded(closeNoBody));
			check(shaded(close) == S * S && shaded(closeNoBody) == 0, "Own body: its shadow stays whole on a wall right in front of the eye");
			gShapeShadow = 0;
			gPlanetShadowDir = dir;
			auto px = [&](const std::vector<uint8_t>& p, float x, float y, float away) { // a point that far from the eye
				return (int)p[((int)((y / away * 0.5f + 0.5f) * S) * S + (int)((x / away * 0.5f + 0.5f) * S)) * 4];
			};
			printf("  own body: ground at the feet %d, beside %d, weapon %d | no body %d px | weapon under a flyer %d\n",
				px(body, -0.5f, 0.3f, 1.5f), px(body, 1.0f, 0.3f, 1.5f), px(body, 0.15f, 0.15f, 0.8f), shaded(noBody),
				px(above, 0.15f, 0.15f, 0.8f));
			check(px(body, -0.5f, 0.3f, 1.5f) < 210 && px(body, 1.0f, 0.3f, 1.5f) >= 250,
				"Own body: a body behind the eye shades the ground at its feet, closer than 2 m, and only where the sun puts it");
			check(px(body, 0.15f, 0.15f, 0.8f) >= 250 && px(above, 0.15f, 0.15f, 0.8f) < 210,
				"Own body: it does not darken the weapon it holds; a flyer above still does");
			printf("  own body: under a roof %d px | a shape close to a camera outside the player %d\n", shaded(indoors),
				px(outside, -0.5f, 0.3f, 1.5f));
			check(shaded(indoors) == 0, "Own body: under a roof the camera does not see, where no sun falls, it casts nothing");
			check(gBldOff >= 0 && gBldOff < 1e-4f, "Shape shadow: a building stands where the engine's matrix puts it");
			check(px(outside, -0.5f, 0.3f, 1.5f) < 210, "Shape shadow: a shape within 2 m of a camera outside the player keeps its shadow");
			check(shaded(noBody) == 0 && mapRules && glGetError() == GL_NO_ERROR,
				"Own body: without it, nothing closer than 2 m casts");
			// The eye inside a box: the engine keeps a face when dot(normal, vertex - eye) <= 0, so none of an inside-out view.
			const float verts[4][4] = { { 1, -1, -1 }, { 1, 1, -1 }, { 1, 1, 1 }, { 1, -1, 1 } }, plane[4] = { 1, 0, 0, 0 };
			const int corners[6] = { 2, 1, 0, 0, 3, 2 };
			float eye[3];
			eyeBeforeFirstFace(verts[0], corners, plane, eye);
			check(plane[0] * (verts[2][0] - 0.0f) > 0 && plane[0] * (verts[2][0] - eye[0]) < 0,
				"Own body: a face turned away from the eye inside the model is kept");
			// A pack 1 m behind a player who faces along +x and stands at (10, 20, 30).
			float item[13] = { 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, -1, 2 }, player[13] = { 0, 0, -1, 0, 1, 0, 0, 0, 0, 1, 10, 20, 30 }, out[13];
			const uint32_t moved = 2, turned = 1;
			memcpy(item, &moved, 4); memcpy(player, &turned, 4);
			mountOnBody(item, player, out);
			uint32_t flags = 0;
			memcpy(&flags, out, 4);
			check(flags == 3 && memcmp(out + 1, player + 1, 9 * sizeof(float)) == 0 && out[10] == 9 && out[11] == 20 && out[12] == 32,
				"Own body: a mounted item follows the player's place and heading");
		}
		{
			char* const page = (char*)VirtualAlloc(NULL, 8192, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
			DWORD was = 0;
			static char got[8192];
			page[5000] = 7;
			bool ok = readEngine(got, page, 8192) && got[5000] == 7 && !readEngine(got, (void*)16, 4) && !readEngine(got, NULL, 4);
			VirtualProtect(page, 4096, PAGE_NOACCESS, &was);
			ok = ok && !readEngine(got, page, 8) && !readEngine(got, page + 4000, 200) && readEngine(got, page + 4096, 4096);
			VirtualFree(page, 0, MEM_RELEASE);
			check(ok && !readEngine(got, page + 4096, 8), "Shape shadow: engine memory that cannot be read is left alone");
		}
		{ // the camera moves, a point of the world stays put: it may only move by whole texels of the map
			const float posWas[3] = { gViewPos[0], gViewPos[1], gViewPos[2] }, world[3] = { 3, 5, -20 };
			float t[2][2], off = 0;
			for (int i = 0; i < 2; ++i) {
				gViewPos[0] = i ? 0.37f : 0.0f; gViewPos[1] = i ? -1.13f : 0.0f; gViewPos[2] = i ? 0.71f : 0.0f;
				aimSunMap();
				for (int k = 0; k < 2; ++k) {
					t[i][k] = gSunMap[k][3];
					for (int c = 0; c < 3; ++c) t[i][k] += gSunMap[k][c] * (world[c] - gViewPos[c]);
					t[i][k] *= 0.5f * SUN_MAP_SIZE;
				}
			}
			for (int k = 0; k < 2; ++k) off = (std::max)(off, fabsf(t[1][k] - t[0][k] - roundf(t[1][k] - t[0][k])));
			check(off < 0.02f && (t[1][0] != t[0][0] || t[1][1] != t[0][1]), "Shape shadow: the map follows the camera in whole texels");
			memcpy(gViewPos, posWas, sizeof(posWas));
		}
		{ // rain and snow: looking along y, 2 m over a floor or 5 m under a roof. The roofs are not in the picture, so above
		  // the horizon the rain that lands on them shows: counted below it
			static TestBuilding all(-70, -70, 70, 70, 5, 5.5f), left(-70, -70, 0, 70, 5, 5.5f), under(-70, -70, 70, 70, -2, -1.5f);
			const int aoDebug = gAoDebug;
			float rotWas[9], posWas[3];
			memcpy(rotWas, gViewRot, sizeof(rotWas)); memcpy(posWas, gViewPos, sizeof(posWas));
			gAoDebug = 0;
			Weather& w = gWx;
			w = Weather();
			static const float rot[9] = { 1, 0, 0, 0, 0, -1, 0, 1, 0 };
			memcpy(w.rot, rot, sizeof(rot));
			w.amount = 1.0f;
			for (int i = 0; i < 3; ++i) w.haze[i] = 0.6f;
			w.object = simTerrain; // leads to the building list like any object of the map
			w.vp[2] = w.vp[3] = S;
			w.range[1] = 1.0f;
			glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-0.1, 0.1, -0.1, 0.1, 0.1, 200.0);
			glGetFloatv(GL_PROJECTION_MATRIX, w.proj);
			glLoadIdentity();
			glMatrixMode(GL_MODELVIEW); glLoadIdentity();
			bool state = true;
			auto lit = [&](std::initializer_list<TestBuilding*> list, bool rain, int from, int to, int bottom, int top) {
				listBuildings(list);
				w.rain = rain;
				w.cover = false;
				w.pending = true;
				glDepthMask(GL_TRUE);
				glClearColor(0, 0, 0, 1);
				glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
				GLint was[10], now[10];
				auto read = [](GLint* s) {
					glGetIntegerv(GL_VERTEX_ARRAY_BINDING, s); glGetIntegerv(GL_ARRAY_BUFFER_BINDING, s + 1);
					glGetIntegerv(GL_CURRENT_PROGRAM, s + 2); glGetIntegerv(GL_ACTIVE_TEXTURE, s + 3);
					glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, s + 4); glGetIntegerv(GL_MATRIX_MODE, s + 5);
					s[6] = glIsEnabled(GL_BLEND) + 2 * glIsEnabled(GL_DEPTH_TEST) + 4 * glIsEnabled(GL_DEPTH_CLAMP);
					glGetIntegerv(GL_BLEND_SRC, s + 7); glGetIntegerv(GL_MODELVIEW_STACK_DEPTH, s + 8);
					glGetIntegerv(GL_TEXTURE_BINDING_2D, s + 9);
				};
				read(was);
				moveWeather(0.05f);
				applyFxaa(0, 0, S, S);
				read(now);
				state = state && memcmp(was, now, sizeof(was)) == 0 && !w.pending && w.cover;
				std::vector<uint8_t> px((size_t)S * S * 4);
				glReadPixels(0, 0, S, S, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
				int n = 0;
				for (int y = bottom; y < top; ++y)
					for (int x = from; x < to; ++x) n += px[(y * S + x) * 4] > 4;
				return n;
			};
			const int open = lit({}, true, 0, S, 0, S), roofed = lit({ &all }, true, 0, S, 0, S / 2);
			const int half = lit({ &left }, true, 0, S / 2 - 6, 0, S / 2), halfOpen = lit({ &left }, true, S / 2 + 6, S, 0, S / 2);
			const int floored = lit({ &under }, true, 0, S, S / 2, S), snow = lit({}, false, 0, S, 0, S),
				snowRoofed = lit({ &all }, false, 0, S, 0, S / 2);
			gWeatherDebug = 1;
			const int shown = lit({ &all }, true, 0, S, 0, S);
			gWeatherDebug = 0;
			printf("  weather, lit pixels of %d: rain %d, under a roof %d, half a roof %d and %d, over a floor %d | snow %d, under a roof %d | debug %d\n",
				S * S, open, roofed, half, halfOpen, floored, snow, snowRoofed, shown);
			check(open > 200 && snow > 100 && floored > 60, "Weather: rain and snow are drawn in the open and over a floor");
			check(roofed == 0 && snowRoofed == 0 && half == 0 && halfOpen > 60, "Weather: nothing falls under a roof, and it starts at the roof's edge");
			check(shown > 200, "Weather: the debug view shows what the roof stops");
			check(state && glGetError() == GL_NO_ERROR, "Weather: all state restored");
			auto over = [&](std::initializer_list<TestBuilding*> list) { // asked for in one view, known in the next
				for (int i = 0; i < 4; ++i) { w.time += 0.2; lit(list, true, 0, S, 0, S); }
				return w.muffled;
			};
			const float in = over({ &all }), inRoof = w.roofed, out = over({}), outRoof = w.roofed, above = over({ &under });
			float walk[6]; // half a roof: 2 m before its edge, then 0, 1, 4, 10 and 30 m under it
			static const float ways[6] = { 2, 0, -1, -4, -10, -30 };
			for (int i = 0; i < 6; ++i) { w.pos[0] = ways[i]; walk[i] = over({ &left }); }
			// 4 m in, behind a wall at the roof's edge: with a doorway 3 m wide ahead, and closed
			static TestBuilding wall1(-2, -70, 5, -1.5f, 0.5f, 1), wall2(-2, 1.5f, 5, 70, 0.5f, 1), wall(-2, -70, 5, 70, 0.5f, 1);
			static const float upright[12] = { 0, 0, 1, 0, 1, 0, -1, 0, 0, 0, 0, 0 }; // a plate has no sides: stood on its edge
			for (TestBuilding* b : { &wall1, &wall2, &wall }) memcpy(b->object + 0xa4, upright, sizeof(upright));
			w.pos[0] = -4;
			const float door = over({ &left, &wall1, &wall2 }), shut = over({ &left, &wall });
			w.pos[0] = 0;
			check(door > walk[3] + 0.05f && shut > door + 0.05f && shut < 1.0f, "Weather: a wall muffles it, a doorway lets it in");
			printf("  weather, muffled 4 m in: no wall %.2f, a doorway %.2f, a wall %.2f\n", walk[3], door, shut);
			printf("  weather, muffled: under a roof %.2f, in the open %.2f, over a floor %.2f | walking in %.2f %.2f %.2f %.2f %.2f %.2f\n",
				in, out, above, walk[0], walk[1], walk[2], walk[3], walk[4], walk[5]);
			check(in == 1.0f && inRoof == 1.0f && out == 0.0f && outRoof == 0.0f && above == 0.0f && state && glGetError() == GL_NO_ERROR,
				"Weather: heard in full in the open and not deep under a roof");
			check(walk[0] < 0.05f && walk[1] < 0.2f && walk[2] < 0.5f && walk[3] > walk[2] && walk[3] < 0.8f && walk[4] > walk[3] && walk[5] == 1.0f,
				"Weather: it gets quieter with the way in from the open, not at the roof's edge");
			const double before = w.drift[0][2];
			moveWeather(30.0f);
			check(before - w.drift[0][2] < 4.0, "Weather: a long pause moves the drops by one step, not by all of it");
			moveWeather(0.0f);
			const double carried = w.drift[0][0];
			for (int i = 0; i < 120; ++i) { // 30 m/s, in steps 32 ms apart, like the engine's
				if (i % 2 == 0) w.pos[0] += 1.0f;
				moveWeather(1.0f / 60.0f);
			}
			const float along = w.velocity[0];
			const double lag = 60.0 - (w.drift[0][0] - carried); // metres of 60, give or take the wind's 8
			check(lag > 0.0 && lag < 20.0, "Weather: the drops go along with most of the camera's way");
			w.pos[0] += 500.0f;
			for (int i = 0; i < 7; ++i) moveWeather(1.0f / 60.0f);
			check(fabsf(along - 30.0f) < 8.0f && fabsf(w.velocity[0]) < 1.0f, "Weather: it follows the camera's speed; a jump is not speed");
			w = Weather();
			memcpy(gViewRot, rotWas, sizeof(rotWas)); memcpy(gViewPos, posWas, sizeof(posWas));
			gAoDebug = aoDebug;
		}
		check(gContactMask == 2, "Contact mask: default 2, only shapes cast contact shadows");
		gContactMask = 0;
		drawScene(false, 1, unmasked);
		gContactMask = 2;
		const int sample = (46 * S + 27) * 4;
		printf("  contact mask: stencil bits=%d texturing=%d | shape=%d wall=%d sealed=%d shapeOnBuilding=%d unmasked=%d\n",
			stencilBits, gBldStencilOk ? 1 : 0, ref[sample], wallOnTerrain[sample], sealed[sample], shapeOnBld[sample],
			unmasked[sample]);
		check(stencilBits >= 8 && gBldStencilOk, "Contact mask: test target has 8 stencil bits and stencil texturing");
		check(ref[sample] < 210 && wallOnTerrain[sample] >= 250 && sealed[sample] >= 250,
			"Contact mask: a building casts no contact shadow on terrain or on itself; a shape still does");
		check(shapeOnBld == ref && unmasked == ref,
			"Contact mask: a shape drawn over a building floor shades it as over terrain; SetContactMask(0) restores it");
		check(stateKept && glGetError() == GL_NO_ERROR, "Contact mask restores stencil state and resets per frame");
		// Whatever stood before a view's first mark stands again after each scope, and a scope's own state after one inside
		// it: test off and on, front and back faces alike and not.
		{
			auto state = []() {
				std::array<GLint, 15> s = { glIsEnabled(GL_STENCIL_TEST) };
				int i = 1;
				for (GLenum e : { GL_STENCIL_FUNC, GL_STENCIL_REF, GL_STENCIL_VALUE_MASK, GL_STENCIL_FAIL, GL_STENCIL_PASS_DEPTH_FAIL,
						GL_STENCIL_PASS_DEPTH_PASS, GL_STENCIL_WRITEMASK, 0x8800, 0x8CA3, 0x8CA4, 0x8801, 0x8802, 0x8803, 0x8CA5 })
					glGetIntegerv(e, &s[i++]);
				return s;
			};
			const auto funcSeparate = (void(APIENTRY*)(GLenum, GLenum, GLint, GLuint))wglGetProcAddress("glStencilFuncSeparate");
			bool same = funcSeparate != NULL;
			for (int k = 0; k < 4 && same; ++k) {
				if (k & 1) glEnable(GL_STENCIL_TEST); else glDisable(GL_STENCIL_TEST);
				glStencilFunc(GL_LESS, 3, 0x7f);
				glStencilOp(GL_INCR, GL_ZERO, GL_INVERT);
				glStencilMask(0x55);
				if (k & 2) funcSeparate(GL_BACK, GL_GREATER, 5, 0x3f);
				const std::array<GLint, 15> was = state();
				gBldMaskFrame = 0;
				{
					BldStencil wall(true);
					const std::array<GLint, 15> marking = state();
					{ BldStencil inside(false); same = same && state() != marking; }
					same = same && marking != was && state() == marking;
				}
				same = same && state() == was;
				{ BldStencil shape(false); same = same && state() != was; }
				same = same && state() == was && gStencilOneSided == (k > 1);
			}
			glDisable(GL_STENCIL_TEST);
			glStencilFunc(GL_ALWAYS, 0, ~0u);
			glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
			glStencilMask(~0u);
			gBldMaskFrame = 0;
			check(same && glGetError() == GL_NO_ERROR, "Contact mask: any stencil state is there again after each mark");
		}
		// No stencil bits: nothing is marked and a building occludes as before.
		GLuint depTex = 0;
		glGenTextures(1, &depTex);
		glBindTexture(GL_TEXTURE_2D, depTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, S, S, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glBindTexture(GL_TEXTURE_2D, 0);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x821A /* GL_DEPTH_STENCIL_ATTACHMENT */, GL_TEXTURE_2D, 0, 0);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00 /* GL_DEPTH_ATTACHMENT */, GL_TEXTURE_2D, depTex, 0);
		std::vector<uint8_t> noStencil;
		drawScene(false, 1, noStencil);
		printf("  contact mask without stencil: frame=%d wall=%d\n", frameState, noStencil[sample]);
		check(frameState == -1 && noStencil == unmasked && stateKept && glGetError() == GL_NO_ERROR,
			"Contact mask: a target without stencil marks nothing and keeps the unmasked result");
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00, GL_TEXTURE_2D, 0, 0);
		glDeleteTextures(1, &depTex);

		gShapeShadow = 1;
		memcpy(gViewRot, savedRot, sizeof(savedRot));
		gPlanetShadowDir = savedDir; gPlanetShadows = savedFlag;
		gAo = oldAo; gSunShadow = oldShadow; gToneCurve = oldTone; gGradeStrength = oldGradeStr;
		gSharpen = oldSharp; gBloom = oldBloom; gSunShafts = oldShafts; gGrade = oldGrade;
		gAoDebug = oldAoDbg; gFxaa = oldFxaa;
		gAoProjValid = false;
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
		glfn.glDeleteFramebuffers(1, &fbo);
		glDeleteTextures(1, &colTex); glDeleteTextures(1, &dsTex);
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

		glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
		glfn.glDeleteFramebuffers(1, &fbo);
		glDeleteTextures(1, &colTex); glDeleteTextures(1, &depTex);

		// No terrain draw between the context switch and HUD. A green LUT proves
		// the pass ran on the new red framebuffer, even if GL reuses object names.
		const int modeBeforeHud = gMode;
		gMode = 5;
		int control[0x200 / sizeof(int)] = {};
		gAoProjValid = true;
		gGroundDrop = 0.3f;
		gShaftsLastRan = true;
		postBeforeHud(control);
		check(!gAoProjValid && !gGroundDrop && !gShaftsLastRan,
			"M8 clipped HUD consumes camera, receiver and shaft state without a post draw");
		gMode = 0;
		gAoProjValid = true;
		gGroundDrop = 0.3f;
		postBeforeHud(control);
		check(!gAoProjValid && !gGroundDrop, "M8 disabled HUD discards the preceding terrain view");
		gMode = 5;
		HGLRC replacement = wglCreateContext(hdc);
		const bool switched = replacement && wglMakeCurrent(hdc, replacement);
		check(switched, "M8 switched to an independent WGL context");
		if (switched) {
			wglDeleteContext(hglrc);
			hglrc = replacement;
			control[0x1f8 / sizeof(int)] = W;
			control[0x1fc / sizeof(int)] = H;
			gGradeStrength = 1.0f;
			gToneCurve = gSharpen = gBloom = 0;
			gFxaa = false;
			for (size_t i = 0; i < gLutRgba.size(); i += 4) {
				gLutRgba[i] = gLutRgba[i + 2] = 0;
				gLutRgba[i + 1] = 255;
			}
			glViewport(0, 0, W, H);
			glClearColor(1, 0, 0, 1);
			glClear(GL_COLOR_BUFFER_BIT);
			postBeforeHud(control);
			unsigned char pixel[4] = {};
			glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
			printf("  M8 first HUD: rgb=%u,%u,%u lut=%d\n", pixel[0], pixel[1], pixel[2], (int)gLutTexValid);
			check(gLastContext == replacement && gLutTexValid && !gLutDirty && !gAoProg &&
				pixel[0] < 5 && pixel[1] > 250 && pixel[2] < 5 && glGetError() == GL_NO_ERROR,
				"M8 first indoor HUD rebuilds grade and uploads the retained LUT without terrain");
		} else if (replacement) {
			wglDeleteContext(replacement);
			wglMakeCurrent(hdc, hglrc);
		}
		gMode = modeBeforeHud;
		gAo = oldAo; gSunShadow = oldShadow; gToneCurve = oldTone; gGrade = oldGrade; gGradeStrength = oldGradeStr;
		gLutN = oldLutN; gLutRgba = oldLutRgba; gLutNames = oldLutNames; gLutDirty = oldLutDirty;
		gFxaa = oldFxaa; gSharpen = oldSharp; gBloom = oldBloom; gSunShafts = oldShafts;
		gAoProjValid = false;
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
