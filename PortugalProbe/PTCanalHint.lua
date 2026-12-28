-- Candidate geometry only. No game state writes, requests or custom operations.
local function neighbors(plot,visit)
    for dir=0,5 do
        local p=Map.GetAdjacentPlot(plot:GetX(),plot:GetY(),dir)
        if p then visit(p) end
    end
end

-- Build once per chooser opening. Keep the sea and land arrivals separate.
local function buildIndex(id,city)
    local start=Map.GetPlot(city:GetX(),city:GetY())
    local visible=PlayersVisibility[id]
    local canalType=GameInfo.Districts.DISTRICT_CANAL
    local coastType=GameInfo.Terrains.TERRAIN_COAST
    if not canalType or not coastType then return nil end
    local canals={}
    for _,own in Players[id]:GetCities():Members() do
        for _,district in own:GetDistricts():Members() do
            if district:GetType()==canalType.Index and district:IsComplete() and not district:IsPillaged() then
                local tile=Map.GetPlot(district:GetX(),district:GetY())
                if tile then canals[tile:GetIndex()]=true end
            end
        end
    end
    if not next(canals) then return nil end
    local kinds={}
    local function kind(p)
        local k=p:GetIndex()
        if not kinds[k] then
            local t="closed"
            if visible:IsRevealed(p:GetX(),p:GetY()) then
                if p:GetDistrictType()==canalType.Index then
                    if canals[k] and p:GetOwner()==id then t="canal" end
                elseif p:GetTerrainType()==coastType.Index and not p:IsImpassable() then
                    t="sea"
                elseif not p:IsWater() and not p:IsImpassable() and not p:IsCity() then
                    t="land"
                end
            end
            kinds[k]=t
        end
        return kinds[k]
    end
    -- Standard Portugal ranges only. The last coastal step enters the destination.
    local function walk(mode,limit)
        local first={plot=start,depth=0}
        local seen={[start:GetIndex()]=first}
        local q={first}
        local head=1
        while head<=#q do
            local here=q[head]
            head=head+1
            if here.depth<limit then
                neighbors(here.plot,function(p)
                    local k=p:GetIndex()
                    if seen[k] then return end
                    local t=kind(p)
                    if t==mode or (here.depth>0 and t=="canal") then
                        local node={plot=p,depth=here.depth+1,parent=here,kind=t}
                        seen[k]=node
                        if mode=="sea" or t~="canal" then q[#q+1]=node end
                    end
                end)
            end
        end
        return seen
    end
    local land=walk("land",3)
    local overlap=false
    for _,v in pairs(land) do if v.kind=="canal" then overlap=true end end
    if not overlap then return nil end
    local sea=walk("sea",44)
    return function(dest)
        local goal=Map.GetPlot(dest:GetX(),dest:GetY())
        local best
        neighbors(goal,function(p)
            local tail=sea[p:GetIndex()]
            if not tail or tail.depth==0 or (best and best.steps<=tail.depth+1) then return end
            local v=tail
            local gate
            while v do
                local dry=land[v.plot:GetIndex()]
                if v.kind=="canal" and dry and dry.depth<v.depth and
                    3-dry.depth<tail.depth+1-v.depth then gate=v end
                v=v.parent
            end
            if not gate then return end
            local path={goal:GetIndex()}
            v=tail
            while v do
                table.insert(path,1,v.plot:GetIndex())
                v=v.parent
            end
            best={gate=gate.plot,steps=#path-1,path=path}
        end)
        return best
    end
end

local items,current={},1
local function hide()
    items={}
    current=1
    if Controls and Controls.RouteHint then Controls.RouteHint:SetHide(true) end
end
local function render()
    local item=items[current]
    if not item then return hide() end
    Controls.HintTitle:SetText("运河商路检查    "..current.." / "..#items)
    Controls.HintCities:SetText(item.from.."  →  "..item.to)
    Controls.HintReason:SetText("游戏未找到路径。沿岸候选 "..item.steps.." 步，经运河 ("..
        item.x..", "..item.y..")，尚未验证。")
    Controls.HintAlt:SetText(item.alt and ("可尝试将商人转移到 "..item.alt.." 再出发。") or
        "未找到同时满足转移和建路条件的其他起点。")
    Controls.HintAltButton:SetHide(not item.alt)
    Controls.HintNext:SetHide(#items<2)
    Controls.RouteHint:SetHide(false)
end
local function alternative(owner,origin,d,u,tm)
    local t=UnitOperationTypes
    if not t.TELEPORT_TO_CITY then return end
    local best,steps
    for _,a in Players[owner]:GetCities():Members() do
        if a:GetID()~=origin:GetID() and tm:CanStartRoute(owner,a:GetID(),d:GetOwner(),d:GetID()) then
            local args={[t.PARAM_X]=a:GetX(),[t.PARAM_Y]=a:GetY()}
            if UnitManager.CanStartOperation(u,t.TELEPORT_TO_CITY,nil,args) then
                local path=tm:GetTradeRoutePath(owner,a:GetID(),d:GetOwner(),d:GetID())
                if path and #path>1 and (not steps or #path<steps) then best,steps=a,#path end
            end
        end
    end
    return best
end
local function show(id,origin,unit,tm,targets)
    hide()
    if #targets==0 or not Controls or not Controls.RouteHint then return end
    if PlayerConfigurations[id]:GetCivilizationTypeName()~="CIVILIZATION_PORTUGAL" then return end
    local lookup=buildIndex(id,origin)
    if not lookup then return end
    for _,d in ipairs(targets) do
        local hit=lookup(d)
        if hit then
            local item={from=Locale.Lookup(origin:GetName()),to=Locale.Lookup(d:GetName()),
                        x=hit.gate:GetX(),y=hit.gate:GetY(),steps=hit.steps}
            local ok,alt=pcall(alternative,id,origin,d,unit,tm)
            if ok and alt then
                item.alt=Locale.Lookup(alt:GetName())
                item.ax,item.ay=alt:GetX(),alt:GetY()
            end
            items[#items+1]=item
            print("PTROUTE|COAST_CANDIDATE|dest="..d:GetOwner().."/"..d:GetID()..
                  "|path="..table.concat(hit.path,",").."|alt="..(item.alt or "none"))
        end
    end
    render()
end
if Controls and Controls.RouteHint then
    Controls.HintClose:RegisterCallback(Mouse.eLClick,hide)
    Controls.HintNext:RegisterCallback(Mouse.eLClick,function()
        if #items>0 then current=current%#items+1;render() end
    end)
    Controls.HintLocate:RegisterCallback(Mouse.eLClick,function()
        local v=items[current]
        if v then UI.LookAtPlot(v.x,v.y) end
    end)
    Controls.HintAltButton:RegisterCallback(Mouse.eLClick,function()
        local v=items[current]
        if v and v.alt then UI.LookAtPlot(v.ax,v.ay) end
    end)
end
PTCanalHint={show=show,hide=hide}
