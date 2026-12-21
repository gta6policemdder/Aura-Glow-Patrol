-- Traffic control. Face oncoming traffic. Stop line is just ahead of the officer.
local function native(n,s,...)
    local ok,x,y,z=pcall(vise.native.call,n,s,...)
    if ok then return x,y,z end
end
local function valid(h) return h and vise.native.handle_valid(h) end
local function pos(h) return native("ENTITY::GET_ENTITY_COORDS","h,b->v3",h,true) end
local function player() return native("PLAYER::PLAYER_PED_ID","->h") end
local function model(h,id)
    return valid(h) and string.upper(tostring(native("ENTITY::GET_ENTITY_MODEL","h->u64",h)))==string.upper(id)
end
-- The shared inbox handles all popups. No native bottom-screen hints.
local function hint(msg)
    local message={title="Traffic Control",text=msg,seconds=3}
    if vise.events and vise.events.emit then
        pcall(vise.events.emit,"patrol:prompt",message)
    end
end
if vise.events and vise.events.emit then
    pcall(vise.events.emit,"patrol:prompt",{ready=true,source="PatrolTraffic"})
end
local cone="0x3505FBFE0F42198F"
local gate="0xF10876D7D991343B"
local lines,held={},{}
local braking=true
local pending=nil
local bridge=require("menu_bridge").new()
local page=bridge:add_menu("patrol_traffic","Traffic Control","Face incoming traffic on foot. Each cone or barrier closes one lane. Clear after use.")
local function nearest(t)
    for _,mission in ipairs({false,true}) do
        local h=native("OBJECT::GET_CLOSEST_OBJECT_OF_TYPE","v3,f32,u64,u64,b->h",t.x,t.y,t.z,1.15,t.id,0,mission)
        if model(h,t.id) then return h end
    end
end
local function remove(t)
    if model(t.obj,t.id) then native("OBJECT::DELETE_OBJECT","buf->",buffer.fromstring(t.obj)) end
end
local function isVehicle(h)
    return valid(h) and native("ENTITY::DOES_ENTITY_EXIST","h->b",h)==true
        and native("ENTITY::IS_ENTITY_A_VEHICLE","h->b",h)==true
end
local function release(h)
    if isVehicle(h) then native("VEHICLE::STOP_BRINGING_VEHICLE_TO_HALT","h->",h) end
    held[h]=nil
end
local function clear()
    for h in pairs(held) do release(h) end
    for _,t in ipairs(lines) do remove(t) end
    lines={}
    if pending then pending.cancel=true end
end
local function place(id)
    if pending then hint("Wait for the previous placement.");return end
    if #lines>=8 then hint("Eight lines active. Clear a line first.");return end
    local p=player()
    if not valid(p) or native("PED::IS_PED_ON_FOOT","h->b",p)~=true then hint("Stand on foot facing approaching traffic.");return end
    local x,y,z=native("ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS","h,v3->v3",p,0,1.8,0)
    local fx,fy=native("ENTITY::GET_ENTITY_FORWARD_VECTOR","h->v3",p)
    local heading=native("ENTITY::GET_ENTITY_HEADING","h->f32",p)
    if not x or not fx or not heading then return end
    local t={x=x,y=y,z=z,fx=fx,fy=fy,angle=heading,id=id,time=0}
    for _,old in ipairs(lines) do
        if (x-old.x)^2+(y-old.y)^2<2.25 then hint("Move farther from the previous marker.");return end
    end
    if nearest(t) then hint("A matching object is already here.");return end
    native("STREAMING::REQUEST_MODEL","u64->",id)
    pending=t
end
local function spawn(dt)
    local t=pending
    t.time+=dt
    if t.sent then
        t.obj=nearest(t)
        if t.obj then
            pending=nil
            if t.cancel then remove(t);return end
            native("ENTITY::SET_ENTITY_AS_MISSION_ENTITY","h,b,b->",t.obj,true,true)
            native("ENTITY::SET_ENTITY_HEADING","h,f32->",t.obj,math.deg(t.angle))
            native("OBJECT::PLACE_OBJECT_ON_GROUND_PROPERLY","h,b,b->b",t.obj,false,false)
            native("ENTITY::FREEZE_ENTITY_POSITION","h,b->",t.obj,true)
            table.insert(lines,t)
            hint((if braking then "Lane control active. " else "Markers only. ")..#lines.." of 8 placed. Use Reopen all to clear.")
        elseif t.time>12 then pending=nil;hint("Object not confirmed. Lane left open.") end
    elseif t.cancel or t.time>8 then
        native("STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED","u64->",t.id)
        pending=nil
        if not t.cancel then hint("Model unavailable. Lane left open.") end
    elseif native("STREAMING::HAS_MODEL_LOADED","u64->b",t.id) then
        if nearest(t) then t.cancel=true;return end
        local v=native("VISE::_CREATE_OBJECT","u64,v3,b->i32",t.id,t.x,t.y,t.z,false)
        if v and v>0 then
            t.sent=true;t.time=0
            native("STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED","u64->",t.id)
        end
    end
end
-- One short-lived vehicle list for all active lines. Validate every handle
-- before asking for vehicle data. Nothing in this table survives the scan.
local function readList(set,x,y,z,r)
    local count=native("ENTITY::_GET_ENTITIES_NEAR_POINT","v3,f32,i32,i32->i32",x,y,z,r,set,2)
    if type(count)~="number" or count<0 then return nil end
    local size=native("ITEMSETS::GET_ITEMSET_SIZE","i32->i32",set)
    if type(size)~="number" or size<0 then return nil end
    local found={}
    for i=0,math.min(48,size)-1 do
        local item=native("ITEMSETS::GET_INDEXED_ITEM_IN_ITEMSET","i32,i32->i32",i,set)
        if type(item)=="number" and item~=-1 then
            local h=native("MISC::_GET_VEHICLE_FROM_INDEXED_ITEM","i32->h",item)
            if valid(h) then found[h]=true end
        end
    end
    return found
end
local function trafficList(x,y,z,r)
    local set=native("ITEMSETS::CREATE_ITEMSET","b->i32",true)
    if type(set)~="number" or set==-1 or native("ITEMSETS::IS_ITEMSET_VALID","i32->b",set)~=true then return nil end
    local ok,list=pcall(readList,set,x,y,z,r)
    local closed=pcall(vise.native.call,"ITEMSETS::DESTROY_ITEMSET","i32->",set)
    if ok and closed then return list end
    return nil
end
local function pauseBraking()
    braking=false
    page:set_toggle("braking",false)
    for h in pairs(held) do release(h) end
    hint("Vehicle scan unavailable. Markers only until traffic control is re-enabled.")
end
local function approach(t,h,own,p,x,y,z)
    if not valid(h) or h==own then return end
    if not x or math.abs(z-t.z)>3 then return end
    local a,b=x-t.x,y-t.y
    local along=a*t.fx+b*t.fy
    if along<0 or along>39 or math.abs(a*t.fy-b*t.fx)>2.15 then return end
    local fx,fy=native("ENTITY::GET_ENTITY_FORWARD_VECTOR","h->v3",h)
    if not fx or fx*t.fx+fy*t.fy>-.55 then return end
    local driver=native("VEHICLE::GET_PED_IN_VEHICLE_SEAT","h,i32->h",h,-1)
    if not valid(driver) or driver==p or native("ENTITY::DOES_ENTITY_EXIST","h->b",driver)~=true then return end
    if native("PED::IS_PED_A_PLAYER","h->b",driver)~=false then return end
    if native("VEHICLE::_IS_LAW_ENFORCEMENT_VEHICLE","h->b",h) or native("VEHICLE::IS_VEHICLE_SIREN_ON","h->b",h) then return end
    return along
end
local function regulate()
    local p=player()
    if not valid(p) then clear();return end
    local own=native("PED::GET_VEHICLE_PED_IS_USING","h,b->h",p,false)
    local x,y,z=pos(p)
    if not x then clear();return end
    local radius=0
    for i=#lines,1,-1 do
        local t=lines[i]
        local d2=(x-t.x)^2+(y-t.y)^2
        if not model(t.obj,t.id) or d2>120^2 then
            remove(t);table.remove(lines,i)
        else
            radius=math.max(radius,math.sqrt(d2)+41)
        end
    end
    local keep={}
    if braking and radius>0 then
        local cars=trafficList(x,y,z,math.min(radius,161))
        if not cars then pauseBraking();return end
        for h in pairs(held) do cars[h]=true end
        for h in pairs(cars) do
            if h~=own and isVehicle(h) and native("ENTITY::IS_ENTITY_A_MISSION_ENTITY","h->b",h)==false then
                local a,b,c=pos(h)
                if a then
                    for _,t in ipairs(lines) do
                        local d=approach(t,h,own,p,a,b,c)
                        if d then keep[h]=math.min(keep[h] or d,d) end
                    end
                end
            end
        end
    end
    for h in pairs(held) do if not keep[h] then release(h) end end
    for h,d in pairs(keep) do
        if not held[h] or held[h]<=1 then
            native("VEHICLE::BRING_VEHICLE_TO_HALT","h,f32,i32,b,b->",h,math.clamp(d-4,1,22),1800,false,false)
            held[h]=3
        else held[h]-=1 end
    end
end
page:add_action("cone","Place cone + stop traffic","Stand facing the vehicles you want to stop.",function() place(cone) end)
page:add_action("barrier","Place barrier + stop traffic","For a second lane, move over and face its traffic.",function() place(gate) end)
page:add_action("undo","Pick up last marker","Release drivers at the last line.",function()
    if pending then pending.cancel=true
    elseif #lines>0 then remove(table.remove(lines));regulate();hint("Last marker removed.") end
end)
page:add_action("clear","Reopen all","Release vehicles and collect all markers placed by this script.",function() clear();hint("Road reopened.") end)
page:add_toggle("braking","Stop civilian traffic","Switch off to place markers without scanning or braking cars.",true,function(value)
    braking=value
    if not value then for h in pairs(held) do release(h) end end
end)
-- Portable scene equipment. Only objects confirmed after an empty-site check are tracked.
local nav=require("world_nav")
local pins=nav.BlipTracker.new()
local strips,lamps,marks={},{},{}
local roll,waiting,measure,shape
local tapeName="prop_am_police_tape_crimescene_01a"
local function here()
    local p=player()
    if not valid(p) or native("PED::IS_PED_ON_FOOT","h->b",p)~=true then return nil end
    local x,y,z=pos(p)
    if x and y and z then return {x=x,y=y,z=z} end
end
local function dist(a,b)
    return math.sqrt((a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2)
end
local function ground(q)
    local z,ok=nav.resolve_ground_z(q.x,q.y,q.z,q.z-1,{probe_offsets={1.5,3},request_collision=false})
    return if ok and math.abs(z-q.z)<2.5 then z else q.z-1
end
local function labelTape()
    page:set_label("roll",if roll then "Finish police tape  |  "..#strips.."/24" else "Roll out police tape  |  "..#strips.."/24")
end
local function stopRoll(msg)
    if roll then native("STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED","u64->",roll.id) end
    roll=nil
    labelTape()
    if msg then hint(msg) end
end
local function toggleTape()
    if roll then stopRoll("Roll closed. Placed tape stays up.");return end
    if waiting then hint("Finishing the last section.");return end
    if #strips>=24 then hint("Pick up a section first.");return end
    local q=here()
    if not q then hint("Step out and stand at the start of the tape.");return end
    local ok,id=pcall(vise.mm3_64,tapeName)
    if not ok or not id or native("STREAMING::IS_MODEL_VALID","u64->b",id)==false then hint("Crime scene tape model unavailable.");return end
    q.id=id;q.age=0;roll=q
    native("STREAMING::REQUEST_MODEL","u64->",id)
    labelTape();hint("Walk slowly to lay tape. Select Finish police tape when done.")
end
local function dimensions(id)
    local lo,hi=buffer.create(64),buffer.create(64)
    native("MISC::GET_MODEL_DIMENSIONS","u64,buf,buf->",id,lo,hi)
    local function axis(off)
        local a,b=buffer.readf32(lo,off),buffer.readf32(hi,off)
        return b-a,(a+b)*.5
    end
    local w,cx=axis(0)
    local l,cy=axis(4)
    local h,cz=axis(8)
    local len=math.max(w,l)
    if not (len>=1.5 and len<=16 and h>=0 and h<4 and math.abs(cx)+math.abs(cy)+math.abs(cz)<25) then
        return {length=3,cx=0,cy=0,cz=0}
    end
    return {length=len,cx=cx,cy=cy,cz=cz,alongY=l>w,post=h>.65}
end
local function settleTape(dt)
    local t=waiting
    t.age+=dt
    local obj=nearest(t)
    if not obj then
        if t.age>5 then waiting=nil;stopRoll("Tape object not confirmed. Try a clear, flat spot.") end
        return
    end
    waiting=nil
    for _,old in ipairs(strips) do
        if old.obj==obj then stopRoll("Too close to existing tape.");return end
    end
    t.obj=obj
    native("ENTITY::SET_ENTITY_AS_MISSION_ENTITY","h,b,b->",obj,true,true)
    if t.cancel then remove(t);return end
    native("ENTITY::SET_ENTITY_HEADING","h,f32->",obj,t.heading)
    if shape.post then native("OBJECT::PLACE_OBJECT_ON_GROUND_PROPERLY","h,b,b->b",obj,false,false) end
    native("ENTITY::FREEZE_ENTITY_POSITION","h,b->",obj,true)
    table.insert(strips,t)
    labelTape()
    if #strips>=24 then stopRoll("All 24 tape sections placed.") end
end
local function layTape(dt)
    if waiting then settleTape(dt);return end
    if not roll then return end
    local q=here()
    if not q then stopRoll("Tape stopped. Stay on foot.");return end
    roll.age+=dt
    if roll.age>120 then stopRoll("Tape roll timed out.");return end
    if not native("STREAMING::HAS_MODEL_LOADED","u64->b",roll.id) then
        if roll.age>8 then stopRoll("Unable to load the tape model.") end
        return
    end
    if not shape then
        shape=dimensions(roll.id)
        vise.log("Police tape section length "..tostring(shape.length))
    end
    local dx,dy=q.x-roll.x,q.y-roll.y
    local d=math.sqrt(dx*dx+dy*dy)
    if d>22 or math.abs(q.z-roll.z)>3 then stopRoll("Move along level ground to lay tape.");return end
    local length=shape.length-.04
    if d<length then return end
    local ux,uy=dx/d,dy/d
    local a=math.atan2(uy,ux)-(if shape.alongY then math.pi/2 else 0)
    local t={id=roll.id,age=0,heading=math.deg(a)%360,
        x=roll.x+ux*length*.5-shape.cx*math.cos(a)+shape.cy*math.sin(a),
        y=roll.y+uy*length*.5-shape.cx*math.sin(a)-shape.cy*math.cos(a),
        z=(roll.z+q.z)*.5}
    t.z=ground(t)+(if shape.post then .45 else 1.05-shape.cz)
    if nearest(t) then stopRoll("Existing tape here. Start a new line farther away.");return end
    local result=native("VISE::_CREATE_OBJECT","u64,v3,b->i32",t.id,t.x,t.y,t.z,false)
    if not result or result<=0 then stopRoll("Tape placement unavailable.");return end
    waiting=t
    roll.x+=ux*length;roll.y+=uy*length;roll.z=q.z
end
local function clearTape()
    stopRoll()
    if waiting then waiting.cancel=true end
    for _,t in ipairs(strips) do remove(t) end
    strips={};labelTape()
end
local function clearMarks()
    for _,m in ipairs(marks) do if m.pin then pins:remove_blip(m.pin) end end
    marks={}
end
local function resetScene()
    clearTape();clearMarks();lamps={};measure=nil
    page:set_label("measure","Start distance measurement")
end
local function sceneFrame()
    if #lamps+#marks==0 then return end
    local p=player()
    if not valid(p) then return end
    local x,y,z=pos(p)
    if not x then return end
    local q={x=x,y=y,z=z}
    for _,l in ipairs(lamps) do
        if dist(l,q)<70 then native("GRAPHICS::DRAW_LIGHT_WITH_RANGE","v3,i32,i32,i32,f32,f32->",l.x,l.y,l.z+2.2,239,246,255,16,9) end
    end
    for _,m in ipairs(marks) do
        if dist(m,q)<30 then native("GRAPHICS::DRAW_LIGHT_WITH_RANGE","v3,i32,i32,i32,f32,f32->",m.x,m.y,m.z+.18,255,168,8,.85,4) end
    end
end
page:add_action("roll","Roll out police tape  |  0/24","Start on foot. Close F4 and walk a few metres per section. Select again to finish. Visual only.",toggleTape)
page:add_action("tapeundo","Undo last tape section","Stop rolling and collect one section.",function()
    stopRoll()
    if waiting then waiting.cancel=true elseif #strips>0 then remove(table.remove(strips)) end
    labelTape()
end)
page:add_action("tapeclear","Remove police tape","Collect all your tape without touching traffic controls.",clearTape)
page:add_action("lamp","Place scene light","Leave a steady white pool of light at your feet. Up to two lights.",function()
    local q=here()
    if not q then hint("Stand on foot.");return end
    if #lamps>=2 then hint("Switch off scene lights first.");return end
    q.z=ground(q);table.insert(lamps,q);hint("Scene lights: "..#lamps.."/2")
end)
page:add_action("dark","Switch off scene lights","Remove both white lights.",function() lamps={} end)
page:add_action("evidence","Mark evidence","Drop a yellow map pin and amber light here. Up to six markers.",function()
    local q=here()
    if not q or #marks>=6 then hint("Stand on foot with fewer than six markers.");return end
    q.z=ground(q)
    q.pin=pins:add_coord_blip(q.x,q.y,q.z,{color=nav.COLORS.YELLOW,scale=.8})
    table.insert(marks,q);hint("Evidence marker "..#marks.." placed.")
end)
page:add_action("findmark","Locate nearest evidence","Show marker number, distance and compass direction.",function()
    local q=here()
    if not q or #marks==0 then hint("Stand on foot near a marked scene.");return end
    q.z=ground(q)
    local best,id=math.huge,0
    for i,m in ipairs(marks) do local d=dist(q,m);if d<best then best=d;id=i end end
    local m=marks[id]
    local dir=({"N","NE","E","SE","S","SW","W","NW"})[1+math.floor(math.atan2(m.x-q.x,m.y-q.y)*4/math.pi+.5)%8]
    hint(string.format("Evidence %d  |  %.1f m %s",id,best,if best<1 then "" else dir))
end)
page:add_action("unmark","Collect evidence markers","Remove all six possible pins and amber lights.",clearMarks)
page:add_action("measure","Start distance measurement","Select at two locations on foot to measure a straight line.",function()
    local q=here()
    if not q then hint("Stand on foot.");return end
    if not measure then measure=q;page:set_label("measure","Finish distance measurement");hint("Walk to the second point and select Finish.");return end
    local d=dist(q,measure);measure=nil
    local msg=string.format("%.1f m / %.1f ft",d,d*3.28084)
    page:set_label("measure","Measure again  |  "..msg);hint(msg)
end)
page:add_action("sceneend","Pack up scene equipment","Clear tape, lights, evidence pins and ruler. Use Reopen all separately for traffic.",resetScene)


local poll,scan,cycle=0,0,0
bridge:sync(true)
vise.on_tick(function(dt)
    local d=math.clamp(tonumber(dt) or .016,0,.25)
    sceneFrame()
    poll-=d;scan-=d;cycle-=d
    if poll<=0 then
        poll=.10;bridge:poll()
        layTape(.1);pins:tick()
        if cycle<=0 then cycle=12;bridge:sync(true) elseif bridge:is_dirty() then bridge:sync() end
        if pending then spawn(.1) end
    end
    if scan<=0 and (#lines>0 or next(held)) then scan=.35;regulate() end
end)
if vise.on_unload then vise.on_unload(function()
    resetScene();if waiting then settleTape(0) end;pins:cleanup()
    clear()
    if pending then
        if pending.sent then pending.obj=nearest(pending);remove(pending)
        else native("STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED","u64->",pending.id) end
    end
end) end
vise.log("Traffic Control ready / bounded vehicle list v2")
