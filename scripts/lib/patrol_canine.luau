-- K9 Unit. Owned animals only. Transport is simulated by despawning while driving.
local Unit={}
local function native(n,s,...)
    local ok,x,y,z=pcall(vise.native.call,n,s,...)
    if ok then return x,y,z end
end
local function valid(h) return h~=nil and vise.native.handle_valid(h) end
local function position(h) return native("ENTITY::GET_ENTITY_COORDS","h,b->v3",h,true) end
local function distance(h,a,b,c)
    local x,y,z=position(h)
    if not x or not a then return math.huge end
    return math.sqrt((x-a)^2+(y-b)^2+(z-c)^2)
end
local function player() return native("PLAYER::PLAYER_PED_ID","->h") end
local function model(h)
    return string.upper(tostring(native("ENTITY::GET_ENTITY_MODEL","h->u64",h))):gsub("^0X","")
end
local function vehicle(p) return native("PED::GET_VEHICLE_PED_IS_USING","h,b->h",p,false) end
local function onFoot(p) return native("PED::IS_PED_ON_FOOT","h->b",p)==true end
-- Snapshot nearby candidates before and after queueing. The director checks the full model ID.
local function candidates(x,y,z,r)
    local found={}
    for _,kind in ipairs({-1,0}) do
        local buf=buffer.create(32)
        if native("PED::GET_CLOSEST_PED","v3,f32,b,b,buf,b,b,b,i32->b",x,y,z,r,true,true,buf,false,false,false,kind) then
            local h=buffer.readstring(buf,0,16)
            if valid(h) and h~=player() then table.insert(found,h) end
        end
    end
    return found
end
function Unit.start(bridge,hint,scene)
    local npc=require("npc_director")
    local cast=npc.Director.new({auto_cleanup_on_unload=false})
    local page=bridge:add_menu("patrol_canine","K9 Unit","Choose a partner on foot. Use a Police Granger for K9 transport.")
    local dog,truck,job=nil,nil,nil
    local mode="Off duty"
    local breeds={{"Rex | German Shepherd","0x1CFE14F55D98CE23"},{"Nova | Belgian Malinois","0xF3928FEB8B3A9E6A"}}
    local breed=1
    local check,retry=0,0
    local function say(msg) hint("K9 Unit",msg) end
    local function state(value)
        mode=value
        page:set_label("status",breeds[breed][1].." - "..value)
    end
    local function putAway(value)
        job=nil
        cast:cleanup("delete")
        dog=nil
        state(value)
    end
    local function assigned()
        return valid(truck) and model(truck)=="1226EFAFEE3CCE80"
    end
    local function deploy()
        local p=player()
        if not valid(p) or not onFoot(p) then say("Step out onto open ground first.");return end
        if dog or cast:pending_count()>0 then say("One partner at a time. Use recall or stand down.");return end
        if mode=="In SUV" and assigned() and distance(p,position(truck))>10 then say("Return to within 10 m of your Granger.");return end
        local x,y,z=native("ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS","h,v3->v3",p,0,2.2,0)
        if not x then say("Move to open ground and try again.");return end
        if #candidates(x,y,z,1.8)>0 then say("Clear the space in front of you.");return end
        state("Deploying")
        cast:spawn_async({model=breeds[breed][2],x=x,y=y,z=z,behavior="none",mission_entity=true,
            block_non_temp_events=true,search_radius=1.9,timeout_ms=4500,async_candidates=candidates},function(h,err)
            if not h then state("Off duty");say("Deployment failed. "..tostring(err));return end
            dog=h;retry=0;state("Heel");say(breeds[breed][1].." reporting. Use Wait or Scan at a new case.")
        end)
    end
    page:add_action("status","Partner","See your assignment.",function()
        say(mode.." | "..(if assigned() then "Police Granger assigned" else "Field deployment"))
    end)
    page:add_action("suv","Assign K9 Police Granger","In the driver seat of a parked Granger, apply the police kit. L controls lights.",function()
        local p=player()
        if not valid(p) then return end
        local h=vehicle(p)
        if not valid(h) or model(h)~="1226EFAFEE3CCE80" or native("VEHICLE::GET_PED_IN_VEHICLE_SEAT","h,i32->h",h,-1)~=p then
            say("Drive the K9 Granger from the station motor pool.");return
        end
        if (native("ENTITY::GET_ENTITY_SPEED","h->f32",h) or 9)>.5 then say("Park first.");return end
        local ok=pcall(vise.native.call,"VEHICLE::_APPLY_VEHICLE_PRESET_BY_HASH","h,u32->",h,0xF6263CCA)
        if not ok then say("Police preset unavailable.");return end
        truck=h
        if not dog and cast:pending_count()==0 then state("In SUV") end
        say("K9 Granger assigned. Step out and select Deploy. Choose K9 perimeter in Patrol Lights.")
    end)
    page:add_action("breed","Switch breed","Switch between Rex and Nova before deployment.",function()
        if dog or cast:pending_count()>0 then say("Stand down before changing partner.");return end
        breed=3-breed;state(mode);say(breeds[breed][1])
    end)
    page:add_action("deploy","Deploy partner","On foot, face clear ground. Your partner spawns ahead.",deploy)
    page:add_action("heel","Recall / heel","Follow on foot.",function()
        if not valid(dog) then say("Deploy first.");return end
        job=nil;retry=0;state("Heel")
    end)
    page:add_action("stay","Wait","Hold here until recalled.",function()
        if not valid(dog) then say("Deploy first.");return end
        job=nil;npc.clear_tasks(dog,false);state("Waiting")
    end)
    page:add_action("scan","Scan current clue","Stay together at the yellow marker for four seconds before collecting the clue.",function()
        local l,d=scene()
        local p=player()
        if not valid(dog) or not valid(p) or not onFoot(p) then say("Deploy a partner on foot first.");return end
        if not l then say("Choose a case from Lost trail through Lost evidence pouch.");return end
        if distance(p,d[2],d[3],d[4])>40 or distance(dog,position(p))>6 then say("Get within 40 m of the clue with your partner nearby.");return end
        npc.clear_tasks(dog,false)
        job={lead=l,remain=4}
        state("Searching");say("Checking the scent. Stay close for four seconds.")
    end)
    page:add_action("off","Stand down","Dismiss partner and release the K9 assignment.",function()
        if cast:pending_count()>0 then say("Wait for deployment to finish.");return end
        truck=nil;putAway("Off duty");say("Unit clear.")
    end)
    state(mode)
    local function stop() cast:cleanup("delete");dog=nil;job=nil end
    if vise.on_unload then vise.on_unload(stop) end
    local function tick(dt)
        if cast:pending_count()>0 then cast:tick(dt) end
        if not dog then return end
        check-=dt;retry-=dt
        if job then job.remain-=dt end
        if check>0 then return end
        check=.25
        local p=player()
        if not valid(dog) or not valid(p) or native("ENTITY::IS_ENTITY_DEAD","h->b",dog)==true then putAway("Off duty");return end
        local h=vehicle(p)
        if valid(h) then
            local aboard=assigned() and h==truck
            putAway(if aboard then "In SUV" else "Off duty")
            say(if aboard then "Partner stowed. Deploy again after exiting." else "Partner dismissed for travel.")
            return
        end
        local gap=distance(dog,position(p))
        if gap>100 then putAway("Off duty");say("Partner out of range. Redeploy on foot.");return end
        if job then
            local l,d=scene()
            if l~=job.lead or gap>6 or distance(p,d[2],d[3],d[4])>40 then
                job=nil;state("Heel");say("Scan interrupted.")
            elseif job.remain<=0 then
                job=nil;state("Heel");say(l[5].." Press 8 for the primary clue.")
            end
        elseif mode=="Heel" and gap>2.6 and retry<=0 then
            retry=1.8
            native("TASK::TASK_GO_TO_ENTITY","h,h,i32,f32,f32->",dog,p,5000,1.6,if gap>8 then 3.0 else 1.8)
        end
    end
    return {tick=tick,stop=stop}
end
return Unit

