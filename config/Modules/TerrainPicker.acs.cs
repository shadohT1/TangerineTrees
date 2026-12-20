// TerrainPicker: in-game menu for TangerineTrees. Needs a config with Core\Hud.cs (LastHope).
//
//   alt t         open or close (closing saves your settings)
//   up, down      choose a line
//   left, right   change it; the terrain behind the menu changes as you go
//
// With t1-script-libs in config\libs (https://github.com/tr1bes/t1-script-libs, std.hud) the menu is a
// window with tabs, and the mouse works too: click a tab, the arrows, a box or drag a slider.
// Without it, it is a plain list worked by the keys above.
//
// The arrow keys only belong to the menu while it is open. The keys to open the menu, switch
// the remaster on or off and step through presets can also be set in Options, under the binds.

$TerrainPicker::KeyMod = "alt";
$TerrainPicker::Key = "t";

$TerrainPicker::W = 392;
$TerrainPicker::H = 574;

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

// tab, label, TangerineTrees::Get key, step, lowest, highest, setter, kind (toggle, cycle or slider)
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
TerrainPicker::Row(1, "Ground drop", "terraindrop", 0.01, 0, 0.5, "SetTerrainDrop", "slider");
TerrainPicker::Row(2, "Slope facets", "facets", 0.05, 0, 2, "SetFacets", "slider");
TerrainPicker::Row(2, "Fold lines", "edges", 0.05, 0, 2, "SetEdges", "slider");
TerrainPicker::Row(2, "Square grid", "polygrid", 0.05, 0, 2, "SetPolyGrid", "slider");
TerrainPicker::Row(3, "Sky colour fog", "skyblend", 0.05, 0, 1, "SetSkyBlend", "slider");
TerrainPicker::Row(3, "Near mist", "atmofog", 0.05, 0, 2, "SetAtmoFog", "slider");
TerrainPicker::Row(3, "Haze bank", "mist", 1, 0, 1, "SetMist", "toggle");
TerrainPicker::Row(3, "Fog follows sky", "worldhaze", 1, 0, 1, "SetWorldHaze", "toggle");
TerrainPicker::Row(3, "Old horizon clamp", "skyclamp", 1, 0, 1, "SetSkyClamp", "toggle");
TerrainPicker::Row(4, "Building remaster", "buildings", 1, 0, 1, "SetBuildings", "toggle");
TerrainPicker::Row(4, "Relief", "buildingrelief", 0.05, 0, 4, "SetBuildingRelief", "slider");
TerrainPicker::Row(4, "Shine", "buildingshine", 0.05, 0, 4, "SetBuildingShine", "slider");
TerrainPicker::Row(4, "Lamp highlights", "buildinglamps", 1, 0, 1, "SetBuildingLamps", "toggle");
TerrainPicker::Row(4, "Sunlit relief", "buildingnormals", 1, 0, 1, "SetBuildingNormals", "toggle");
TerrainPicker::Row(4, "Anti-tiling", "antitile", 1, 0, 1, "SetAntiTile", "toggle");
TerrainPicker::Row(4, "Detail range", "buildingdetail", 1, 1, 64, "SetBuildingDetail", "slider");
TerrainPicker::Row(5, "Bloom", "bloom", 0.1, 0, 4, "SetBloom", "slider");
TerrainPicker::Row(5, "Building glow", "buildingglow", 0.05, 0, 4, "SetBuildingGlow", "slider");
TerrainPicker::Row(5, "Smoothing (FXAA)", "fxaa", 1, 0, 1, "SetFxaa", "toggle");
TerrainPicker::Row(5, "Sharpen", "sharpen", 0.05, 0, 1, "SetSharpen", "slider");
TerrainPicker::Row(5, "Bloom debug", "bloomdebug", 1, 0, 2, "SetBloomDebug", "slider");
TerrainPicker::Row(5, "Building debug", "buildingdebug", 1, 0, 3, "SetBuildingDebug", "slider");

function TerrainPicker::Text(%i) {
	%key = $TerrainPicker::Get[%i];
	%v = TangerineTrees::Get(%key);
	if ($TerrainPicker::Kind[%i] == "toggle") {
		if (%v == 1)
			return "on";
		return "off";
	}
	if (%key == "preset")
		return TangerineTrees::Get("presetname") @ "  (" @ %v @ " of " @ TangerineTrees::Get("presetcount") @ ")";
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
	return floor(%v * 100 + 0.5) @ " percent";
}

function TerrainPicker::Draw() {
	if ($TerrainPicker::Window) {
		TerrainPicker::DrawWindow();
		return;
	}
	%labels = "";
	%values = "";
	for (%i = 0; %i < $TerrainPicker::Rows; %i++) {
		%font = "<f1>";
		if (%i == $TerrainPicker::Line)
			%font = "<f2>";
		%labels = %labels @ %font @ $TerrainPicker::Label[%i] @ "\n";
		%values = %values @ %font @ TerrainPicker::Text(%i) @ "\n";
	}
	Control::setValue("TerrainPicker::Labels", %labels);
	Control::setValue("TerrainPicker::Values", %values);
}

function TerrainPicker::Move(%by) {
	$TerrainPicker::Line += %by;
	if ($TerrainPicker::Line < 0)
		$TerrainPicker::Line = $TerrainPicker::Rows - 1;
	if ($TerrainPicker::Line >= $TerrainPicker::Rows)
		$TerrainPicker::Line = 0;
	if ($TerrainPicker::Window)
		TerrainPicker::ShowTab($TerrainPicker::RowTab[$TerrainPicker::Line]); // moving past a tab's last line opens the next
	TerrainPicker::Draw();
}

function TerrainPicker::Change(%by) {
	TerrainPicker::ChangeRow($TerrainPicker::Line, %by);
}

function TerrainPicker::ChangeRow(%i, %by) {
	$TerrainPicker::Line = %i;
	%key = $TerrainPicker::Get[%i];
	%v = TangerineTrees::Get(%key);
	if (%key == "enabled") {
		TangerineTrees::Toggle();
	} else if (%key == "preset") {
		%count = TangerineTrees::Get("presetcount");
		%v += %by;
		if (%v < 1)
			%v = %count;
		if (%v > %count)
			%v = 1;
		TangerineTrees::Preset(%v);
		if ($TerrainPicker::Window)
			TerrainPicker::PlaceSliders(); // a preset sets most of the lines
	} else if (%key == "aniso") {
		// 1, 2, 4, 8, 16
		if (%by > 0 && %v < 16)
			TangerineTrees::SetAniso(%v * 2);
		if (%by < 0 && %v > 1)
			TangerineTrees::SetAniso(floor(%v / 2));
	} else if ($TerrainPicker::Kind[%i] == "toggle") {
		TerrainPicker::Set(%i, 1 - %v);
	} else {
		TerrainPicker::Set(%i, %v + %by * $TerrainPicker::Step[%i]);
		if ($TerrainPicker::Window)
			TerrainPicker::PlaceSlider(%i);
		return;
	}
	TerrainPicker::Draw();
}

// Puts line %i at %v, kept within its range, and tells the plugin.
function TerrainPicker::Set(%i, %v) {
	if (%v < $TerrainPicker::Min[%i])
		%v = $TerrainPicker::Min[%i];
	if (%v > $TerrainPicker::Max[%i])
		%v = $TerrainPicker::Max[%i];
	eval("TangerineTrees::" @ $TerrainPicker::Set[%i] @ "(" @ %v @ ");");
	TerrainPicker::Draw();
}

// ---- the window (t1-script-libs) ----

$TerrainPicker::WinW = 680;
$TerrainPicker::WinH = 340;

// One row of controls per line, made once; a tab shows its own lines.
function TerrainPicker::MakeWindow() {
	if ($TerrainPicker::Made)
		return;
	$TerrainPicker::Made = true;
	%p = Obj::named("TerrainPickerWin", "HudPanel", 0, 0, $TerrainPicker::WinW, $TerrainPicker::WinH, 2);
	$TerrainPicker::Panel = %p;
	HudPanel::setTitle(%p, "TangerineTrees");
	HudPanel::onClose(%p, "TerrainPicker::Close", "");
	// the - box: minimizing shows every control again, so the tab is put back after
	%c = Control::getId("TerrainPickerWinTabBtn");
	%c.consoleCommand = "TerrainPicker::Minimize();";
	// Hud.cs calls a HUD's sleep function when the play screen closes: close the menu with it
	for (%h = 0; %h < $Hud::Count; %h++)
		if ($Hud::Huds[%h, name] == "TerrainPickerWin")
			$Hud::Huds[%h, sleep] = "TerrainPicker::Close";
	// a row of tabs, each a box with a click layer over it (the box first, so it does not take the click)
	for (%t = 0; %t < $TerrainPicker::Tabs; %t++) {
		%box = newObject("TerrainPickerTabBox" @ %t, FearGui::FGControl, 20 + %t * 106, 32, 100, 24);
		HudKit::addChild("TerrainPickerWin", "TerrainPickerTabBox" @ %t);
		%box.border = "True";
		%box.borderColor = "0.172549 0.6 0.070588";
		%box.fillColor = "0.06 0.24 0.03";
		%b = Obj::named("TerrainPickerTab" @ %t, "HudButton", %p, 20 + %t * 106, 32, 100, 24);
		HudButton::onClick(%b, "TerrainPicker::ShowTab", %t);
	}
	%w = $TerrainPicker::WinW;
	for (%i = 0; %i < $TerrainPicker::Rows; %i++) {
		%y = 76 + TerrainPicker::RowInTab(%i) * 32;
		Obj::named("TerrainPickerL" @ %i, "HudLabel", %p, 24, %y, 180, 18);
		%kind = $TerrainPicker::Kind[%i];
		if (%kind == "cycle") {
			%b = Obj::named("TerrainPickerPrev" @ %i, "HudButton", %p, 210, %y - 3, 24, 22);
			HudButton::setLabel(%b, "<");
			HudButton::onClick(%b, "TerrainPicker::Prev", %i);
			%b = Obj::named("TerrainPickerNext" @ %i, "HudButton", %p, %w - 48, %y - 3, 24, 22);
			HudButton::setLabel(%b, ">");
			HudButton::onClick(%b, "TerrainPicker::Next", %i);
			Obj::named("TerrainPickerV" @ %i, "HudLabel", %p, 242, %y, %w - 296, 18);
		}
		else if (%kind == "toggle") {
			%b = Obj::named("TerrainPickerBox" @ %i, "HudButton", %p, 210, %y - 3, %w - 234, 22);
			HudButton::onClick(%b, "TerrainPicker::Next", %i);
		}
		else {
			%s = newObject("TerrainPickerS" @ %i, FearGui::FGSlider, 210, %y, 300, 17);
			HudKit::addChild("TerrainPickerWin", "TerrainPickerS" @ %i);
			%s.minVal = "0";
			%s.maxVal = "1";
			%s.numDiscreteValues = "0";
			%s.consoleCommand = "TerrainPicker::Slide(" @ %i @ ");";
			%s.active = "True";
			FGSlider::setDiscretePositions("TerrainPickerS" @ %i, 0);
			Obj::named("TerrainPickerV" @ %i, "HudLabel", %p, 526, %y, %w - 546, 18);
		}
	}
	Obj::named("TerrainPickerHint", "HudLabel", %p, 24, $TerrainPicker::WinH - 32, %w - 48, 16);
	TerrainPicker::ShowTab(0);
}

function TerrainPicker::Prev(%i) {
	TerrainPicker::ChangeRow(%i, -1);
}

function TerrainPicker::Next(%i) {
	TerrainPicker::ChangeRow(%i, 1);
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
	if (%kind == "cycle")
		return "TerrainPickerL" @ %i @ " TerrainPickerV" @ %i @ " TerrainPickerPrev" @ %i @ " TerrainPickerPrev" @ %i @ "T TerrainPickerNext" @ %i @ " TerrainPickerNext" @ %i @ "T";
	if (%kind == "toggle")
		return "TerrainPickerL" @ %i @ " TerrainPickerBox" @ %i @ " TerrainPickerBox" @ %i @ "T";
	return "TerrainPickerL" @ %i @ " TerrainPickerS" @ %i @ " TerrainPickerV" @ %i;
}

function TerrainPicker::ShowTab(%t) {
	$TerrainPicker::CurTab = %t;
	%first = -1;
	for (%i = 0; %i < $TerrainPicker::Rows; %i++) {
		%on = $TerrainPicker::RowTab[%i] == %t;
		if (%on && %first == -1)
			%first = %i;
		%names = TerrainPicker::RowControls(%i);
		for (%k = 0; getWord(%names, %k) != -1; %k++)
			Control::setVisible(getWord(%names, %k), %on);
	}
	TerrainPicker::PlaceSliders();
	%hint = "<f0>arrow keys work too       alt t closes and saves";
	if (%t == 5) // one line fits about 80 letters
		%hint = "<f0>arrows work too     alt t saves     bloom per texture or effect: bloom.csv";
	Control::setValue("TerrainPickerHint", %hint);
	if ($TerrainPicker::RowTab[$TerrainPicker::Line] != %t)
		$TerrainPicker::Line = %first;
	TerrainPicker::Draw();
}

function TerrainPicker::Minimize() {
	HudPanel::toggle($TerrainPicker::Panel);
	if (Obj::get($TerrainPicker::Panel, "collapsed") != 1)
		TerrainPicker::ShowTab($TerrainPicker::CurTab);
}

function TerrainPicker::DrawWindow() {
	for (%t = 0; %t < $TerrainPicker::Tabs; %t++) {
		%font = "<f1>";
		if (%t == $TerrainPicker::CurTab)
			%font = "<f2>";
		%box = Control::getId("TerrainPickerTabBox" @ %t);
		%box.opaque = "False";
		if (%t == $TerrainPicker::CurTab)
			%box.opaque = "True"; // the open tab is filled
		Control::setValue("TerrainPickerTab" @ %t @ "T", %font @ "  " @ $TerrainPicker::TabLabel[%t]);
	}
	for (%i = 0; %i < $TerrainPicker::Rows; %i++) {
		if ($TerrainPicker::RowTab[%i] == $TerrainPicker::CurTab)
			TerrainPicker::DrawRow(%i);
	}
}

function TerrainPicker::DrawRow(%i) {
	%font = "<f1>";
	if (%i == $TerrainPicker::Line)
		%font = "<f2>";
	Control::setValue("TerrainPickerL" @ %i, %font @ $TerrainPicker::Label[%i]);
	if ($TerrainPicker::Kind[%i] == "toggle") {
		%box = "[  ]  ";
		if (TangerineTrees::Get($TerrainPicker::Get[%i]) == 1)
			%box = "[x]  ";
		Control::setValue("TerrainPickerBox" @ %i @ "T", %font @ %box @ TerrainPicker::Text(%i));
	}
	else
		Control::setValue("TerrainPickerV" @ %i, %font @ TerrainPicker::Text(%i));
}

// Sliders are only placed here (opening, a tab, the keys, a preset), never by a redraw, so a drag is not fought.
function TerrainPicker::PlaceSlider(%i) {
	%v = TangerineTrees::Get($TerrainPicker::Get[%i]);
	Control::setValue("TerrainPickerS" @ %i, (%v - $TerrainPicker::Min[%i]) / ($TerrainPicker::Max[%i] - $TerrainPicker::Min[%i]));
}

function TerrainPicker::PlaceSliders() {
	for (%i = 0; %i < $TerrainPicker::Rows; %i++)
		if ($TerrainPicker::Kind[%i] == "slider")
			TerrainPicker::PlaceSlider(%i);
}

// A slider moved: its 0 to 1 position, to the line's steps.
function TerrainPicker::Slide(%i) {
	%min = $TerrainPicker::Min[%i];
	%step = $TerrainPicker::Step[%i];
	%v = %min + floor(Control::getValue("TerrainPickerS" @ %i) * ($TerrainPicker::Max[%i] - %min) / %step + 0.5) * %step;
	$TerrainPicker::Line = %i;
	if (%v != TangerineTrees::Get($TerrainPicker::Get[%i]))
		TerrainPicker::Set(%i, %v);
	else
		TerrainPicker::Draw();
}

// ---- opening and closing ----

function TerrainPicker::Open() {
	if ($TerrainPicker::KeysPushed)
		return;
	// Both menus use the arrow keys, so only one is open at a time.
	if ($SkyPicker::KeysPushed)
		SkyPicker::Close();
	$TerrainPicker::KeysPushed = true;
	%name = "TerrainPicker::Hud";
	%w = $TerrainPicker::W;
	%h = $TerrainPicker::H;
	if ($TerrainPicker::Window) {
		TerrainPicker::MakeWindow();
		%name = "TerrainPickerWin";
		%w = $TerrainPicker::WinW;
		%h = $TerrainPicker::WinH;
	}
	// Until the HUD has been moved, place it in the middle of the screen. Hud.cs saves every HUD's
	// position whenever the play screen closes, so an unmoved one is saved at the top left corner.
	%saved = $pref::hudPositions[%name];
	if (%saved == "" || String::findSubStr(%saved, "0 0||") == 0) {
		// The HUD places itself from fracPos, a fraction of the space left around it.
		%size = Control::getExtent("playGui");
		%handle = $Hud::Huds[%name];
		%handle.position = floor((getWord(%size, 0) - %w) / 2) @ " " @ floor((getWord(%size, 1) - %h) / 2);
		%handle.fracPos = "0.5 0.5 0";
	}
	pushActionMap("terrainpicker.sae");
	if ($TerrainPicker::Window) {
		HudPanel::expand($TerrainPicker::Panel);
		HudPanel::show($TerrainPicker::Panel);
		TerrainPicker::ShowTab($TerrainPicker::RowTab[$TerrainPicker::Line]);
		cursorOn(MainWindow);
	// A new slider's track length is only known once it has been drawn (FGSlider::onPreRender sets it; onAdd
	// runs before the size is applied), so a value set before that sits at the left end: set them again.
		schedule("TerrainPicker::PlaceSliders();", 0.1);
	}
	else {
		Control::setVisible("TerrainPicker::Hud", true);
		TerrainPicker::Draw();
	}
}

function TerrainPicker::Close() {
	if (!$TerrainPicker::KeysPushed)
		return;
	$TerrainPicker::KeysPushed = false;
	popActionMap("terrainpicker.sae");
	if ($TerrainPicker::Window) {
		HudPanel::hide($TerrainPicker::Panel);
		cursorOff(MainWindow);
	}
	else
		Control::setVisible("TerrainPicker::Hud", false);
	TangerineTrees::Save();
}

function TerrainPicker::Toggle() {
	if ($TerrainPicker::KeysPushed)
		TerrainPicker::Close();
	else if ($TangerineTrees::Loaded != "True")
		echo("TerrainPicker: TangerineTrees.dll is not loaded.");
	else
		TerrainPicker::Open();
}

function TerrainPicker::NextPreset() {
	if ($TangerineTrees::Loaded != "True")
		return;
	TangerineTrees::NextPreset();
	if ($TerrainPicker::KeysPushed) {
		if ($TerrainPicker::Window)
			TerrainPicker::PlaceSliders();
		TerrainPicker::Draw();
	}
}

function TerrainPicker::onConnected() {
	if (!$TerrainPicker::TogglePushed) {
		pushActionMap("terrainpickerToggle.sae");
		$TerrainPicker::TogglePushed = true;
	}
}

function TerrainPicker::onLeaveServer() {
	TerrainPicker::Close();
	if ($TerrainPicker::TogglePushed) {
		popActionMap("terrainpickerToggle.sae");
		$TerrainPicker::TogglePushed = false;
	}
}

function TerrainPicker::Wake() {}

function TerrainPicker::Init() {
	if ($TerrainPicker::Ready)
		return;
	$TerrainPicker::Ready = true;
	$TerrainPicker::Line = 0;
	// The window needs t1-script-libs (the release zip has the parts it uses in config\libs); it is made
	// on first open. The library loads itself here unless autoexec.cs already ran libs\lib.cs.
	$TerrainPicker::Window = false;
	if (!isFunction("import") && isFile("config\\libs\\lib.cs"))
		exec("libs\\lib.cs");
	if (isFunction("import"))
		$TerrainPicker::Window = import("std.hud");
	if (!$TerrainPicker::Window) {
		Hud::New::Shaded("TerrainPicker::Hud", 0, 0, $TerrainPicker::W, $TerrainPicker::H, TerrainPicker::Wake, TerrainPicker::Close);
		Control::setVisible("TerrainPicker::Hud", false);
		newObject("TerrainPicker::Labels", FearGuiFormattedText, 8, 6, 140, $TerrainPicker::H - 6);
		newObject("TerrainPicker::Values", FearGuiFormattedText, 152, 6, $TerrainPicker::W - 156, $TerrainPicker::H - 6);
		Hud::Add("TerrainPicker::Hud", "TerrainPicker::Labels");
		Hud::Add("TerrainPicker::Hud", "TerrainPicker::Values");
	}

	// Own maps: newActionMap clears an existing map, so never reuse playMap.sae.
	newActionMap("terrainpickerToggle.sae");
	bindCommand(keyboard0, make, $TerrainPicker::KeyMod, $TerrainPicker::Key, TO, "TerrainPicker::Toggle();");
	newActionMap("terrainpicker.sae");
	bindCommand(keyboard0, make, "up", TO, "TerrainPicker::Move(-1);");
	bindCommand(keyboard0, make, "down", TO, "TerrainPicker::Move(1);");
	bindCommand(keyboard0, make, "left", TO, "TerrainPicker::Change(-1);");
	bindCommand(keyboard0, make, "right", TO, "TerrainPicker::Change(1);");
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
