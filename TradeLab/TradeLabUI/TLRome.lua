-- Trade Lab | single-player UI only. No operations, commands, or property writes.
local function log(s) print("TLROME|"..s) end
local function read(f)
    local ok,r=pcall(f)
    if not ok then return "ERR" end
    return tostring(r)
end
-- Read-only, restricted to this map's four matching origin coordinates.
local function egyptRoutes(id,cities,reason)
    if not (cities[182] and cities[446] and cities[710] and cities[974]) then return false end
    local civ=PlayerConfigurations[id]:GetCivilizationTypeName()
    local rome=civ=="CIVILIZATION_ROME"
    if not rome and civ~="CIVILIZATION_PORTUGAL" then return false end
    local me=Players[id]
    local tm=Game.GetTradeManager()
    local vis=PlayersVisibility[id]
    local function field(fun)
        local ok,v=pcall(fun)
        return ok and tostring(v) or "unknown"
    end
    local harborMap=Map.GetPlot(7,4):IsWater() and not Map.GetPlot(10,10):IsWater()
    local sideMap=harborMap and not Map.GetPlot(10,4):IsWater()
    if rome and not sideMap then return false end
    local tag=rome and "TLROMESIDE" or sideMap and "TLPTSIDE" or harborMap and "TLPTH" or "TLPT"
    print(tag.."|BEGIN|turn="..Game.GetCurrentGameTurn().."|event="..reason..
        "|capacity="..field(function()return me:GetTrade():GetOutgoingRouteCapacity()end)..
        "|active="..field(function()return me:GetTrade():GetNumOutgoingRoutes()end))
    for _,y in ipairs({4,10,16,22}) do
        local o=cities[y*44+6]
        local d
        if vis:IsRevealed(11,y) then
            for _,other in ipairs(Game.GetPlayers{Alive=true}) do
                if other:GetID()~=id and me:GetDiplomacy():HasMet(other:GetID()) then
                    for _,c in other:GetCities():Members() do
                        if c:GetX()==11 and c:GetY()==y then d=c end
                    end
                end
            end
        end
        local gate=Map.GetPlot(8,y)
        local short=Map.GetPlot(7,y)
        local layout=field(function()
            if sideMap then
                local canal=GameInfo.Districts.DISTRICT_CANAL.Index
                local harbor=GameInfo.Districts.DISTRICT_HARBOR.Index
                local x=y==4 and 10 or 9
                for i=6,13 do
                    if not vis:IsRevealed(i,y) then return false end
                    local plot=Map.GetPlot(i,y)
                    if plot:IsWater()~=((i>6 and i<x) or (i==13 and y==22)) then return false end
                    if (plot:GetDistrictType()==canal)~=(i==x and y~=16) then return false end
                    if (plot:GetDistrictType()==harbor)~=(i==13 and y==22) then return false end
                end
                for _,dy in ipairs({-1,1}) do
                    if Map.GetPlot(x-1,y+dy):IsWater() then return false end
                    if Map.GetPlot(x,y+dy):IsWater()~=(dy==-1 and y~=4) then return false end
                end
                return true
            end
            if harborMap then
                local harbor=GameInfo.Districts.DISTRICT_HARBOR.Index
                if not short:IsWater() or not gate:IsWater() then return false end
                if (gate:GetDistrictType()==harbor)~=(y==10) then return false end
                if (Map.GetPlot(9,y-1):GetDistrictType()==harbor)~=(y==16) then return false end
                for x=7,11 do
                    if not vis:IsRevealed(x,y) then return false end
                    if (x==9 or x==10) and Map.GetPlot(x,y):IsWater()~=(y==4) then return false end
                end
                return vis:IsRevealed(9,y-1)
            end
            local canal=GameInfo.Districts.DISTRICT_CANAL
            local forest=GameInfo.Features.FEATURE_FOREST
            if not canal or not forest then return false end
            if y==16 then
                if not gate:IsWater() then return false end
            elseif gate:GetDistrictType()~=canal.Index then return false end
            if short:IsMountain()~=(y==4) or short:IsHills()~=(y==22) then return false end
            if (short:GetFeatureType()==forest.Index)~=(y==22) then return false end
            for _,p in ipairs({{6,y+1},{7,y+1},{9,y},{10,y}}) do
                if not vis:IsRevealed(p[1],p[2]) or not Map.GetPlot(p[1],p[2]):IsWater() then return false end
            end
            return vis:IsRevealed(8,y) and vis:IsRevealed(7,y)
        end)
        local line=tag.."|ROW|y="..y.."|layout="..layout.."|road="..short:GetRouteType()
        if sideMap then
            local cases={[4]="direct",[10]="side",[16]="noCanal",[22]="sideHarbor"}
            line=line.."|case="..cases[y]
        elseif harborMap then
            local cases={[4]="coastal",[10]="ring3",[16]="ring2",[22]="inland"}
            line=line.."|case="..cases[y]
        end
        if not d then
            print(line.."|contact=false")
        else
            local a,p,b=o:GetID(),d:GetOwner(),d:GetID()
            local path=field(function()
                local list=tm:GetTradeRoutePath(id,a,p,b)
                if not list or #list==0 then return "none" end
                return table.concat(list,",")
            end)
            local op=field(function()
                for _,u in me:GetUnits():Members() do
                    if u:GetX()==6 and u:GetY()==y and u:GetType()==GameInfo.Units.UNIT_TRADER.Index then
                        local t=UnitOperationTypes
                        return UnitManager.CanStartOperation(u,t.MAKE_TRADE_ROUTE,nil,
                            {[t.PARAM_X0]=11,[t.PARAM_Y0]=y,[t.PARAM_X1]=6,[t.PARAM_Y1]=y})
                    end
                end
                return "none"
            end)
            print(line.."|contact=true|player="..p..
                "|rules="..field(function()return tm:IsRouteAllowed(id,a,p,b,true)end)..
                "|canFree="..field(function()return tm:CanStartRoute(id,a,p,b,true)end)..
                "|can="..field(function()return tm:CanStartRoute(id,a,p,b)end)..
                "|op="..op.."|path="..path)
        end
    end
    print(tag.."|END")
    return true
end

local function run(reason)
    local id=Game.GetLocalPlayer()
    local w,h=Map.GetGridSize()
    if id<0 or w~=44 or h~=26 or not Players[id] then return end
    local cities={}
    for _,city in Players[id]:GetCities():Members() do
        cities[city:GetY()*w+city:GetX()]=city
    end
    if egyptRoutes(id,cities,reason) then return end
    if not (cities[6*w+6] and cities[12*w+6] and cities[18*w+6]) then
        log("SKIP|expected three Roman origins not found")
        return
    end
    local test=Map.GetPlot(9,12)
    local hills=read(function() return test:IsHills() end)
    local forest=read(function() return test:GetFeatureType()==GameInfo.Features.FEATURE_FOREST.Index end)
    local road=read(function() return test:GetRouteType()>=0 end)
    local variant="unknown"
    if hills=="true" and forest=="true" and road=="false" then variant="hill"
    elseif hills=="false" and forest=="false" and road=="true" then variant="base" end
    local rows={6,12,18}
    if cities[22*w+6] and cities[22*w+22] and cities[23*w+9] then
        variant="combined"
        rows[4]=22
    end
    local tm=Game.GetTradeManager()
    local visibility=PlayersVisibility[id]
    log("BEGIN|turn="..Game.GetCurrentGameTurn().."|event="..reason.."|id="..id.."|variant="..variant..
        "|capacity="..read(function() return Players[id]:GetTrade():GetOutgoingRouteCapacity() end)..
        "|active="..read(function() return Players[id]:GetTrade():GetNumOutgoingRoutes() end))
    for _,y in ipairs(rows) do
        local o,d,p=cities[y*w+6],cities[y*w+22],cities[(y+1)*w+9]
        if not d then log("ERROR|missing destination y="..y) return end
        local a,b=o:GetID(),d:GetID()
        local function pair(f) return read(function() return f(tm,id,a,id,b,true) end) end
        local post=p and read(function() return p:GetTrade():HasActiveTradingPost(id) end) or "none"
        local rules=pair(tm.IsRouteAllowed)
        local can=pair(tm.CanStartRoute)
        local normal=read(function() return tm:CanStartRoute(id,a,id,b) end)
        local path=read(function()
            local list=tm:GetTradeRoutePath(id,a,id,b)
            if not list then return "none" end
            local points={}
            for _,n in ipairs(list) do
                local plot=Map.GetPlotByIndex(n)
                points[#points+1]=plot:GetX()..","..plot:GetY()
            end
            return #points==0 and "none" or table.concat(points,";")
        end)
        local postOp="none"
        local active,unitID,position,operation="unknown","none","none","none"
        local ok=pcall(function()
            local routes=o:GetTrade():GetOutgoingRoutes()
            if not routes then return end
            active="false"
            for _,r in ipairs(routes) do
                if r.DestinationCityPlayer==id and r.DestinationCityID==b then
                    active="true"
                    unitID=tostring(r.TraderUnitID)
                    position=read(function()
                        local u=Players[id]:GetUnits():FindID(r.TraderUnitID)
                        return u:GetX()..","..u:GetY()
                    end)
                end
            end
        end)
        if not ok then active="unknown" end
        if active=="false" then
            operation=read(function()
                local t=UnitOperationTypes
                for _,u in Players[id]:GetUnits():Members() do
                    if u:GetX()==6 and u:GetY()==y and u:GetType()==GameInfo.Units.UNIT_TRADER.Index then
                        local args={[t.PARAM_X0]=22,[t.PARAM_Y0]=y,[t.PARAM_X1]=6,[t.PARAM_Y1]=y}
                        local allowed=UnitManager.CanStartOperation(u,t.MAKE_TRADE_ROUTE,nil,args)
                        if p then
                            local mid={[t.PARAM_X0]=p:GetX(),[t.PARAM_Y0]=p:GetY(),[t.PARAM_X1]=6,[t.PARAM_Y1]=y}
                            postOp=read(function() return UnitManager.CanStartOperation(u,t.MAKE_TRADE_ROUTE,nil,mid) end)
                        end
                        return allowed
                    end
                end
                return "none"
            end)
        end
        local reverse=read(function() return tm:CanStartRoute(id,b,id,a,true) end)
        local leg1,leg2="none","none"
        if p then
            leg1=read(function() return tm:CanStartRoute(id,a,id,p:GetID(),true) end)
            leg2=read(function() return tm:CanStartRoute(id,p:GetID(),id,b,true) end)
        end
        local via="none"
        if leg1=="true" and leg2=="true" and post=="true" then
            via=read(function()
                local first=tm:GetTradeRoutePath(id,a,id,p:GetID())
                local last=tm:GetTradeRoutePath(id,p:GetID(),id,b)
                if not first or not last or #first<2 or #last<2 or #first>16 or #last>16 then return "invalid" end
                if first[1]~=y*w+6 or first[#first]~=(y+1)*w+9 or last[1]~=first[#first] or last[#last]~=y*w+22 then return "invalid" end
                local ids,seen={},{}
                local function append(n)
                    if seen[n] then return false end
                    local prev=ids[#ids]
                    if prev and Map.GetPlotDistance(prev%w,math.floor(prev/w),n%w,math.floor(n/w))~=1 then return false end
                    ids[#ids+1]=n
                    seen[n]=true
                    return true
                end
                for _,n in ipairs(first) do if not append(n) then return "invalid" end end
                for i=2,#last do if not append(last[i]) then return "invalid" end end
                return table.concat(ids,",")
            end)
        end
        local masked,bad,unroaded=0,0,0
        for yy=y,y+1 do
            for x=6,22 do
                local open=(yy==y and (y~=6 or x~=9)) or (yy==y+1 and y~=18 and (x==8 or x==9))
                local plot=Map.GetPlot(x,yy)
                if open and not visibility:IsRevealed(x,yy) then masked=masked+1 end
                if open==plot:IsMountain() then bad=bad+1 end
                if open and plot:GetRouteType()<0 then unroaded=unroaded+1 end
            end
        end
        log("ROW|y="..y.."|post="..post.."|rulesFree="..rules.."|canFree="..can.."|can="..normal..
            "|hidden="..masked.."|bad="..bad.."|missingRoad="..unroaded.."|path="..path..
            "|paired="..active.."|unit="..unitID.."|position="..position.."|op="..operation..
            "|reverse="..reverse.."|leg1="..leg1.."|leg2="..leg2.."|postOp="..postOp.."|via="..via)
    end
    log("END")
end
local listeners={}
local closed=false
local function watch(event,name)
    if not event then return end
    local function handler()
        if closed or not pcall or not Game then return end
        local ok,e=pcall(run,name)
        if not ok then log("ERROR|"..tostring(e)) end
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
watch(Events.LoadScreenClose,"load")
watch(Events.LocalPlayerTurnBegin,"turn")
watch(Events.TradeRouteActivityChanged,"activity")
log("loaded")
