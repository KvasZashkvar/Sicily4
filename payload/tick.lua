-- Sicily4 / Chapter 1 square. Only this local file is executable.
-- The bridge passes decimal numbers, never Lua source or entity names.
local root = "Sicily4/"
local function readFrame()
    local f = io.open(root .. "in.txt", "r")
    if not f then return end
    local line = f:read("*l")
    f:close()
    if not line or #line > 600 then return end
    local a = {}
    for token in line:gmatch("%S+") do
        local n = tonumber(token)
        if not n or n ~= n then return end
        a[#a + 1] = n
    end
    -- heartbeat, epoch, active, deaths, models, number of peers, [slot,x,y,z,dx,dy]...
    if not a[6] or a[6] < 0 or a[6] > 3 or #a ~= 6 + 6*a[6] then return end
    return a
end

local function writeFrame(epoch, status, pos, dir, seen, down, count)
    local f = io.open(root .. "out.txt", "w")
    if not f then return end
    pos, dir = pos or {x=0,y=0,z=0}, dir or {x=0,y=0}
    f:write(string.format("%.0f %d %.3f %.3f %.3f %.4f %.4f %.0f %.0f %d\n",
        epoch, status, pos.x, pos.y, pos.z, dir.x, dir.y, seen or 0, down or 0, count or 0))
    f:close()
end

local function actor(name)
    local e = game.entitywrapper:GetEntityByName(name)
    if e and e:IsValid() then return e end
end

local function has(bits, bit)
    return bits % (2*bit) >= bit
end

local function dist2(a, b)
    return (a.x-b.x)^2 + (a.y-b.y)^2 + (a.z-b.z)^2
end

local function release(s)
    for _, id in pairs(s.icons) do
        pcall(function() game.navigation:UnregisterIconPos(id) end)
    end
    s.icons, s.models, s.slots = {}, {}, {}
end

local function newState(epoch)
    return {epoch=epoch, seen=0, down=0, ticks=0, ids={}, applied={},
            icons={}, slots={}, models={}, index=1, silent=0}
end

-- Experimental visual stand-ins: reject known mission actors and non-civilians.
-- Keep GUIDs only; never hold an engine wrapper across frames.
local function protectedActors()
    local skip = {}
    local function exclude(name)
        local a = actor(name)
        if a then skip[tostring(a:GetGuid())] = true end
    end
    for _, name in ipairs({"corporal", "angelo", "williams"}) do exclude(name) end
    for i=1,24 do
        exclude("sicMan"..i)
        exclude("sicWoman"..i)
        exclude("itSoldier"..i)
    end
    return skip
end

local function civilian(e)
    return e and e:IsValid() and e:IsActive() and not e:IsDeath()
        and e:GetAIType() == enums.AI_TYPE.CIVILIAN
end

local function model(s, slot, pos, dir, playerPos)
    if not coopWrapEntity or dist2(pos,playerPos) > 90^2 then return false end
    local id = s.slots[slot]
    local e = id and game.entitywrapper:GetEntityByGUID(id)
    if not civilian(e) or tostring(e:GetGuid()) ~= tostring(id) then
        if id then s.models[tostring(id)] = nil end
        s.slots[slot] = nil
        if s.index > 120 or s.ticks % 2 ~= 0 then return false end
        if not s.skip then s.skip = protectedActors() end
        local candidate = coopWrapEntity(14, s.index)
        s.index = s.index + 1
        if not civilian(candidate) or dist2(candidate:GetPos(),playerPos) > 70^2 then return false end
        id = candidate:GetGuid()
        if not id or s.models[tostring(id)] or s.skip[tostring(id)] then return false end
        s.models[tostring(id)] = true
        s.slots[slot], e = id, candidate
    end
    e:SetPos(Math:newVector(pos.x, pos.y, pos.z))
    if dir.x^2 + dir.y^2 > 0.1 then e:SetDir(Math:newVector(dir.x,dir.y,0)) end
    return true
end

local function teammates(s, data, pos)
    local count = 0
    for i=7,#data,6 do
        local slot = data[i]
        local p = {x=data[i+1],y=data[i+2],z=data[i+3]}
        local d = {x=data[i+4],y=data[i+5]}
        if s.ticks % 4 == 1 then
            pcall(function()
                if s.icons[slot] then game.navigation:UnregisterIconPos(s.icons[slot]) end
                s.icons[slot] = game.navigation:RegisterIconPos(p.x,p.y,1,1,"P"..slot,true)
            end)
        end
        if data[5] == 1 then
            local ok, shown = pcall(model, s, slot, p, d, pos)
            if ok and shown then count = count + 1 end
        end
    end
    return count
end

local function soldier(s, i, shared, active, pos)
    local a = actor("itSoldier"..i)
    if not a then return end
    local id, bit = tostring(a:GetGuid()), 2^(i-1)
    if s.ids[i] and s.ids[i] ~= id then return end
    if a:IsDeath() then
        if active and s.ids[i] and not has(s.down, bit) then s.down = s.down + bit end
        return
    end
    if not a:IsActive() or a:GetAIType() ~= enums.AI_TYPE.ENEMY
        or dist2(a:GetPos(),pos) > 120^2 then return end
    if not s.ids[i] then
        s.ids[i] = id
        s.seen = s.seen + bit
    end
    if active and has(shared, bit) and not s.applied[i] then
        a.health = 0
        s.applied[i] = true
    end
end

local function tick()
    local data = readFrame()
    local s = Sicily4State
    if not data or (s and s.pulse == data[1]) then
        if s then
            s.silent = s.silent + 1
            if s.silent >= 12 then release(s); Sicily4State = nil end
        end
        return
    end
    local epoch = data[2]
    if not s or s.epoch ~= epoch then
        if s then release(s) end
        s = newState(epoch)
        Sicily4State = s
    end
    s.silent, s.pulse = 0, data[1]
    if not game or not game.game or not game.entitywrapper or epoch == 0 then
        return writeFrame(epoch,0)
    end
    local p = game.game:GetActivePlayer()
    if not p or not p:IsValid() or not p:IsActive() or p:IsDeath() then
        release(s)
        Sicily4State = nil
        return writeFrame(epoch,0)
    end
    local pos, dir = p:GetPos(), p:GetDir()
    if not actor("corporal") or not (actor("williams") or actor("angelo")) then
        release(s)
        Sicily4State = nil
        return writeFrame(epoch,1,pos,dir)
    end
    local active = data[3] == 1
    s.ticks = s.ticks + 1
    for i=1,24 do soldier(s,i,data[4],active,pos) end
    local models = 0
    if active then models = teammates(s,data,pos) end
    writeFrame(epoch, s.seen > 0 and 2 or 3, pos, dir, s.seen, s.down, models)
end

local ok, err = pcall(tick)
if not ok then
    if not Sicily4LastError or Sicily4LastError ~= tostring(err) then
        Sicily4LastError = tostring(err)
        local f = io.open(root.."error.txt","w")
        if f then f:write(Sicily4LastError); f:close() end
    end
    writeFrame(0,4)
end
