local onTurn
Events={LocalPlayerTurnBegin={Add=function(f)onTurn=f end}}
local function city(x,y,id)
    return {GetID=function()return 44*y+x end,GetX=function()return x end,GetY=function()return y end,
        GetOwner=function()return id end,GetType=function()return 1 end}
end
local function player(x,id)
    local cities={}
    for _,y in ipairs({4,10,16,22}) do table.insert(cities,city(x,y,id)) end
    return {GetID=function()return id end,GetCities=function()return {Members=function()return ipairs(cities) end}end,
        GetUnits=function()return {Members=function()return ipairs({cities[2]})end}end,
        GetDiplomacy=function()return {HasMet=function()return true end}end,
        GetTrade=function()return {GetOutgoingRouteCapacity=function()return 2 end,GetNumOutgoingRoutes=function()return 0 end}end}
end
Players={[0]=player(6,0),[1]=player(11,1)}
PlayerConfigurations={[0]={GetCivilizationTypeName=function()return "CIVILIZATION_PORTUGAL" end}}
PlayersVisibility={[0]={IsRevealed=function()return true end}}
GameInfo={Districts={DISTRICT_CANAL={Index=3}},Units={UNIT_TRADER={Index=1}},Features={FEATURE_FOREST={Index=7}}}
Map={GetGridSize=function()return 44,26 end,GetPlot=function(x,y)
    return {GetDistrictType=function()return 3 end,IsWater=function()return true end,
        IsMountain=function()return y==4 end,IsHills=function()return y==22 end,
        GetFeatureType=function()return y==22 and 7 or -1 end,GetRouteType=function()return -1 end}
end}
Game={GetLocalPlayer=function()return 0 end,GetCurrentGameTurn=function()return 1 end,
    GetPlayers=function()return {Players[0],Players[1]}end,
    GetTradeManager=function()return {IsRouteAllowed=function()return true end,
    CanStartRoute=function(_,id,a)return a~=446 end,GetTradeRoutePath=function(_,id,a)
        if a~=446 then return {a,a+44,a+45,a+2,a+3,a+4,a+5} end
    end}end}
UnitOperationTypes={PARAM_X0=1,PARAM_Y0=2,PARAM_X1=3,PARAM_Y1=4,MAKE_TRADE_ROUTE=5}
UnitManager={CanStartOperation=function(u,t,f,a)assert(a[1]==11 and a[2]==10 and a[3]==6 and a[4]==10)return false end}
dofile("TradeLab/TradeLabUI/TLRome.lua")
onTurn()

GameInfo.Districts.DISTRICT_HARBOR={Index=4}
Map.GetPlot=function(x,y)
    return {IsWater=function()return x<=8 or y==4 or y%2==1 end,
        GetDistrictType=function()return ((x==8 and y==10) or (x==9 and y==15)) and 4 or -1 end,
        GetRouteType=function()return -1 end}
end
onTurn()

Map.GetPlot=function(x,y)
    return {IsWater=function()
        if y%2==1 then return x==9 and y%6==3 and y~=3 end
        return x==7 or x==8 or (x==9 and y==4) or (x==13 and y==22)
    end,GetDistrictType=function()
        if (x==10 and y==4) or (x==9 and (y==10 or y==22)) then return 3 end
        return x==13 and y==22 and 4 or -1
    end,GetRouteType=function()return -1 end}
end
onTurn()
PlayerConfigurations[0].GetCivilizationTypeName=function()return "CIVILIZATION_ROME" end
onTurn()
