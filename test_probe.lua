local callback,activity
local active=false
local omitted,blocked=false,false
Events={InterfaceModeChanged={Add=function(f) callback=f end},TradeRouteActivityChanged={Add=function(f) activity=f end}}
InterfaceModeTypes={MAKE_TRADE_ROUTE=1}
local function city(n)
    return {GetOwner=function() return n end,GetID=function() return n end,GetX=function() return n end,
        GetY=function() return 0 end,GetName=function() return "city"..n end,
        GetDistricts=function() return {HasDistrict=function() return true end,
            Members=function() return ipairs({{GetType=function() return 1 end,
                GetX=function() return n+3 end,GetY=function() return 0 end,
                IsComplete=function() return true end}}) end} end}
end
local u=city(0)
u.GetTrade=function() return {GetOutgoingRoutes=function()
    if active then return {{DestinationCityPlayer=1,DestinationCityID=1}} end
    return {}
end} end
local origin=u
u=city(0)
u.GetTrade=function() return {GetLastOriginTradeCityComponentID=function() return {player=0,id=0} end,
    GetLastDestinationTradeCityComponentID=function() return {player=1,id=1} end} end
UI={GetHeadSelectedUnit=function() return u end}
Map={GetPlot=function() return {IsCoastalLand=function() return true end} end,
    GetPlotDistance=function(x,y,dx,dy) return dx-x end}
local harbor={Index=1,DistrictType="DISTRICT_HARBOR",TradeEmbark=true}
GameInfo={Districts={DISTRICT_HARBOR=harbor,[1]=harbor}}
PlayersVisibility={[0]={IsRevealed=function(self,x) return x~=3 end}}
Players={[0]={GetCities=function() return {Members=function() return ipairs({origin}) end,FindID=function() if not omitted then return origin end end} end,
    GetTrade=function() return {GetOutgoingRouteCapacity=function() return 2 end} end}}
Game={GetPlayers=function() return {{GetCities=function() return {Members=function() return ipairs({city(1),city(2),city(3)}) end} end}} end,
    GetLocalPlayer=function() return 0 end, GetCurrentGameTurn=function() return 10 end,
    GetTradeManager=function() return {IsRouteAllowed=function(self,a,b,p,d,flag) return not active and (d==1 or flag==true) end,
    CanStartRoute=function(self,a,b,p,d,flag) return not blocked and not active and (d==1 or flag==true) end,
    GetTradeRoutePath=function(self,a,b,p,d) if d==1 then return {1,2} end end} end}
UnitOperationTypes={PARAM_X0=1,PARAM_X1=2,PARAM_Y0=3,PARAM_Y1=4,MAKE_TRADE_ROUTE=5}
UnitManager={CanStartOperation=function(unit,op,unused,args) assert(args[2]==0) return args[1]==2 end}
local lines={}
local output=print
print=function(s) table.insert(lines,s) end
dofile("PortugalProbe/PortugalProbe.lua")
callback(1,0)
assert(#lines==1)
callback(0,1)
assert(#lines==5 and lines[3]:find("op=false route=true flagTrue=true plots=2 rules=true rulesNoCap=true active=false previous=true")
    and lines[4]:find("op=true route=false flagTrue=true plots=nil rules=false rulesNoCap=true active=false previous=false"))
assert(lines[3]:find("access=DISTRICT_HARBOR@4,0/distance=3/complete=true"))
active=true
activity()
activity()
active=false
activity()
assert(#lines==7 and lines[6]:find("pair=0/1/1 state=present route=false flagTrue=false plots=2 rules=false"))
assert(lines[7]:find("pair=0/1/1 state=absent route=true flagTrue=true plots=2 rules=true"))
assert(lines[3]:find("diagnosis=CHECK_UNIT_OR_CAPACITY") and lines[4]:find("diagnosis=OPERATION_ALLOWED"))
omitted=true
callback(0,1)
assert(lines[#lines-1]:find("diagnosis=VANILLA_ORIGIN_OMITTED"))
blocked=true
callback(0,1)
assert(lines[#lines-1]:find("diagnosis=NO_PATH_RETURNED"))
active=true
callback(0,1)
assert(lines[#lines-2]:find("diagnosis=ACTIVE") and lines[#lines-1]:find("diagnosis=RULES_BLOCKED"))
output("PASS")
