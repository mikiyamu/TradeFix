local hill=arg[1]=="hill"
local active=false
local onLoad,onActivity,shutdown
ContextPtr={SetShutdown=function(self,f)shutdown=f end}
GameInfo={Features={FEATURE_FOREST={Index=3}},Units={UNIT_TRADER={Index=9}}}
UnitOperationTypes={PARAM_X0=1,PARAM_Y0=2,PARAM_X1=3,PARAM_Y1=4,MAKE_TRADE_ROUTE=7}
UnitManager={CanStartOperation=function(u,t,f,a)
    assert(t==7 and a[1]==22 and a[2]==12 and a[3]==6 and a[4]==12)
    return hill
end}
local u={GetType=function()return 9 end,GetX=function()return active and 8 or 6 end,GetY=function()return active and 13 or 12 end}

Events={LoadScreenClose={Add=function(f) onLoad=f end}}
Events.TradeRouteActivityChanged={Add=function(f) onActivity=f end}
local removed=0
for _,evt in pairs(Events) do evt.Remove=function(f)assert(f==onLoad or f==onActivity);removed=removed+1 end end
local cities={}
local function city(x,y)
    cities[#cities+1]={GetX=function() return x end,GetY=function() return y end,
        GetID=function() return 44*y+x end,GetTrade=function() return {GetOutgoingRoutes=function()
        return active and y==12 and {{DestinationCityPlayer=0,DestinationCityID=550,TraderUnitID=42}} or {}
        end,HasActiveTradingPost=function() return true end} end}
end
for _,y in ipairs({6,12,18}) do
    city(6,y);city(22,y)
    if y~=18 then city(9,y+1) end
end
local function plot(x,y)
    return {GetX=function() return x end,GetY=function() return y end,IsHills=function() return hill end, GetFeatureType=function()return hill and 3 or -1 end,
      GetRouteType=function() return hill and x==9 and y==12 and -1 or 0 end,
      IsMountain=function() if y%2==0 then return x==9 and y==6 end return y==19 or (x~=8 and x~=9) end}
end
Map={GetGridSize=function() return 44,26 end,GetPlot=plot,GetPlotByIndex=function(i) return plot(i%44,math.floor(i/44)) end}
PlayersVisibility={[0]={IsRevealed=function() return true end}}
Players={[0]={GetUnits=function()return {Members=function() return ipairs({u}) end,FindID=function()return u end} end,GetCities=function() return {Members=function() return ipairs(cities) end} end,
    GetTrade=function() return {GetOutgoingRouteCapacity=function() return 1 end,GetNumOutgoingRoutes=function() return active and 1 or 0 end} end}}
Game={GetLocalPlayer=function() return 0 end,GetCurrentGameTurn=function() return 1 end,GetTradeManager=function()
    return {IsRouteAllowed=function(self,id,a,p,b,flag) return flag end, CanStartRoute=function(self,id,a,p,b,flag) return a==270 or (hill and a==534) end,
    GetTradeRoutePath=function(self,id,a,p,b)
       if hill and a==534 then local t={534,535,536,580,581};for i=538,550 do t[#t+1]=i end;return t end
       if a~=270 then return {} end
       local t={270,271,272,316,317}
       for i=274,286 do t[#t+1]=i end
       return t
    end}
end}
local raw=print
local lines={}
print=function(s) lines[#lines+1]=s end
dofile('TradeLab/TradeLabUI/TLRome.lua')
onLoad()
assert(#lines==6 and lines[6]=='TLROME|END',lines[#lines])
assert(lines[3]:find('post=true|rulesFree=true|canFree=true') and lines[3]:find('9,7;10,6'))
if hill then
    assert(lines[4]:find("op=true") and lines[4]:find("paired=false"))
    active=true
    onActivity()
    assert(lines[9]:find("paired=true|unit=42|position=8,13"))
else
assert(lines[4]:find('post=true|rulesFree=true|canFree=false') and lines[5]:find('post=none'))
for _,i in ipairs({3,4,5}) do assert(lines[i]:find('hidden=0|bad=0|missingRoad=0')) end
end
for _,s in ipairs(lines) do raw(s) end

local count=#lines
shutdown()
onLoad()
onActivity()
assert(#lines==count and removed==2)
