local function log(s) print("PTROUTE|"..s) end
if include then
    local ok,e=pcall(include,"PTCanalHint")
    if not ok then log("hint load error "..tostring(e)) end
end
local function read(f)
    local ok,v=pcall(f)
    if not ok then return "ERR("..tostring(v)..")" end
    return tostring(v)
end
local function describe(c)
    local x,y=c:GetX(),c:GetY()
    local coast=read(function() return Map.GetPlot(x,y):IsCoastalLand() end)
    local harbor=read(function()
        for _,key in ipairs({"DISTRICT_HARBOR","DISTRICT_ROYAL_NAVY_DOCKYARD","DISTRICT_COTHON"}) do
            local d=GameInfo.Districts[key]
            if d and c:GetDistricts():HasDistrict(d.Index,true) then return key end
        end
        return "none"
    end)
    local access=read(function()
        local locations={}
        for _,district in c:GetDistricts():Members() do
            local info=GameInfo.Districts[district:GetType()]
            if info and (info.TradeEmbark==true or info.TradeEmbark==1) and info.DistrictType~="DISTRICT_CITY_CENTER" then
                local dx,dy=district:GetX(),district:GetY()
                local distance=Map.GetPlotDistance(x,y,dx,dy)
                table.insert(locations,info.DistrictType.."@"..dx..","..dy.."/distance="..distance.."/complete="..tostring(district:IsComplete()))
            end
        end
        return #locations>0 and table.concat(locations,",") or "none"
    end)
    return c:GetOwner().."/"..c:GetID().." "..c:GetName().."@"..x..","..y.." coast="..coast.." harbor="..harbor.." access="..access
end
local function verdict(tm,id,origin,p,j)
    local rules=read(function() return tm:IsRouteAllowed(id,origin,p,j) end)
    local noCap=read(function() return tm:IsRouteAllowed(id,origin,p,j,true) end)
    local route=read(function() return tm:CanStartRoute(id,origin,p,j) end)
    local relaxed=read(function() return tm:CanStartRoute(id,origin,p,j,true) end)
    local path=read(function()
        local plots=tm:GetTradeRoutePath(id,origin,p,j)
        if plots==nil then return "nil" end
        local count=0
        for _ in pairs(plots) do count=count+1 end
        return count
    end)
    return " route="..route.." flagTrue="..relaxed.." plots="..path.." rules="..rules.." rulesNoCap="..noCap,
        relaxed,noCap,path
end
local function activePairs(id)
    local pairsByKey={}
    for _,o in Players[id]:GetCities():Members() do
        for _,r in ipairs(o:GetTrade():GetOutgoingRoutes() or {}) do
            local p,j=r.DestinationCityPlayer,r.DestinationCityID
            if p and j then
                pairsByKey[o:GetID().."/"..p.."/"..j]={o:GetID(),p,j}
            end
        end
    end
    return pairsByKey
end
local previous={}
local function snapshot(reason)
    local id=Game.GetLocalPlayer()
    if id<0 or not Players[id] then return end
    local old=previous[id] or {}
    local current=activePairs(id)
    local tm=Game.GetTradeManager()
    local function report(key,v,status)
        log("turn="..Game.GetCurrentGameTurn().." player="..id.." event="..reason.." pair="..key.." state="..status..
            verdict(tm,id,v[1],v[2],v[3]))
    end
    for k,v in pairs(old) do
        if not current[k] then report(k,v,"absent") end
    end
    for k,v in pairs(current) do
        if not old[k] then report(k,v,"present") end
    end
    previous[id]=current
end
local listeners={}
local closed=false
local function subscribe(event,fn)
    if not event then return end
    local function handler(...)
        if not closed and pcall and Game then fn(...) end
    end
    event.Add(handler)
    listeners[#listeners+1]={event,handler}
end
if ContextPtr and ContextPtr.SetShutdown then
    ContextPtr:SetShutdown(function()
        closed=true
        for _,entry in ipairs(listeners) do
            if entry[1].Remove then entry[1].Remove(entry[2]) end
        end
    end)
end
local function monitor(event,reason)
    if event then subscribe(event,function()
        if PTCanalHint then PTCanalHint.hide() end
        local ok,e=pcall(snapshot,reason)
        if not ok then log("snapshot error "..tostring(e)) end
    end) end
end
monitor(Events.LocalPlayerTurnBegin,"turn")
monitor(Events.TradeRouteActivityChanged,"activity")
monitor(Events.LoadScreenClose,"load")
local function probe()
    local u=UI.GetHeadSelectedUnit()
    local id=Game.GetLocalPlayer()
    if not u or u:GetOwner()~=id then return log("no selected local unit") end
    local o
    for _,c in Players[id]:GetCities():Members() do
        if c:GetX()==u:GetX() and c:GetY()==u:GetY() then o=c break end
    end
    if not o then return log("unit outside a local city center") end
    local tm=Game.GetTradeManager()
    local vis=PlayersVisibility[id]
    local t=UnitOperationTypes
    log("turn="..Game.GetCurrentGameTurn().." unit="..u:GetID().." origin="..describe(o).." capacity="..
        read(function() return Players[id]:GetTrade():GetOutgoingRouteCapacity() end))
    -- Reproduce only vanilla overview origin enumeration. Other overviews may differ.
    local legacy=read(function()
        local own=Players[id]:GetCities()
        for key in own:Members() do
            local found=own:FindID(key)
            if found and found:GetID()==o:GetID() then return true end
        end
        return false
    end)
    local targets={}
    local function check(c)
        local p,j=c:GetOwner(),c:GetID()
        if p==id and j==o:GetID() then return end
        if p~=id and not vis:IsRevealed(c:GetX(),c:GetY()) then return end
        local args={[t.PARAM_X0]=c:GetX(),[t.PARAM_Y0]=c:GetY(),[t.PARAM_X1]=u:GetX(),[t.PARAM_Y1]=u:GetY()}
        local op=read(function() return UnitManager.CanStartOperation(u,t.MAKE_TRADE_ROUTE,nil,args) end)
        local active=read(function()
            for _,r in ipairs(o:GetTrade():GetOutgoingRoutes() or {}) do
                if r.DestinationCityPlayer==p and r.DestinationCityID==j then return true end
            end
            return false
        end)
        local prev=read(function()
            local a=u:GetTrade():GetLastOriginTradeCityComponentID()
            local b=u:GetTrade():GetLastDestinationTradeCityComponentID()
            return a.player==id and a.id==o:GetID() and b.player==p and b.id==j
        end)
        local detail,canFree,rulesFree,points=verdict(tm,id,o:GetID(),p,j)
        local reason="UNRESOLVED"
        if active=="true" then reason="ACTIVE"
        elseif active=="false" then
            if canFree=="true" and legacy=="false" then reason="VANILLA_ORIGIN_OMITTED"
            elseif rulesFree=="false" then reason="RULES_BLOCKED"
            elseif rulesFree=="true" and canFree=="false" and (points=="nil" or points=="0") then
                reason="NO_PATH_RETURNED"
            elseif canFree=="true" and op=="false" then reason="CHECK_UNIT_OR_CAPACITY"
            elseif canFree=="true" and op=="true" then reason="OPERATION_ALLOWED" end
        end
        if PTCanalHint and reason=="NO_PATH_RETURNED" and p~=id and op=="false" and
           Players[id]:GetDiplomacy():HasMet(p) and tm:IsRouteAllowed(id,o:GetID(),p,j) then
            targets[#targets+1]=c
        end
        log("dest="..describe(c).." op="..op..detail.." active="..active.." previous="..prev..
            " vanillaOrigin="..legacy.." diagnosis="..reason)
    end
    for _,player in ipairs(Game.GetPlayers{Alive=true}) do
        for _,c in player:GetCities():Members() do
            local ok,e=pcall(check,c)
            if not ok then log("city error "..tostring(e)) end
        end
    end
    if PTCanalHint then
        local ok,e=pcall(PTCanalHint.show,id,o,u,tm,targets)
        if not ok then log("hint error "..tostring(e)) end
    end
    log("end")
end
subscribe(Events.InterfaceModeChanged,function(old,new)
    if PTCanalHint then PTCanalHint.hide() end
    if new==InterfaceModeTypes.MAKE_TRADE_ROUTE then
        local ok,e=pcall(probe)
        if not ok then log("error "..tostring(e)) end
    end
end)
log("loaded")
