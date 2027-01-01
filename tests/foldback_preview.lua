local calls = {}
local active = false
Map = {GetGridSize=function() return 2000, 30 end,
       GetPlotLocation=function(p) return p, 0 end,
       GetPlotDistance=function() return 1 end}
UILens = {SetLayerHexesPath = function(layer, player, path, marks, color)
    assert(layer == 7 and player == 0 and color == 42)
    calls[#calls+1] = {path, marks}
end}
UILens.IsLensActive = function() return active end
UILens.SetActive = function() active = true end
local file = assert(io.open("TradeLab/FoldbackPreview.lua", "r"))
local draw = assert(load(file:read("*a") .. "\nreturn TradeFixDrawPath"))()
file:close()
local function test(path, lengths, selected)
    calls = {}
    local before = table.concat(path,",")
    local marks = {{"TradeRoute_Destination",path[#path]}, {"TradeRoute_Destination",path[1]}}
    draw(7,0,path,marks,42,nil,nil,selected)
    assert(#calls == #lengths and before == table.concat(path,","))
    local rebuilt = {}
    for j,call in ipairs(calls) do
        local segment, tags = call[1], call[2]
        assert(#segment == lengths[j])
        local seen = {}
        for k,n in ipairs(segment) do
            assert(not seen[n])
            seen[n] = true
            if k==1 and j>1 then assert(n==rebuilt[#rebuilt])
            else rebuilt[#rebuilt+1] = n end
        end
        assert(#tags == (j==1 and 1 or 0) + (j==#calls and 1 or 0))
        for _,tag in ipairs(tags) do assert(seen[tag[2]]) end
    end
    assert(table.concat(rebuilt,",")==before)
    if #calls==1 then assert(calls[1][1]==path and calls[1][2]==marks) end
end
test({1,2,3,4}, {4})
test({534,535,536,537,581,537,493,494,495,496,497,498,499,500,501,502,503,504,505}, {5,15})
test({270,271,272,273,317,273,229,230,231,232,233,234,235,236,237,238,239,240,241,286,241,198,199,200,201,202,203,204,205}, {5,16,10})
test({0,1,2,3,4,1,5}, {5,3})
local sea = {}
for i=1,70 do sea[i] = i end
test(sea, {17,17,17,17,6}, true)
assert(active)
Map.GetGridSize = function() return 100, 20 end
test({98,99,0,1,2}, {5}, true)
calls = {}
draw(7,0,{1,2,50,51},{{"TradeRoute_Destination",51}},42,{[2]=3},{[3]=49},true)
assert(#calls==2 and calls[1][1][3]==3 and calls[2][1][1]==49 and #calls[2][2]==1)
Map.GetPlotDistance = function(x,y,u,v) return math.abs(x-u) end
calls = {}
draw(7,0,{2,3,50,51},{},42,nil,nil,true)
assert(#calls==2 and calls[1][1][2]==3 and calls[2][1][1]==50)
-- Real overview paths from the 106-column Portugal game. Simulate a distance
-- lookup that does not know about wrapping, including the diagonal case.
Map.GetGridSize = function() return 106, 66 end
Map.GetPlotLocation = function(i) return i%106, math.floor(i/106) end
Map.GetPlotDistance = function(x,y,u,v) return math.max(math.abs(x-u), math.abs(v-y)) end
for _,selected in ipairs({false,true}) do
    test({3076,3075,3074,3179,3178,3177}, {6}, selected)
    test({3286,3392,3603,3709,3708}, {5}, selected)
    test({3708,3709,3603,3392,3286}, {5}, selected)
    local line = {}
    for i=0,17 do line[#line+1] = 3074 + (15-i)%106 end
    test(line,{15,4}, selected)
    for j=1,18 do line[j]=3074+j end
    test(line,{16,3}, selected)
end
print("PASS: folds, long previews, portal, gaps and horizontal/diagonal map seams")
