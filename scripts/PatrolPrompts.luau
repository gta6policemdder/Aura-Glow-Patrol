-- Patrol Inbox. One card per frame, no full-width help banners or input capture.
local bridge=require("menu_bridge").new()
local page=bridge:add_menu("patrol_inbox","Patrol Inbox","Read the latest five patrol messages. Select a message to show it again.")
local ready,Draw=pcall(require,"ui_kit_draw")
local screenOK,Game=pcall(require,"ui_kit_game")
local visible=true
local history={}
local current,remaining=nil,0
local blank=false
local refresh=false
local previous,cooldown=nil,0
local delay,resize=0,0
local function log(s) vise.log("Patrol Inbox: "..tostring(s)) end
if vise.storage and vise.storage.get then
    local ok,value=pcall(vise.storage.get,"patrol_cards")
    if ok and value=="off" then visible=false end
end
local function close()
    if current then blank=true end
    current=nil;remaining=0
end
local function show(m,secs)
    current=m;remaining=secs;blank=false
end
local function update()
    for i=1,5 do
        local key="last"..i
        local item=history[i]
        page:set_label(key,if item then i.."  |  "..item.title.."  -  "..item.text else i.."  |  No message")
        page._items_by_id[key].description=if item then item.text else "New patrol messages appear here."
    end
    refresh=false
end
page:add_toggle("cards","Show compact prompts","Switch off for inbox only. Dispatch offer buttons stay available.",visible,function(v)
    visible=v
    if not v then close() end
    if vise.storage and vise.storage.set then pcall(vise.storage.set,"patrol_cards",if v then "on" else "off") end
end)
page:add_action("close","Dismiss prompt","Hide the current card and keep the message here.",close)
for j=1,5 do
    local k=j
    page:add_action("last"..k,k.."  |  No message","New patrol messages appear here.",function()
        if history[k] then show(history[k],6) end
    end)
end
page:add_action("clear","Clear history","Clear the five messages from this session.",function()
    table.clear(history);close();previous=nil;cooldown=0;refresh=true
end)
local function receive(m)
    if type(m)~="table" then return end
    if m.source and m.ready==true then log("connected "..tostring(m.source));return end
    if type(m.title)~="string" or type(m.text)~="string" or #m.text==0 then return end
    if previous and cooldown>0 and previous.title==m.title and previous.text==m.text then return end
    local entry={title=string.sub(m.title,1,72),text=string.sub(m.text,1,240)}
    cooldown=4;previous=entry
    if history[1] and history[1].title==entry.title and history[1].text==entry.text then
        history[1]=entry
    else
        table.insert(history,1,entry)
        if #history>5 then table.remove(history) end
    end
    refresh=true
    if visible and not m.silent then show(entry,math.clamp(tonumber(m.seconds) or 3,2,6)) end
end
local bg={10,24,40,.96}
local teal={103,230,220,1}
local white={241,248,255,1}
local muted={185,207,225,1}
local heading={size=18,bold=true,color=teal,max_width=314}
local badge={size=16,bold=true,color=muted,align="right"}
local body={size=20,color=white,max_width=426}
local function linesFor(text)
    local lines={}
    local row=""
    for word in text:gmatch("%S+") do
        local nextRow=if row=="" then word else row.." "..word
        if row~="" and Draw.measure(nextRow,20)>422 then
            if #lines==2 then
                table.insert(lines,row.." ...")
                return lines
            end
            table.insert(lines,row);row=word
        else row=nextRow end
    end
    if row~="" then table.insert(lines,row) end
    return lines
end
local function render(dt)
    if not current then
        if blank and Draw.backend()=="overlay" then Draw.begin_frame(dt);Draw.end_frame() end
        blank=false;return
    end
    if resize<=0 then
        resize=5
        if screenOK then
            local ok,w,h=pcall(Game.screen)
            if ok and w and h then Draw.set_screen(w,h) end
        end
    end
    Draw.begin_frame(dt)
    if Draw.backend()=="record" then
        Draw.end_frame();error("HUD unavailable")
    end
    local m=current
    if not m.lines then
        m.lines=linesFor(m.text)
        m.head=string.upper(m.title)
    end
    local x,y=Draw.width()-502,194
    local gap=math.max(24,Draw.line_height(20))
    local height=55+gap*#m.lines
    Draw.rect(x,y,460,height,bg)
    Draw.rect(x,y,4,height,teal)
    Draw.text(m.head,x+18,y+10,heading)
    Draw.text("F4   INBOX",x+442,y+11,badge)
    for i,line in ipairs(m.lines) do Draw.text(line,x+18,y+37+(i-1)*gap,body) end
    Draw.end_frame()
end
assert(vise.events and vise.events.on and vise.events.emit,"Patrol Inbox requires VISE events")
vise.events.on("patrol:prompt",receive)
bridge:sync(true)
vise.on_tick(function(dt)
    dt=math.clamp(tonumber(dt) or .016,0,.25)
    delay-=dt;cooldown-=dt;resize-=dt
    if delay<=0 then
        delay=.16
        bridge:poll()
        if refresh then update() end
        if bridge:is_dirty() then bridge:sync() end
    end
    if current then
        remaining-=dt
        if remaining<=0 then close() end
    end
    if ready and (current or blank) then
        local ok,reason=pcall(render,dt)
        if not ok then
            ready=false;close()
            log("Inbox only / "..tostring(reason))
        end
    end
end)
log(if ready then "ready / compact prompts" else "ready / inbox only")
