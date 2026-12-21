-- Manual shift totals. This page never changes duty, writes a route or takes a key.
local bridge = require("menu_bridge").new()
local page = bridge:add_menu("patrol_log", "Patrol Log", "Record your own totals and save one scene without changing dispatch GPS.")
local nav = require("world_nav")
local tracker = nav.BlipTracker.new()
local key = "shift_v1"
local function fresh()
    return {seconds=0, drive=0, metres=0, stops=0, citations=0, arrests=0, open=false}
end
local function finite(x)
    return type(x) == "number" and math.abs(x) < 1e10
end
local function point(p)
    return type(p)=="table" and finite(p.x) and finite(p.y) and finite(p.z)
end
local s = fresh()
if vise.storage then
    local ok, saved = pcall(vise.storage.get, key)
    if ok and type(saved)=="table" then
        for k,v in pairs(s) do
            if type(v)=="number" and finite(saved[k]) and saved[k]>=0 then s[k]=saved[k] end
        end
        s.open = saved.open==true
        if point(saved.scene) then s.scene = saved.scene end
    end
end
-- A reload pauses the shift. The player can resume it without counting time away.
local active, marker, previous, undo = false, nil, nil, nil
local poll, sample, refresh, checkpoint = 0,0,0,0
local warning, bearing = "", ""
local function save()
    checkpoint=0
    local ok, result = false, false
    if vise.storage then ok,result=pcall(vise.storage.set,key,s) end
    warning = if ok and result then "" else "  |  Unsaved"
end
local function native(name,sig,...)
    local ok,a,b,c = pcall(vise.native.call,name,sig,...)
    if ok then return a,b,c end
    return nil
end
local function valid(h) return h ~= nil and vise.native.handle_valid(h) end
local function player()
    local p = native("PLAYER::PLAYER_PED_ID","->h")
    return if valid(p) then p else nil
end
local function coords(h)
    if h==nil then return nil end
    local x,y,z = native("ENTITY::GET_ENTITY_COORDS","h,b->v3",h,true)
    if finite(x) and finite(y) and finite(z) then return {x=x,y=y,z=z} end
    return nil
end
local function record(dt)
    local p = player()
    local car = p and native("PED::GET_VEHICLE_PED_IS_USING","h,b->h",p,false)
    if not valid(car) or native("VEHICLE::GET_PED_IN_VEHICLE_SEAT","h,i32->h",car,-1) ~= p then
        previous=nil
        return
    end
    local pos = coords(car)
    if not pos then previous=nil; return end
    pos.car=car
    if previous and previous.car==car then
        local d=math.sqrt((pos.x-previous.x)^2+(pos.y-previous.y)^2+(pos.z-previous.z)^2)
        -- Exclude idle jitter, teleports and transitions between vehicles.
        if d>=0.1 and d<=125*dt then
            s.metres+=d
            s.drive+=dt
        end
    end
    previous=pos
end
local function clock(t)
    return string.format("%02d:%02d:%02d",math.floor(t/3600),math.floor(t/60)%60,math.floor(t)%60)
end
local function labels()
    local title = if active then "On shift" elseif s.open then "Paused" else "Off shift"
    page:set_label("shift", if active then "End shift" elseif s.open then "Resume shift" else "Start new shift")
    page:set_label("time", title.."  |  "..clock(s.seconds)..warning)
    page:set_label("drive", string.format("Driving  %s  |  %.2f km",clock(s.drive),s.metres/1000))
    for _,name in {"stops","citations","arrests"} do
        local label = string.upper(string.sub(name,1,1))..string.sub(name,2)
        page:set_label(name, label.."  "..s[name]..(if active then "   [+1]" else ""))
    end
    page:set_label("undo", if undo then "Undo last count ("..undo..")" else "No count to undo")
    page:set_label("mark", if s.scene then "Move scene pin here" else "Mark current scene")
    page:set_label("scene", if marker then "Hide pin"..bearing elseif s.scene then "Show saved scene"..bearing else "No scene saved"..bearing)
end
local function hide()
    if marker then tracker:remove_blip(marker); marker=nil end
    bearing=""
end
local function show()
    local q=s.scene
    if not q then return end
    marker=tracker:add_coord_blip(q.x,q.y,q.z,{color=nav.COLORS.WHITE,scale=1.15})
    bearing=if marker then "" else "  |  Map unavailable"
end
local function locate()
    if not marker or not s.scene then return end
    local p=coords(player())
    if not p then bearing="";return end
    local dx,dy=s.scene.x-p.x,s.scene.y-p.y
    local d=math.sqrt(dx*dx+dy*dy)
    local dir=({"N","NE","E","SE","S","SW","W","NW"})[1+math.floor(math.atan2(dx,dy)*4/math.pi+.5)%8]
    bearing=if d<15 then "  |  On scene" else string.format("  |  %d m %s",math.floor(d),dir)
end
local function changed()
    save()
    labels()
end
page:add_action("shift","Start new shift","Start from zero, resume a paused log, or finish and keep totals until the next shift. Your scene pin stays saved.",function()
    if not active and not s.open then
        local scene=s.scene
        s=fresh()
        s.scene=scene
    end
    active=not active
    s.open=active
    previous,undo,sample=nil,nil,0
    changed()
end)
page:add_action("time","Shift","Time in gameplay since starting this log. This does not change your duty status.")
page:add_action("drive","Driving","Estimated moving time and distance while you are in the driver seat.")
for _,name in {"stops","citations","arrests"} do
    page:add_action(name,name,"Select once to add one during your shift.",function()
        if not active then return end
        s[name]+=1
        undo=name
        changed()
    end)
end
page:add_action("undo","Undo","Reverse your most recent count on this shift.",function()
    if not undo then return end
    s[undo]-=1
    undo=nil
    changed()
end)
page:add_action("mark","Mark current scene","Save your position and place a white pin. Your existing GPS route stays active.",function()
    local p=coords(player())
    if not p then
        page:set_label("mark","Position unavailable  |  Try again")
        return
    end
    hide()
    s.scene=p
    show()
    changed()
end)
page:add_action("scene","Show saved scene","Show or hide the white pin. Distance and direction are measured in a straight line.",function()
    if marker then hide() else show();locate() end
    labels()
end)
page:add_action("clear","Forget scene","Remove only the scene saved in this log.",function()
    if not s.scene then return end
    hide()
    s.scene=nil
    changed()
end)
labels()
bridge:sync(true)
vise.on_tick(function(dt)
    if not finite(dt) or dt<0 or dt>1 then
        previous=nil
        sample=0
        dt=0
    end
    if active then
        s.seconds+=dt
        checkpoint+=dt
        sample+=dt
        if sample>=.35 then record(sample); sample=0 end
        if checkpoint>=30 then save() end
    end
    refresh+=dt
    if refresh>=1 then
        refresh=0
        tracker:tick()
        if active or marker then locate();labels() end
    end
    poll-=dt
    if poll<=0 then
        poll=.1
        bridge:poll()
        if bridge:is_dirty() then bridge:sync() end
    end
end)
vise.on_unload(function(reason)
    if active then save() end
    if reason~="shutdown" then hide() end
end)
vise.log("PatrolLog: Ready. Open Patrol Log to start or resume a shift.")
