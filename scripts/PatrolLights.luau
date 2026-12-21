-- Patrol lighting for LPDFR. No HUD hook or vehicle layout changes.
local car=nil
local pattern=1
local lit=false
local parked=false
local parkedReport=false
local quiet=false
local pending=0
local check=0
local report=false
local function log(s) vise.log("PatrolLights: "..s) end
local function call(name,sig,...)
    local ok,result=pcall(vise.native.call,name,sig,...)
    if not ok then log(name.." failed: "..tostring(result));return nil end
    return result
end
local function valid(h) return h~=nil and vise.native.handle_valid(h) end
-- Local police presets by full vehicle ID. Keep 64-bit identifiers as strings.
local policeKits={
    ["3E44C05A19E2EBBD"]={0xC1445B20}, -- apc
    ["090032E09079F6FE"]={0x272B583F,0x916E4C03}, -- bison1800
    ["FDA9BEA1D416F987"]={0x825481B7}, -- blast
    ["813B4B530E463889"]={0x86A3B6ED}, -- brigade
    ["4A107770FE63D53A"]={0x1FD2CC6C}, -- buffalo
    ["006FB8715D528CAE"]={0x845C4327,0x84F29776,0x6FCFC207}, -- buffalo6
    ["96F79E5E3405B7E9"]={0x5E3E0034}, -- coquette4
    ["1E4C5B339626C217"]={0x087D0BC4,0x829DF565}, -- gauntlet4
    ["1226EFAFEE3CCE80"]={0xF6263CCA}, -- granger
    ["0969E976D376E60B"]={0x82D4A58C}, -- landstalker2
    ["E72C86983FEF4C16"]={0x25A217E7,0xFEB8CA15,0xF8C7DE61,0xA8CE1EF9,0x8FAD92A8,0xAA183385}, -- lowline
    ["AB8A9425D879B1C4"]={0xB6213FB3}, -- montagne
    ["0BB9FDEFC4BDE3DB"]={0x0948AC66,0x178648E1,0x07EC61DC}, -- riot
    ["BF0A70C52349C98F"]={0x8BDE041C,0x2CA274DE,0x7F8AE636,0xD75192A7}, -- stanierg2
    ["C5DFEB180225A12A"]={0xAA5C6802}, -- tempesta
    ["4B82320CC5293143"]={0xB129588A}, -- verus
}
local kitIndex=1
local function kitsFor(model)
    local id=string.upper(tostring(model)):gsub("^0X","")
    if #id>16 then return nil end
    return policeKits[string.rep("0",16-#id)..id]
end
local function current()
    local ped=call("PLAYER::PLAYER_PED_ID","->h")
    if not valid(ped) then return nil end
    local veh=call("PED::GET_VEHICLE_PED_IS_USING","h,b->h",ped,false)
    if not valid(veh) or call("VEHICLE::GET_PED_IN_VEHICLE_SEAT","h,i32->h",veh,-1)~=ped then return nil end
    local model=call("ENTITY::GET_ENTITY_MODEL","h->u64",veh)
    local kits=kitsFor(model)
    if kits or call("VEHICLE::_IS_LAW_ENFORCEMENT_VEHICLE","h->b",veh)==true then return veh,kits end
    return nil
end
local function mute(on)
    call("VEHICLE::SET_VEHICLE_HAS_MUTED_SIRENS","h,b->",car,on)
end
local function bar(n)
    call("VEHICLE::_SET_EMERGENCY_VEHICLE_SIREN_STATE","h,i32,i32,i32->",car,n,0,0)
end
local tones={"Wail","Yelp","Priority","HiLo","Phaser","Mechanical","Dual","Metro Sweep", "Rapid Yelp", "Hi Lo Burst", "Piercer", "Low Rumbler", "Alternator", "Pulse Stack", "Rescue Sweep","Harbor Wail", "Twin Yelp", "Interceptor", "County Hi Lo", "Night Shift", "Rapid Phaser"}
local tone=1
local sound=nil
local remaining=0
local function stopTone()
    if sound=="local" then pcall(vise.audio.play,"PatrolTones/Silence.wav");sound=nil end
    if sound then pcall(vise.audio.stop,sound);sound=nil end
end
local function playTone()
    stopTone()
    local folder=if tone<=3 then "PatrolTones/" else "PatrolAudio/"
    if not vise.audio or not vise.audio.play_at or not vise.audio.stop or not vise.audio.playing then
        if vise.audio and vise.audio.play then
            local ok,started=pcall(vise.audio.play,folder..tones[tone]..".wav")
            if ok and started then sound="local";remaining=12;log(tones[tone]);return end
        end
        log("Audio unavailable");return
    end
    local ok,id=pcall(vise.audio.play_at,folder..tones[tone]..".wav",0,0,0)
    if ok and id then sound=id;log(tones[tone]) else log("Tone playback failed: "..tostring(id)) end
end
-- Effects are attached to the tracked unit, independent of the slower seat check.
local bright=true
local glow=true
local glowClock=0
local glowFault=false
local designs={"Classic red / blue","K9 perimeter","Amber left sweep","Amber right sweep","Blue split","White scene flood","Low glare red / blue","State Patrol blue / white","Crossfire","Amber center out","Blue double pulse","Rear guard","Red / blue pursuit sweep","Highway split", "Amber escort", "Blue orbit", "Red rear sweep", "Intersection clear", "Blue amber relay", "Scene perimeter"}
local design=1
local function drawGlow(dt)
    if not glow or glowFault or not lit or not valid(car) then return end
    glowClock=(glowClock+dt)%72
    local function lamp(x,y,z,r,g,b,power,reach)
        local ok,a,c,d=pcall(vise.native.call,"ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS","h,v3->v3",car,x,y,z)
        if not ok or type(a)~="number" or type(c)~="number" or type(d)~="number" then return end
        if bright then reach*=1.60;power*=3.15 end
        local drawn,err=pcall(vise.native.call,"GRAPHICS::DRAW_LIGHT_WITH_RANGE","v3,i32,i32,i32,f32,f32->",a,c,d,r,g,b,reach,power)
        if not drawn then glowFault=true;log("Reflections unavailable: "..tostring(err)) end
    end
    local t=glowClock
    local side=if t%.72<.36 then -1 else 1
    if bright and design<=7 and design~=3 and design~=4 and design~=6 and design~=7 then
        local a=if side<0 then 255 else 15
        local c=if side<0 then 18 else 255
        if design==5 then a=14;c=255 end
        lamp(-side*.88,2.12,.75,a,26,c,5.5,14)
        lamp(side*.88,-2.18,.85,a,26,c,5.5,14)
    end
    local power=7.6+1.8*math.sin(math.pi*(t%.36)/.36)
    if design==1 or design==7 then
        lamp(side*1.03,0,1.04,if side<0 then 255 else 12,18,if side<0 then 12 else 255,if design==7 then 2.1 else power,if design==7 then 10 else 26)
    elseif design==2 then
        lamp(side,1.2,1.18,if side<0 then 255 else 8,25,if side<0 then 16 else 255,power,20)
        lamp(-side,-2.1,.88,255,135,14,5.2,12)
    elseif design==3 or design==4 then
        local x=(math.floor(t%1.2/.3)-1.5)*.7
        lamp(if design==3 then -x else x,-2.3,1.05,255,122,6,6,10)
    elseif design==5 then
        lamp(side,1.6,.9,16,55,255,power,17)
        lamp(-side,-1.8,1.1,16,88,255,power*.7,13)
    elseif design==8 then
        lamp(side,0,1.45,15,55,255,10,24)
        lamp(-side,2.1,.84,210,235,255,6,15)
        lamp(-side,-2,.9,18,47,255,7,17)
    elseif design==9 then
        lamp(side,2,.9,255,12,12,9,20)
        lamp(-side,-2,1,18,32,255,9,20)
    elseif design==10 then
        local span=.15+1.02*(t%.92)/.92
        for _,dir in ipairs({-1,1}) do lamp(dir*span,-2.3,1,255,123,5,7,14) end
    elseif design==11 then
        local u=t%.96
        local strength=if u<.19 or (u>.32 and u<.51) then 10 else 1.5
        lamp(-1,.4,1.3,9,50,255,strength,22)
        lamp(1,-.4,1.3,9,50,255,strength,22)
    elseif design==12 then
        lamp(side,-2.4,1.1,255,125,4,9,16)
        lamp(-side,-2.1,.82,255,10,4,7,14)
    elseif design==13 then
        local sweep=math.sin(t*5)
        lamp(sweep,1.8,1.18,255,12,8,9,20)
        lamp(-sweep,-1.9,1.18,8,36,255,9,20)
    elseif design==14 then
        local a=math.sin(t*5)
        lamp(-1,1.8,1,255,14,18,6+4*a,18)
        lamp(1,-1.9,1,14,55,255,6-4*a,18)
    elseif design==15 then
        local x=math.sin(t*3.2)
        lamp(x,-2.3,1,255,140,6,8,15)
        lamp(-x,2.1,1,255,105,5,5,12)
    elseif design==16 then
        local x=math.sin(t*4)
        local y=math.cos(t*4)*2
        lamp(x,y,1.3,15,66,255,9,19)
        lamp(-x,-y,1.1,40,145,255,5,14)
    elseif design==17 then
        lamp(math.sin(t*4),-2.3,1,255,8,12,9,16)
        lamp(0,-2,1,255,80,6,3,10)
    elseif design==18 then
        lamp(side,2,1,255,35,24,8,16)
        lamp(-side,2,1,35,70,255,8,16)
        lamp(0,3,1,218,235,255,3+2*math.sin(t*4),14)
    elseif design==19 then
        lamp(side,.8,1.2,20,66,255,9,19)
        lamp(-side,-2.1,1,255,135,5,7,14)
    elseif design==20 then
        lamp(-1.4,0,1.6,225,235,255,5,12)
        lamp(1.4,0,1.6,225,235,255,5,12)
        lamp(0,-2.2,1,255,140,12,5+2*math.sin(t*3),13)
    elseif design==6 then
        lamp(0,3.6,1.65,245,247,255,5.4,15)
        lamp(0,-3.3,1.55,255,235,210,4,12)
    end
end


local horn=nil
local radio=nil
local exchange=0
local dispatch=0
local chatter=false
local delay=38
local function stopClip(id)
    if id and vise.audio and vise.audio.stop then pcall(vise.audio.stop,id) end
end
local function clip(name,vol,folder)
    if not vise.audio or not vise.audio.play_at or not vise.audio.stop then return nil end
    local ok,id=pcall(vise.audio.play_at,(folder or "PatrolAudio/")..name..".wav",0,0,0,{volume=vol})
    if ok and id then return id end
    log("Could not play "..name)
    return nil
end
local function activeClip(id)
    if not id or not vise.audio.playing then return false end
    local ok,active=pcall(vise.audio.playing,id)
    return ok and active
end
local officer=nil
local autoTalk=false
local cmdIndex,trafficIndex=0,0
local commands={1,2,7,8,5,6}
local traffic={11,9,10,3,4,12}
-- Speech and short pedestrian reactions. Florinida manages custody.
local replies=true
local pendingReply,answer=nil,nil
local lastVariant={}
local questions={21,22,15,23,24,16}
local questionIndex=0
local lastWitness=nil
local cue=nil
local function cancelReply()
    cue=nil
    pendingReply=nil
    stopClip(answer)
    answer=nil
end
local function position(h)
    local ok,x,y,z=pcall(vise.native.call,"ENTITY::GET_ENTITY_COORDS","h,b->v3",h,true)
    if ok and type(x)=="number" and type(y)=="number" and type(z)=="number" then return x,y,z end
end
local function nearby(me,person,radius)
    if not valid(me) or not valid(person) or me==person then return false end
    if call("ENTITY::IS_ENTITY_A_PED","h->b",person)~=true
        or call("PED::IS_PED_HUMAN","h->b",person)~=true
        or call("ENTITY::IS_ENTITY_DEAD","h->b",person)~=false
        or call("PED::_IS_PED_A_COP","h->b",person)==true then return false end
    local x,y,z=position(me)
    local a,b,c=position(person)
    if not x or not a then return false end
    local dx,dy,dz=a-x,b-y,c-z
    local dist2=dx*dx+dy*dy+dz*dz
    return math.abs(dz)<2.6 and dist2<=radius*radius
end
local function interlocutor()
    local me=call("PLAYER::PLAYER_PED_ID","->h")
    if not valid(me) then return nil end
    local who=buffer.create(32)
    local player=call("PLAYER::PLAYER_ID","->i32")
    if player and call("PLAYER::GET_PLAYER_INTERACTION_TARGET_ENTITY","i32,buf,b,b->b",player,who,true,false) then
        local person=buffer.readstring(who,0,16)
        if nearby(me,person,7) then return person end
        return nil
    end
    local x,y,z=position(me)
    if not x then return nil end
    local h=call("ENTITY::GET_ENTITY_HEADING","h->f32",me)
    if type(h)~="number" then return nil end
    local fx,fy=-math.sin(h),math.cos(h)
    buffer.fill(who,0,0)
    if call("PED::GET_CLOSEST_PED","v3,f32,b,b,buf,b,b,b,b->b",
        x+fx*1.8,y+fy*1.8,z,3.4,true,true,who,false,false,false,false) then
        local person=buffer.readstring(who,0,16)
        if nearby(me,person,5) then
            local a,b=position(person)
            if a and (a-x)*fx+(b-y)*fy>0 then return person end
        end
    end
    return nil
end
-- The shared inbox handles all popups. No native bottom-screen hints.
local function notify(title,msg)
    local message={title=title,text=msg,seconds=2.6}
    if vise.events and vise.events.emit then
        pcall(vise.events.emit,"patrol:prompt",message)
    end
end
if vise.events and vise.events.emit then
    pcall(vise.events.emit,"patrol:prompt",{ready=true,source="PatrolLights"})
end
-- Street dialogue. No changes to Florinida's custody records or tasks on mission peds.
local uniform={["48FA43A3052A9F80"]=true,["36CB5213A45139F9"]=true,["22E42094ED6623D4"]=true,["771F3F79D38015C0"]=true,["5F3CE8B799B5FDBD"]=true,["3B070EE77EACCE7E"]=true,["E30935864A8FDB5A"]=true}
local greetings=true
local plain=true
local gestures=true
local greetingDelay=8
local scanTick=0
local recent={}
local clock=0
local currentWitness=nil
local witnessVariant=0
local function role(p)
    if plain then return true end
    local m=string.upper(tostring(call("ENTITY::GET_ENTITY_MODEL","h->u64",p))):gsub("^0X","")
    return uniform[m]==true or call("PED::_IS_PED_A_COP","h->b",p)==true
end
local function available(p,c)
    return nearby(p,c,6)
        and call("PED::IS_PED_ON_FOOT","h->b",p)==true
        and call("PED::IS_PED_ON_FOOT","h->b",c)==true
        and call("PED::IS_PED_A_PLAYER","h->b",c)==false
        and call("ENTITY::IS_ENTITY_A_MISSION_ENTITY","h->b",c)==false
        and call("TASK::IS_PED_CUFFED","h->b",c)==false
        and not call("PED::IS_PED_IN_COMBAT","h,h->b",c,p)
        and not call("PED::IS_PED_FLEEING","h->b",c)
        and not call("PED::IS_PED_USING_ANY_SCENARIO","h,b->b",c,false)
        and not call("TASK::IS_PED_RUNNING","h->b",c)
        and (call("ENTITY::GET_ENTITY_SPEED","h->f32",c) or 9)<2.5
end
local function react(p,c,n)
    if not gestures or not available(p,c) then return end
    if n==1 or n==7 or n==104 then
        call("TASK::TASK_STAND_STILL","h,i32->",c,if n==104 then 7000 else 3500)
    elseif n==2 then
        call("TASK::TASK_HANDS_UP","h,i32,h,i32,i32->",c,4000,p,-1,0)
    elseif n~=105 and n~=16 then
        call("TASK::TASK_TURN_PED_TO_FACE_ENTITY","h,h,i32,f32,f32,f32->",c,p,2600,0,0,0)
    end
end
local phrases={"Stop! Police!","Show me your hands","Step out of the vehicle","Hands where I can see them","Hands behind your back","You are under arrest","Stay right there","Get down","License and registration","Why I pulled you over","Pull over","Free to go","Anyone need an ambulance?","Move back","What happened?","Thanks for your help","Request transport","Call for backup","Come with me","Take a seat","Ask to talk","Ask for a name","Which direction?","Vehicle description","Anything on you?","Give a warning"}
local topics={"Are you okay?","What did you hear or see?","How long have you been here?","Please wait here","Thanks, you can go","Did you get a plate?","Which way did they go?","Can you describe the car?","Will you give a statement?"}
local chats={"Radio check","Back in service","On scene","Switch channel"}
local streetText={[21]="Morning, Officer. Quiet shift so far?",[22]="Excuse me, Officer. Can I ask you something?",[23]="Officer, I'm glad you're here.",[24]="Hey, Officer. Everything okay around here?",[25]="Afternoon, Officer. Stay safe out there.",[26]="Officer, do you need me to move?",[27]="Evening, Officer. Thanks for checking on us.",[28]="Officer, is this street still open?",[29]="Sorry, Officer. I couldn't read it.",[30]="Only the last two digits, Officer. Seven, four.",[31]="Toward the highway, Officer.",[32]="They turned left at the lights, Officer.",[33]="A gray sedan, Officer. The rear window was cracked.",[34]="Officer, it was a white truck with a dent in the door.",[35]="Yes, Officer. I'll stay right here.",[36]="Sure, Officer. Let me get my glasses.",[11]="I'm shaken up, but I'm okay.",[12]="Give me a second. I'm a bit dizzy.",[13]="I heard a shout, then a car took off.",[14]="I turned around when I heard the tires squeal.",[15]="Just a few minutes.",[16]="I got here right before you did.",[17]="Okay, I'll wait here.",[18]="Sure. Can I sit down?",[19]="Thank you, officer.",[20]="All right. Take care."}
local response={"I'm stopping.", "Okay, my hands are up.", "All right, I'm getting out.", "You can see my hands.", "Okay, easy.", "Can I call somebody?", "I'll stay here.", "Okay, okay!", "My license is in my wallet.", "Was I speeding?", "I'll pull in up ahead.", "Thanks, officer.", "I'm okay. Check on the others.", "I'm moving back.", "I heard someone yelling. I didn't see who.", "No problem.", "", "", "I'll follow you.", "All right.", "Sure, what's wrong?", "I'd rather show you my ID.", "I lost sight of them at the corner.", "It went by too fast to tell.", "Just my keys and my phone.", "Understood. I'll be careful."}
local function streetAudio(c,n)
    if streetText[n] then notify("Civilian",streetText[n]) end
end
local function ask(n)
    local p=call("PLAYER::PLAYER_PED_ID","->h")
    local c=interlocutor()
    if not available(p,c) then
        notify("Quick Interview","Face a free pedestrian within 5 m. Use Y for police interaction.");return
    end
    cancelReply();stopClip(officer);stopClip(radio);radio=nil
    greetingDelay=45;recent[c]=clock+180;delay=math.max(delay,15)
    if c~=currentWitness then currentWitness=c;witnessVariant=math.random(0,1) end
    officer=nil;notify("Officer",topics[n])
    react(p,c,100+n)
    cue={person=c,line=(if n>5 then 17+2*n else 9+2*n)+witnessVariant,wait=1.5,timeout=10}
end
local function talkTick(dt)

    clock+=dt;scanTick-=dt;greetingDelay-=dt
    if vise.input.just_pressed("H") or vise.input.just_pressed("T") then
        greetingDelay=35;cue=nil;cancelReply();stopClip(officer);officer=nil
    end
    if cue then
        local q=cue
        q.timeout-=dt
        if q.timeout<=0 or not replies then cue=nil;return end
        if officer then return end
        q.wait-=dt
        if q.wait<=0 then
            cue=nil
            local p=call("PLAYER::PLAYER_PED_ID","->h")
            if available(p,q.person) then streetAudio(q.person,q.line) end
        end
        return
    end
    if scanTick>0 or greetingDelay>0 or not greetings or not replies then return end
    scanTick=1.2
    if officer or answer or radio or pendingReply or sound or horn then return end
    local p=call("PLAYER::PLAYER_PED_ID","->h")
    if not valid(p) or call("PED::IS_PED_ON_FOOT","h->b",p)~=true or not role(p) then return end
    if (call("ENTITY::GET_ENTITY_SPEED","h->f32",p) or 9)>1.65 or call("WEAPON::IS_PED_ARMED","h,i32->b",p,4)~=false then return end
    local c=interlocutor()
    if not c or (recent[c] or 0)>clock or not nearby(p,c,4.5) or not available(p,c) then return end
    for who,untilTime in pairs(recent) do if untilTime<=clock then recent[who]=nil end end
    recent[c]=clock+180;greetingDelay=24
    local hour=call("CLOCK::GET_CLOCK_HOURS","->i32")
    local n=math.random(1,8)
    if n==1 or n==5 or n==7 then
        n=if not hour then 3 elseif hour>=5 and hour<12 then 1 elseif hour>=12 and hour<18 then 5 else 7
    end
    react(p,c,0)
    streetAudio(c,n+20)
end
local function interviewMenu(b)
    local g=b:add_menu("patrol_interview","Quick Interview","Close F4 and press Y near a subject to open LPDFR interaction.")
    g:add_action("live_ai","9  |  Quick interview","Face a civilian on foot. Press 9 for each question.",function()
        notify("Quick interview","Close F4 and press 9 near a civilian.")
    end)
    for i,name in ipairs(topics) do
        local k=i
        g:add_action("ask"..k,name,"Speak to a nearby pedestrian and read a scripted response.",function() ask(k) end)
    end
    g:add_action("custody","Cuff / release  |  LPDFR","Use the LPDFR command panel near a stopped person.",function()
        notify("Custody shortcuts","Close F4. Hold right mouse near a stopped person, highlight Cuff and press 3. T opens the radio.")
    end)
    g:add_toggle("greetings","Automatic greetings","Approach slowly in police uniform. No more than one greeting every 24 seconds.",true,function(v) greetings=v end)
    g:add_toggle("plain","Recognize plainclothes officer","Enable if you use a story character. Switch off after duty.",true,function(v) plain=v end)
    g:add_toggle("react","Physical responses","Brief turns, pauses and hands up for nearby free pedestrians.",true,function(v) gestures=v end)
end

local function advanceDialogue(dt)
    if answer and not activeClip(answer) then answer=nil end
    if officer and not activeClip(officer) then officer=nil end
    local q=pendingReply
    if not q then return end
    q.timeout-=dt
    if q.timeout<=0 or not replies then pendingReply=nil;return end
    if officer then return end
    q.pause-=dt
    if q.pause>0 then return end
    pendingReply=nil
    local me=call("PLAYER::PLAYER_PED_ID","->h")
    if not nearby(me,q.person,7) or call("TASK::IS_PED_CUFFED","h->b",q.person)==true then return end
    if response[q.line] then notify("Civilian",response[q.line]) end
end
local function speak(n,target)
    cancelReply()
    stopClip(officer)
    stopClip(radio);radio=nil
    delay=math.max(delay,12)
    officer=nil;notify("Officer",phrases[n])
    greetingDelay=35
    if n==17 or n==18 then return end
    local person=target or interlocutor()
    if person and (n==1 or n==2 or n==7 or n==15 or n>=21) then react(call("PLAYER::PLAYER_PED_ID","->h"),person,n) end
    if not replies then return end
    if person and call("TASK::IS_PED_CUFFED","h->b",person)~=true then
        pendingReply={person=person,line=n,timeout=10,pause=1.4+(n%4)*.07}
    end
end


local function talkKeys()
    local key=vise.input.just_pressed
    if key(0x39) then
        local person=interlocutor()
        if not person or person~=lastWitness then questionIndex=0 end
        lastWitness=person
        if role(call("PLAYER::PLAYER_PED_ID","->h")) and available(call("PLAYER::PLAYER_PED_ID","->h"),person) then
            questionIndex=questionIndex%7+1
            ask(({1,2,6,7,8,9,5})[questionIndex])
            return
        end
        questionIndex=questionIndex%#questions+1
        speak(questions[questionIndex],person)
    elseif key(0xBD) then
        trafficIndex=trafficIndex%#traffic+1
        speak(traffic[trafficIndex])
    elseif autoTalk and key("I") then
        local me=call("PLAYER::PLAYER_PED_ID","->h")
        if valid(me) and not valid(call("PED::GET_VEHICLE_PED_IS_USING","h,b->h",me,false)) then speak(5) end
    end
end
local function transmit(n)
    cancelReply()
    stopClip(officer);officer=nil
    stopClip(radio)
    if n then
        exchange=n
        radio=nil;notify("Radio",chats[n])
    else
        dispatch=dispatch%12+1
        radio=clip("Dispatch"..dispatch,.66)
    end
    delay=58+(dispatch*13)%29
end
local function extraAudio(dt)
    talkKeys()
    advanceDialogue(dt)
    talkTick(dt)
    if vise.input.just_pressed("P") then transmit(exchange%4+1) end
    if radio and not activeClip(radio) then radio=nil end
    if horn and not activeClip(horn) then horn=nil end
    if chatter and lit and not radio and not horn and not sound and not officer and not answer and not pendingReply then
        delay-=dt
        if delay<=0 then transmit(nil) end
    end
end


local function reset()
    parked=false
    stopTone()
    if valid(car) then
        if lit then bar(0) end
        if quiet then mute(false) end
    end
    car=nil;lit=false;quiet=false;pending=0;check=0
end
local action=nil
local bridge=nil
local count=0
local codes="123456789ABCDEFGHIJK"
local function garageMenu(b,page)
    local g=b:add_menu("quick_cruiser","Police Mod Garage","Park in the driver seat. Pick a preset or edit the four rows below. Applying a police kit may replace workshop paint.")
    local presets={
        {"State Patrol",8,3,12,true},
        {"Crossfire response",9,2,11,true},
        {"Traffic split",10,4,10,true},
        {"Blue escort",11,1,8,true},
        {"Rear guard",12,4,7,true},
        {"Pursuit sweep",13,5,14,true},
        {"Night patrol",1,1,1,true},
        {"K9 response",2,2,2,true},
        {"Highway pursuit",5,3,3,true},
        {"Road closure",3,4,4,false},
        {"Scene lighting",6,5,6,false},
        {"Quiet patrol",7,1,1,false},
        {"Traffic diversion right",4,4,10,false},
        {"Traffic diversion left",3,4,10,false},
        {"Metro response",1,3,8,true},
        {"Rapid pursuit",5,2,9,true},
        {"Rescue escort",6,3,15,true},
        {"Night supervisor",7,5,12,false},
    }
    local function driver()
        local v,k=current()
        if not v then notify("Police Mod Garage","Sit in the driver seat of a supported patrol vehicle.");return end
        if (call("ENTITY::GET_ENTITY_SPEED","h->f32",v) or 9)>.55 then notify("Police Mod Garage","Park before customizing.");return end
        return v,k
    end
    local function refresh()
        g:set_label("design","Reflections  |  "..designs[design])
        g:set_label("bar","Bar pattern  |  "..pattern.." of 5")
        g:set_label("tone","Siren  |  "..tones[tone])
        g:set_label("bright",if bright then "Brightness  |  SUPER BRIGHT" else "Brightness  |  Standard")
    end
    local function apply(d,p,t,high)
        local v,k=driver()
        if not v then return end
        design=d;tone=t;bright=high;glow=true;glowClock=0;glowFault=false
        page:set_toggle("extra_glow",true)
        page:set_toggle("super",bright)
        stopTone()
        action=p;pattern=p;refresh()
        notify("Police Mod Garage",designs[d].." | "..tones[t].." | "..(if high then "Super bright" else "Standard")..". F4 > Patrol Lights controls the siren.")
    end
    g:add_action("wheels","Rims and stance  |  Page Up","Close F4, press Page Up and select Wheels & Tires in the vehicle menu.",function()
        notify("Wheels & Tires","Close F4. Page Up > Vehicle > Wheels & Tires. Choose rims, width, height or camber.")
    end)
    g:add_action("paint","Colour and livery  |  Page Up","Fit equipment first. Use Paint for colour or Mod Shop for supported wraps.",function()
        notify("Paint","Close F4. Page Up > Vehicle > Paint or Mod Shop > Paint & Wraps. Save under Saved Vehicles.")
    end)
    local first=0
    local function presetPage()
        g:set_label("bank",if first==0 then "Presets 1-9  |  Show 10-18" else "Presets 10-18  |  Show 1-9")
        for slot=1,9 do
            local r=presets[first+slot]
            local id="preset"..slot
            g:set_label(id,r[1])
            g._items_by_id[id].description=designs[r[2]].." / pattern "..r[3].." / "..tones[r[4]]..(if r[5] then " / super bright" else "")
        end
    end
    g:add_action("bank","Next presets","Switch garage pages without changing the car.",function()
        first=9-first
        presetPage()
    end)
    for i=1,9 do
        local slot=i
        g:add_action("preset"..slot,presets[slot][1],"Apply preset.",function()
            local r=presets[first+slot]
            apply(r[2],r[3],r[4],r[5])
        end)
    end
    presetPage()
    g:add_action("bright","Brightness","Toggle super bright reflections. More graphics work per frame.",function()apply(design,pattern,tone,not bright) end)
    g:add_action("design","Reflections","Next custom lighting effect.",function()apply(design%#designs+1,pattern,tone,bright) end)
    g:add_action("bar","Bar pattern","Next physical flash pattern.",function()apply(design,pattern%5+1,tone,bright) end)
    g:add_action("tone","Siren","Change the selected tone silently. Use Patrol Lights to start it.",function()apply(design,pattern,tone%#tones+1,bright) end)
    g:add_action("kit","Next police equipment kit","Cycles supported factory police presets. May reset paint and livery.",function()
        local v,k=driver()
        if not v then return end
        if not k then notify("Garage","No known equipment kit for this vehicle.");return end
        local i=if v==car then kitIndex%#k+1 else 1
        if v~=car then reset();car=v;kitIndex=#k end
        action="kit"
        notify("Garage","Requested police kit "..i.." of "..#k..".")
    end)
    local function saveKey()
        local v=driver()
        if not v or not vise.storage then return end
        local m=call("ENTITY::GET_ENTITY_MODEL","h->u64",v)
        if m then return "garage_"..tostring(m) end
    end
    g:add_action("save","Save favorite for this model","Stores reflections, physical pattern, tone and brightness.",function()
        local key=saveKey()
        if key then
            local ok,res=pcall(vise.storage.set,key,string.format("%s%d%d%d",codes:sub(design,design),pattern,tone,if bright then 1 else 0))
            notify("Police Mod Garage",if ok and res then "Favorite saved for this vehicle model." else "Save unavailable.")
        end
    end)
    g:add_action("restore","Load model favorite","Apply the saved lights, tone and brightness.",function()
        local key=saveKey()
        if not key then return end
        local ok,v=pcall(vise.storage.get,key)
        if not ok or type(v)~="string" or not v:match("^[1-9A-K][1-5][1-9]%d?[01]$") or tonumber(v:sub(3,-2))>#tones then notify("Garage","Save a favorite for this model first.");return end
        apply((codes:find(v:sub(1,1),1,true)),tonumber(v:sub(2,2)),tonumber(v:sub(3,-2)),v:sub(-1)=="1")
    end)
    g:add_action("saveB","Save setup B","Stores reflections, physical pattern, tone and brightness.",function()
        local key=saveKey();if key then key..="_B" end
        if key then
            local ok,res=pcall(vise.storage.set,key,string.format("%s%d%d%d",codes:sub(design,design),pattern,tone,if bright then 1 else 0))
            notify("Police Mod Garage",if ok and res then "Favorite saved for this vehicle model." else "Save unavailable.")
        end
    end)
    g:add_action("restoreB","Load setup B","Apply the saved lights, tone and brightness.",function()
        local key=saveKey();if key then key..="_B" end
        if not key then return end
        local ok,v=pcall(vise.storage.get,key)
        if not ok or type(v)~="string" or not v:match("^[1-9A-K][1-5][1-9]%d?[01]$") or tonumber(v:sub(3,-2))>#tones then notify("Garage","Save a favorite for this model first.");return end
        apply((codes:find(v:sub(1,1),1,true)),tonumber(v:sub(2,2)),tonumber(v:sub(3,-2)),v:sub(-1)=="1")
    end)
    g:add_action("saveC","Save setup C","Stores reflections, physical pattern, tone and brightness.",function()
        local key=saveKey();if key then key..="_C" end
        if key then
            local ok,res=pcall(vise.storage.set,key,string.format("%s%d%d%d",codes:sub(design,design),pattern,tone,if bright then 1 else 0))
            notify("Police Mod Garage",if ok and res then "Favorite saved for this vehicle model." else "Save unavailable.")
        end
    end)
    g:add_action("restoreC","Load setup C","Apply the saved lights, tone and brightness.",function()
        local key=saveKey();if key then key..="_C" end
        if not key then return end
        local ok,v=pcall(vise.storage.get,key)
        if not ok or type(v)~="string" or not v:match("^[1-9A-K][1-5][1-9]%d?[01]$") or tonumber(v:sub(3,-2))>#tones then notify("Garage","Save a favorite for this model first.");return end
        apply((codes:find(v:sub(1,1),1,true)),tonumber(v:sub(2,2)),tonumber(v:sub(3,-2)),v:sub(-1)=="1")
    end)
    for n=1,6 do
        local slot=n
        g:add_action("kit"..slot,"Fit equipment kit "..slot,"Model-specific factory setup. May reset paint and livery.",function()
            local v,k=driver()
            if not v then return end
            if not k or not k[slot] then notify("Garage","Available kits for this model: "..(if k then #k else 0));return end
            if v~=car then reset();car=v end
            kitIndex=slot-1
            action="kit"
        end)
    end
    refresh()
    return refresh
end
local syncGarage=nil
local lightPage=nil

local menuOK,reason=pcall(function()
    local b=require("menu_bridge").new()
    local page=b:add_menu("patrol_lights","Patrol Lights","Driver controls for police vehicles")
    lightPage=page
    page:add_action("stages","Cycle lights and siren  [G]","Tap once for lights, again for siren, then off. O shuts both off.",function() action="stage" end)
    page:add_action("lights","Lights only","Lights stay on silently when you exit. Select again in the car to turn them off.",function() action="L" end)
    page:add_action("kit","Next police preset","Apply the next police kit to the vehicle you are driving. Also turns the lights on.",function() action="kit" end)
    page:add_action("mute","Next siren tone  [ . ]","21 tones. Open Patrol Audio to pick one by name.",function() action="M" end)
    page:add_action("quiet","Siren on/off","Keep the light bar on.",function() action="J" end)
    for i=1,5 do
        local n=i
        page:add_action("pattern"..n,"Flash pattern "..n,"Comma cycles patterns.",function() action=n end)
    end
    page:add_toggle("extra_glow","Custom light reflections","Add a pool of light around the car, including while parked.",true,function(v) glow=v;glowFault=false end)
    for i,title in ipairs(designs) do
        local n=i
        page:add_action("glow"..n,title,"Select Lights only to activate.",function()
            if not current() then return end
            design=n;glowClock=0;glowFault=false
            glow=true;page:set_toggle("extra_glow",true)
            if not lit then action=pattern end
            log("Lighting effect: "..designs[n])
        end)
    end
    page:add_toggle("super","Super bright reflections","Stronger reflections, plus front and rear lights on standard, blue and K9 patterns.",true,function(v) bright=v;glowFault=false end)
    syncGarage=garageMenu(b,page)
    local audioPage=b:add_menu("patrol_audio","Patrol Audio","21 sirens. Use O to stop. For live calls, use LPDFR on M or T.")
    audioPage:add_action("airhorn","Air horn","Play a short blast while driving a patrol car.",function() if current() and not activeClip(horn) then horn=clip("AirHorn",1) end end)
    for i,name in ipairs(tones) do
        local n=i
        audioPage:add_action("tone"..n,name,"Lights and siren. O stops.",function() action="tone"..n end)
    end

    for i,label in ipairs(chats) do
        local n=i
        audioPage:add_action("ptt"..n,label,"Show a radio message.",function() transmit(n) end)
    end
    audioPage:add_action("listen","Hear dispatch","Play the next background transmission.",function() transmit(nil) end)
    audioPage:add_toggle("background","Occasional dispatch","While lights are on and the siren is quiet. Does not assign calls.",false,function(v) chatter=v end)
    audioPage:add_action("silence","Stop transmission","Cut the current voice clip.",function() stopClip(radio);radio=nil end)
    local voice=b:add_menu("patrol_voice","Officer Voice","9 interviews a nearby civilian. Y opens LPDFR interaction. Minus (-) cycles traffic lines.")
    voice:add_toggle("replies","Civilian replies","Nearby civilians can answer after your officer finishes. These are scripted responses.",true,function(v) replies=v;if not v then cancelReply() end end)
    voice:add_toggle("cuffvoice","Optional command on I","Show a command caption. Use the LPDFR command panel for cuffs.",false,function(v) autoTalk=v end)

    for i,label in ipairs(phrases) do
        local n=i
        voice:add_action("line"..n,label,"Show this line.",function() speak(n) end)
    end


    interviewMenu(b)
    bridge=b
end)
if not menuOK then log("Keyboard only: "..tostring(reason)) end
-- Keep polling commands even if the combined VISE menu file is busy.
-- A failed refresh must not cause a full rebuild on every poll.
local retryAt,failed=0,false
local function publish()
    local ok,sent=pcall(bridge.sync,bridge,true)
    if not ok or not sent then
        -- Keep all IDs and callbacks even when the full description list is too large.
        ok,sent=pcall(function()
            local compact=bridge:to_json():gsub(',"description":"[^"\\]*"','')
            if vise.menu.sync(compact) then bridge._dirty=false;return true end
            return false
        end)
    end
    if ok and sent then
        if failed then log("Police extras menu restored") end
        retryAt,failed=0,false
    else
        if not failed then log("Menu publish failed. Retrying in 180 ticks.") end
        retryAt,failed=count+180,true
    end
end
local function poll()
    if not bridge then return end
    count+=1
    if count%6==1 then
        if count==1 then publish() end
        bridge:poll()
        if syncGarage then syncGarage() end
        if lightPage then
            lightPage:set_label("quiet",if sound then "Siren on/off  |  ACTIVE" else "Siren on/off")
        end
        if count>1 and count>=retryAt and (failed or count%600==1 or bridge:is_dirty()) then publish() end
    end
end
-- LPDFR observes the actual vehicle switch. Give it a single edge per press
-- and leave the siren mute and second-tap restore to its own state machine.
local function releaseCustom()
    stopTone()
    car=nil;lit=false;quiet=false;parked=false;parkedReport=false
    report=false;pending=0;check=0
end
local pollFault=false
local function driverTick()
    if bridge then
        local ok,err=pcall(poll)
        if not ok and not pollFault then log("Menu polling failed: "..tostring(err)) end
        pollFault=not ok
    end
    local cmd=action;action=nil
    local key=vise.input.just_pressed
    local stage=cmd=="stage" or (not cmd and key("G"))
    local off=key("O")
    local changePattern=not cmd and key(0xBC)
    local changeTone=not cmd and key(0xBE)
    local shortcut=changePattern or changeTone
    if stage or off or shortcut then
        local v=current()
        if not v then return end
        if off or stage then
            local on=call("VEHICLE::IS_VEHICLE_SIREN_ON","h->b",v)
            if stage and not off and on==nil then return end
            if car==v then releaseCustom() elseif car then reset() end
            if not off then
                call("VEHICLE::_SET_VEHICLE_SPECIAL_LIGHTS","h,b->",v,not on)
                log("Requested next LPDFR light stage")
            end
            return
        end
        cmd=if changePattern then pattern%5+1 else "M"
    end
    local lights,cycle,silent=cmd=="L",type(cmd)=="number",cmd=="M"
    local chosen=type(cmd)=="string" and tonumber(string.match(cmd,"^tone(%d+)$"))
    if chosen and (chosen<1 or chosen>#tones) then return end
    local toggle=cmd=="J"
    local nextKit=cmd=="kit"
    local pressed=lights or cycle or silent or toggle or nextKit or chosen
    if not pressed and not car then return end
    if car and key("N") then
        if parked then reset();return end
        stopTone()
        if quiet and valid(car) then mute(false) end
        car=nil;lit=false;quiet=false;pending=0;check=0
        return
    end
    if not pressed and pending==0 and check>0 then check-=1;return end
    local veh,kits=current()
    -- Keep one parked unit under control until the driver returns or changes.
    if not veh and lit and valid(car) then
        local driver=call("VEHICLE::GET_PED_IN_VEHICLE_SEAT","h,i32->h",car,-1)
        if not valid(driver) or driver==call("PLAYER::PLAYER_PED_ID","->h") then
            if not parked then
                stopTone()
                parked=true
                parkedReport=true
                quiet=true
                pending=0
                report=false
                log("Parked: lights on, siren silent")
            end
            mute(true)
            local active=call("VEHICLE::IS_VEHICLE_SIREN_ON","h->b",car)
            if active~=true or parkedReport then
                bar(pattern)
                mute(true)
            end
            if parkedReport then
                parkedReport=false
                report=true
            elseif report then
                report=false
                local audio=call("VEHICLE::IS_VEHICLE_SIREN_AUDIO_ON","h->b",car)
                log("Parked readback: lights="..tostring(active)..", audio="..tostring(audio))
            end
            check=10
            return
        end
    end
    if veh~=car then reset();kitIndex=1 end
    if parked then
        parked=false
        if call("VEHICLE::IS_VEHICLE_SIREN_ON","h->b",car)==false then
            bar(pattern)
            mute(true)
        end
        log("Driver returned")
    end
    if not veh then
        if pressed then log("Select the driver seat in a police vehicle") end
        return
    end
    if nextKit and not kits then log("No police preset for this model");return end
    if kits and pressed and not shortcut and (nextKit or (not lit and call("VEHICLE::_IS_LAW_ENFORCEMENT_VEHICLE","h->b",veh)~=true)) then
        if nextKit then kitIndex=kitIndex%#kits+1 end
        if not kits[kitIndex] then kitIndex=1 end
        call("VEHICLE::_APPLY_VEHICLE_PRESET_BY_HASH","h,u32->",veh,kits[kitIndex])
        log("Police preset "..kitIndex.." of "..#kits)
    end
    car=veh
    if pressed then
        if silent or toggle or chosen then
            quiet=true
            mute(true)
            if toggle and (sound or tone==0) then
                stopTone()
                log("Siren muted")
            else
                if chosen then tone=chosen elseif silent then tone=tone%#tones+1 end
                if not lit then lit=true;bar(pattern);mute(true) end
                playTone()
            end
        else
            local was=lit or call("VEHICLE::IS_VEHICLE_SIREN_ON","h->b",car)==true
            if cycle then pattern=if type(cmd)=="number" then cmd else pattern%5+1 end
            lit=nextKit or cycle or not lit
            pending=0
            if lit then
                quiet=true
                mute(true)
                if was and not cycle then bar(0);pending=8 else bar(pattern);mute(true) end
                log("Silent pattern "..tostring(pattern))
            else
                stopTone();bar(0);mute(true);quiet=true
                log("Light bar off, siren muted")
            end
        end
        report=true; check=10
    elseif pending>0 then
        pending-=1
        if pending<=0 then pending=0;bar(pattern);mute(quiet);check=10 end
    else
        if sound=="local" then
            remaining-=0.11
            if remaining<=0 then playTone() end
        elseif sound then
            local ok,active=pcall(vise.audio.playing,sound)
            if not ok then stopTone() elseif not active then playTone() end
        end
        if quiet then mute(true) end
        if report then
            report=false
            local light=call("VEHICLE::IS_VEHICLE_SIREN_ON","h->b",car)
            local audio=call("VEHICLE::IS_VEHICLE_SIREN_AUDIO_ON","h->b",car)
            log("Vehicle readback: lights="..tostring(light)..", audio="..tostring(audio))
        end
        check=15
    end
    if not lit and not quiet then car=nil end
end
vise.on_tick(function(dt)
    local elapsed=math.clamp(tonumber(dt) or .016,0,.25)
    driverTick()
    extraAudio(elapsed)
    drawGlow(elapsed)
end)
if vise.on_unload then vise.on_unload(function()
    cancelReply()
    stopClip(radio);stopClip(horn);stopClip(officer)
    reset()
end) end
log("Ready / G stages / comma patterns / period 21 tones / O off / F4 garage / 9 Quick Interview")
