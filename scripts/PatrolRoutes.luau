-- Patrol Routes. Menu only. CaseDispatch uses slot 3 and player waypoints use 0.
local nav = require("world_nav")
local bridge = require("menu_bridge").new()
local page = bridge:add_menu("patrol_routes", "Patrol Routes", "Choose a circuit. Pass within 40 m of each stop to check in.")
local tracker = nav.BlipTracker.new()
local SLOT, CASE = 4, 3

-- Key Lento motor pool approach from Florinida FR-station.ini, local roads
-- from CaseDispatch, and three station locations from viDuty's booking list.
local points = {
    hq = {"Key Lento station", -2749.557, -6235.724, 3.661},
    bend = {"Surfside Dr west", -2655.993, -6355.917, 2.959},
    surf = {"Surfside Dr", -2566.402, -6238.235, 3.793},
    east = {"Surfside Dr east", -2477.405, -6121.519, 2.483},
    bridge = {"Sunbelt Hwy south", -2957.352, -6493.280, 4.300},
    mile = {"Sunbelt Hwy west", -3156.176, -6572.124, 3.212},
    turn = {"Sunbelt Hwy junction", -2515.479, -6012.058, 1.133736},
    north = {"Sunbelt Hwy north", -2424.858, -5867.774, 3.658},
    palm = {"Peach Palm Dr", -2430.594, -5673.134, 2.902},
    palms = {"Peach Palm Dr east", -2272.939, -5508.980, 2.956},
    fuel = {"Arrow Gas", -2143.64, -5226.41, 3.51},
    camera = {"Sunbelt Hwy east", -2136.321, -5542.804, 4.813},
    store = {"Ocean Sound Rd", -2003.62, -5352.98, 5.17},
    hamlet = {"Hamlet station", -2644.8, -3518.2, 11.0},
    vice = {"Vice City station", -1276.3, -1414.8, 4.0},
    dale = {"Vice-Dale station", -793.5, 804.2, 5.6},
}
local routes = {
    {"surfside", "Surfside patrol", "Follow Surfside from west to east, then return to the motor pool.",
        {"bend", "surf", "east", "hq"}},
    {"sunbelt", "Sunbelt highway patrol", "Check the bridge approach and western highway. Return via Surfside.",
        {"bridge", "mile", "bend", "hq"}},
    {"ocean", "Ocean Sound patrol", "Cover Peach Palm, Arrow Gas and Ocean Sound Road. Loop back along the highway.",
        {"turn", "palm", "palms", "fuel", "store", "camera", "north", "hq"}},
    {"stations", "Four-station circuit", "Visit Hamlet, Vice City and Vice-Dale before returning to Key Lento.",
        {"hamlet", "vice", "dale", "hq"}},
    {"home", "Return to station", "End this circuit and head straight to the Key Lento motor pool.", {"hq"}},
}
local active, index, visited, paused = nil, 1, 0, false
local marker, routed = nil, false
local summary = "Choose a circuit. Check in within 40 m of each stop."

-- The shared inbox handles all popups. No native bottom-screen hints.
local function message(title, body)
    local message={title=title,text=body,seconds=4}
    if vise.events and vise.events.emit then
        pcall(vise.events.emit,"patrol:prompt",message)
    end
end
if vise.events and vise.events.emit then
    pcall(vise.events.emit,"patrol:prompt",{ready=true,source="PatrolRoutes"})
end
local function flag(name, sig, ...)
    local ok, state = pcall(vise.native.call, name, sig, ...)
    if ok and type(state) == "boolean" then return state end
    return nil
end
local function occupied(slot)
    local live = flag("PATH::_HAS_ROUTE_IN_GPS_SLOT","i32->b",slot)
    if live or flag("PATH::_IS_PENDING_ROUTE_IN_GPS_SLOT","i32->b",slot) then return true end
    return live
end
local function conflict()
    local dispatch = occupied(CASE)
    if dispatch then return "Case GPS is active." end
    if flag("MAP::IS_WAYPOINT_ACTIVE","->b") then return "Your map waypoint is active." end
    if dispatch == nil then return nil, false end
    if not routed then
        local busy = occupied(SLOT)
        if busy then return "Another route is using the GPS." end
        if busy == nil then return nil, false end
    end
    return nil, true
end
local function release()
    -- Stop only our own successful slot request. Never set or clear the map waypoint.
    if routed then tracker:stop_gps_route(SLOT) end
    if marker then tracker:remove_blip(marker) end
    marker, routed = nil, false
end
local function target()
    return points[active[4][index]]
end
local function progress()
    return string.format("%d/%d  %s",index,#active[4],target()[1])
end
local function label(distance)
    if not active then
        page.description = summary
        page:set_label("status","Patrol briefing")
    else
        page.description = active[2].."  |  "..visited.." checked in. Pass within 40 m or skip a stop."
        local range = ""
        if distance then
            range = if distance >= 1000 then string.format("  %.1f km",distance/1000)
                else string.format("  %d m",math.floor(distance/10+.5)*10)
        end
        page:set_label("status",(if paused then "Resume  " else "")..progress()..range)
    end
end
local function pause(reason)
    release()
    paused = true
    label()
    message("Patrol paused",reason.." Select Resume in Patrol Routes when ready.")
end
local function guide()
    local reason, safe = conflict()
    if reason then pause(reason) return end
    local p = target()
    paused = false
    if not marker then
        marker = tracker:add_coord_blip(p[2],p[3],p[4],{color=nav.COLORS.WHITE,scale=1.1})
    end
    if not routed and safe then
        routed = tracker:start_gps_route(SLOT,p[2],p[3],p[4],{color=nav.COLORS.WHITE})
    end
    label()
    local suffix = if routed then "" elseif marker then "  Follow the white marker." else "  Guidance unavailable. Select this stop to retry."
    message(active[2],progress()..suffix)
end
local function finish(reason)
    summary = active[2].."  |  "..visited.."/"..#active[4].." stops visited."
    release()
    active, paused = nil, false
    label()
    message(reason,summary)
end
local function advance(arrived)
    if arrived then visited += 1 end
    if index == #active[4] then
        finish(if visited == index then "Patrol complete" else "End of route")
        return
    end
    release()
    index += 1
    guide()
end

page:add_action("status","Patrol briefing","Review your next stop or resume a paused route.",function()
    if active then guide() else message("Patrol Routes",summary) end
end)
for _,route in ipairs(routes) do
    local choice = route
    local text = if #choice[4] > 1 then choice[2].."  |  "..#choice[4].." stops" else choice[2]
    page:add_action(choice[1],text,choice[3],function()
        release()
        active, index, visited = choice, 1, 0
        guide()
    end)
end
page:add_action("next","Next waypoint","Skip this stop without counting it as a visit.",function()
    if active and not paused then advance(false)
    else message("Patrol Routes",if paused then "Resume your route first." else summary) end
end)
page:add_action("pause","Pause route","Take another call. Select Resume at the top to continue.",function()
    if active and not paused then pause("Your progress is saved for this session.") end
end)
page:add_action("stop","Stop patrol","End the route and remove its marker. Your personal waypoint stays in place.",function()
    if active then finish("Patrol ended") else message("Patrol Routes",summary) end
end)

local poll, pulse, refresh = 0, 0, 0
bridge:sync(true)
vise.on_tick(function(dt)
    dt = math.clamp(tonumber(dt) or .016, 0, .5)
    poll -= dt
    pulse -= dt
    refresh -= dt
    if poll <= 0 then
        poll = .1
        bridge:poll()
    end
    if pulse <= 0 then
        pulse = .35
        tracker:tick()
        if active and not paused then
            local reason = conflict()
            if reason then
                pause(reason)
            else
                local ok, x, y, z = nav.player_coords()
                if ok then
                    local p = target()
                    local distance = nav.dist3d(x,y,z,p[2],p[3],p[4])
                    if distance <= 40 then advance(true)
                    elseif refresh <= 0 then label(distance) refresh = 2 end
                end
            end
        end
    end
    if bridge:is_dirty() then bridge:sync() end
end)
vise.log("PatrolRoutes: Ready / 4 circuits / Key Lento return / menu only")
