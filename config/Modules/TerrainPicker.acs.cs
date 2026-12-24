// TerrainPicker: in-game menu for TangerineTrees. Needs a config with Core\Hud.cs (LastHope).
//
//   alt t           open or close (closing saves your settings); a key set in Options > binds replaces it
//   up, down        choose a line; past a tab's last line the next tab opens
//   left, right     change it; the terrain behind the menu changes as you go
//   0-9 . -, Enter  type a value for the selected line and set it; Backspace takes a character back
//
// With t1-script-libs in config\libs (https://github.com/tr1bes/t1-script-libs, std.hud) the menu is a
// window with tabs, and the mouse works too: click a tab, the arrows, a box or drag a slider.
// Without it, it is a plain list worked by the keys above.
//
// The menu's keys are one key map, made again and pushed on top each time the menu opens, and popped
// when it closes. Every key has a make line and an empty break line. The keys to open the menu, switch
// the remaster on or off and step through presets can also be set in Options, under the binds.

$TerrainPicker::KeyMod = "alt";
$TerrainPicker::Key = "t";

$TerrainPicker::W = 608; // plain list: room for effect names and the Defaults description at 640 wide
$TerrainPicker::H = 380;
$TerrainPicker::WinW = 784; // the window: seven tabs
$TerrainPicker::WinH = 532; // up to 13 lines on a tab, the hint and a margin
// the flat style's colours (the sky menu uses the same)
$TerrainPicker::Header = "0.118 0.141 0.118";
$TerrainPicker::Edge = "0.227 0.259 0.22";
$TerrainPicker::Body = "0.063 0.075 0.063";
$TerrainPicker::Stripe = "0.086 0.102 0.086";
$TerrainPicker::Selected = "0.204 0.141 0.078";
$TerrainPicker::Foot = "0.102 0.118 0.102";
$TerrainPicker::TabOn = "0.588 0.29 0.055";
$TerrainPicker::TabOff = "0.125 0.149 0.125";
$TerrainPicker::Button = "0.157 0.18 0.157";
$TerrainPicker::BoxEdge = "0.376 0.408 0.369";
$TerrainPicker::Accent = "0.941 0.502 0.125";

// ---- what the menu holds ----

$TerrainPicker::Tabs = 0;
function TerrainPicker::Tab(%label) {
	$TerrainPicker::TabLabel[$TerrainPicker::Tabs] = %label;
	$TerrainPicker::Tabs++;
}
TerrainPicker::Tab("Terrain");
TerrainPicker::Tab("Ground");
TerrainPicker::Tab("Lines");
TerrainPicker::Tab("Fog");
TerrainPicker::Tab("Buildings");
TerrainPicker::Tab("Screen");
TerrainPicker::Tab("Colour");

// tab, label, TangerineTrees::Get key, step, lowest, highest, setter, kind (toggle, cycle, slider or open)
$TerrainPicker::Rows = 0;
function TerrainPicker::Row(%tab, %label, %key, %step, %min, %max, %set, %kind) {
	%i = $TerrainPicker::Rows;
	$TerrainPicker::RowTab[%i] = %tab;
	$TerrainPicker::Label[%i] = %label;
	$TerrainPicker::Get[%i] = %key;
	$TerrainPicker::Step[%i] = %step;
	$TerrainPicker::Min[%i] = %min;
	$TerrainPicker::Max[%i] = %max;
	$TerrainPicker::Set[%i] = %set;
	$TerrainPicker::Kind[%i] = %kind;
	$TerrainPicker::Unit[%i] = 1;
	$TerrainPicker::Rows++;
}
TerrainPicker::Row(0, "Terrain remaster", "enabled", 1, 0, 1, "", "toggle");
TerrainPicker::Row(0, "Preset", "preset", 1, 0, 0, "", "cycle");
TerrainPicker::Row(0, "Picmip", "picmip", 0.5, 0, 9, "SetPicmip", "slider");
TerrainPicker::Row(0, "Saturation", "saturation", 0.1, 0, 2, "SetSaturation", "slider");
TerrainPicker::Row(0, "Shadow lift", "shadowlift", 0.05, 0, 1, "SetShadowLift", "slider");
TerrainPicker::Row(0, "Anisotropy", "aniso", 0, 1, 16, "", "cycle");
TerrainPicker::Row(1, "Ground detail", "detail", 0.05, 0, 2, "SetDetail", "slider");
TerrainPicker::Row(1, "Normal maps", "normals", 0.05, 0, 2, "SetNormals", "slider");
TerrainPicker::Row(1, "Lighting", "lighting", 0.05, 0, 2, "SetLighting", "slider");
TerrainPicker::Row(1, "Valley shading", "occlusion", 0.05, 0, 2, "SetOcclusion", "slider");
TerrainPicker::Row(1, "Sky fill", "skyambient", 0.02, 0, 1, "SetSkyAmbient", "slider");
TerrainPicker::Row(1, "Hill shadows", "hillshadow", 0.05, 0, 1, "SetHillShadow", "slider");
TerrainPicker::Row(1, "Ground drop", "terraindrop", 0.01, 0, 0.5, "SetTerrainDrop", "slider");
TerrainPicker::Row(2, "Slope facets", "facets", 0.05, 0, 2, "SetFacets", "slider");
TerrainPicker::Row(2, "Fold lines", "edges", 0.05, 0, 2, "SetEdges", "slider");
TerrainPicker::Row(2, "Square grid", "polygrid", 0.05, 0, 2, "SetPolyGrid", "slider");
TerrainPicker::Row(3, "Sky colour fog", "skyblend", 0.05, 0, 1, "SetSkyBlend", "slider");
TerrainPicker::Row(3, "Near mist", "atmofog", 0.05, 0, 2, "SetAtmoFog", "slider");
TerrainPicker::Row(3, "Haze bank", "mist", 1, 0, 1, "SetMist", "toggle");
TerrainPicker::Row(3, "Fog follows sky", "worldhaze", 1, 0, 1, "SetWorldHaze", "toggle");
TerrainPicker::Row(3, "Old horizon clamp", "skyclamp", 1, 0, 1, "SetSkyClamp", "toggle");
TerrainPicker::Row(3, "Rain and snow", "weather", 0.1, 0, 2, "SetWeather", "slider");
TerrainPicker::Row(4, "Building remaster", "buildings", 1, 0, 1, "SetBuildings", "toggle");
TerrainPicker::Row(4, "Relief", "buildingrelief", 0.05, 0, 4, "SetBuildingRelief", "slider");
TerrainPicker::Row(4, "Shine", "buildingshine", 0.05, 0, 4, "SetBuildingShine", "slider");
TerrainPicker::Row(4, "Lamp highlights", "buildinglamps", 1, 0, 1, "SetBuildingLamps", "toggle");
TerrainPicker::Row(4, "Sunlit relief", "buildingnormals", 1, 0, 1, "SetBuildingNormals", "toggle");
TerrainPicker::Row(4, "Anti-tiling", "antitile", 1, 0, 1, "SetAntiTile", "toggle");
TerrainPicker::Row(4, "Detail range", "buildingdetail", 1, 1, 64, "SetBuildingDetail", "slider");
TerrainPicker::Row(4, "Shape lighting", "shapelight", 1, 0, 1, "SetShapeLight", "toggle");
TerrainPicker::Row(4, "Shape sky fill", "shapeskyfill", 0.1, 0, 3, "SetShapeSkyFill", "slider");
TerrainPicker::Row(4, "Shape sheen", "shapespec", 0.1, 0, 3, "SetShapeSpec", "slider");
TerrainPicker::Row(4, "Shape rim light", "shaperim", 0.05, 0, 1, "SetShapeRim", "slider");
TerrainPicker::Row(5, "Bloom", "bloom", 0.1, 0, 4, "SetBloom", "slider");
TerrainPicker::Row(5, "Bloom per effect", "fxopen", 1, 0, 0, "", "open");
$TerrainPicker::FxOpenRow = $TerrainPicker::Rows - 1;
TerrainPicker::Row(5, "Building glow", "buildingglow", 0.05, 0, 4, "SetBuildingGlow", "slider");
TerrainPicker::Row(5, "Smoothing (FXAA)", "fxaa", 1, 0, 1, "SetFxaa", "toggle");
TerrainPicker::Row(5, "Sharpen", "sharpen", 0.05, 0, 1, "SetSharpen", "slider");
TerrainPicker::Row(5, "Ambient occlusion", "ao", 0.1, 0, 2, "SetAo", "slider");
TerrainPicker::Row(5, "AO radius", "aoradius", 0.25, 0.25, 5, "SetAoRadius", "slider");
TerrainPicker::Row(5, "Sun shadows", "sunshadow", 0.1, 0, 1, "SetSunShadow", "slider");
TerrainPicker::Row(5, "AO debug", "aodebug", 1, 0, 2, "SetAoDebug", "slider");
TerrainPicker::Row(5, "Sun shafts", "sunshafts", 0.05, 0, 1, "SetSunShafts", "slider");
TerrainPicker::Row(5, "Soft particles", "softparticles", 0.05, 0, 3, "SetSoftParticles", "slider");
TerrainPicker::Row(5, "Bloom debug", "bloomdebug", 1, 0, 2, "SetBloomDebug", "slider");
TerrainPicker::Row(5, "Building debug", "buildingdebug", 1, 0, 3, "SetBuildingDebug", "slider");
// a tab's lines stay together: up and down walk them in this order, opening the next tab past the last
TerrainPicker::Row(6, "Tone curve", "tonecurve", 0.05, 0, 1, "SetToneCurve", "slider");
TerrainPicker::Row(6, "Colour grade", "grade", 1, 0, 0, "", "cycle");
TerrainPicker::Row(6, "Grade strength", "gradestrength", 0.05, 0, 1, "SetGradeStrength", "slider");
TerrainPicker::Row(6, "Light bounce", "bounce", 0.1, 0, 2, "SetBounce", "slider");
TerrainPicker::Row(6, "Bounce debug", "bouncedebug", 1, 0, 1, "SetBounceDebug", "toggle");
TerrainPicker::Row(6, "Reflections", "reflect", 0.05, 0, 2, "SetReflect", "slider");
TerrainPicker::Row(6, "Reflect debug", "reflectdebug", 1, 0, 1, "SetReflectDebug", "toggle");

// The effect bloom screen, opened from the Screen tab (it has no tab of its own): one section of the plugin's list
// (TangerineTrees::BloomSection, BloomEntry) at a time, eight sliders a page. The plugin saves each change to the
// player's own file, plugins\TangerineTrees_bloom.csv, so nothing waits for the menu to close.
$TerrainPicker::FxTab = 7;
$TerrainPicker::FxPerPage = 8;
function TerrainPicker::FxRows() {
	TerrainPicker::Row($TerrainPicker::FxTab, "Show", "fxsection", 1, 0, 0, "", "cycle");
	TerrainPicker::Row($TerrainPicker::FxTab, "Page", "fxpage", 1, 0, 0, "", "cycle");
	for (%s = 1; %s <= $TerrainPicker::FxPerPage; %s++) {
		TerrainPicker::Row($TerrainPicker::FxTab, "", "fx" @ %s, 0.05, 0, 1, "", "slider");
		$TerrainPicker::Slot[$TerrainPicker::Rows - 1] = %s;
		$TerrainPicker::Unit[$TerrainPicker::Rows - 1] = 100;
	}
	TerrainPicker::Row($TerrainPicker::FxTab, "Defaults", "fxreset", 1, 0, 0, "", "open");
	TerrainPicker::Row($TerrainPicker::FxTab, "Back", "fxback", 1, 0, 0, "", "open");
}
TerrainPicker::FxRows();

// What an effect slider does, by section (the order of TangerineTrees::BloomSection).
$TerrainPicker::FxHelp[0] = "Glowing effects drawn this game, newest first. 0 no glow, 100 full; saved at once.";
$TerrainPicker::FxHelp[1] = "Every glowing part of a weapon together. Each effect part sets them one by one.";
$TerrainPicker::FxHelp[2] = "Jet flames, by armour. 0 no glow, 100 full; saved at once.";
$TerrainPicker::FxHelp[3] = "One effect model or beam at a time. 0 no glow, 100 full; saved at once.";
$TerrainPicker::FxHelp[4] = "Blinking lights on bases and vehicles. 0 no glow, 100 full; saved at once.";
$TerrainPicker::FxHelp[5] = "Glowing building textures: screens, panels, painted lights. Saved at once.";

// key, the unit a typed value is in (100: percent, so 100 means 1), and the line's explanation
function TerrainPicker::About(%key, %unit, %help) {
	for (%i = 0; %i < $TerrainPicker::Rows; %i++)
		if ($TerrainPicker::Get[%i] == %key) {
			$TerrainPicker::Unit[%i] = %unit;
			$TerrainPicker::Help[%i] = %help;
		}
}
TerrainPicker::About("enabled", 1, "Switches the terrain remaster on or off; off is the stock game.");
TerrainPicker::About("preset", 1, "Choose a look. Quality adds 16x filtering, ambient occlusion and sun shadows.");
TerrainPicker::About("picmip", 1, "Blurs the ground textures like Quake's picmip, for a flatter, cleaner view.");
TerrainPicker::About("saturation", 100, "Colour strength of the ground: 0 is grey, 100 normal, 200 double.");
TerrainPicker::About("shadowlift", 100, "Brightens shadows and fades the ground so players stand out.");
TerrainPicker::About("aniso", 1, "Texture sharpness at shallow angles, 1x to 16x.");
TerrainPicker::About("detail", 100, "Close-up grain on the ground.");
TerrainPicker::About("normals", 100, "Depth of the bumps and cracks in the ground.");
TerrainPicker::About("lighting", 100, "Sun highlights and small shadows on the ground's surface.");
TerrainPicker::About("occlusion", 100, "Darkens valleys and hollows and brightens ridges.");
TerrainPicker::About("skyambient", 100, "Light from the sky filling in shadowed slopes.");
TerrainPicker::About("hillshadow", 100, "Soft shadows cast by hills, built from the map's height grid.");
TerrainPicker::About("terraindrop", 100, "Lowers the ground a little so building floors stop flickering through it.");
TerrainPicker::About("facets", 100, "Shades each ground triangle flat, for a low-poly look.");
TerrainPicker::About("edges", 100, "Draws the folds between ground triangles.");
TerrainPicker::About("polygrid", 100, "Draws the 8 m square grid over the ground.");
TerrainPicker::About("skyblend", 100, "Distant ground fades into the colour of the sky.");
TerrainPicker::About("atmofog", 100, "Low mist in valleys and towards the horizon.");
TerrainPicker::About("mist", 1, "A haze bank at the map's view distance, so far hills come out of it.");
TerrainPicker::About("worldhaze", 1, "Tints the game's own fog, on buildings too, with the sky's colour.");
TerrainPicker::About("skyclamp", 1, "Older way to read the sky at the horizon; leave off unless it looks wrong.");
TerrainPicker::About("buildings", 1, "Switches the remastered building textures on or off.");
TerrainPicker::About("buildingrelief", 100, "Depth of the bumps on the remastered building textures.");
TerrainPicker::About("buildingshine", 100, "Sun highlights and sky reflections on metal and glass.");
TerrainPicker::About("buildinglamps", 1, "Indoor highlights from the lamps nearby.");
TerrainPicker::About("buildingnormals", 1, "Lights the relief from the map's sun; off lights it from the top left.");
TerrainPicker::About("antitile", 1, "Breaks up the visible repeat of large building textures.");
TerrainPicker::About("buildingdetail", 1, "Keeps building detail further out, so indoor light does not flip as you move.");
TerrainPicker::About("shapelight", 1, "Per-pixel lighting on players, turrets and vehicles; off uses stock vertex lighting.");
TerrainPicker::About("shapeskyfill", 100, "Sky and ground hemisphere fill on shapes, matched to the live sky tint.");
TerrainPicker::About("shapespec", 100, "Sun specular sheen and sky reflection on metal and painted armour.");
TerrainPicker::About("shaperim", 100, "Optional subtle silhouette rim light on shapes; 0 is off.");
TerrainPicker::About("sunshafts", 100, "Subtle crepuscular light rays from the map's sun behind terrain and bases; 0 is off.");
TerrainPicker::About("weather", 100, "How much rain or snow falls on maps that have it; 0 is the game's own.");
TerrainPicker::About("softparticles", 1, "Depth fade distance in metres for explosions, trails and jet flames; 0 is off.");
TerrainPicker::About("bloom", 100, "Glow of lights, screens, fields and weapons, all together.");
TerrainPicker::About("fxopen", 1, "How strongly each weapon, jet, light and screen glows, one by one.");
TerrainPicker::About("fxsection", 1, "Fire a weapon, then Seen this game lists what it drew.");
TerrainPicker::About("fxpage", 1, "More of this section.");
TerrainPicker::About("fxreset", 1, "Puts every line of this section, on all its pages, back to its default.");
TerrainPicker::About("fxback", 1, "Back to the Screen tab.");
TerrainPicker::About("buildingglow", 100, "Glow of the lights painted into the building textures.");
TerrainPicker::About("fxaa", 1, "Smooths jagged edges in the 3D view; the HUD stays sharp.");
TerrainPicker::About("sharpen", 100, "Brings back texture detail after the smoothing.");
TerrainPicker::About("tonecurve", 100, "More contrast in the middle tones, colours kept.");
TerrainPicker::About("grade", 1, "A look for the whole view. Add your own: plugins\\TangerineTrees\\luts");
TerrainPicker::About("gradestrength", 100, "How much of the colour grade is used.");
TerrainPicker::About("sunshadow", 100, "Short shadows cast toward the sun, from what is on screen.");
TerrainPicker::About("ao", 100, "Soft shadow in corners, under ledges and where things meet the ground.");
TerrainPicker::About("aoradius", 1, "How far, in metres, a surface shades what is beside it.");
TerrainPicker::About("aodebug", 1, "1 shows the occlusion alone (white is none), 2 the surface facing it uses.");
TerrainPicker::About("bounce", 100, "Lit surfaces tint what is near them, such as a red wall the floor beside it.");
TerrainPicker::About("bouncedebug", 1, "Shows the light bounce's tint alone, on plain grey.");
TerrainPicker::About("reflect", 100, "Bare metal in buildings mirrors what is on screen, players too.");
TerrainPicker::About("reflectdebug", 1, "Shows the reflections alone, on black.");
TerrainPicker::About("bloomdebug", 1, "1 shows what blooms, 2 the bloom alone, to tune it.");
TerrainPicker::About("buildingdebug", 1, "1 shows remastered textures green, 2 the relief's light, 3 the shine.");

// ---- the effect screen's list ----

// Reads the section count and the open section's effects. The first time, Seen this game opens if anything has glowed.
// The list is kept as read, so an effect first seen while the screen is open does not move the lines under the mouse.
function TerrainPicker::CountItems() {
	%s = 0;
	while (TangerineTrees::BloomSection(%s) != "")
		%s++;
	$TerrainPicker::FxSections = %s;
	if (!$TerrainPicker::FxChosen) {
		$TerrainPicker::FxChosen = true;
		$TerrainPicker::FxSection = 1;
		if (TangerineTrees::BloomEntry(0, 0) != "")
			$TerrainPicker::FxSection = 0;
	}
	%n = 0;
	%key = TangerineTrees::BloomEntry($TerrainPicker::FxSection, 0);
	while (%key != "") {
		$TerrainPicker::FxKey[%n] = %key;
		%n++;
		%key = TangerineTrees::BloomEntry($TerrainPicker::FxSection, %n);
	}
	$TerrainPicker::FxCount = %n;
	if ($TerrainPicker::FxPage >= TerrainPicker::FxPages())
		$TerrainPicker::FxPage = 0;
}

function TerrainPicker::FxPages() {
	%pages = floor(($TerrainPicker::FxCount + $TerrainPicker::FxPerPage - 1) / $TerrainPicker::FxPerPage);
	if (%pages < 1)
		return 1;
	return %pages;
}

// The effect line %i shows on this page (a name, or "#disc" for a weapon); "" for other lines or past the end.
function TerrainPicker::Item(%i) {
	%slot = $TerrainPicker::Slot[%i];
	if (!%slot)
		return "";
	%n = $TerrainPicker::FxPage * $TerrainPicker::FxPerPage + %slot - 1;
	if (%n >= $TerrainPicker::FxCount)
		return "";
	return $TerrainPicker::FxKey[%n];
}

// ---- lines ----

// Whether line %i can be chosen now: the effect screen's lines only while it is open, the rest only while it is not.
function TerrainPicker::Shown(%i) {
	%fx = $TerrainPicker::RowTab[%i] == $TerrainPicker::FxTab;
	if (%fx != ($TerrainPicker::CurTab == $TerrainPicker::FxTab))
		return false;
	if ($TerrainPicker::Get[%i] == "fxpage")
		return TerrainPicker::FxPages() > 1;
	return !$TerrainPicker::Slot[%i] || TerrainPicker::Item(%i) != "";
}

function TerrainPicker::LabelOf(%i) {
	if ($TerrainPicker::Slot[%i])
		return TangerineTrees::BloomEntryLabel(TerrainPicker::Item(%i));
	return $TerrainPicker::Label[%i];
}

// A plugin setting, or an effect line's bloom strength.
function TerrainPicker::Value(%i) {
	if (!$TerrainPicker::Slot[%i])
		return TangerineTrees::Get($TerrainPicker::Get[%i]);
	%item = TerrainPicker::Item(%i);
	if (%item == "")
		return 0;
	return TangerineTrees::GetBloomItem(%item);
}

function TerrainPicker::Percent(%v) {
	return floor(%v * 100 + 0.5) @ " percent";
}

function TerrainPicker::Text(%i) {
	%key = $TerrainPicker::Get[%i];
	if (%key == "fxsection") {
		%name = TangerineTrees::BloomSection($TerrainPicker::FxSection);
		if ($TerrainPicker::FxCount == 0 && $TerrainPicker::FxSection == 0)
			return %name @ "  (nothing yet: fire a weapon)";
		if ($TerrainPicker::FxCount == 0)
			return %name @ "  (none here yet)";
		%s = $TerrainPicker::FxSection + 1;
		return %name @ "  (" @ %s @ " of " @ $TerrainPicker::FxSections @ ")";
	}
	if (%key == "fxpage") {
		%page = $TerrainPicker::FxPage + 1;
		return %page @ " of " @ TerrainPicker::FxPages();
	}
	if (%key == "fxopen")
		return "weapons, jets, lights, screens  >";
	if (%key == "fxreset")
		return "put this section back to its defaults";
	if (%key == "fxback")
		return "<  Screen tab";
	if ($TerrainPicker::Slot[%i])
		return TangerineTrees::BloomItemText(TerrainPicker::Item(%i));
	%v = TerrainPicker::Value(%i);
	if ($TerrainPicker::Kind[%i] == "toggle") {
		if (%v == 1)
			return "on";
		return "off";
	}
	if (%key == "preset")
		return TangerineTrees::Get("presetname") @ "  (" @ %v @ " of " @ TangerineTrees::Get("presetcount") @ ")";
	if (%key == "grade")
		return TangerineTrees::Get("gradename") @ "  (" @ %v @ " of " @ TangerineTrees::Get("gradecount") @ ")";
	if (%key == "picmip") {
		if (%v == 0)
			return "off";
		return %v;
	}
	if (%key == "aniso")
		return %v @ "x";
	if (%key == "terraindrop")
		return floor(%v * 100 + 0.5) @ " cm";
	if (%key == "buildingdetail") {
		if (%v == 1)
			return "stock";
		return %v @ " times";
	}
	if (%key == "softparticles") {
		if (%v == 0)
			return "off";
		return %v @ " m";
	}
	if (%key == "weather" && %v == 0)
		return "stock";
	if (%key == "sunshafts" && %v == 0)
		return "off";
	if (%key == "bloomdebug") {
		if (%v == 1)
			return "what blooms";
		if (%v == 2)
			return "bloom alone";
		return "off";
	}
	if (%key == "buildingdebug") {
		if (%v == 1)
			return "remastered green";
		if (%v == 2)
			return "relief light";
		if (%v == 3)
			return "shine alone";
		return "off";
	}
	return TerrainPicker::Percent(%v);
}

// ---- changing things ----

// To the next line shown, wrapping round. A line on another tab opens that tab.
function TerrainPicker::Move(%by) {
	if (!$TerrainPicker::KeysPushed)
		return;
	%i = $TerrainPicker::Line;
	for (%n = 0; %n < $TerrainPicker::Rows; %n++) {
		%i = TerrainPicker::Wrap(%i + %by, 0, $TerrainPicker::Rows - 1);
		if (TerrainPicker::Shown(%i))
			%n = $TerrainPicker::Rows; // found: stop
	}
	$TerrainPicker::Line = %i;
	$TerrainPicker::Fresh = false;
	if ($TerrainPicker::RowTab[%i] != $TerrainPicker::CurTab)
		TerrainPicker::ShowTab($TerrainPicker::RowTab[%i]);
	else
		TerrainPicker::Draw();
}

function TerrainPicker::Change(%by) {
	if ($TerrainPicker::KeysPushed)
		TerrainPicker::ChangeRow($TerrainPicker::Line, %by);
}

// The window's < and > buttons, boxes and the Options bind call these.
function TerrainPicker::Prev(%i) {
	TerrainPicker::ChangeRow(%i, -1);
}
function TerrainPicker::Next(%i) {
	TerrainPicker::ChangeRow(%i, 1);
}

// Steps line %i by %by: a cycle to its next choice, a toggle over, a slider by its step, an "open" line to its screen.
function TerrainPicker::ChangeRow(%i, %by) {
	$TerrainPicker::Fresh = false;
	$TerrainPicker::Line = %i;
	%key = $TerrainPicker::Get[%i];
	if (%key == "fxopen")
		return TerrainPicker::ShowTab($TerrainPicker::FxTab);
	if (%key == "fxback") {
		$TerrainPicker::Line = $TerrainPicker::FxOpenRow;
		return TerrainPicker::ShowTab($TerrainPicker::RowTab[$TerrainPicker::FxOpenRow]);
	}
	if (%key == "fxsection")
		return TerrainPicker::ShowSection($TerrainPicker::FxSection + %by);
	if (%key == "fxreset") {
		for (%n = 0; %n < $TerrainPicker::FxCount; %n++)
			TangerineTrees::ResetBloomItem($TerrainPicker::FxKey[%n]);
		return TerrainPicker::ShowTab($TerrainPicker::FxTab);
	}
	if (%key == "fxpage") {
		$TerrainPicker::FxPage = TerrainPicker::Wrap($TerrainPicker::FxPage + %by, 0, TerrainPicker::FxPages() - 1);
		return TerrainPicker::ShowTab($TerrainPicker::FxTab);
	}
	%v = TerrainPicker::Value(%i);
	if (%key == "enabled")
		TangerineTrees::Toggle();
	else if (%key == "preset") {
		TangerineTrees::Preset(TerrainPicker::Wrap(%v + %by, 1, TangerineTrees::Get("presetcount")));
		TerrainPicker::PlaceSliders(); // a preset sets most of the lines
	}
	else if (%key == "grade")
		TangerineTrees::SetGrade(TerrainPicker::Wrap(%v + %by, 0, TangerineTrees::Get("gradecount")));
	else if (%key == "aniso") {
		// 1, 2, 4, 8, 16
		if (%by > 0 && %v < 16)
			TangerineTrees::SetAniso(%v * 2);
		if (%by < 0 && %v > 1)
			TangerineTrees::SetAniso(floor(%v / 2));
	}
	else if ($TerrainPicker::Kind[%i] == "toggle")
		return TerrainPicker::Set(%i, 1 - %v);
	else {
		TerrainPicker::Set(%i, %v + %by * $TerrainPicker::Step[%i]);
		return TerrainPicker::PlaceSlider(%i);
	}
	TerrainPicker::Draw();
}

function TerrainPicker::Wrap(%v, %lo, %hi) {
	if (%v < %lo)
		return %hi;
	if (%v > %hi)
		return %lo;
	return %v;
}

// Opens section %s of the effect screen (wrapping round) at its first page.
function TerrainPicker::ShowSection(%s) {
	if (!$TerrainPicker::FxSections)
		TerrainPicker::CountItems();
	$TerrainPicker::FxChosen = true;
	$TerrainPicker::FxSection = TerrainPicker::Wrap(%s, 0, $TerrainPicker::FxSections - 1);
	$TerrainPicker::FxPage = 0;
	TerrainPicker::ShowTab($TerrainPicker::FxTab);
}

// Puts line %i at %v, kept within its range, and tells the plugin.
function TerrainPicker::Set(%i, %v) {
	if (%v < $TerrainPicker::Min[%i])
		%v = $TerrainPicker::Min[%i];
	if (%v > $TerrainPicker::Max[%i])
		%v = $TerrainPicker::Max[%i];
	if ($TerrainPicker::Slot[%i]) {
		%item = TerrainPicker::Item(%i);
		if (%item != "")
			TangerineTrees::SetBloomItem(%item, %v);
	}
	else
		eval("TangerineTrees::" @ $TerrainPicker::Set[%i] @ "(" @ %v @ ");");
	TerrainPicker::Draw();
}

// ---- typed values ----
// Digits come through the menu's key map, not a text box: a focused text box keeps every key, the game's too.

function TerrainPicker::Key(%c) {
	if (!$TerrainPicker::KeysPushed)
		return;
	$TerrainPicker::Fresh = false;
	if (String::len($TerrainPicker::Entry) < 8)
		$TerrainPicker::Entry = $TerrainPicker::Entry @ %c;
	TerrainPicker::DrawHint();
}

function TerrainPicker::Back() {
	%n = String::len($TerrainPicker::Entry);
	if (%n > 0)
		$TerrainPicker::Entry = String::getSubStr($TerrainPicker::Entry, 0, %n - 1);
	TerrainPicker::DrawHint();
}

// Enter: the typed value, in the units the selected line shows, to that line.
function TerrainPicker::Enter() {
	%text = $TerrainPicker::Entry;
	$TerrainPicker::Entry = "";
	TerrainPicker::DrawHint();
	if (String::len(%text) == 0 || !$TerrainPicker::KeysPushed)
		return;
	%i = $TerrainPicker::Line;
	%key = $TerrainPicker::Get[%i];
	%v = %text / $TerrainPicker::Unit[%i];
	if (%key == "enabled") {
		if ((%v != 0) != (TangerineTrees::Get("enabled") == 1))
			TangerineTrees::Toggle();
	}
	else if (%key == "preset") {
		if (%v >= 1 && %v <= TangerineTrees::Get("presetcount"))
			TangerineTrees::Preset(floor(%v));
		TerrainPicker::PlaceSliders();
	}
	else if (%key == "grade")
		TangerineTrees::SetGrade(floor(%v));
	else if (%key == "aniso")
		TangerineTrees::SetAniso(floor(%v));
	else if (%key == "fxsection") {
		if (%v >= 1 && %v <= $TerrainPicker::FxSections)
			return TerrainPicker::ShowSection(floor(%v) - 1);
	}
	else if (%key == "fxpage") {
		if (%v >= 1 && %v <= TerrainPicker::FxPages()) {
			$TerrainPicker::FxPage = floor(%v) - 1;
			return TerrainPicker::ShowTab($TerrainPicker::FxTab);
		}
	}
	else if ($TerrainPicker::Kind[%i] == "open")
		return;
	else if ($TerrainPicker::Kind[%i] == "toggle") {
		if (%v != 0)
			%v = 1;
		return TerrainPicker::Set(%i, %v);
	}
	else {
		TerrainPicker::Set(%i, %v);
		return TerrainPicker::PlaceSlider(%i);
	}
	TerrainPicker::Draw();
}

// ---- drawing ----

function TerrainPicker::Draw() {
	if ($TerrainPicker::Window)
		return TerrainPicker::DrawWindow();
	// the plain list: the open tab's lines under its name, like a tab of the window
	%t = $TerrainPicker::CurTab;
	%title = $TerrainPicker::TabLabel[%t] @ "  (" @ (%t + 1) @ " of " @ $TerrainPicker::Tabs @ ")";
	if (%t == $TerrainPicker::FxTab)
		%title = "Bloom per effect";
	%labels = "<f2>" @ %title @ "\n";
	%values = "<f2> \n"; // the same font as the title, so both columns' lines stay level
	for (%i = 0; %i < $TerrainPicker::Rows; %i++)
		if ($TerrainPicker::RowTab[%i] == %t && TerrainPicker::Shown(%i)) {
			%font = "<f1>";
			if (%i == $TerrainPicker::Line)
				%font = "<f2>";
			%labels = %labels @ %font @ TerrainPicker::LabelOf(%i) @ "\n";
			%values = %values @ %font @ TerrainPicker::Text(%i) @ "\n";
		}
	Control::setValue("TerrainPicker::Labels", %labels);
	Control::setValue("TerrainPicker::Values", %values);
	TerrainPicker::DrawHint();
}

function TerrainPicker::DrawWindow() {
	for (%t = 0; %t < $TerrainPicker::Tabs; %t++) {
		%font = "<f1>";
		%box = Control::getId("TerrainPickerTabBox" @ %t);
		%box.fillColor = $TerrainPicker::TabOff;
		if (%t == $TerrainPicker::CurTab) {
			%font = "<f2>";
			%box.fillColor = $TerrainPicker::TabOn;
		}
		// centred by spaces: a label's own centring uses the width it grows to, not the tab's
		%label = $TerrainPicker::TabLabel[%t];
		Control::setValue("TerrainPickerTab" @ %t @ "T", %font @ TerrainPicker::Space((96 - Text::width(%label)) / 2) @ %label);
	}
	// the bar behind the selected line
	%on = $TerrainPicker::Line != -1;
	Control::setVisible("TerrainPickerBar", %on);
	Control::setVisible("TerrainPickerBarEdge", %on);
	if (%on) {
		%y = 71 + TerrainPicker::RowInTab($TerrainPicker::Line) * 32;
		Control::setPosition("TerrainPickerBar", 12, %y);
		Control::setPosition("TerrainPickerBarEdge", 12, %y);
	}
	for (%i = 0; %i < $TerrainPicker::Rows; %i++)
		if ($TerrainPicker::RowTab[%i] == $TerrainPicker::CurTab && TerrainPicker::Shown(%i))
			TerrainPicker::DrawRow(%i);
	TerrainPicker::DrawHint();
}

function TerrainPicker::DrawRow(%i) {
	%font = "<f1>";
	if (%i == $TerrainPicker::Line)
		%font = "<f2>";
	Control::setValue("TerrainPickerL" @ %i, %font @ TerrainPicker::LabelOf(%i));
	%kind = $TerrainPicker::Kind[%i];
	if (%kind == "toggle") {
		// the drawn box is left of the text; its accent square shows the value
		Control::setVisible("TerrainPickerCI" @ %i, TerrainPicker::Value(%i) == 1);
		Control::setValue("TerrainPickerBox" @ %i @ "T", %font @ TerrainPicker::Space(22) @ TerrainPicker::Text(%i));
	}
	else if (%kind == "open")
		Control::setValue("TerrainPickerBox" @ %i @ "T", %font @ TerrainPicker::Text(%i));
	else {
		Control::setValue("TerrainPickerV" @ %i, %font @ TerrainPicker::Text(%i));
		if (%kind == "cycle") {
			Control::setValue("TerrainPickerPrev" @ %i @ "T", %font @ HudText::escape("<"));
			Control::setValue("TerrainPickerNext" @ %i @ "T", %font @ HudText::escape(">"));
		}
	}
}

// The bottom line: the keys when the window opens or a tab is clicked, then what the selected line does,
// and a number while one is typed.
function TerrainPicker::DrawHint() {
	%text = "<f1>" @ $TerrainPicker::Help[$TerrainPicker::Line];
	if ($TerrainPicker::Slot[$TerrainPicker::Line])
		%text = "<f1>" @ $TerrainPicker::FxHelp[$TerrainPicker::FxSection];
	%how = "arrows or the mouse";
	if (!$TerrainPicker::Window)
		%how = "arrows";
	if ($TerrainPicker::Fresh)
		%text = "<f0>" @ %how @ "     type a number and Enter     " @ TerrainPicker::CloseKey() @ " closes and saves";
	if (String::len($TerrainPicker::Entry) > 0)
		%text = "<f2>" @ $TerrainPicker::Entry @ "_     <f0>Enter sets it";
	if ($TerrainPicker::Window)
		Control::setValue("TerrainPickerHint", %text);
	else
		Control::setValue("TerrainPicker::Hint", %text);
}

// ---- the window (t1-script-libs) ----

// One row of controls per line, made once; a tab shows its own lines.
function TerrainPicker::MakeWindow() {
	if ($TerrainPicker::Made)
		return;
	$TerrainPicker::Made = true;
	%w = $TerrainPicker::WinW;
	%p = Obj::named("TerrainPickerWin", "HudPanel", 0, 0, %w, $TerrainPicker::WinH, 2);
	$TerrainPicker::Panel = %p;
	HudPanel::setTitle(%p, "TangerineTrees");
	HudPanel::onClose(%p, "TerrainPicker::Close", "");
	// the - box: minimizing shows every control again, so the tab is put back after
	%c = Control::getId("TerrainPickerWinTabBtn");
	%c.consoleCommand = "TerrainPicker::Minimize();";
	// Hud.cs calls a HUD's sleep function when the play screen closes: close the menu with it.
	// It restores saved positions when the play screen opens, before this window is made: do it here.
	for (%h = 0; %h < $Hud::Count; %h++)
		if ($Hud::Huds[%h, name] == "TerrainPickerWin") {
			$Hud::Huds[%h, sleep] = "TerrainPicker::Close";
			Hud::Restore(%h);
		}
	%h = $TerrainPicker::WinH;
	// The flat style (the same as the sky menu's): the panel's own frame pieces are refilled, not replaced.
	// The outline becomes the whole window in the header colour; the title box and the - and x boxes lose their
	// borders and take the header colour; a body fill (made next) leaves the header row showing.
	Control::setPosition("TerrainPickerWinOutline", 0, 0);
	%o = Control::getId("TerrainPickerWinOutline");
	%o.extent = %w @ " " @ %h;
	%o.opaque = "True";
	%o.fillColor = $TerrainPicker::Header;
	%o.borderColor = $TerrainPicker::Edge;
	%names = "TerrainPickerWinTab TerrainPickerWinCloseBox TerrainPickerWinMinBox";
	for (%k = 0; getWord(%names, %k) != -1; %k++) {
		%c = Control::getId(getWord(%names, %k));
		%c.border = "False";
		%c.fillColor = $TerrainPicker::Header;
	}
	// Decoration goes first: a control made later lies over it and takes its clicks, wherever they overlap.
	TerrainPicker::Fill("TerrainPickerAccent", 1, 23, %w - 2, 1, $TerrainPicker::Accent);
	TerrainPicker::Fill("TerrainPickerBody", 1, 24, %w - 2, %h - 25, $TerrainPicker::Body);
	TerrainPicker::Fill("TerrainPickerFoot", 1, %h - 38, %w - 2, 37, $TerrainPicker::Foot);
	// tabs: flat boxes (DrawWindow colours them), then the click layers
	for (%t = 0; %t < $TerrainPicker::Tabs; %t++)
		TerrainPicker::Fill("TerrainPickerTabBox" @ %t, 20 + %t * 106, 32, 100, 24, $TerrainPicker::TabOff);
	for (%t = 0; %t < $TerrainPicker::Tabs; %t++)
		HudButton::onClick(Obj::named("TerrainPickerTab" @ %t, "HudButton", %p, 20 + %t * 106, 32, 100, 24), "TerrainPicker::ClickTab", %t);
	// a light stripe behind every other line of a tab, then the selected line's bar and its accent edge
	for (%i = 0; %i < $TerrainPicker::Rows; %i++)
		if (TerrainPicker::RowInTab(%i) % 2 == 0)
			TerrainPicker::Fill("TerrainPickerZ" @ %i, 12, 71 + TerrainPicker::RowInTab(%i) * 32, %w - 24, 26, $TerrainPicker::Stripe);
	TerrainPicker::Fill("TerrainPickerBar", 12, 71, %w - 24, 26, $TerrainPicker::Selected);
	TerrainPicker::Fill("TerrainPickerBarEdge", 12, 71, 3, 26, $TerrainPicker::Accent);
	for (%i = 0; %i < $TerrainPicker::Rows; %i++) {
		%y = 76 + TerrainPicker::RowInTab(%i) * 32;
		// Effect names such as "Moving lights on the ground" need a wider label.
		// Keep the slider's right edge and the value column aligned with the other tabs.
		%trackX = 210;
		if ($TerrainPicker::Slot[%i])
			%trackX = 258;
		Obj::named("TerrainPickerL" @ %i, "HudLabel", %p, 24, %y, %trackX - 30, 18);
		%kind = $TerrainPicker::Kind[%i];
		if (%kind == "cycle") {
			// flat squares under the < and > buttons
			TerrainPicker::Fill("TerrainPickerPA" @ %i, 212, %y - 2, 20, 19, $TerrainPicker::Button);
			TerrainPicker::Fill("TerrainPickerNA" @ %i, %w - 46, %y - 2, 20, 19, $TerrainPicker::Button);
			// Before the buttons: setting a label's text widens it to the window, and a label made later lies
			// over the > button and takes its clicks.
			Obj::named("TerrainPickerV" @ %i, "HudLabel", %p, 242, %y, %w - 296, 18);
			HudButton::onClick(Obj::named("TerrainPickerPrev" @ %i, "HudButton", %p, 210, %y - 3, 24, 22), "TerrainPicker::Prev", %i);
			HudButton::onClick(Obj::named("TerrainPickerNext" @ %i, "HudButton", %p, %w - 48, %y - 3, 24, 22), "TerrainPicker::Next", %i);
			// the arrow text is moved to the square's middle: a space before an escaped < shows it twice
			Control::setPosition("TerrainPickerPrev" @ %i @ "T", 219, %y - 1);
			Control::setPosition("TerrainPickerNext" @ %i @ "T", %w - 39, %y - 1);
		}
		else if (%kind == "toggle" || %kind == "open") {
			if (%kind == "toggle") {
				// the check box: a square, and an accent square in it when on (DrawRow shows it)
				%c = TerrainPicker::Fill("TerrainPickerCB" @ %i, 212, %y + 1, 13, 13, $TerrainPicker::Button);
				%c.border = "True";
				%c.borderColor = $TerrainPicker::BoxEdge;
				TerrainPicker::Fill("TerrainPickerCI" @ %i, 215, %y + 4, 7, 7, $TerrainPicker::Accent);
			}
			HudButton::onClick(Obj::named("TerrainPickerBox" @ %i, "HudButton", %p, 210, %y - 3, %w - 234, 22), "TerrainPicker::Next", %i);
		}
		else {
			// t1-script-libs' HudSlider draws its own track, bar and knob and never takes the keyboard (the game's
			// FGSlider took every key once an arrow moved the focus to it). Its number is hidden: the label after it
			// shows the value in the line's units. The steps are the line's (Slide), not whole numbers.
			%s = Obj::named("TerrainPickerS" @ %i, "HudSlider", %p, %trackX, %y, 510 - %trackX, $TerrainPicker::Min[%i] @ " " @ $TerrainPicker::Max[%i]);
			$TerrainPicker::Slider[%i] = %s;
			Obj::set(%s, "whole", 0);
			HudSlider::onChange(%s, "TerrainPicker::Slide", %i);
			%c = Control::getId("TerrainPickerS" @ %i @ "T");
			%c.fillColor = $TerrainPicker::Button;
			%c.borderColor = $TerrainPicker::BoxEdge;
			Control::getId("TerrainPickerS" @ %i @ "F").fillColor = $TerrainPicker::Accent;
			%c = Control::getId("TerrainPickerS" @ %i @ "K");
			%c.fillColor = $TerrainPicker::Accent;
			%c.borderColor = $TerrainPicker::BoxEdge;
			Control::setVisible("TerrainPickerS" @ %i @ "V", false);
			Obj::named("TerrainPickerV" @ %i, "HudLabel", %p, 526, %y, %w - 546, 18);
		}
	}
	Obj::named("TerrainPickerHint", "HudLabel", %p, 24, $TerrainPicker::WinH - 32, %w - 48, 18);
	TerrainPicker::ShowTab(0);
}

// A flat filled box in the window, under everything made after it.
function TerrainPicker::Fill(%name, %x, %y, %w, %h, %color) {
	%c = newObject(%name, FearGui::FGControl, %x, %y, %w, %h);
	HudKit::addChild("TerrainPickerWin", %name);
	%c.opaque = "True";
	%c.border = "False";
	%c.fillColor = %color;
	return %c;
}

// Spaces about %px pixels wide, to place text in a label.
function TerrainPicker::Space(%px) {
	%sp = Text::width("a a") - Text::width("aa");
	if (%sp < 1)
		%sp = 6;
	%s = "";
	for (%n = floor(%px / %sp + 0.5); %n > 0; %n--)
		%s = %s @ " ";
	return %s;
}

// Which line of its tab line %i is.
function TerrainPicker::RowInTab(%i) {
	%n = 0;
	for (%j = 0; %j < %i; %j++)
		if ($TerrainPicker::RowTab[%j] == $TerrainPicker::RowTab[%i])
			%n++;
	return %n;
}

// The controls of line %i, for showing and hiding.
function TerrainPicker::RowControls(%i) {
	%kind = $TerrainPicker::Kind[%i];
	%z = "";
	if (TerrainPicker::RowInTab(%i) % 2 == 0)
		%z = " TerrainPickerZ" @ %i;
	if (%kind == "cycle")
		return "TerrainPickerL" @ %i @ %z @ " TerrainPickerPA" @ %i @ " TerrainPickerNA" @ %i @ " TerrainPickerV" @ %i @ " TerrainPickerPrev" @ %i @ " TerrainPickerPrev" @ %i @ "T TerrainPickerNext" @ %i @ " TerrainPickerNext" @ %i @ "T";
	if (%kind == "toggle")
		return "TerrainPickerL" @ %i @ %z @ " TerrainPickerCB" @ %i @ " TerrainPickerCI" @ %i @ " TerrainPickerBox" @ %i @ " TerrainPickerBox" @ %i @ "T";
	if (%kind == "open")
		return "TerrainPickerL" @ %i @ %z @ " TerrainPickerBox" @ %i @ " TerrainPickerBox" @ %i @ "T";
	// the slider's track, bar, knob, grab handle and click strips (its own number, V, stays hidden)
	%s = "TerrainPickerS" @ %i;
	%names = "TerrainPickerL" @ %i @ %z @ " " @ %s @ "T " @ %s @ "F " @ %s @ "K " @ %s @ "G TerrainPickerV" @ %i;
	for (%k = Obj::get($TerrainPicker::Slider[%i], "n") - 1; %k >= 0; %k--)
		%names = %names @ " " @ %s @ "C" @ %k;
	return %names;
}

function TerrainPicker::ClickTab(%t) {
	TerrainPicker::ShowTab(%t);
}

// Shows tab %t's lines and hides the rest. The selected line moves to the tab's first if it is not on it.
function TerrainPicker::ShowTab(%t) {
	if (%t != $TerrainPicker::CurTab)
		$TerrainPicker::Fresh = true;
	$TerrainPicker::CurTab = %t;
	%title = "TangerineTrees";
	if (%t == $TerrainPicker::FxTab) {
		TerrainPicker::CountItems();
		%title = "TangerineTrees: bloom per effect";
	}
	if (!$TerrainPicker::Window) { // the plain list: Draw lists the tab's lines
		if ($TerrainPicker::RowTab[$TerrainPicker::Line] != %t || !TerrainPicker::Shown($TerrainPicker::Line))
			for (%i = $TerrainPicker::Rows - 1; %i >= 0; %i--)
				if ($TerrainPicker::RowTab[%i] == %t && TerrainPicker::Shown(%i))
					$TerrainPicker::Line = %i; // the tab's first line
		return TerrainPicker::Draw();
	}
	HudPanel::setTitle($TerrainPicker::Panel, %title);
	%first = -1;
	for (%i = 0; %i < $TerrainPicker::Rows; %i++) {
		%on = $TerrainPicker::RowTab[%i] == %t && TerrainPicker::Shown(%i);
		if (%on && %first == -1)
			%first = %i;
		// Only lines that change are shown or hidden: a slider line has over 40 controls, and the keys call this
		// on every press. Opening and minimizing show every control, so they clear $TerrainPicker::Vis (0).
		%vis = 1;
		if (%on)
			%vis = 2;
		if ($TerrainPicker::Vis[%i] != %vis) {
			$TerrainPicker::Vis[%i] = %vis;
			if ($TerrainPicker::Names[%i] == "")
				$TerrainPicker::Names[%i] = TerrainPicker::RowControls(%i);
			%names = $TerrainPicker::Names[%i];
			for (%k = 0; getWord(%names, %k) != -1; %k++)
				Control::setVisible(getWord(%names, %k), %on);
			if ($TerrainPicker::Kind[%i] == "slider")
				Control::setVisible("TerrainPickerS" @ %i @ "V", false);
		}
	}
	if ($TerrainPicker::RowTab[$TerrainPicker::Line] != %t || !TerrainPicker::Shown($TerrainPicker::Line))
		$TerrainPicker::Line = %first;
	TerrainPicker::PlaceSliders();
	TerrainPicker::Draw();
}

// Every line shown or hidden again by the next ShowTab (after the panel showed all its controls).
function TerrainPicker::ForgetShown() {
	for (%i = 0; %i < $TerrainPicker::Rows; %i++)
		$TerrainPicker::Vis[%i] = 0;
}

function TerrainPicker::Minimize() {
	TerrainPicker::ForgetShown();
	HudPanel::toggle($TerrainPicker::Panel);
	if (Obj::get($TerrainPicker::Panel, "collapsed") != 1)
		TerrainPicker::ShowTab($TerrainPicker::CurTab);
}

// Sliders are only placed here (opening, a tab, the keys, a preset), never by a redraw or a drag, so a drag is not fought.
function TerrainPicker::PlaceSlider(%i) {
	if ($TerrainPicker::Window && $TerrainPicker::Kind[%i] == "slider")
		HudSlider::set($TerrainPicker::Slider[%i], TerrainPicker::Value(%i));
}

// The lines on show only: ShowTab places a tab's sliders when it shows them.
function TerrainPicker::PlaceSliders() {
	for (%i = 0; %i < $TerrainPicker::Rows; %i++)
		if ($TerrainPicker::Vis[%i] == 2)
			TerrainPicker::PlaceSlider(%i);
}

// A slider was dragged or clicked to %v: rounded to the line's steps. The knob stays where the mouse put it.
function TerrainPicker::Slide(%i, %v) {
	$TerrainPicker::Fresh = false;
	$TerrainPicker::Line = %i;
	%min = $TerrainPicker::Min[%i];
	%step = $TerrainPicker::Step[%i];
	%v = %min + floor((%v - %min) / %step + 0.5) * %step;
	if (%v != TerrainPicker::Value(%i))
		TerrainPicker::Set(%i, %v);
	else
		TerrainPicker::Draw();
}

// ---- keys ----

function TerrainPicker::Nothing() {}

// One key: a make line that runs %cmd and a break line that does nothing.
function TerrainPicker::Bind(%mod, %key, %cmd) {
	if (%mod == "") {
		bindCommand(keyboard0, make, %key, TO, %cmd);
		bindCommand(keyboard0, break, %key, TO, "TerrainPicker::Nothing();");
	}
	else {
		bindCommand(keyboard0, make, %mod, %key, TO, %cmd);
		bindCommand(keyboard0, break, %mod, %key, TO, "TerrainPicker::Nothing();");
	}
}

// The menu's map, made again each time it opens (newActionMap empties it first), then pushed on top of the others.
function TerrainPicker::PushKeys() {
	newActionMap("terrainpicker.sae");
	// No open key here: the player's own (Options) or the default key falls through to the maps below and closes it.
	TerrainPicker::Bind("", "up", "TerrainPicker::Move(-1);");
	TerrainPicker::Bind("", "down", "TerrainPicker::Move(1);");
	TerrainPicker::Bind("", "left", "TerrainPicker::Change(-1);");
	TerrainPicker::Bind("", "right", "TerrainPicker::Change(1);");
	for (%d = 0; %d < 10; %d++) {
		TerrainPicker::Bind("", %d, "TerrainPicker::Key(" @ %d @ ");");
		TerrainPicker::Bind("", "numpad" @ %d, "TerrainPicker::Key(" @ %d @ ");");
	}
	TerrainPicker::Bind("", "period", "TerrainPicker::Key(\".\");");
	TerrainPicker::Bind("", "decimal", "TerrainPicker::Key(\".\");");
	TerrainPicker::Bind("", "-", "TerrainPicker::Key(\"-\");");
	TerrainPicker::Bind("", "numpad-", "TerrainPicker::Key(\"-\");");
	TerrainPicker::Bind("", "backspace", "TerrainPicker::Back();");
	TerrainPicker::Bind("", "enter", "TerrainPicker::Enter();");
	TerrainPicker::Bind("", "numpadenter", "TerrainPicker::Enter();");
	pushActionMap("terrainpicker.sae");
}

// The default key (alt t), for players who have not set one in Options: its own map, made again and pushed on top
// whenever a game is joined. The Options bind runs TerrainPicker::Toggle and the default key TerrainPicker::DefaultKey,
// so the first press of an Options key shows the player has their own, and the default key is retired for good.
function TerrainPicker::PushToggle() {
	if ($pref::TerrainPicker::OwnKey || $TerrainPicker::TogglePushed)
		return;
	newActionMap("terrainpickerToggle.sae");
	TerrainPicker::Bind($TerrainPicker::KeyMod, $TerrainPicker::Key, "TerrainPicker::DefaultKey();");
	pushActionMap("terrainpickerToggle.sae");
	$TerrainPicker::TogglePushed = true;
}

function TerrainPicker::PopToggle() {
	if ($TerrainPicker::TogglePushed)
		popActionMap("terrainpickerToggle.sae");
	$TerrainPicker::TogglePushed = false;
}

function TerrainPicker::DefaultKey() {
	if (!$pref::TerrainPicker::OwnKey)
		TerrainPicker::OpenOrClose();
}

// What the hint says closes the menu.
function TerrainPicker::CloseKey() {
	if ($pref::TerrainPicker::OwnKey)
		return "your menu key";
	return $TerrainPicker::KeyMod @ " " @ $TerrainPicker::Key;
}

// ---- opening and closing ----

function TerrainPicker::Open() {
	if ($TerrainPicker::KeysPushed)
		return;
	if ($TangerineTrees::Loaded != "True") {
		echo("TerrainPicker: TangerineTrees.dll is not loaded.");
		return;
	}
	// Both menus use the arrow keys, so only one is open at a time.
	if ($SkyPicker::KeysPushed)
		SkyPicker::Close();
	$TerrainPicker::KeysPushed = true;
	$TerrainPicker::Entry = "";
	%name = "TerrainPicker::Hud";
	%w = $TerrainPicker::W;
	%h = $TerrainPicker::H;
	if ($TerrainPicker::Window) {
		TerrainPicker::MakeWindow();
		%name = "TerrainPickerWin";
		%w = $TerrainPicker::WinW;
		%h = $TerrainPicker::WinH;
	}
	// Until the menu has been moved, it opens in the middle of the screen. Hud.cs saves every HUD's position
	// whenever the play screen closes, so an unmoved one is saved at the top left corner.
	%saved = $pref::hudPositions[%name];
	if (%saved == "" || String::findSubStr(%saved, "0 0||") == 0) {
		%size = Control::getExtent("playGui");
		%handle = $Hud::Huds[%name];
		%handle.position = floor((getWord(%size, 0) - %w) / 2) @ " " @ floor((getWord(%size, 1) - %h) / 2);
		%handle.fracPos = "0.5 0.5 0"; // the HUD places itself from this, a fraction of the space around it
	}
	if ($TerrainPicker::Window) {
		// Expanding shows every control of every tab (over 1,500), which ShowTab then hides again: only a minimized
		// window needs it. A closed one keeps each line as it was.
		if (Obj::get($TerrainPicker::Panel, "collapsed") == 1) {
			TerrainPicker::ForgetShown();
			HudPanel::expand($TerrainPicker::Panel);
		}
		HudPanel::show($TerrainPicker::Panel);
		$TerrainPicker::Fresh = true;
		TerrainPicker::ShowTab($TerrainPicker::RowTab[$TerrainPicker::Line]);
		cursorOn(MainWindow);
	}
	else {
		Control::setVisible("TerrainPicker::Hud", true);
		$TerrainPicker::Fresh = true;
		TerrainPicker::ShowTab($TerrainPicker::RowTab[$TerrainPicker::Line]);
	}
	TerrainPicker::PushKeys(); // last, after everything the window made
}

function TerrainPicker::Close() {
	if (!$TerrainPicker::KeysPushed)
		return;
	$TerrainPicker::KeysPushed = false;
	$TerrainPicker::Entry = "";
	popActionMap("terrainpicker.sae");
	if ($TerrainPicker::Window) {
		HudPanel::hide($TerrainPicker::Panel);
		cursorOff(MainWindow);
	}
	else
		Control::setVisible("TerrainPicker::Hud", false);
	TangerineTrees::Save();
}

// The Options bind ("Terrain menu").
function TerrainPicker::Toggle() {
	$pref::TerrainPicker::OwnKey = true;
	TerrainPicker::PopToggle();
	TerrainPicker::OpenOrClose();
}

function TerrainPicker::OpenOrClose() {
	if ($TerrainPicker::KeysPushed)
		TerrainPicker::Close();
	else
		TerrainPicker::Open();
}

function TerrainPicker::NextPreset() {
	if ($TangerineTrees::Loaded != "True")
		return;
	TangerineTrees::NextPreset();
	if ($TerrainPicker::KeysPushed) {
		TerrainPicker::PlaceSliders();
		TerrainPicker::Draw();
	}
}

function TerrainPicker::onConnected() {
	TerrainPicker::PushToggle();
}

function TerrainPicker::onLeaveServer() {
	TerrainPicker::Close();
	TerrainPicker::PopToggle();
}

function TerrainPicker::Wake() {}

function TerrainPicker::Init() {
	if ($TerrainPicker::Ready)
		return;
	$TerrainPicker::Ready = true;
	$TerrainPicker::Line = 0;
	$TerrainPicker::CurTab = 0;
	// The window needs t1-script-libs (the release zip has the parts it uses in config\libs); it is made on first
	// open. The library loads itself here unless autoexec.cs already ran libs\lib.cs.
	$TerrainPicker::Window = false;
	if (!isFunction("import") && isFile("config\\libs\\lib.cs"))
		exec("libs\\lib.cs");
	if (isFunction("import"))
		$TerrainPicker::Window = import("std.hud") && isFunction("HudSlider::init"); // std.hud 1.8 or newer
	if (!$TerrainPicker::Window) {
		Hud::New::Shaded("TerrainPicker::Hud", 0, 0, $TerrainPicker::W, $TerrainPicker::H, TerrainPicker::Wake, TerrainPicker::Close);
		Control::setVisible("TerrainPicker::Hud", false);
		%listH = $TerrainPicker::H - 52; // the hint's two lines below
		newObject("TerrainPicker::Labels", FearGuiFormattedText, 8, 6, 264, %listH);
		newObject("TerrainPicker::Values", FearGuiFormattedText, 280, 6, $TerrainPicker::W - 288, %listH);
		newObject("TerrainPicker::Hint", FearGuiFormattedText, 8, %listH + 8, $TerrainPicker::W - 16, 40);
		Hud::Add("TerrainPicker::Hud", "TerrainPicker::Labels");
		Hud::Add("TerrainPicker::Hud", "TerrainPicker::Values");
		Hud::Add("TerrainPicker::Hud", "TerrainPicker::Hint");
	}
	Event::Attach(eventConnected, TerrainPicker::onConnected);
	Event::Attach(eventLeaveServer, TerrainPicker::onLeaveServer);
}

// Entries in Options > binds, which players can set to any key.
function TerrainPicker::BindInit()
  after GameBinds::Init {
	$GameBinds::CurrentMapHandle = GameBinds::GetActionMap2("actionMap.sae");
	$GameBinds::CurrentMap = "actionMap.sae";
	GameBinds::addBindCommand("Terrain menu", "TerrainPicker::Toggle();");
	GameBinds::addBindCommand("Terrain remaster on/off", "TangerineTrees::Toggle();");
	GameBinds::addBindCommand("Next terrain preset", "TerrainPicker::NextPreset();");
}

TerrainPicker::Init();
