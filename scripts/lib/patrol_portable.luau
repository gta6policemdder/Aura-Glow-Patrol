-- Unit 2-14 portable. Keep the native Florinida handheld and this one mutually exclusive.
local Portable={}
local id="0x811A343152CA7CAF"
local dict="ambient@iteminteraction@clothing@rh@from_hip@walkietalkie"
local function native(n,s,...)
    local ok,a,b,c=pcall(vise.native.call,n,s,...)
    if ok then return a,b,c end
end
local function exists(h)
    return h and vise.native.handle_valid(h) and native("ENTITY::DOES_ENTITY_EXIST","h->b",h)==true
end
local function isRadio(h)
    return exists(h) and string.upper(tostring(native("ENTITY::GET_ENTITY_MODEL","h->u64",h)))==string.upper(id)
end
local function find(x,y,z,r)
    for _,mission in ipairs({false,true}) do
        local h=native("OBJECT::GET_CLOSEST_OBJECT_OF_TYPE","v3,f32,u64,u64,b->h",x,y,z,r,id,0,mission)
        if isRadio(h) then return h end
    end
end
local function remove(h)
    if not isRadio(h) then return end
    native("ENTITY::DETACH_ENTITY","h,b,b->",h,false,false)
    native("OBJECT::DELETE_OBJECT","buf->",buffer.fromstring(h))
end
local function free(p)
    return exists(p) and native("PED::IS_PED_ON_FOOT","h->b",p)==true
        and native("WEAPON::IS_PED_ARMED","h,i32->b",p,4)==false
        and not native("ENTITY::IS_ENTITY_DEAD","h->b",p)
        and not native("PED::IS_PED_RAGDOLL","h->b",p)
end
function Portable.start(bridge,hint,send,other,status)
    local menu=bridge:add_menu("patrol_portable","Handheld Radio","Unit 2-14 | On foot with hands free. Stows when switching to Florinida controls.")
    local owner,obj,pending,bone
    local check,remaining,cooldown=0,0,0
    local raised,playing,tones,pose=false,false,true,true
    local function tell(text) hint("Portable | 2-14",text) end
    local function tone()
        if tones and vise.audio and vise.audio.play_at then
            pcall(vise.audio.play_at,"StreetTalk/KeyUp.wav",0,0,0,{volume=.46})
        end
    end
    local function unpose()
        if playing and exists(owner) and vise.anim and vise.anim.stop then
            pcall(vise.anim.stop,owner,dict,"base",.15)
        end
        playing=false
    end
    local function stow()
        unpose()
        if obj then remove(obj);obj=nil end
        if pending then pending.cancel=true end
        owner=nil;raised=false;remaining=0
        menu:set_label("power","[  Draw radio")
    end
    local function draw()
        if raised then return true end
        local p=native("PLAYER::PLAYER_PED_ID","->h")
        if not free(p) then tell("Step out and put your weapon away.");return false end
        if pending then tell("Wait for the last prop to clear.");return false end
        local x,y,z=native("ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS","h,v3->v3",p,.22,.32,.36)
        if not x then return false end
        local old=find(x,y,z,1.35)
        if old and native("ENTITY::IS_ENTITY_ATTACHED_TO_ENTITY","h,h->b",old,p) then tell("Close the other radio first.");return false end
        owner=p;raised=true;remaining=60
        menu:set_label("power","[  Stow radio")
        for _,name in ipairs({"ph_r_hand","skel_r_hand"}) do
            local b=native("ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME","h,u32->i32",p,vise.joaat(name))
            if b and b>0 and b<1024 then bone=b;break end
        end
        if bone and not find(x,y,z,.18) then
            native("STREAMING::REQUEST_MODEL","u64->",id)
            pending={x=x,y=y,z=z,age=0}
        end
        tell(status().." | ] transmit, backslash decline or replay, [ stow")
        return true
    end
    local function spawn(dt)
        local q=pending
        q.age+=dt
        if not q.sent then
            if q.cancel or q.age>6 then
                native("STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED","u64->",id)
                if not q.cancel then tell("Handset model unavailable. Radio audio still works.") end
                pending=nil
            elseif native("STREAMING::HAS_MODEL_LOADED","u64->b",id) then
                if find(q.x,q.y,q.z,.18) then q.cancel=true;return end
                local accepted=native("VISE::_CREATE_OBJECT","u64,v3,b->i32",id,q.x,q.y,q.z,false)
                if accepted and accepted>0 then
                    q.sent=true;q.age=0
                    native("STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED","u64->",id)
                end
            end
            return
        end
        local h=find(q.x,q.y,q.z,.12)
        if not h then
            if q.age>15 then pending=nil;tell("Radio audio only. Handset did not appear.") end
            return
        end
        pending=nil
        if q.cancel or not free(owner) then remove(h);return end
        obj=h
        native("ENTITY::SET_ENTITY_COLLISION","h,b,b,b->",obj,false,false,false)
        native("ENTITY::ATTACH_ENTITY_TO_ENTITY","h,h,i32,v3,v3,b,b,b,b,i32->",obj,owner,bone,0,0,0,0,0,180,false,false,false,false,2)
        if pose and vise.anim and vise.anim.play and vise.anim.stop then
            local ok,r=pcall(vise.anim.play,owner,dict,"base",{loop=true,secondary=true,upper_body=true,blend_in=.18,blend_out=.15,timeout=2})
            playing=ok and r~=nil and r.status~="unavailable"
        end
    end
    local function toggle()
        if raised then stow() else bone=nil;draw() end
    end
    local function tx(alt)
        if cooldown>0 or not draw() then return end
        cooldown=.5;remaining=60;tone()
        if alt then other() else send() end
    end
    menu:add_action("power","[  Draw radio","Left bracket draws or stows.",toggle)
    menu:add_action("send","]  Request / accept / GPS","Right bracket requests a call, accepts an offer or restores the active route.",function() tx(false) end)
    menu:add_action("alt","Backslash  |  Decline / replay","Decline a pending offer or replay the current briefing.",function() tx(true) end)
    menu:add_toggle("tones","Transmit chirp","Short tone on transmit.",true,function(v) tones=v end)
    menu:add_toggle("pose","Raise to speak","Try the walkie-talkie hold animation on the next draw.",true,function(v) pose=v;if not v then unpose() end end)
    local function stop()
        stow()
        if pending then
            if pending.sent then remove(find(pending.x,pending.y,pending.z,.12))
            else native("STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED","u64->",id) end
            pending=nil
        end
    end
    local function tick(dt,offerKeys)
        cooldown-=dt;check-=dt
        local key=vise.input.just_pressed
        if key(0xDB) then toggle()
        elseif raised then
            remaining-=dt
            if remaining<=0 or key("T") or key("H") or key("I") or key(0x38) or key(0x39) or key("Y") or key("U") then stow()
            elseif not offerKeys and key(0xDD) then tx(false)
            elseif not offerKeys and key(0xDC) then tx(true) end
        end
        if check>0 then return end
        check=.1
        if raised and (native("PLAYER::PLAYER_PED_ID","->h")~=owner or not free(owner)) then stow() end
        if obj and (not isRadio(obj) or not native("ENTITY::IS_ENTITY_ATTACHED_TO_ENTITY","h,h->b",obj,owner)) then
            unpose();remove(obj);obj=nil
        end
        if pending then spawn(.1) end
    end
    if vise.on_unload then vise.on_unload(stop) end
    return {tick=tick,stop=stop}
end
return Portable
