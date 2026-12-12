// UiKit: widget runtime embedded in every generated SWF (compiled to ActionScript 2 by HtmlToSwf).
// Written in the script subset the compiler accepts: no switch, no for..in, no classes.
// The converter appends calls to UiKit_Register / UiKit_Hide / UiKit_Spacing generated from the HTML.

var UiKit_Widgets = {};      // id -> widget object
var UiKit_List = [];         // registration order
var UiKit_Tickers = [];      // widgets with per-frame work
var UiKit_Radios = {};       // group name -> array of radio widgets

// ------------------------------------------------------------------------------------------------ helpers

function UiKit_Clip(path)
{
	if (path == undefined || path == "") return _root;
	var parts = String(path).split(".");
	var c = _root;
	for (var i = 0; i < parts.length; i++)
	{
		c = c[parts[i]];
		if (c == undefined) return undefined;
	}
	return c;
}

function UiKit_Num(v, def)
{
	if (v == undefined || v == "") return def;
	var n = Number(v);
	if (isNaN(n)) return def;
	return n;
}

function UiKit_Emit(w, value)
{
	// Every widget raises the generic event; widgets with data-event also raise their own one.
	flash.external.ExternalInterface.call("OnWidget", w.id, String(value));
	if (w.event != undefined && w.event != "")
		flash.external.ExternalInterface.call(w.event, w.id, value);
}

function UiKit_ShowVariant(clip, names, index)
{
	if (clip == undefined) return;
	for (var i = 0; i < names.length; i++)
	{
		var v = clip[names[i]];
		if (v != undefined) v._visible = (i == index);
	}
	// A missing variant falls back to the first one.
	if (clip[names[index]] == undefined && clip[names[0]] != undefined) clip[names[0]]._visible = true;
}

function UiKit_Round(v, decimals)
{
	var k = Math.pow(10, decimals);
	return Math.round(v * k) / k;
}

function UiKit_Format(w, v)
{
	var text = String(UiKit_Round(v, w.decimals));
	if (w.decimals > 0 && text.indexOf(".") < 0)
	{
		text = text + ".";
		for (var i = 0; i < w.decimals; i++) text = text + "0";
	}
	var f = w.format;
	if (f == undefined || f == "") return text;
	var at = f.indexOf("{v}");
	if (at < 0) return f;
	return f.substr(0, at) + text + f.substr(at + 3);
}

function UiKit_SetText(clip, text)
{
	if (clip == undefined) return;
	clip.text = text;
	if (clip.UiKit_Format != undefined) clip.setTextFormat(clip.UiKit_Format);
}

function UiKit_Quantize(w, v)
{
	if (v < w.min) v = w.min;
	if (v > w.max) v = w.max;
	if (w.step > 0) v = w.min + Math.round((v - w.min) / w.step) * w.step;
	if (v > w.max) v = w.max;
	return UiKit_Round(v, 6);
}

function UiKit_Fraction(w)
{
	if (w.max == w.min) return 0;
	return (w.value - w.min) / (w.max - w.min);
}

// Transparent rectangle that receives mouse events for a widget whose children are interactive too.
function UiKit_HitArea(w)
{
	var hit = w.clip.createEmptyMovieClip("UiKit_hit", w.clip.getNextHighestDepth());
	hit.beginFill(0x000000, 0);
	hit.moveTo(0, 0);
	hit.lineTo(w.w, 0);
	hit.lineTo(w.w, w.h);
	hit.lineTo(0, w.h);
	hit.lineTo(0, 0);
	hit.endFill();
	return hit;
}

// Clickable part with st0/st1/st2 variants (normal, hover, pressed).
function UiKit_Pressable(w, clip, action)
{
	if (clip == undefined) return;
	var names = ["st0", "st1", "st2"];
	UiKit_ShowVariant(clip, names, 0);
	clip.onRollOver = function() { if (w.enabled) UiKit_ShowVariant(clip, names, 1); };
	clip.onRollOut = function() { UiKit_ShowVariant(clip, names, 0); };
	clip.onDragOut = function() { UiKit_ShowVariant(clip, names, 0); };
	clip.onPress = function() { if (w.enabled) UiKit_ShowVariant(clip, names, 2); };
	clip.onReleaseOutside = function() { UiKit_ShowVariant(clip, names, 0); };
	clip.onRelease = function()
	{
		UiKit_ShowVariant(clip, names, 1);
		if (w.enabled) action();
	};
}

// Drawing of a ring segment (used by the curved progress widget).
function UiKit_ArcPoint(cx, cy, r, deg)
{
	var a = (deg - 90) * Math.PI / 180;
	return { x: cx + Math.cos(a) * r, y: cy + Math.sin(a) * r };
}

function UiKit_ArcTo(clip, cx, cy, r, from, sweep)
{
	var steps = Math.ceil(Math.abs(sweep) / 45);
	if (steps < 1) steps = 1;
	var step = sweep / steps;
	for (var i = 1; i <= steps; i++)
	{
		var mid = from + step * (i - 0.5);
		var end = from + step * i;
		var cr = r / Math.cos(step / 2 * Math.PI / 180);
		var c = UiKit_ArcPoint(cx, cy, cr, mid);
		var p = UiKit_ArcPoint(cx, cy, r, end);
		clip.curveTo(c.x, c.y, p.x, p.y);
	}
}

function UiKit_DrawRing(w)
{
	var arc = w.clip.arc;
	if (arc == undefined) return;
	arc.clear();
	var sweep = w.sweep * UiKit_Fraction(w);
	if (Math.abs(sweep) < 0.05) return;
	var rOut = w.r;
	var rIn = w.r - w.thickness;
	var p0 = UiKit_ArcPoint(w.cx, w.cy, rOut, w.start);
	arc.beginFill(w.rgb, w.alpha);
	arc.moveTo(p0.x, p0.y);
	UiKit_ArcTo(arc, w.cx, w.cy, rOut, w.start, sweep);
	var p1 = UiKit_ArcPoint(w.cx, w.cy, rIn, w.start + sweep);
	arc.lineTo(p1.x, p1.y);
	UiKit_ArcTo(arc, w.cx, w.cy, rIn, w.start + sweep, -sweep);
	arc.lineTo(p0.x, p0.y);
	arc.endFill();
	if (w.cap && w.thickness > 0)
	{
		// Rounded ends.
		var half = w.thickness / 2;
		var mid = w.r - half;
		UiKit_Dot(arc, UiKit_ArcPoint(w.cx, w.cy, mid, w.start), half, w.rgb, w.alpha);
		UiKit_Dot(arc, UiKit_ArcPoint(w.cx, w.cy, mid, w.start + sweep), half, w.rgb, w.alpha);
	}
}

function UiKit_Dot(clip, p, r, rgb, alpha)
{
	clip.beginFill(rgb, alpha);
	clip.moveTo(p.x + r, p.y);
	UiKit_ArcTo(clip, p.x, p.y, r, 90, 360);
	clip.endFill();
}

// ------------------------------------------------------------------------------------------------ value display

function UiKit_Refresh(w)
{
	var k = w.kind;
	var c = w.clip;
	var t = UiKit_Fraction(w);
	if (k == "slider" || k == "progress")
	{
		if (c.fill != undefined)
		{
			if (w.vertical) c.fill._yscale = t * 100;
			else c.fill._xscale = t * 100;
		}
		if (c.thumb != undefined)
		{
			if (w.vertical) c.thumb._y = w.t0 - t * w.tlen;
			else c.thumb._x = w.t0 + t * w.tlen;
		}
		UiKit_SetText(c.val, UiKit_Format(w, w.value));
	}
	else if (k == "knob")
	{
		if (c.pointer != undefined) c.pointer._rotation = w.start + t * w.sweep;
		UiKit_SetText(c.val, UiKit_Format(w, w.value));
	}
	else if (k == "ring")
	{
		UiKit_DrawRing(w);
		UiKit_SetText(c.val, UiKit_Format(w, w.value));
	}
	else if (k == "stepper")
	{
		UiKit_SetText(c.val, UiKit_Format(w, w.value));
		if (c.dec != undefined) c.dec._alpha = (w.value <= w.min && !w.wrap) ? 40 : 100;
		if (c.inc != undefined) c.inc._alpha = (w.value >= w.max && !w.wrap) ? 40 : 100;
	}
	else if (k == "cycler" || k == "dropdown")
	{
		UiKit_SetText(c.val, w.options[w.value] == undefined ? "" : w.options[w.value]);
		if (k == "dropdown")
		{
			for (var i = 0; i < w.count; i++)
			{
				var o = c.list["o" + i];
				if (o != undefined) o._alpha = (i == w.value) ? 100 : 85;
			}
		}
	}
	else if (k == "toggle" || k == "checkbox" || k == "radio")
	{
		var hover = w.hover ? 1 : 0;
		UiKit_ShowVariant(c, ["u0", "u1", "c0", "c1"], (w.value ? 2 : 0) + hover);
	}
	else if (k == "tabs")
	{
		for (var j = 0; j < w.count; j++)
		{
			var tab = c["t" + j];
			var h = (tab != undefined && tab.UiKit_hover) ? 1 : 0;
			UiKit_ShowVariant(tab, ["u0", "u1", "c0", "c1"], (j == w.value ? 2 : 0) + h);
			var page = UiKit_Clip(w.pages[j]);
			if (page != undefined && w.pages[j] != "") page._visible = (j == w.value);
		}
	}
	else if (k == "pips")
	{
		for (var p = 0; p < w.count; p++)
		{
			var pip = c["pip" + p];
			if (pip != undefined) pip._alpha = (p < w.value) ? 100 : w.dim;
		}
	}
}

function UiKit_Change(w, v, emit)
{
	var k = w.kind;
	if (k == "toggle" || k == "checkbox" || k == "radio") v = (v == true || v == 1 || v == "1" || v == "true") ? 1 : 0;
	else if (k == "cycler" || k == "dropdown" || k == "tabs")
	{
		v = Math.round(UiKit_Num(v, 0));
		if (v < 0) v = 0;
		if (v > w.count - 1) v = w.count - 1;
	}
	else if (k == "pips") v = Math.max(0, Math.min(w.count, Math.round(UiKit_Num(v, 0))));
	else v = UiKit_Quantize(w, UiKit_Num(v, w.min));
	var changed = (v != w.value);
	w.value = v;
	if (k == "radio" && v == 1)
	{
		var group = UiKit_Radios[w.group];
		for (var i = 0; i < group.length; i++)
		{
			if (group[i] != w && group[i].value == 1)
			{
				group[i].value = 0;
				UiKit_Refresh(group[i]);
			}
		}
	}
	UiKit_Refresh(w);
	if (emit && changed) UiKit_Emit(w, UiKit_EventValue(w));
}

function UiKit_EventValue(w)
{
	if (w.kind == "dropdown" || w.kind == "cycler") return w.values[w.value];
	if (w.kind == "tabs") return w.tabIds[w.value];
	return w.value;
}

// ------------------------------------------------------------------------------------------------ behaviours

function UiKit_SetupButton(w)
{
	UiKit_Pressable(w, w.clip, function() { UiKit_Emit(w, 1); });
}

function UiKit_SetupCheck(w)
{
	var c = w.clip;
	c.onRollOver = function() { w.hover = true; UiKit_Refresh(w); };
	c.onRollOut = function() { w.hover = false; UiKit_Refresh(w); };
	c.onReleaseOutside = c.onRollOut;
	c.onRelease = function()
	{
		if (!w.enabled) return;
		if (w.kind == "radio") UiKit_Change(w, 1, true);
		else UiKit_Change(w, w.value ? 0 : 1, true);
	};
}

function UiKit_SliderFromMouse(w)
{
	var c = w.clip;
	var t;
	if (w.vertical) t = (w.t0 - c._ymouse) / w.tlen;
	else t = (c._xmouse - w.t0) / w.tlen;
	if (t < 0) t = 0;
	if (t > 1) t = 1;
	UiKit_Change(w, w.min + t * (w.max - w.min), true);
}

function UiKit_SetupSlider(w)
{
	var c = w.clip;
	c.onPress = function()
	{
		if (!w.enabled) return;
		w.dragging = true;
		UiKit_SliderFromMouse(w);
	};
	c.onMouseMove = function() { if (w.dragging) UiKit_SliderFromMouse(w); };
	c.onRelease = function() { w.dragging = false; };
	c.onReleaseOutside = c.onRelease;
}

function UiKit_SetupKnob(w)
{
	var c = w.clip;
	c.onPress = function()
	{
		if (!w.enabled) return;
		w.dragging = true;
		w.dragY = c._ymouse;
		w.dragValue = w.value;
	};
	c.onMouseMove = function()
	{
		if (!w.dragging) return;
		// Dragging up raises the value; 200 px cover the whole range.
		UiKit_Change(w, w.dragValue + (w.dragY - c._ymouse) / 200 * (w.max - w.min), true);
	};
	c.onRelease = function() { w.dragging = false; };
	c.onReleaseOutside = c.onRelease;
}

function UiKit_SetupStepper(w)
{
	var c = w.clip;
	var step = w.step > 0 ? w.step : 1;
	UiKit_Pressable(w, c.dec, function()
	{
		var v = w.value - step;
		if (v < w.min) v = w.wrap ? w.max : w.min;
		UiKit_Change(w, v, true);
	});
	UiKit_Pressable(w, c.inc, function()
	{
		var v = w.value + step;
		if (v > w.max) v = w.wrap ? w.min : w.max;
		UiKit_Change(w, v, true);
	});
}

function UiKit_SetupCycler(w)
{
	var c = w.clip;
	UiKit_Pressable(w, c.prev, function() { UiKit_Change(w, (w.value + w.count - 1) % w.count, true); });
	UiKit_Pressable(w, c.next, function() { UiKit_Change(w, (w.value + 1) % w.count, true); });
}

function UiKit_BindOption(w, index)
{
	UiKit_Pressable(w, w.clip.list["o" + index], function()
	{
		w.clip.list._visible = false;
		UiKit_Change(w, index, true);
	});
}

function UiKit_SetupDropdown(w)
{
	var c = w.clip;
	var hit = UiKit_HitArea(w);
	if (c.list != undefined)
	{
		c.list.swapDepths(c.getNextHighestDepth());
		c.list._visible = false;
	}
	hit.onRelease = function()
	{
		if (!w.enabled || c.list == undefined) return;
		c.list._visible = !c.list._visible;
	};
	for (var i = 0; i < w.count; i++) UiKit_BindOption(w, i);
}

function UiKit_BindTab(w, index)
{
	var tab = w.clip["t" + index];
	if (tab == undefined) return;
	tab.onRollOver = function() { tab.UiKit_hover = true; UiKit_Refresh(w); };
	tab.onRollOut = function() { tab.UiKit_hover = false; UiKit_Refresh(w); };
	tab.onReleaseOutside = tab.onRollOut;
	tab.onRelease = function() { if (w.enabled) UiKit_Change(w, index, true); };
}

function UiKit_SetupTabs(w)
{
	for (var i = 0; i < w.count; i++) UiKit_BindTab(w, i);
}

// Loop animation for progress bars and rings: value runs from min to max in 'loop' seconds, then restarts.
function UiKit_TickLoop(w, now)
{
	if (w.loop <= 0 || w.paused) return;
	if (w.loopStart == undefined) w.loopStart = now;
	var t = ((now - w.loopStart) / 1000) / w.loop;
	if (t >= 1)
	{
		w.loopStart = now;
		t = 0;
		UiKit_Emit(w, "loop");
	}
	w.value = w.min + t * (w.max - w.min);
	UiKit_Refresh(w);
}

function UiKit_TickElement(w, now)
{
	var c = w.clip;
	var s = now / 1000;
	if (w.animate == "spin") c._rotation = (s * w.speed * 360) % 360;
	else if (w.animate == "pulse") c._alpha = 65 + 35 * Math.sin(s * w.speed * Math.PI * 2);
	else if (w.animate == "blink") c._visible = (Math.floor(s * w.speed * 2) % 2) == 0;
	else if (w.animate == "bob") c._y = w.baseY + Math.sin(s * w.speed * Math.PI * 2) * 4;
	else if (w.animate == "breathe")
	{
		var k = 100 + 4 * Math.sin(s * w.speed * Math.PI * 2);
		c._xscale = k;
		c._yscale = k;
	}
}

function UiKit_Tick()
{
	var now = getTimer();
	for (var i = 0; i < UiKit_Tickers.length; i++)
	{
		var w = UiKit_Tickers[i];
		if (w.kind == "element") UiKit_TickElement(w, now);
		else UiKit_TickLoop(w, now);
	}
}

// ------------------------------------------------------------------------------------------------ registration

function UiKit_Register(o)
{
	var w = o;
	w.clip = UiKit_Clip(o.path);
	if (w.clip == undefined) return;
	w.enabled = true;
	w.hover = false;
	w.min = UiKit_Num(o.min, 0);
	w.max = UiKit_Num(o.max, w.kind == "progress" || w.kind == "ring" ? 100 : (w.kind == "pips" ? UiKit_Num(o.count, 5) : 100));
	w.step = UiKit_Num(o.step, 0);
	w.decimals = UiKit_Num(o.decimals, 0);
	w.vertical = (o.orient == "vertical");
	w.wrap = (o.wrap == "1" || o.wrap == "true");
	w.t0 = UiKit_Num(o.t0, 0);
	w.tlen = UiKit_Num(o.tlen, 1);
	w.w = UiKit_Num(o.w, 0);
	w.h = UiKit_Num(o.h, 0);
	w.count = UiKit_Num(o.count, 0);
	w.cx = UiKit_Num(o.cx, 0);
	w.cy = UiKit_Num(o.cy, 0);
	w.r = UiKit_Num(o.r, 0);
	w.thickness = UiKit_Num(o.thickness, 8);
	w.rgb = UiKit_Num(o.rgb, 0xffffff);
	w.alpha = UiKit_Num(o.alpha, 100);
	w.cap = (o.cap == "round");
	w.loop = UiKit_Num(o.loop, 0);
	w.dim = UiKit_Num(o.dim, 25);
	w.speed = UiKit_Num(o.speed, 1);
	if (w.kind == "knob")
	{
		w.start = UiKit_Num(o.start, -135);
		w.sweep = UiKit_Num(o.sweep, 270);
	}
	else
	{
		w.start = UiKit_Num(o.start, 0);
		w.sweep = UiKit_Num(o.sweep, 360);
	}
	w.options = (o.options == undefined || o.options == "") ? [] : String(o.options).split("|");
	w.values = (o.values == undefined || o.values == "") ? w.options : String(o.values).split("|");
	if (w.kind == "cycler") w.count = w.options.length;
	if (w.kind == "tabs")
	{
		w.pages = (o.pagePaths == undefined) ? [] : String(o.pagePaths).split("|");
		w.tabIds = (o.pages == undefined) ? [] : String(o.pages).split("|");
	}
	UiKit_Widgets[w.id] = w;
	UiKit_List.push(w);

	var k = w.kind;
	var initial = o.value;
	if (k == "cycler" || k == "dropdown")
	{
		// The initial value may be given as an option value or as an index.
		var found = -1;
		for (var i = 0; i < w.values.length; i++) if (w.values[i] == initial) found = i;
		initial = found >= 0 ? found : UiKit_Num(initial, 0);
	}
	if (k == "radio")
	{
		if (UiKit_Radios[w.group] == undefined) UiKit_Radios[w.group] = [];
		UiKit_Radios[w.group].push(w);
	}
	if (k == "element")
	{
		w.baseY = w.clip._y;
		if (w.animate != undefined && w.animate != "") UiKit_Tickers.push(w);
		return;
	}
	if (k == "text") return;
	w.value = undefined;
	if (k == "button") UiKit_SetupButton(w);
	else if (k == "toggle" || k == "checkbox" || k == "radio") UiKit_SetupCheck(w);
	else if (k == "slider") UiKit_SetupSlider(w);
	else if (k == "knob") UiKit_SetupKnob(w);
	else if (k == "stepper") UiKit_SetupStepper(w);
	else if (k == "cycler") UiKit_SetupCycler(w);
	else if (k == "dropdown") UiKit_SetupDropdown(w);
	else if (k == "tabs") UiKit_SetupTabs(w);
	if ((k == "progress" || k == "ring") && w.loop > 0) UiKit_Tickers.push(w);
	if (k != "button") UiKit_Change(w, initial == undefined ? w.min : initial, false);
}

function UiKit_Hide(path)
{
	var c = UiKit_Clip(path);
	if (c != undefined) c._visible = false;
}

function UiKit_Spacing(path, spacing)
{
	var c = UiKit_Clip(path);
	if (c == undefined) return;
	var tf = c.getTextFormat();
	tf.letterSpacing = spacing;
	c.UiKit_Format = tf;
	c.setTextFormat(tf);
	c.setNewTextFormat(tf);
}

function UiKit_Start()
{
	_root.onEnterFrame = function() { UiKit_Tick(); };
	flash.external.ExternalInterface.call("OnUiReady", _root.UiKit_Name);
}

// ------------------------------------------------------------------------------------------------ engine API
// These root functions are declared in the UIElement XML, so C++, Lua and Flow Graph can call them.

function SetValue(id, value)
{
	var w = UiKit_Widgets[id];
	if (w == undefined) return;
	if (w.kind == "text") { UiKit_SetText(w.clip, String(value)); return; }
	if ((w.kind == "dropdown" || w.kind == "cycler") && isNaN(Number(value)))
	{
		for (var i = 0; i < w.values.length; i++) if (w.values[i] == value) value = i;
	}
	if (w.kind == "tabs" && isNaN(Number(value)))
	{
		for (var j = 0; j < w.tabIds.length; j++) if (w.tabIds[j] == value) value = j;
	}
	w.loopStart = undefined;
	UiKit_Change(w, value, false);
}

function SetText(id, text)
{
	var w = UiKit_Widgets[id];
	if (w == undefined) return;
	if (w.kind == "text") UiKit_SetText(w.clip, String(text));
	else UiKit_SetText(w.clip.val, String(text));
}

function SetVisible(id, visible)
{
	var w = UiKit_Widgets[id];
	if (w == undefined) return;
	w.clip._visible = (visible == true || visible == 1 || visible == "1" || visible == "true");
}

function SetEnabled(id, enabled)
{
	var w = UiKit_Widgets[id];
	if (w == undefined) return;
	w.enabled = (enabled == true || enabled == 1 || enabled == "1" || enabled == "true");
	w.clip._alpha = w.enabled ? 100 : 40;
}

function SetOptions(id, options)
{
	var w = UiKit_Widgets[id];
	if (w == undefined || (w.kind != "cycler" && w.kind != "dropdown")) return;
	w.options = String(options).split("|");
	w.values = w.options;
	if (w.kind == "cycler") w.count = w.options.length;
	else
	{
		// Dropdown rows are drawn at conversion time: only the existing rows can be relabelled.
		for (var i = 0; i < w.count; i++)
		{
			var o = w.clip.list["o" + i];
			if (o != undefined) o._visible = (i < w.options.length);
		}
	}
	UiKit_Change(w, 0, false);
}

function SetPaused(id, paused)
{
	var w = UiKit_Widgets[id];
	if (w == undefined) return;
	w.paused = (paused == true || paused == 1 || paused == "1" || paused == "true");
	if (!w.paused) w.loopStart = undefined;
}

function Call(name, a, b, c)
{
	var f = _root[name];
	if (typeof f == "function") return f(a, b, c);
	return undefined;
}
