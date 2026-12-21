-- Adapted 2026-12-20 from keiranross/lightbar c89b0ee. GPL-3.0. Police parts protection only.
-- Lightbar: emergency lights and siren in stages, on the game's own siren
-- button. Driving an emergency vehicle, each tap of that button moves on:
--   1st tap: lights only, siren silent
--   2nd tap: lights and siren
--   3rd tap: both off
-- To switch the lights off without the siren: tap twice quickly from lights
-- only (quick_off below), or press the off key (O on the keyboard).
-- It works with any controller or with the keyboard, because it never reads
-- the button itself: the game's own toggle does that (the keyboard reaches it
-- through vise-mnk's virtual pad).
-- Also: park mode (lights stay on, siren off while parked), an airhorn on the
-- held horn button while the lights are on, an optional auto siren that
-- follows your speed.
--
-- How (game version 1.0.2.1, traced in the game's code): a tap runs the
-- game's toggle, which sets the siren state 0 <-> 1 (lights component +0x60
-- bits 3-5). Sound is a separate "muted sirens" flag on the car's audio.
-- So:
--   * whenever your vehicle's lights are off, the car is muted ahead of
--     time (SET_VEHICLE_HAS_MUTED_SIRENS), so the game's next "on" is lights
--     only, with no blip of siren first;
--   * at the 2nd tap the game switches the lights off; this script unmutes
--     and puts them straight back on (_SET_VEHICLE_SPECIAL_LIGHTS = the same
--     state-1 switch the tap uses), now with the siren;
--   * the 3rd tap's "off" is left alone, and the car is muted again.
--
-- Other scripts: IS_VEHICLE_SIREN_ON is true in both lit stages (mute is not
-- the lights), so a script that reads it sees lights only as on. The 2nd tap's
-- off lasts until this script's next tick, and VISE ticks scripts in file-name
-- order: scripts named after this one never see it, so keep the name early.
--
-- The siren button is the horn button. In an emergency vehicle the game's
-- player code (0x03822150) runs the horn input through a tap detector: a press
-- shorter than 0.3 s is a tap (the siren toggle); held longer, the game holds
-- the lights on (state 1) and plays no horn. The horn of an emergency vehicle
-- is on the left stick instead: pushed down past 0.65 the game sets audio flag
-- 0x1E and starts the player horn (0x03822800), every frame the stick stays
-- down. The airhorn here gives that horn to the held horn button while your
-- lights are on: each tick it holds, the script tells the game the stick is
-- down for the next frame (PAD::SET_CONTROL_VALUE_NEXT_FRAME), so the game
-- plays its own emergency-vehicle horn for as long as you hold.
--
-- The siren blip: pushing the left stick up while you drive sets a sound flag
-- of its own on the car (audio flag 0x1D, while the game reads
-- INPUT_VEH_MOVE_UD below -0.65). With stick_blip off this script switches
-- that stick action off (PAD::DISABLE_CONTROL_ACTION, as the game's own
-- scripts do) on every tick you drive, so the game reads the stick as centred.
-- It can't react to a push instead: every read of a switched-off action gives
-- 0, the switch-off lasts into the next tick, and VISE ticks (22-38 a second
-- live) miss game frames. Live 2026-12-10 that let the game see every other
-- frame of a push and the blip kept restarting. A tick where the stick's
-- separate down-only action reads a push down skips the switch-off, so the
-- game still gets pushes down (its horn), except while the lights are on with
-- the airhorn: then the horn is on the horn button, and pushes down are held
-- back too, so they make no sound.
-- Every-tick switch-off still let the odd blip through live (a game frame
-- with no VISE tick). So while the up-only half reads a push, each tick also
-- calls PAD::_DEBOUNCE_CONTROL_ACTION on the stick action: the game marks the
-- stick's input as debounced (0x41CC940, bit 2 of the source +0x6C; state 3
-- on each bound value, 0x14F3840) and clears that only once the stick is back
-- at 0 (0x41CC320), so the hold lasts on frames without a tick too.
--
-- Not while the game runs: a game that was already running when this file
-- first appeared doesn't get it until its next start (one log line says so).
-- After that first start, reloads run at once as usual.

-- Settings: change a value and save the file; VISE reloads the script.
local SETTINGS = {
	-- The siren blip when you push the left stick up while driving.
	-- false: pushing the stick up does nothing to the siren.
	-- true: the game's blip, as without this script.
	stick_blip = false,

	-- The lights-only stage.
	-- true: tap once for lights only, again for the siren, again for off.
	-- false: the siren button works as in the game (lights and siren
	-- together, then off); stick_blip still applies.
	lights_only = true,

	-- Which vehicles this script handles.
	-- false: every emergency vehicle (police cars, ambulances, fire trucks).
	-- true: police vehicles only; the others keep the game's siren.
	police_only = true,

	-- Lights off without the siren, on a controller or the keyboard: from
	-- lights only, tap the siren button twice within this many seconds. The
	-- siren then waits this long after a tap before it sounds, in case a
	-- second tap follows. 0: no quick off, the siren sounds at once.
	quick_off = 0.4,

	-- A keyboard key that switches the lights (and siren) off at once, from
	-- any stage. "" for none. O is free in viDuty and in vise-mnk's default
	-- keys; pick another if your bindings use it. On foot it switches off the
	-- lights of a car you left parked (park mode).
	off_key = "O",

	-- Keep the light bar on the car. true: the emergency vehicle you drive
	-- can't have pieces broken off it in a crash (the light bar, but also
	-- bumpers and other loose pieces; the car still dents). false: the game's
	-- own breaking.
	keep_lightbar = true,

	-- Park mode, for scenes. true: when you stop with your lights on and
	-- switch the engine off, or get out and leave the car standing, the
	-- lights stay on and the siren goes quiet. Drive off and it comes back
	-- as you left it (the siren too, if it was on). false: no park mode.
	park_mode = true,

	-- The airhorn. true: while your lights are on, hold the horn button (the
	-- siren button) and the car sounds the game's own emergency-vehicle horn
	-- for as long as you hold it. A short tap still moves the siren stage on,
	-- as always. false: holding the button does what the game does.
	airhorn = true,

	-- Auto siren. true: with the siren on, it goes quiet by itself when you
	-- slow down below auto_siren_off_mph and sounds again above
	-- auto_siren_on_mph; the lights stay on. false: the siren stays as you set it.
	auto_siren = false,
	auto_siren_off_mph = 15,
	auto_siren_on_mph = 25,
}

local LOG = "lightbar: "
local EMERGENCY_CLASS = 18 -- GET_VEHICLE_CLASS: EMERGENCY
local DRIVER_SEAT = -1
local START_TICKS = 1200 -- loaded within VISE's first ticks = loaded at a game start
local RESTORE_FRAMES = 3 -- ticks to wait for the lights to come back on at the 2nd tap
local AUDIO_CHECK_FRAMES = 30 -- how often lights only checks that the siren is still silent
local PLAYER_CONTROL = 0
local INPUT_VEH_MOVE_UD = 0x8A81C00C -- left stick up/down in a vehicle: the siren reads this one
local INPUT_VEH_MOVE_UP_ONLY = 0xDEBD7EF6 -- the stick's up half alone
local INPUT_VEH_MOVE_DOWN_ONLY = 0x16D73E1D -- the stick's down half alone
local INPUT_VEH_HORN = 0x63A0D258 -- the horn: in emergency vehicles also the siren button
local STICK_PUSHED = 0.3 -- a half-axis read past this is a push
local STICK_LEAVING = 0.1 -- an up-only read past this is debounced (the game blips at 0.65)
local STICK_LINES = 3 -- log lines about the stick per load (the first pushes only)
local HORN_HELD = 0.5 -- a horn read past this is a press
local AIRHORN_AFTER = 0.35 -- seconds held before the airhorn: the game's tap ends at 0.3
local AIRHORN_STICK = 1.0 -- the stick value the airhorn sends (down: the game's horn at 0.65)
local AIRHORN_LINES = 20 -- airhorn on/off log lines per load
local PARK_STOPPED = 1.0 -- m/s: slower than this is standing still
local PARK_DRIVE = 2.5 -- m/s: faster than this with the engine on is driving off
local PARK_FIXES = 5 -- times park mode puts the lights back on before it gives up
local PARK_TAP_GAP = 0.6 -- s: lights going off this long after a horn press weren't a tap
local PARK_ENGINE_GAP = 2.0 -- s: an engine that went off within this of standing still running = switched off
local PARK_ENGINE_SETTLE = 1.0 -- s: the engine off this long with you still in the seat (getting out stops it too)
local MPH = 2.23694 -- m/s to mph

type Parked = { car: string, resume: number, fixes: number } -- a car left in park mode

local function log(m: string)
	vise.log(LOG .. m)
end

local warned: { [string]: boolean } = {}
local function call(name: string, sig: string, ...: any): (boolean, any, any, any)
	local r = table.pack(pcall(vise.native.call, name, sig, ...))
	if not r[1] then
		if not warned[name] then
			warned[name] = true
			log(name .. " failed: " .. tostring(r[2]))
		end
		return false, nil, nil, nil
	end
	return true, r[2], r[3], r[4]
end

local function setting(name: string, default: boolean): boolean
	local v = (SETTINGS :: any)[name]
	if type(v) == "boolean" then
		return v
	end
	log("setting " .. name .. " should be true or false: using " .. tostring(default))
	return default
end
local function number_setting(name: string, default: number, low: number, high: number, what: string): number
	local v = (SETTINGS :: any)[name]
	if type(v) == "number" and v >= low and v <= high then
		return v
	end
	log("setting " .. name .. " should be " .. what .. " from " .. low .. " to " .. high .. ": using " .. tostring(default))
	return default
end
local function key_setting(name: string, default: string): string
	local v = (SETTINGS :: any)[name]
	if type(v) == "string" and #v <= 16 then
		return string.upper(v)
	end
	log("setting " .. name .. " should be a key name in quotes: using " .. default)
	return default
end
local STICK_BLIP = setting("stick_blip", false)
local LIGHTS_ONLY = setting("lights_only", true)
local POLICE_ONLY = setting("police_only", false)
local QUICK_OFF = number_setting("quick_off", 0.4, 0, 3, "a number of seconds")
local OFF_KEY = key_setting("off_key", "O")
local KEEP_LIGHTBAR = setting("keep_lightbar", true)
local PARK_MODE = setting("park_mode", true)
local AIRHORN = setting("airhorn", true)
local AUTO_SIREN = setting("auto_siren", false)
local AUTO_OFF_MPH = number_setting("auto_siren_off_mph", 15, 0, 200, "a speed in mph")
local AUTO_ON_MPH = number_setting("auto_siren_on_mph", 25, 0, 200, "a speed in mph")
if AUTO_ON_MPH <= AUTO_OFF_MPH then
	log("setting auto_siren_on_mph should be more than auto_siren_off_mph: using " .. (AUTO_OFF_MPH + 10))
	AUTO_ON_MPH = AUTO_OFF_MPH + 10
end

-- Seconds, for quick_off. os.clock if VISE has it, else counted ticks at 30 a second.
local clock_ticks = 0
local function clock(): number
	local ok, t = pcall(function(): number return os.clock() end)
	if ok and type(t) == "number" then
		return t
	end
	return clock_ticks / 30
end

-- A key pressed since the last tick. Not while a VISE menu has the keys.
local function key_pressed(key: string): boolean
	if key == "" or vise.input == nil or vise.input.just_pressed == nil then
		return false
	end
	if vise.input.external_menu_open ~= nil then
		local ok_m, open = pcall(vise.input.external_menu_open)
		if ok_m and open then
			return false
		end
	end
	local ok, pressed = pcall(vise.input.just_pressed, key)
	return ok and pressed == true
end

-- Started in a game that was already running? Then wait for the next start.
local armed = vise.storage.get("armed") == true
if not armed then
	local ok, stats = pcall(vise.stats)
	local ticks = if ok and type(stats) == "table" then stats.ticks else nil
	if type(ticks) == "number" and ticks <= START_TICKS then
		armed = true
		vise.storage.set("armed", true)
	else
		log("added while the game was running (VISE tick " .. tostring(ticks) .. "): it starts at the next game start")
	end
end

if armed then
	local NAMES = { [0] = "off", [1] = "lights only", [2] = "lights and siren" }

	local car: string? = nil -- the emergency vehicle you're driving
	local me: string? = nil -- your character, this tick
	local kept: { [string]: boolean } = {} -- cars this script stopped from breaking (one log line each)
	local KEEP_EVERY = 30 -- frames between two keep_lightbar_on calls
	local keep_failed = false -- this VISE can't do it: don't ask again
	local stage = 0
	local restoring = 0 -- ticks left for the lights to come back on (2nd tap)
	local siren_at: number? = nil -- quick_off: when the 2nd tap's siren sounds, unless a tap comes first
	local frames = 0
	local emergency: { [string]: boolean } = {} -- emergency check per vehicle handle
	local emergency_count = 0

	-- Vehicles another script names as emergency vehicles, for police cars the
	-- game doesn't count as police (viDuty's white Key Lento car): event
	-- lightbar.emergency_vehicle { car = the handle as 32 hex digits }.
	local named: { [string]: boolean } = {}
	local named_count = 0
	local function to_hex(s: string): string
		return (string.gsub(s, ".", function(c: string): string
			return string.format("%02x", string.byte(c))
		end))
	end
	local ok_on, why_not = pcall(if vise.events then vise.events.on else function() end, "lightbar.emergency_vehicle", function(p: any)
		if type(p) ~= "table" or type(p.car) ~= "string" or #p.car ~= 32 then
			return
		end
		local k = string.lower(p.car)
		if not named[k] then
			if named_count >= 16 then
				named, named_count = {}, 0
			end
			named_count += 1
			named[k] = true
			emergency, emergency_count = {}, 0 -- checked again
			log("another script named an emergency vehicle: " .. k)
		end
	end)
	if not ok_on then
		log("can't hear other scripts' emergency vehicles: " .. tostring(why_not))
	end
	local stick_lines = 0
	local stick_up = false -- for the log lines: a push in progress
	local stick_down = false

	-- The horn button and the airhorn.
	local horn_since: number? = nil -- when the current press began
	local horn_lit = false -- the lights were on when it began
	local horn_seen: number? = nil -- the last tick the horn read as pressed
	local horn_works = false -- the horn read has shown a press since the load
	local airhorn_on = false
	local airhorn_ticks = 0 -- ticks of the current airhorn
	local airhorn_misses = 0 -- read-backs of the stick that didn't show the airhorn
	local airhorn_broken = false -- the game didn't take it: off until the next load
	local airhorn_lines = 0
	local airhorn_checked = false -- the read-back line is written once a load

	-- Park mode, auto siren.
	local parked: Parked? = nil
	local park_hold: string? = nil -- you ended park mode in this car: not again until it drives or starts
	local stopped_running: number? = nil -- the last time the car stood still with its engine running
	local engine_off_at: number? = nil -- when the engine went off (switched off, not died)
	local auto_quiet = false -- auto siren: the siren is quiet for the speed

	local function is_emergency_vehicle(h: string): boolean
		local known = emergency[h]
		if known ~= nil then
			return known
		end
		if emergency_count >= 64 then -- handles are reused: keep the cache small and fresh
			emergency, emergency_count = {}, 0
		end
		emergency_count += 1
		if named[to_hex(h)] then
			emergency[h] = true
			return true
		end
		local ok, law = call("VEHICLE::_IS_LAW_ENFORCEMENT_VEHICLE", "h->b", h)
		local yes = ok and law == true
		if not yes and not POLICE_ONLY then
			local ok_c, class = call("VEHICLE::GET_VEHICLE_CLASS", "h->i32", h)
			yes = ok_c and class == EMERGENCY_CLASS
		end
		emergency[h] = yes
		return yes
	end

	-- The emergency vehicle you're driving, or nil. Sets `me`.
	local function driven_emergency_vehicle(): string?
		local ok, p = call("PLAYER::PLAYER_PED_ID", "->h")
		if not ok or not vise.native.handle_valid(p) then
			me = nil
			return nil
		end
		me = p
		local ok_v, v = call("PED::GET_VEHICLE_PED_IS_USING", "h,b->h", p, false)
		if not ok_v or not vise.native.handle_valid(v) then
			return nil
		end
		local ok_d, driver = call("VEHICLE::GET_PED_IN_VEHICLE_SEAT", "h,i32->h", v, DRIVER_SEAT)
		if not ok_d or driver ~= p then
			return nil
		end
		return if is_emergency_vehicle(v) then v else nil
	end

	local function lights_on(h: string): boolean?
		local ok, on = call("VEHICLE::IS_VEHICLE_SIREN_ON", "h->b", h)
		if not ok then
			return nil
		end
		return on == true
	end

	local function sound_on(h: string): boolean
		local ok, on = call("VEHICLE::IS_VEHICLE_SIREN_AUDIO_ON", "h->b", h)
		return ok and on == true
	end

	local function mute(h: string, muted: boolean)
		call("VEHICLE::SET_VEHICLE_HAS_MUTED_SIRENS", "h,b->", h, muted)
	end

	local function special_lights(h: string, on: boolean)
		call("VEHICLE::_SET_VEHICLE_SPECIAL_LIGHTS", "h,b->", h, on)
	end

	local function speed_of(h: string): number
		local ok, s = call("ENTITY::GET_ENTITY_SPEED", "h->f32", h)
		return if ok and type(s) == "number" then s else 0
	end

	local function engine_running(h: string): boolean
		local ok, on = call("VEHICLE::GET_IS_VEHICLE_ENGINE_RUNNING", "h->b", h)
		return not ok or on == true -- unknown: count it as running (no park mode)
	end

	local function in_water(h: string): boolean
		local ok, wet = call("ENTITY::IS_ENTITY_IN_WATER", "h->b", h)
		return ok and wet == true
	end

	-- The horn button is the siren button: a tap that switched the lights off
	-- came with a press just before. With the horn read working and no press,
	-- the game (or another script) switched them off: in water, a wreck, a
	-- scene. Not a tap.
	local function switched_off_by_game(): boolean
		return horn_works and (horn_seen == nil or clock() - (horn_seen :: number) > PARK_TAP_GAP)
	end

	local function set_stage(n: number, why: string)
		stage = n
		log("stage " .. n .. ", " .. NAMES[n] .. " (" .. why .. ")")
	end

	local function stick_line(m: string)
		if stick_lines < STICK_LINES then
			stick_lines += 1
			log(m)
		end
	end

	local function airhorn_line(m: string)
		if airhorn_lines < AIRHORN_LINES then
			airhorn_lines += 1
			log(m)
		end
	end

	local function stop_airhorn(why: string)
		if airhorn_on then
			airhorn_on = false
			airhorn_line("airhorn off (" .. why .. ")")
		end
	end

	-- Park mode: the lights stay on, the siren goes quiet, until you drive off.
	local function enter_park(h: string, why: string)
		parked = { car = h, resume = stage, fixes = 0 }
		siren_at = nil
		auto_quiet = false
		restoring = 0
		mute(h, true)
		if LIGHTS_ONLY and stage == 2 then
			stage = 1
		end
		log("park mode: lights stay on, siren off (" .. why .. ")")
	end

	local function leave_park(h: string, why: string)
		local p = parked
		parked = nil
		if p == nil then
			return
		end
		if p.resume == 2 then
			mute(h, false)
			if LIGHTS_ONLY then
				set_stage(2, why)
			end
		end
		log("park mode off (" .. why .. ")")
	end

	-- Any switch to off: nothing left to resume, no auto quiet, no airhorn.
	local function now_off(h: string)
		if parked ~= nil and parked.car == h then
			parked = nil
			log("park mode off (lights off)")
		end
		if auto_quiet and not LIGHTS_ONLY then
			mute(h, false)
		end
		auto_quiet = false
		stop_airhorn("lights off")
	end

	local function read_half(action: number): number
		local ok, v = call("PAD::GET_CONTROL_NORMAL", "i32,u32->f32", PLAYER_CONTROL, action)
		return if ok and type(v) == "number" then v else 0
	end

	-- Each tick in the vehicle. With stick_blip off the stick's up/down is
	-- switched off, so the game reads it as centred, unless the down-only half
	-- reads a push down (left to the game: its horn) and the airhorn doesn't
	-- have the horn. While the airhorn sounds, the script sends the stick down
	-- instead and holds nothing back.
	local function handle_stick(h: string, lit: boolean)
		if airhorn_on then
			airhorn_ticks += 1
			-- From the 3rd tick on (an earlier switch-off can still be in the
			-- frame), the stick should read what the airhorn sent.
			if airhorn_ticks >= 3 and airhorn_ticks <= 5 then
				local ok, v = call("PAD::GET_CONTROL_NORMAL", "i32,u32->f32", PLAYER_CONTROL, INPUT_VEH_MOVE_UD)
				if ok and type(v) == "number" and v > 0.5 then
					if airhorn_ticks == 3 and not airhorn_checked then
						airhorn_checked = true
						airhorn_line(string.format("airhorn: the game reads the stick at %.2f (its horn)", v))
					end
				else
					airhorn_misses += 1
					if airhorn_misses >= 3 then
						airhorn_broken = true
						stop_airhorn("not working")
						log(string.format("airhorn: the game didn't take the horn (stick read %s): airhorn off until the next load",
							tostring(v)))
					end
				end
			end
			if airhorn_on then
				call("PAD::SET_CONTROL_VALUE_NEXT_FRAME", "i32,u32,f32->b", PLAYER_CONTROL, INPUT_VEH_MOVE_UD, AIRHORN_STICK)
				stick_up = false
				stick_down = false
				return
			end
		end
		if STICK_BLIP then
			return
		end
		local down_read = read_half(INPUT_VEH_MOVE_DOWN_ONLY)
		-- With the lights on and the airhorn, the horn is on the horn button:
		-- pushes down are held back too.
		local hold_down = AIRHORN and not airhorn_broken and lit
		-- Positive only: a read that went negative for a push up must not let it through.
		local down = down_read > STICK_PUSHED
		if not down or hold_down then
			call("PAD::DISABLE_CONTROL_ACTION", "i32,u32,b->", PLAYER_CONTROL, INPUT_VEH_MOVE_UD, false)
		end
		if down and not stick_down then
			if hold_down then
				stick_line(string.format("stick down (down-only read %.2f): held back, lights on (horn on the horn button)", down_read))
			else
				stick_line(string.format("stick down (down-only read %.2f): let through to the game", down_read))
			end
		end
		stick_down = down
		-- The up half: debounced as soon as it leaves the centre, so the game
		-- holds it at 0 until the stick is let go, ticks or no ticks. A held-back
		-- push down the same way.
		local up_read = read_half(INPUT_VEH_MOVE_UP_ONLY)
		local leaving = up_read > STICK_LEAVING or (hold_down and down_read > STICK_LEAVING)
		if leaving then
			call("PAD::_DEBOUNCE_CONTROL_ACTION", "i32,u32->", PLAYER_CONTROL, INPUT_VEH_MOVE_UD)
		end
		local up = up_read > STICK_PUSHED
		if up and not stick_up then
			stick_line(string.format("stick up (up-only read %.2f): held back from the siren", up_read))
		end
		stick_up = up
	end

	-- Each tick in the vehicle: the horn button, for the airhorn (and for park
	-- mode, to tell a tap from the game switching the lights off).
	local function read_horn(lit: boolean)
		if not AIRHORN and not PARK_MODE and not LIGHTS_ONLY then
			return
		end
		local ok, v = call("PAD::GET_CONTROL_NORMAL", "i32,u32->f32", PLAYER_CONTROL, INPUT_VEH_HORN)
		local held = ok and type(v) == "number" and v > HORN_HELD
		local t = clock()
		if held then
			horn_seen = t
			horn_works = true
			if horn_since == nil then
				horn_since = t
				horn_lit = lit
			end
			if AIRHORN and not airhorn_on and not airhorn_broken and horn_lit and lit
				and t - (horn_since :: number) >= AIRHORN_AFTER then
				airhorn_on = true
				airhorn_ticks = 0
				airhorn_misses = 0
				airhorn_line("airhorn on (horn held, lights on)")
			end
		else
			horn_since = nil
			stop_airhorn("horn let go")
		end
	end

	-- The light bar is a part fitted to the car, with breaking of its own. The
	-- game's switches for that (SET_DISABLE_BREAKING and the rest) are for
	-- objects only; VISE::_SET_ENTITY_CAN_BREAK sets them on a car and on every
	-- part fitted to it. It stays set after you get out, so the bar doesn't
	-- drop later. Called again as you drive: a part can be fitted later.
	local function keep_lightbar_on(h: string)
		if not KEEP_LIGHTBAR or keep_failed then
			return
		end
		local ok, set = call("VISE::_SET_ENTITY_CAN_BREAK", "h,b->i32", h, false)
		keep_failed = not ok
		if ok and type(set) == "number" and set > 0 and not kept[h] then
			kept[h] = true
			log("light bar kept on: this car and its " .. (set - 1) .. " fitted parts can't break")
		end
	end

	local function get_in(h: string)
		car = h
		restoring = 0
		siren_at = nil
		auto_quiet = false
		horn_since = nil
		keep_lightbar_on(h)
		local on = lights_on(h)
		if parked ~= nil and parked.car ~= h then
			parked = nil -- a different car: that one's park mode is over
		end
		if park_hold ~= h then
			park_hold = nil
		end
		if not LIGHTS_ONLY then
			-- The game's own siren: undo a mute from an earlier load (not while parked).
			if parked == nil then
				mute(h, false)
			end
			stage = if on == true then 2 else 0
		elseif on == true then
			stage = if sound_on(h) then 2 else 1
		else
			stage = 0
			mute(h, true) -- the next tap is lights only
		end
		local p = if parked ~= nil then " (parked: drive off for " .. NAMES[parked.resume] .. ")" else ""
		log("driving an emergency vehicle: " .. NAMES[stage] .. p)
	end

	local function get_out(h: string)
		stop_airhorn("out of the vehicle")
		local valid = vise.native.handle_valid(h)
		-- Got out and left it standing with the lights on: park mode.
		if PARK_MODE and valid and stage ~= 0 and parked == nil and park_hold ~= h and speed_of(h) < PARK_STOPPED
			and not in_water(h) then
			enter_park(h, "you got out")
		end
		-- Lights off: the car gets its siren back for whoever drives it next.
		-- Lights only stays muted, as you left it.
		if LIGHTS_ONLY and valid and stage == 0 then
			mute(h, false)
		end
		stick_up = false
		stick_down = false
		horn_since = nil
		stopped_running = nil
		engine_off_at = nil
		car = nil
		restoring = 0
		siren_at = nil
		auto_quiet = false
		log("out of the emergency vehicle: " .. NAMES[stage])
	end

	-- Each tick while you're not in the car you left parked: keep its lights on.
	local function parked_tick(now: string?)
		local p = parked
		if p == nil or p.car == now then
			return
		end
		local h = p.car
		if not vise.native.handle_valid(h) then
			parked = nil
			return
		end
		if now == nil and key_pressed(OFF_KEY) then
			special_lights(h, false)
			if LIGHTS_ONLY then
				mute(h, false) -- off: its siren back for whoever drives it next
			end
			parked = nil
			log("park mode off, lights off (" .. OFF_KEY .. " key, on foot)")
			return
		end
		local on = lights_on(h)
		if on == false then
			if p.fixes >= PARK_FIXES then
				parked = nil
				log("park mode: the game keeps switching the lights off: left off")
				return
			end
			p.fixes += 1
			mute(h, true)
			special_lights(h, true)
			log("park mode: the lights went off while parked: back on")
		elseif frames % AUDIO_CHECK_FRAMES == 0 then
			if speed_of(h) > PARK_DRIVE then
				parked = nil
				log("park mode off (someone drove the car away)")
			elseif in_water(h) then
				parked = nil
				log("park mode off (the car is in water)")
			elseif sound_on(h) then
				mute(h, true)
			end
		end
	end

	-- Each tick in the vehicle, before the stages: park mode on and off.
	-- Returns true when this tick is done.
	local function park_drive(h: string, on: boolean, speed: number): boolean
		if not PARK_MODE then
			return false
		end
		if parked == nil then
			if park_hold == h then
				-- You ended park mode here: it waits until the car drives or the engine starts.
				if speed > PARK_STOPPED or (speed < PARK_STOPPED and engine_running(h)) then
					park_hold = nil
				end
			elseif on and stage ~= 0 and speed < PARK_STOPPED then
				-- Only an engine switched off while the car stood still with it
				-- running: not one that died in a crash or in water. And only once
				-- it has stayed off a second with you still in the seat: getting
				-- out stops the engine too, and that's "you got out".
				local t = clock()
				if engine_running(h) then
					stopped_running = t
					engine_off_at = nil
				elseif engine_off_at == nil then
					if stopped_running ~= nil and t - (stopped_running :: number) <= PARK_ENGINE_GAP then
						engine_off_at = t
					end
					stopped_running = nil
				elseif t - (engine_off_at :: number) >= PARK_ENGINE_SETTLE then
					engine_off_at = nil
					if not in_water(h) then
						enter_park(h, "engine off")
						return true
					end
				end
			else
				stopped_running = nil
				engine_off_at = nil
			end
		elseif parked.car == h then
			if speed > PARK_DRIVE and engine_running(h) then
				leave_park(h, "driving off")
				return true
			elseif frames % AUDIO_CHECK_FRAMES == 0 and in_water(h) then
				parked = nil
				log("park mode off (the car is in water)")
			end
		end
		return false
	end

	-- Auto siren in the lights and siren stage, once its sound is due.
	local function auto_siren(h: string, speed: number)
		if not AUTO_SIREN or (parked ~= nil and parked.car == h) then
			return
		end
		local mph = speed * MPH
		if not auto_quiet and mph < AUTO_OFF_MPH then
			auto_quiet = true
			mute(h, true)
			log(string.format("auto siren: quiet at %d mph (lights stay on)", math.floor(mph)))
		elseif auto_quiet and mph > AUTO_ON_MPH then
			auto_quiet = false
			mute(h, false)
			log(string.format("auto siren: sounding again at %d mph", math.floor(mph)))
		end
	end

	-- The stage machine for the car you drive.
	local function drive(now: string, h: string?)
		if h == nil then
			get_in(now)
			return
		end
		if frames % KEEP_EVERY == 0 then
			keep_lightbar_on(h)
		end
		local on = lights_on(h)
		if on == nil then
			return
		end
		if key_pressed(OFF_KEY) then
			if on or stage ~= 0 then
				special_lights(h, false)
				if LIGHTS_ONLY then
					mute(h, true) -- the next tap is lights only again
				end
				restoring = 0
				siren_at = nil
				now_off(h)
				set_stage(0, "off key")
			end
			return
		end
		local speed = if PARK_MODE or AUTO_SIREN then speed_of(h) else 0
		if park_drive(h, on, speed) then
			return
		end
		if not LIGHTS_ONLY then
			local s = if on then 2 else 0
			if s ~= stage then
				if s == 0 then
					now_off(h)
				elseif parked ~= nil then
					parked = nil -- the siren button: you took over
					park_hold = h
					log("park mode off (siren button)")
				end
				set_stage(s, "siren button")
			end
			if stage == 2 then
				auto_siren(h, speed)
			end
			return
		end
		if restoring > 0 then
			if on then
				restoring = 0
			else
				restoring -= 1
				if restoring == 0 then
					mute(h, true)
					siren_at = nil
					now_off(h)
					set_stage(0, "the lights didn't come back on")
				end
			end
			return
		end
		local p = parked
		if p ~= nil and p.car == h and not on and stage ~= 0 and switched_off_by_game() then
			-- Parked, the lights went off and the horn button wasn't touched:
			-- the game did it (engine off), not a tap. Back on.
			if p.fixes >= PARK_FIXES then
				parked = nil
				log("park mode: the game keeps switching the lights off: left off")
			else
				p.fixes += 1
				mute(h, true)
				special_lights(h, true)
				log("park mode: the lights went off while parked: back on")
				return
			end
		end
		if stage ~= 0 and not on and switched_off_by_game() then
			-- Off without a press of the siren button: the game did it (in water,
			-- a wreck, a scene) or another script. Off it is; no tap counted.
			siren_at = nil
			mute(h, true)
			now_off(h)
			set_stage(0, "the game switched the lights off, no siren button press")
			return
		end
		if stage == 0 then
			if on then
				-- 1st tap. Muted already; muting again costs nothing.
				mute(h, true)
				set_stage(1, "tap 1")
			end
		elseif stage == 1 then
			if not on then
				-- 2nd tap: the game switched the lights off. Sound first, then
				-- the lights back on with it (the game's own scripts unmute
				-- before they set a siren state). With quick_off the lights come
				-- back still muted, and the sound waits for a possible 3rd tap.
				if parked ~= nil then
					parked = nil
					park_hold = h
					log("park mode off (siren button)")
				end
				auto_quiet = false
				if QUICK_OFF > 0 then
					siren_at = clock() + QUICK_OFF
				elseif AUTO_SIREN and speed * MPH < AUTO_OFF_MPH then
					auto_quiet = true -- slow: auto siren keeps it quiet
				else
					mute(h, false)
				end
				special_lights(h, true)
				-- Back on already? Then a tap from the next tick on is a tap,
				-- not the lights still coming back.
				restoring = if lights_on(h) == true then 0 else RESTORE_FRAMES
				set_stage(2, "tap 2")
			elseif frames % AUDIO_CHECK_FRAMES == 0 and sound_on(h) then
				mute(h, true)
				log("lights only had its siren sound back: muted again")
			end
		elseif not on then
			-- 3rd tap (or anything else that switched them off). A tap before
			-- the siren sounded is a quick double tap: off, never a siren.
			local quick = siren_at ~= nil
			siren_at = nil
			mute(h, true)
			now_off(h)
			set_stage(0, if quick then "quick double tap, no siren" else "tap 3")
		elseif siren_at ~= nil then
			if clock() >= siren_at then
				siren_at = nil
				if AUTO_SIREN and speed * MPH < AUTO_OFF_MPH then
					auto_quiet = true
					log(string.format("auto siren: quiet at %d mph (lights stay on)", math.floor(speed * MPH)))
				else
					mute(h, false)
					log("siren on")
				end
			end
		else
			auto_siren(h, speed)
		end
	end

    -- Keep the OEM parts guard only. PatrolLights owns the signal pattern, horn and sirens.
    vise.on_tick(function()
        frames+=1
        if frames%KEEP_EVERY==0 and vise.native.available() then
            local h=driven_emergency_vehicle()
            if h then keep_lightbar_on(h) end
        end
    end)
    log("Patrol Extras: protecting police light bars. Sirens remain with PatrolLights.")
end

