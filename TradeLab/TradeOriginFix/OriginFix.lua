include("TradeOverview")

-- A Members key is an iteration index. Keep the city received alongside it.
local function enumerateOrigins(owner, players, manager, emit)
    local origins = owner:GetCities()
    local count = 0
    for _, player in ipairs(players) do
        for _, destination in player:GetCities():Members() do
            for _, origin in origins:Members() do
                if origin and manager:CanStartRoute(origin:GetOwner(), origin:GetID(),
                        destination:GetOwner(), destination:GetID(), true) then
                    emit(player, origin, destination)
                    count = count + 1
                end
            end
        end
    end
    return count
end

if type(AddRoute) == "function" and type(ViewAvailableRoutes) == "function"
    and type(SetAvailableRoutesTabSelected) == "function"
    and type(SetMyRoutesTabSelected) == "function"
    and type(SetRoutesToCitiesTabSelected) == "function"
    and type(CreateCityStateHeader) == "function" and type(CreatePlayerHeader) == "function"
    and not AddRouteInstancesFromTable then
    function ViewAvailableRoutes()
        SetMyRoutesTabSelected(false)
        SetRoutesToCitiesTabSelected(false)
        SetAvailableRoutesTabSelected(true)
        local id = Game.GetLocalPlayer()
        if id < 0 or not Players[id] then return end
        Controls.HeaderLabel:SetText(Locale.ToUpper("LOC_TRADE_OVERVIEW_AVAILABLE_ROUTES"))
        Controls.ActiveRoutesLabel:SetHide(true)
        local owner = Players[id]
        local headers, minors = {}, false
        local rows = {}
        local function flush()
            if #rows > 0 then
                print("OriginFix|rows="..table.concat(rows,","))
                rows = {}
            end
        end
        print("OriginFix|begin="..Game.GetCurrentGameTurn().."/"..id)
        local count = enumerateOrigins(owner, Game.GetPlayers(), Game.GetTradeManager(),
            function(player, origin, destination)
                if player:GetInfluence():CanReceiveInfluence() then
                    if not minors then
                        CreateCityStateHeader()
                        minors = true
                    end
                elseif not headers[player:GetID()] then
                    CreatePlayerHeader(player)
                    headers[player:GetID()] = true
                end
                AddRoute(owner, origin, player, destination, -1)
                rows[#rows+1] = origin:GetID().."/"..destination:GetOwner().."/"..destination:GetID()
                if #rows == 12 then flush() end
            end)
        flush()
        print("OriginFix|available="..count)
    end
    print("OriginFix|ready")
else
    print("OriginFix|other overview, skipped")
end
