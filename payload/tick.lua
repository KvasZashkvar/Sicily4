-- Sicily4 / Chapter 1 square & teammate stand-ins. Only this local file is executable.
-- Driven at 60Hz by native dxgi.dll over localhost UDP (no in.txt / out.txt file I/O).
local root = "Sicily4/"

local function sendFrame(epoch, status, pos, dir, seen, down, count, state)
    if not sicily4_send then return end
    pos, dir = pos or {x=0,y=0,z=0}, dir or {x=0,y=0}
    sicily4_send(string.format("%.0f %d %.3f %.3f %.3f %.4f %.4f %.0f %.0f %d %d",
        epoch or 0, status or 0, pos.x, pos.y, pos.z, dir.x, dir.y,
        seen or 0, down or 0, count or 0, state or 0))
end

local function dbg(msg)
    local f = io.open(root .. "debug.txt", "a")
    if f then f:write(msg .. "\n"); f:close() end
end

local function dbgOnce(s, key, msg)
    if not s.logged[key] then
        s.logged[key] = true
        dbg(msg)
    end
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

local function restoreActor(id)
    local e = id and game.entitywrapper:GetEntityByGUID(id)
    if e and e:IsValid() then
        pcall(function() e:Stop() end)
        pcall(function() e:ScriptControl(false) end)
        pcall(function() e:SetDemigod(false) end)
        pcall(function() e:EnableInjury(true) end)
        pcall(function() e:BlockSpeech(false) end)
        pcall(function() e:DespawnImmunity(false) end)
    end
end

local function release(s)
    for _, id in pairs(s.icons) do
        pcall(function() game.navigation:UnregisterIconPos(id) end)
    end
    for slot, id in pairs(s.slots) do
        if not (s.nativeSlots and s.nativeSlots[slot]) then
            restoreActor(id)
        end
    end
    if sicily4_despawn_peers then
        pcall(sicily4_despawn_peers)
    end
    s.icons, s.models, s.slots, s.nativeSlots, s.prev, s.weapons, s.moving, s.claimTick = {}, {}, {}, {}, {}, {}, {}, {}
end

local function newState(epoch)
    return {epoch=epoch, seen=0, down=0, ticks=0, ids={}, applied={},
            icons={}, slots={}, nativeSlots={}, models={}, prev={}, weapons={}, moving={},
            claimTick={}, lastWpn=-1, lastAmmoSpace=nil, fireHold=0,
            index=1, phase=1, silent=0, logged={}}
end

-- Never hijack the active player, mission allies, or synced soldiers.
local function criticalActors(player)
    local skip = {}
    local function exclude(e)
        if e and e:IsValid() then
            local g = e:GetGuid()
            if g then skip[tostring(g)] = true end
        end
    end
    exclude(player)
    for _, name in ipairs({"corporal", "angelo", "williams"}) do exclude(actor(name)) end
    for i=1,24 do exclude(actor("itSoldier"..i)) end
    return skip
end

local function namedCrowd()
    local crowd = {}
    for i=1,24 do
        for _, prefix in ipairs({"sicMan", "sicWoman"}) do
            local a = actor(prefix..i)
            if a then
                local g = a:GetGuid()
                if g then crowd[tostring(g)] = true end
            end
        end
    end
    return crowd
end

local function aliveActor(e)
    return e and e:IsValid() and e:IsActive() and not e:IsDeath()
end

local function prepareStandIn(s, slot, e, inSquare)
    pcall(function() e:DespawnImmunity(true) end)
    pcall(function() e:Show(true) end)
    pcall(function() e:ShowModel(true) end)
    pcall(function() e:SetDemigod(true) end)
    pcall(function() e:EnableInjury(false) end)
    pcall(function() e:SetReactions(false, false, false) end)
    pcall(function() e:SetAggressivity(0) end)
    pcall(function() e:BlockSpeech(true) end)
    pcall(function() e:ScriptControl(true) end)
    pcall(function() e:AnimationReset() end)
    pcall(function() e:AnimStop() end)
    pcall(function() e:Stop() end)
    pcall(function() e:InventorySetUnlimitedAmmo(true) end)
    local okType, aiType = pcall(function() return e:GetAIType() end)
    dbgOnce(s, "info"..slot, "slot " .. slot .. " aiType=" .. tostring(aiType) .. " (ok=" .. tostring(okType) .. ")")
    if inSquare then
        local okH, hasM = pcall(function() return e:HasModel("vitarmy") end)
        local okC, resC = pcall(function() return e:ChangeModel("vitarmy") end)
        dbgOnce(s, "model"..slot, "slot " .. slot .. " HasModel(vitarmy)=" .. tostring(okH) .. ":" .. tostring(hasM)
            .. " ChangeModel=" .. tostring(okC) .. ":" .. tostring(resC))
    end
end

local function claim(s, slot, e, source, inSquare)
    local id = e:GetGuid()
    if not id then return false end
    local key = tostring(id)
    if s.models[key] or s.skip[key] then return false end
    s.models[key] = true
    s.slots[slot] = id
    s.weapons[slot] = -1
    s.moving[slot] = false
    s.prev[slot] = nil
    s.claimTick[slot] = s.ticks
    prepareStandIn(s, slot, e, inSquare)
    dbgOnce(s, "claim"..slot, "slot " .. slot .. " claimed via " .. source .. " guid=" .. key)
    return e
end

local function findStandIn(s, slot, player, playerPos, inSquare)
    if not s.skip then
        s.skip = criticalActors(player)
        s.crowd = namedCrowd()
    end
    -- Phase 1: prefer non-enemy humans that already have combat capability or are non-civilian allies
    -- (excluding critical story actors) via coopWrapEntity
    if coopWrapEntity and s.phase == 1 then
        for _=1,16 do
            if s.index > 160 then
                s.phase = 2
                s.index = 1
                break
            end
            local ok, cand = pcall(coopWrapEntity, 14, s.index)
            s.index = s.index + 1
            if ok and aliveActor(cand) and cand:GetAIType() ~= enums.AI_TYPE.ENEMY
                and cand:GetAIType() ~= enums.AI_TYPE.CIVILIAN
                and dist2(cand:GetPos(), playerPos) <= 200^2 then
                local got = claim(s, slot, cand, "ally_human", inSquare)
                if got then return got end
            end
        end
    elseif s.phase == 1 then
        s.phase = 2
        s.index = 1
    end
    -- Phase 2: Chapter 1 background crowd (sicMan1..24 / sicWoman1..24) via native Lua API
    if s.phase == 2 then
        for i=1,24 do
            for _, prefix in ipairs({"sicMan", "sicWoman"}) do
                local cand = actor(prefix..i)
                if aliveActor(cand) then
                    local got = claim(s, slot, cand, prefix..i, inSquare)
                    if got then return got end
                end
            end
        end
        s.phase = 3
        s.index = 1
    end
    -- Phase 3: any alive non-critical, non-enemy human via coopWrapEntity
    if coopWrapEntity and s.phase == 3 then
        for _=1,16 do
            if s.index > 160 then
                s.phase = 1
                s.index = 1
                dbgOnce(s, "none"..slot, "slot " .. slot .. " no stand-in found in full scan (wrap=" .. tostring(coopWrapEntity ~= nil) .. ")")
                break
            end
            local ok, cand = pcall(coopWrapEntity, 14, s.index)
            s.index = s.index + 1
            if ok and aliveActor(cand) and cand:GetAIType() ~= enums.AI_TYPE.ENEMY
                and dist2(cand:GetPos(), playerPos) <= 220^2 then
                local got = claim(s, slot, cand, "human", inSquare)
                if got then return got end
            end
        end
    elseif s.phase == 3 then
        s.phase = 2
    end
    return nil
end

local function hasWeaponInHand(e)
    local ok, v = pcall(function() return e:HaveFireWeaponInHand() end)
    return ok and v == true
end

local function syncWeapon(s, slot, e, weapon)
    s.wpnTick = s.wpnTick or {}
    s.drawingUntil = s.drawingUntil or {}
    if weapon > 1 and hasWeaponInHand(e) then
        if s.drawingUntil[slot] then
            s.drawingUntil[slot] = nil
            dbgOnce(s, "inhand_"..slot.."_"..weapon, "slot " .. slot .. " WEAPON IN HAND! wpn=" .. weapon .. " sel=" .. tostring(e:InventoryGetSelected()))
        end
        if s.weapons[slot] == weapon then return false end
    end
    if s.weapons[slot] == weapon then
        if weapon <= 1 then return false end
        -- Let the in-flight InventorySelect AI command finish without interrupting it.
        if s.drawingUntil[slot] and s.ticks < s.drawingUntil[slot] then
            return true
        end
        if s.ticks - (s.wpnTick[slot] or 0) < 12 then return false end
    end
    s.weapons[slot] = weapon
    s.wpnTick[slot] = s.ticks
    if weapon > 1 then
        local okA, resA = pcall(function() return e:InventoryAddWeapon(weapon, 999) end)
        pcall(function() e:InventoryAddAmmo(weapon, 999) end)
        pcall(function() e:InventorySetUnlimitedAmmo(true) end)
        local okS1, resS1 = pcall(function() return e:InventorySelect(weapon, true, true) end)
        if not hasWeaponInHand(e) then
            pcall(function() e:InventorySelect(weapon, false, true) end)
        end
        s.drawingUntil[slot] = s.ticks + 10
        local okH, have = pcall(function() return e:InventoryHaveWeapon(weapon) end)
        local okG, sel = pcall(function() return e:InventoryGetSelected() end)
        local inHand = hasWeaponInHand(e)
        dbgOnce(s, "wpn"..slot.."_"..weapon,
            "slot " .. slot .. " wpn=" .. weapon
            .. " add=" .. tostring(okA) .. ":" .. tostring(resA)
            .. " sel=" .. tostring(okS1) .. ":" .. tostring(resS1)
            .. " have=" .. tostring(okH) .. ":" .. tostring(have)
            .. " gotSel=" .. tostring(okG) .. ":" .. tostring(sel)
            .. " inHand=" .. tostring(inHand))
        return not inHand
    else
        s.drawingUntil[slot] = nil
        pcall(function() e:Aim(false) end)
        pcall(function() e:InventoryHolster(true) end)
        return false
    end
end

local function tryMove(s, slot, e, targetVec, modeStr, modeNum)
    -- Auto-probe valid MoveVec / MoveNav signature once and cache it.
    local kind = s.moveKind
    if kind == "mv_str" then
        return pcall(function() e:MoveVec(targetVec, modeStr) end)
    elseif kind == "mv_num" then
        return pcall(function() e:MoveVec(targetVec, modeNum) end)
    elseif kind == "mn_str" then
        return pcall(function() e:MoveNav(targetVec, modeStr) end)
    elseif kind == "mn_num" then
        return pcall(function() e:MoveNav(targetVec, modeNum) end)
    elseif kind == "none" then
        return false
    end
    local trials = {
        {"mv_str", function() e:MoveVec(targetVec, modeStr) end},
        {"mv_num", function() e:MoveVec(targetVec, modeNum) end},
        {"mn_str", function() e:MoveNav(targetVec, modeStr) end},
        {"mn_num", function() e:MoveNav(targetVec, modeNum) end},
    }
    for _, t in ipairs(trials) do
        local ok, err = pcall(t[2])
        dbgOnce(s, "try_"..t[1], "probe " .. t[1] .. ": ok=" .. tostring(ok) .. (err and (" err="..tostring(err)) or ""))
        if ok then
            s.moveKind = t[1]
            return true
        end
    end
    s.moveKind = "none"
    return false
end

local function tryFire(s, slot, e, pos, dir)
    local aimVec = Math:newVector(pos.x + dir.x * 30, pos.y + dir.y * 30, pos.z + 1.45)
    pcall(function() e:FreeFire() end)
    local okAim, errAim = pcall(function() e:AimAt(nil, aimVec, true) end)
    local okShot, errShot = pcall(function() e:ShootAt(nil, aimVec, 0.35) end)
    dbgOnce(s, "fire"..slot, "slot " .. slot
        .. " AimAt=" .. tostring(okAim) .. (errAim and (":"..tostring(errAim)) or "")
        .. " ShootAt=" .. tostring(okShot) .. (errShot and (":"..tostring(errShot)) or ""))
    s.firingSlot = s.firingSlot or {}
    s.firingSlot[slot] = true
end

local function stopFire(s, slot, e)
    if s.firingSlot and s.firingSlot[slot] then
        pcall(function() e:HoldFire() end)
        pcall(function() e:Aim(false) end)
        s.firingSlot[slot] = false
    end
end

local function syncMovement(s, slot, e, pos, dir, firing, crouch, speed)
    local cur = e:GetPos()
    local prev = s.prev[slot] or pos
    local stepDist = math.sqrt(dist2(pos, prev))
    local lag = math.sqrt(dist2(cur, pos))
    s.prev[slot] = {x=pos.x, y=pos.y, z=pos.z}
    local targetVec = Math:newVector(pos.x, pos.y, pos.z)
    local hasDir = dir.x^2 + dir.y^2 > 0.05
    local dirVec = hasDir and Math:newVector(dir.x, dir.y, 0) or nil

    pcall(function() e:SetStealthMove(crouch) end)

    -- Initial settle ticks: snap cleanly to spawn position.
    if s.ticks - (s.claimTick[slot] or 0) <= 3 then
        pcall(function() e:Stop() end)
        e:SetPos(targetVec)
        if dirVec then e:SetDir(dirVec) end
        s.moving[slot] = false
        return
    end

    local spd = speed or (stepDist * 10.0)
    if lag > 4.0 then
        pcall(function() e:Stop() end)
        e:SetPos(targetVec)
        if dirVec then e:SetDir(dirVec) end
        s.moving[slot] = false
    elseif spd > 0.35 or lag > 0.45 then
        local modeStr = (spd > 4.6 or lag > 2.4) and "SPRINT"
            or ((spd > 2.1 or lag > 1.1) and "RUN" or "WALK")
        local modeNum = modeStr == "SPRINT" and 3 or (modeStr == "RUN" and 2 or 1)
        -- Re-issue MoveVec every ~8 ticks (~130ms at 60Hz) or when mode changes so animations stay fluid.
        local lastMv = s.lastMoveTick and s.lastMoveTick[slot] or 0
        local lastMode = s.lastMoveMode and s.lastMoveMode[slot] or ""
        if not s.moving[slot] or lastMode ~= modeStr or (s.ticks - lastMv >= 8) then
            local ok = tryMove(s, slot, e, targetVec, modeStr, modeNum)
            if not ok then
                e:SetPos(targetVec)
                if dirVec then e:SetDir(dirVec) end
            end
            s.lastMoveTick = s.lastMoveTick or {}
            s.lastMoveMode = s.lastMoveMode or {}
            s.lastMoveTick[slot] = s.ticks
            s.lastMoveMode[slot] = modeStr
        end
        if lag > 2.0 then
            local mid = Math:newVector((cur.x + pos.x) * 0.5, (cur.y + pos.y) * 0.5, pos.z)
            e:SetPos(mid)
        end
        s.moving[slot] = true
    else
        if s.moving[slot] then
            pcall(function() e:Stop() end)
            s.moving[slot] = false
            if s.lastMoveMode then s.lastMoveMode[slot] = "" end
        end
        if lag > 0.25 then
            e:SetPos(targetVec)
        end
        if dirVec then
            e:SetDir(dirVec)
            pcall(function() e:TurnAtDir(dirVec) end)
        end
    end

    if firing and hasDir then
        tryFire(s, slot, e, pos, dir)
    else
        stopFire(s, slot, e)
    end
end

local function prepareNativePeer(s, slot, e, weapon)
    local okAct0, isAct0 = pcall(function() return e:IsActive() end)
    dbgOnce(s, "nat0_"..slot, "slot " .. slot .. " native pre-Activate IsActive=" .. tostring(okAct0) .. ":" .. tostring(isAct0))
    if not isAct0 then
        local initWpn = (weapon and weapon > 1) and weapon or 25
        pcall(function() e:InventoryAddWeapon(initWpn, 999) end)
        pcall(function() e:InventoryAddAmmo(initWpn, 999) end)
        pcall(function() e:InventorySetUnlimitedAmmo(true) end)
        pcall(function() e:InventorySelect(initWpn, true, true) end)
        local okA, resA = pcall(function() return e:Activate() end)
        dbgOnce(s, "natA_"..slot, "slot " .. slot .. " native Activate(preWpn="..initWpn..")=" .. tostring(okA) .. ":" .. tostring(resA))
    end
    local okAct1, isAct1 = pcall(function() return e:IsActive() end)
    local okG, sel = pcall(function() return e:InventoryGetSelected() end)
    local inHand = hasWeaponInHand(e)
    dbgOnce(s, "nat1_"..slot, "slot " .. slot .. " native post-Activate IsActive=" .. tostring(okAct1) .. ":" .. tostring(isAct1)
        .. " gotSel=" .. tostring(okG) .. ":" .. tostring(sel) .. " inHand=" .. tostring(inHand))
    if isAct1 then
        pcall(function() e:DespawnImmunity(true) end)
        pcall(function() e:Show(true) end)
        pcall(function() e:ShowModel(true) end)
        pcall(function() e:SetDemigod(true) end)
        pcall(function() e:EnableInjury(false) end)
        pcall(function() e:SetReactions(false, false, false) end)
        pcall(function() e:SetAggressivity(0) end)
        pcall(function() e:BlockSpeech(true) end)
        pcall(function() e:ScriptControl(true) end)
        pcall(function() e:InventorySetUnlimitedAmmo(true) end)
    end
    s.nativeSlots[slot] = true
    s.weapons[slot] = -1
    s.moving[slot] = false
    s.prev[slot] = nil
    s.claimTick[slot] = s.ticks
end

local function model(s, slot, pos, dir, state, speed, player, playerPos, inSquare)
    if (pos.x == 0 and pos.y == 0 and pos.z == 0) or dist2(pos, playerPos) > 220^2 then
        return false
    end
    local weapon = state % 64
    local firing = has(state, 64)
    local crouch = has(state, 128)
    local e = nil
    if sicily4_spawn_peer then
        local ok, nativeE = pcall(sicily4_spawn_peer, slot)
        if ok and nativeE and nativeE:IsValid() then
            e = nativeE
            if not s.nativeSlots[slot] then
                prepareNativePeer(s, slot, e, weapon)
            end
            local okAct, isAct = pcall(function() return e:IsActive() end)
            if not (okAct and isAct) then
                return false
            end
        end
    end
    if not e then
        local id = s.slots[slot]
        e = id and game.entitywrapper:GetEntityByGUID(id)
        if not aliveActor(e) or tostring(e:GetGuid()) ~= tostring(id) then
            if id then
                s.models[tostring(id)] = nil
                s.slots[slot] = nil
            end
            e = findStandIn(s, slot, player, playerPos, inSquare)
            if not e then return false end
        end
    end
    -- Wait for initial settle ticks to finish before drawing weapon so Stop() never cancels InventorySelect.
    local drawing = false
    if s.ticks - (s.claimTick[slot] or 0) > 4 then
        drawing = syncWeapon(s, slot, e, weapon)
    end
    if not drawing then
        syncMovement(s, slot, e, pos, dir, firing, crouch, speed)
    end
    return true
end

local function teammates(s, modelsEnabled, peers, player, pos, inSquare)
    local count = 0
    local stride = (#peers % 8 == 0) and 8 or 7
    for i=1,#peers,stride do
        local slot = peers[i]
        local p = {x=peers[i+1],y=peers[i+2],z=peers[i+3]}
        local d = {x=peers[i+4],y=peers[i+5]}
        local st = peers[i+6] or 0
        local spd = stride == 8 and peers[i+7] or nil
        if s.ticks % 16 == 1 and (p.x ~= 0 or p.y ~= 0 or p.z ~= 0) then
            pcall(function()
                if s.icons[slot] then game.navigation:UnregisterIconPos(s.icons[slot]) end
                s.icons[slot] = game.navigation:RegisterIconPos(p.x,p.y,1,1,"P"..slot,true)
            end)
        end
        if modelsEnabled == 1 then
            local ok, shown = pcall(model, s, slot, p, d, st, spd, player, pos, inSquare)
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
        if active and s.ids[i] and not has(s.down, bit) then
            s.down = s.down + bit
            dbgOnce(s, "dead_local_"..i, "local kill itSoldier"..i)
        end
        return
    end
    if not a:IsActive() or a:GetAIType() ~= enums.AI_TYPE.ENEMY
        or dist2(a:GetPos(),pos) > 120^2 then return end
    if not s.ids[i] then
        s.ids[i] = id
        s.seen = s.seen + bit
    end
    if active and has(shared, bit) and not s.applied[i] then
        pcall(function() a:SetDemigod(false) end)
        a.health = 0
        s.applied[i] = true
        dbgOnce(s, "dead_remote_"..i, "applied remote kill itSoldier"..i.." isDeath="..tostring(a:IsDeath()))
    end
end

local function playerState(s, p)
    local w = 0
    pcall(function()
        local v = p:InventoryGetSelected()
        if type(v) == "number" and v >= 0 and v < 64 then w = math.floor(v) end
    end)
    local fired = false
    if w > 1 then
        local ok, space = pcall(function() return p:InventoryHowMuchAmmoCanAdd(w) end)
        if ok and type(space) == "number" then
            if s.lastWpn == w and s.lastAmmoSpace ~= nil and space > s.lastAmmoSpace then
                fired = true
                s.fireHold = 2
                dbgOnce(s, "local_fire", "detected local shot wpn="..w.." ammoSpace="..s.lastAmmoSpace.."->"..space)
            end
            s.lastWpn, s.lastAmmoSpace = w, space
        end
    else
        s.lastWpn, s.lastAmmoSpace = w, nil
    end
    if s.fireHold > 0 then
        fired = true
        s.fireHold = s.fireHold - 1
    end
    local crouch = false
    pcall(function()
        if p:IsStealthMove() or p:IsCoverCrouch() then crouch = true end
    end)
    return w + (fired and 64 or 0) + (crouch and 128 or 0)
end

local function tick(pulse, epoch, activeFlag, deadBits, modelsEnabled, peers)
    local s = Sicily4State
    if not game or not game.game or not game.entitywrapper then
        return sendFrame(epoch or 0, 0)
    end
    local p = game.game:GetActivePlayer()
    if not p or not p:IsValid() or not p:IsActive() or p:IsDeath() then
        if s then release(s); Sicily4State = nil end
        return sendFrame(epoch or 0, 0)
    end

    local pos, dir = p:GetPos(), p:GetDir()
    -- When holding a firearm, prefer player camera horizontal look direction for accurate aiming.
    local okCam, camDir = pcall(function()
        local cam = game.cameramanager and game.cameramanager:GetPlayerMainCamera(0)
        return cam and cam:GetDir()
    end)
    if okCam and camDir and (camDir.x^2 + camDir.y^2 > 0.01) then
        local inv = 1.0 / math.sqrt(camDir.x^2 + camDir.y^2)
        dir = {x = camDir.x * inv, y = camDir.y * inv}
    end

    if not pulse or pulse == 0 then
        if s then
            s.silent = s.silent + 1
            if s.silent >= 90 then release(s); Sicily4State = nil end
        end
        -- Still stream local player coordinates over localhost UDP even before a room epoch is active.
        local st = s and playerState(s, p) or 0
        return sendFrame(0, 1, pos, dir, 0, 0, 0, st)
    end

    if not s or s.epoch ~= epoch then
        if s then release(s) end
        s = newState(epoch)
        Sicily4State = s
    end
    if s.pulse == pulse then
        s.silent = s.silent + 1
        if s.silent >= 90 then
            release(s)
            Sicily4State = nil
            return sendFrame(0, 1, pos, dir, 0, 0, 0, 0)
        end
    else
        s.silent, s.pulse = 0, pulse
    end
    local state = playerState(s, p)
    s.ticks = s.ticks + 1
    local inSquare = actor("corporal") and (actor("williams") or actor("angelo"))
    local status = 1
    if inSquare then
        local active = activeFlag == 1
        for i=1,24 do soldier(s, i, deadBits or 0, active, pos) end
        status = s.seen > 0 and 2 or 3
    end
    local models = 0
    if peers and #peers >= 7 then
        models = teammates(s, modelsEnabled or 0, peers, p, pos, inSquare)
    end
    sendFrame(epoch, status, pos, dir, s.seen, s.down, models, state)
end

function Sicily4Tick(pulse, epoch, activeFlag, deadBits, modelsEnabled, peers)
    local ok, err = pcall(tick, pulse, epoch, activeFlag, deadBits, modelsEnabled, peers)
    if not ok then
        if not Sicily4LastError or Sicily4LastError ~= tostring(err) then
            Sicily4LastError = tostring(err)
            local f = io.open(root.."error.txt","w")
            if f then f:write(Sicily4LastError); f:close() end
        end
        sendFrame(0, 4)
    end
end
