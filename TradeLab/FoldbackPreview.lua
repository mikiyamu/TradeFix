-- Better Trade Screen passes the complete walk to the TradeRoutes lens.
-- Restart at a turning point before the next visit would repeat a plot.
local tradeFixPreviewDebug = false
local tradeFixPreviewLogged = {}
local function TradeFixDrawPath(layer, player, path, variations, color, entrances, exits, selected)
    local n = #path
    if n < 2 then
        if tradeFixPreviewDebug then print("TFPREVIEW|empty|plots=" .. n .. "|selected=" .. tostring(selected)) end
        return
    end
    local cuts, portals, wraps, gaps, repeats = 0, 0, 0, 0, 0
    local width = Map.GetGridSize()
    local seams = {}
    local function crosses(a,b)
        local x,y = Map.GetPlotLocation(a)
        local u,v = Map.GetPlotLocation(b)
        if width <= 2 or math.abs(x-u) ~= width-1 then return false end
        -- Even rows have their left diagonals in the preceding column.
        return y == v or (math.abs(y-v) == 1 and (x == 0) == (y % 2 == 0))
    end
    local sections, segment, seen = {}, {}, {}
    local function flush()
        if #segment >= 2 then sections[#sections+1] = segment end
        segment, seen = {}, {}
    end
    local function append(plot)
        local prev = segment[#segment]
        if prev == plot then return end
        if prev then
            local x, y = Map.GetPlotLocation(prev)
            local u, v = Map.GetPlotLocation(plot)
            local seam = crosses(prev, plot)
            if seam then
                wraps = wraps + 1
                if tradeFixPreviewDebug then seams[#seams+1] = tostring(prev) .. ">" .. tostring(plot) end
            end
            if not seam and Map.GetPlotDistance(x,y,u,v) > 1 then
                gaps = gaps + 1
                flush()
            elseif seen[plot] then
                repeats = repeats+1
                flush()
                segment[1], seen[prev] = prev, true
            end
        end
        segment[#segment+1], seen[plot] = plot, true
    end
    for i, plot in ipairs(path) do
        local exit = exits and exits[i]
        if exit and exit >= 0 then append(exit) end
        append(plot)
        local entrance = entrances and entrances[i]
        if entrance and entrance >= 0 then
            portals = portals+1
            append(entrance)
            flush()
        end
    end
    flush()
    -- Keep a point on either side of a wrap whenever possible. Never cut
    -- an otherwise continuous route down to a final one-edge fragment.
    local full = sections
    sections = {}
    for _, part in ipairs(full) do
        local first = 1
        while #part-first > 16 do
            local last = math.min(first+16, #part-2)
            while last > first+2 and
                (crosses(part[last-1],part[last]) or crosses(part[last],part[last+1])) do
                last = last-1
            end
            local chunk = {}
            for j=first,last do chunk[#chunk+1] = part[j] end
            sections[#sections+1] = chunk
            cuts = cuts+1
            first = last
        end
        if first == 1 then
            sections[#sections+1] = part
        else
            local tail = {}
            for j=first,#part do tail[#tail+1] = part[j] end
            sections[#sections+1] = tail
        end
    end
    local active = UILens.IsLensActive(layer)
    if selected and not active then UILens.SetActive(layer) end
    local key = tostring(path[1]) .. "-" .. tostring(path[n]) .. "-" .. tostring(n)
    if tradeFixPreviewDebug and (selected or ((repeats+wraps+gaps > 0) and not tradeFixPreviewLogged[key])) then
        tradeFixPreviewLogged[key] = true
        print("TFPREVIEW|path=" .. key .. "|selected=" .. tostring(selected)
            .. "|active=" .. tostring(active) .. "|segments=" .. #sections
            .. "|repeat=" .. repeats .. "|portals=" .. portals .. "|wrap=" .. wraps
            .. "|gap=" .. gaps .. "|cuts=" .. cuts .. "|seams=" .. table.concat(seams,","))
        if selected then print("TFPREVIEW|plots=" .. table.concat(path, ",")) end
    end
    if #sections == 1 and #sections[1] == n and portals == 0 and not next(exits or {}) then
        return UILens.SetLayerHexesPath(layer, player, path, variations, color)
    end
    for i, part in ipairs(sections) do
        local marks = {}
        for _, mark in ipairs(variations) do
            if (i == #sections and mark[2] == part[#part]) or (i == 1 and mark[2] == part[1]) then
                marks[#marks+1] = mark
            end
        end
        UILens.SetLayerHexesPath(layer, player, part, marks, color)
    end
end
