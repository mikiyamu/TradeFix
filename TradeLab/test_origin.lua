-- Verify the actual UI replacement, with a mock for vanilla controls.
local function makePlayer(id,ids,minor)
    local cities={}
    for _,cid in ipairs(ids) do
        local value=cid
        cities[#cities+1]={GetID=function() return value end,GetOwner=function()return id end}
    end
    return {GetID=function()return id end,
        GetInfluence=function()return {CanReceiveInfluence=function()return minor end} end,
        GetCities=function()return {Members=function()return ipairs(cities)end,
        FindID=function()error("city index lookup")end}end}
end
Players={[0]=makePlayer(0,{65536,131073,262147}),[1]=makePlayer(1,{900001}),[2]=makePlayer(2,{40001},true),[3]=makePlayer(3,{40002},true)}
local id=0
Game={GetLocalPlayer=function()return id end,GetPlayers=function()return {Players[0],Players[1],Players[2],Players[3]}end,
    GetTradeManager=function()return {CanStartRoute=function(_,p,a,q,b,ignore)
        assert(p==0 and ignore==true)
        return a==65536 and b~=65536 or a==131073 and q==1
    end}end}
Game.GetCurrentGameTurn=function()return 1 end
function include(n)assert(n=="TradeOverview")end
Controls={HeaderLabel={SetText=function()end},ActiveRoutesLabel={SetHide=function()end}}
Locale={ToUpper=function(s)return s end}
function SetMyRoutesTabSelected(x)assert(not x)end
function SetRoutesToCitiesTabSelected(x)assert(not x)end
function SetAvailableRoutesTabSelected(x)assert(x)end
local headers,minor,seen,n={},0,{},0
function CreatePlayerHeader(p)assert(not headers[p]);headers[p]=true end
function CreateCityStateHeader()minor=minor+1 end
function AddRoute(p,o,q,d,u)
    assert(p==Players[0] and u==-1 and q:GetID()==d:GetOwner())
    local k=o:GetID().."/"..d:GetID()
    assert(not seen[k])
    seen[k]=true
    n=n+1
end
function ViewAvailableRoutes()error("original")end
local path='TradeLab/TradeOriginFix/OriginFix.lua'
dofile(path)
ViewAvailableRoutes()
assert(n==6 and seen['65536/131073'] and seen['65536/262147'])
assert(headers[Players[0]] and headers[Players[1]] and minor==1)
id=-1
ViewAvailableRoutes()
assert(n==6)
local other=function()end
ViewAvailableRoutes=other
AddRouteInstancesFromTable=other
dofile(path)
assert(ViewAvailableRoutes==other)
print('PASS: two Ostia routes, international routes, ignored capacity, headers, inactive player, custom overview')
